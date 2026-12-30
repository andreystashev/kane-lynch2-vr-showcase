#define NOMINMAX
#include <windows.h>
#include <tlhelp32.h>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>
#include <shlwapi.h>
#include "profile.hpp"

// Installer preflight only. Never injects, changes input, or closes a process.
static int VerifyGame(const wchar_t* path,bool detailed) {
    // Inspect the original file without loading it or invoking the Steam adapter.
    // This branch only reads the EXE; installation/configuration has separate modes.
    ExecutableIdentity identity{};
    if(!InspectExecutable(path,identity)) {
        std::fputs("Could not read the game executable.\n",stderr);
        return 5;
    }
    const bool supported=identity.Supported();
    std::printf("%s: %s\nSHA256: %s\n",supported?"Supported":"Unsupported",identity.BuildName(),identity.sha256);
    if(identity.fingerprintMatched)
        std::printf("Qualification: compatible Steam fingerprint; Valve signature %s.\n",identity.valveSignatureValid?"verified":"not verified");
    std::printf("%ls\n",ExecutableCheckText(identity.check));
    if(detailed)switch(identity.check){
        case ExeCheck::ValveLowViolence:return 6;
        case ExeCheck::UnsignedExact:return 8;
        case ExeCheck::Format:return 10;
        case ExeCheck::Layout:return 11;
        case ExeCheck::Native:return 12;
        case ExeCheck::Resources:return 13;
        case ExeCheck::Untrusted:return 14;
        default:break;
    }
    return supported?0:3;
}
static std::wstring Full(const std::wstring& path) {
    wchar_t output[32768]{};
    const DWORD size=GetFullPathNameW(path.c_str(),32768,output,nullptr);
    if(!size||size>=32768)return {};
    std::wstring value(output,size);
    for(auto& ch:value)if(ch==L'/')ch=L'\\';
    while(value.size()>3&&value.back()==L'\\')value.pop_back();
    return value;
}
static bool Under(const std::wstring& path,const std::wstring& folder) {
    return path.size()>folder.size()&&_wcsnicmp(path.c_str(),folder.c_str(),folder.size())==0&&path[folder.size()]==L'\\';
}
static bool Relevant(const wchar_t* name) {
    for(const wchar_t* candidate:{L"kl2.exe",L"LaunchVR.exe",L"KaneLynch2VRHost.exe",L"KaneLynch2OpenXRHost.exe",L"KaneLynch2VRSettings.exe",L"KaneLynch2VRSetupGuard.exe"})
        if(_wcsicmp(name,candidate)==0)return true;
    return false;
}
static int Check(const wchar_t* requested) {
    const std::wstring input=requested;
    if(input.size()<3||input.find_first_of(L"\r\n\"")!=std::wstring::npos||
       !((input[1]==L':'&&(input[2]==L'\\'||input[2]==L'/'))||input.substr(0,2)==L"\\\\"))return 5;
    const auto folder=Full(input);if(folder.empty())return 5;
    const HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
    if(snapshot==INVALID_HANDLE_VALUE)return 5;
    PROCESSENTRY32W entry{};entry.dwSize=sizeof(entry);int result=0;
    if(!Process32FirstW(snapshot,&entry)){CloseHandle(snapshot);return 5;}
    do {
        if(entry.th32ProcessID==GetCurrentProcessId()||!Relevant(entry.szExeFile))continue;
        const HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,entry.th32ProcessID);
        if(!process){if(GetLastError()!=ERROR_INVALID_PARAMETER)result=5;continue;}
        wchar_t image[32768]{};DWORD length=32768;
        if(!QueryFullProcessImageNameW(process,0,image,&length)) {
            if(WaitForSingleObject(process,0)!=WAIT_OBJECT_0)result=5;
            CloseHandle(process);continue;
        }
        const auto path=Full(image);
        if(path.empty()){CloseHandle(process);result=5;continue;}
        if(Under(path,folder)){CloseHandle(process);result=4;break;}
        if(_wcsicmp(entry.szExeFile,L"kl2.exe")==0) {
            HANDLE modules=INVALID_HANDLE_VALUE;
            for(int attempt=0;attempt<8;++attempt) {
                modules=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE|TH32CS_SNAPMODULE32,entry.th32ProcessID);
                if(modules!=INVALID_HANDLE_VALUE||GetLastError()!=ERROR_BAD_LENGTH)break;
                Sleep(1);
            }
            if(modules==INVALID_HANDLE_VALUE){if(WaitForSingleObject(process,0)!=WAIT_OBJECT_0)result=5;}
            else {
                MODULEENTRY32W module{};module.dwSize=sizeof(module);
                if(!Module32FirstW(modules,&module)){if(WaitForSingleObject(process,0)!=WAIT_OBJECT_0)result=5;}
                else {
                    do {
                        const auto modulePath=Full(module.szExePath);
                        if(modulePath.empty()){result=5;continue;}
                        if(Under(modulePath,folder)){result=4;break;}
                    }while(Module32NextW(modules,&module));
                    if(result!=4&&GetLastError()!=ERROR_NO_MORE_FILES&&WaitForSingleObject(process,0)!=WAIT_OBJECT_0)result=5;
                }
                CloseHandle(modules);
            }
        }
        CloseHandle(process);if(result==4)break;
    }while(Process32NextW(snapshot,&entry));
    if(result!=4&&GetLastError()!=ERROR_NO_MORE_FILES)result=5;
    CloseHandle(snapshot);return result;
}
struct IniPatch {const wchar_t *section,*key,*value;bool onlyIfMissing=false;};
static int PatchConfig(const wchar_t* folder,const wchar_t* file,std::initializer_list<IniPatch> changes) {
    const auto app=Full(folder);if(app.empty())return 5;
    const auto attributes=GetFileAttributesW(app.c_str());
    if(attributes==INVALID_FILE_ATTRIBUTES||!(attributes&FILE_ATTRIBUTE_DIRECTORY)||(attributes&FILE_ATTRIBUTE_REPARSE_POINT))return 5;
    const auto config=app+L"\\"+file;std::wstring text;
    HANDLE input=CreateFileW(config.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(input!=INVALID_HANDLE_VALUE){
        LARGE_INTEGER length{};
        if(!GetFileSizeEx(input,&length)||length.QuadPart<0||length.QuadPart>4194304){CloseHandle(input);return 5;}
        const DWORD size=static_cast<DWORD>(length.QuadPart);std::vector<char> bytes(size);DWORD read=0;
        const bool ok=ReadFile(input,bytes.data(),size,&read,nullptr)&&read==size;CloseHandle(input);if(!ok)return 5;
        if(size>=2&&static_cast<unsigned char>(bytes[0])==255&&static_cast<unsigned char>(bytes[1])==254){
            if(size&1)return 5;text.assign(reinterpret_cast<const wchar_t*>(bytes.data()+2),(size-2)/2);
        }else if(size){
            const int offset=size>=3&&static_cast<unsigned char>(bytes[0])==239&&static_cast<unsigned char>(bytes[1])==187&&static_cast<unsigned char>(bytes[2])==191?3:0;
            int length=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes.data()+offset,size-offset,nullptr,0);
            const UINT encoding=length?CP_UTF8:CP_ACP;
            if(!length)length=MultiByteToWideChar(encoding,0,bytes.data()+offset,size-offset,nullptr,0);
            if(!length)return 5;text.resize(length);MultiByteToWideChar(encoding,0,bytes.data()+offset,size-offset,text.data(),length);
        }
    }else if(GetLastError()!=ERROR_FILE_NOT_FOUND)return 5;
    const auto stage=config+L".setup-"+std::to_wstring(GetCurrentProcessId())+L".tmp";
    HANDLE output=CreateFileW(stage.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);if(output==INVALID_HANDLE_VALUE)return 5;
    const wchar_t bom=0xfeff;DWORD written=0;
    bool ok=WriteFile(output,&bom,2,&written,nullptr)&&written==2;
    ok=ok&&WriteFile(output,text.data(),DWORD(text.size()*2),&written,nullptr)&&written==text.size()*2;
    ok=ok&&FlushFileBuffers(output);CloseHandle(output);
    for(const auto& change:changes){
        if(!ok)break;
        wchar_t existing[16]{};
        if(change.onlyIfMissing&&GetPrivateProfileStringW(change.section,change.key,L"",existing,16,stage.c_str()))continue;
        ok=WritePrivateProfileStringW(change.section,change.key,change.value,stage.c_str())!=FALSE;
    }
    if(ok)ok=MoveFileExW(stage.c_str(),config.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=FALSE;
    if(!ok)DeleteFileW(stage.c_str());return ok?0:5;
}
static int SaveSelection(const wchar_t* folder,const wchar_t* game,bool automatic,const wchar_t* approval=L"") {
    const auto app=Full(folder),target=Full(game);if(app.empty()||target.empty()||
        GetFileAttributesW(target.c_str())==INVALID_FILE_ATTRIBUTES||_wcsicmp(PathFindFileNameW(target.c_str()),L"kl2.exe"))return 5;
    std::wstring selected;
    if(!automatic){
        wchar_t relative[MAX_PATH]{};
        selected=PathRelativePathToW(relative,app.c_str(),FILE_ATTRIBUTE_DIRECTORY,target.c_str(),FILE_ATTRIBUTE_NORMAL)?relative:target;
        if(selected.size()>2&&selected.substr(0,2)==L".\\")selected.erase(0,2);
    }
    if(*approval){
        ExecutableIdentity identity;
        if(!InspectExecutable(target.c_str(),identity)||!identity.CanConfirm()||
           std::wstring(identity.sha256,identity.sha256+64)!=approval)return 5;
    }
    return PatchConfig(folder,L"launcher.ini",{{L"Launcher",L"GameExe",selected.c_str()},
        {L"Launcher",L"ConfirmedExecutableSHA256",approval}});
}
static int ReleaseProfile(const wchar_t* folder) {
    // Release upgrades keep gameplay choices and connection paths, but must
    // never inherit a developer build's recorder, probes or logging switches.
    return PatchConfig(folder,L"vr.ini",{
        {L"Diagnostics",L"ReleaseMode",L"1"},{L"Diagnostics",L"PerformanceLogging",L"0"},
        {L"Diagnostics",L"MarketVisibilityTrace",L"0"},{L"Diagnostics",L"ShaderProjectionProbe",L"0"},
        {L"Launcher",L"RecorderEnabled",L"0"},{L"Logging",L"StatusLogging",L"0"},
        {L"VR",L"ProfileTiming",L"0"},{L"VR",L"RenderProbe",L"0"},{L"VR",L"CaptureWithoutHost",L"0"},
        {L"Hands",L"DebugAimCompare",L"0"},{L"VR",L"AutoStart",L"1"},
        // Older installers preserved vr.ini wholesale. Supply new defaults
        // for absent keys while respecting explicit compatibility overrides.
        {L"VR",L"NativeStereoViews",L"1",true},{L"VR",L"GPUSharedD3D9",L"1",true},
        {L"VR",L"GPUSharedD3D9EarlyPoll",L"1",true},{L"VR",L"RoomScale",L"1",true},
        {L"VR",L"EyeLevelOffsetMm",L"-30",true},{L"VR",L"OriginalMarkers",L"1",true},
        {L"VR",L"OriginalTutorials",L"1",true},{L"VR",L"OriginalWeaponIcon",L"1",true},
        {L"Hands",L"WeaponCollision",L"1",true},{L"Hands",L"PhysicalReload",L"1",true},
        {L"Hands",L"InventoryHaptics",L"1",true},{L"Hands",L"VirtualStock",L"1",true},
        {L"Hands",L"ReducedSpread",L"1",true}});
}
int wmain(int count,wchar_t** arguments) {
    if(count==3&&std::wcscmp(arguments[1],L"--verify-game")==0)return VerifyGame(arguments[2],false);
    if(count==3&&std::wcscmp(arguments[1],L"--verify-game-detail")==0)return VerifyGame(arguments[2],true);
    if(count==3&&std::wcscmp(arguments[1],L"--check-install-path")==0)return Check(arguments[2]);
    if((count==4||count==5)&&std::wcscmp(arguments[1],L"--save-game-selection")==0)return SaveSelection(arguments[2],arguments[3],false,count==5?arguments[4]:L"");
    if((count==4||count==5)&&std::wcscmp(arguments[1],L"--save-auto-selection")==0)return SaveSelection(arguments[2],arguments[3],true,count==5?arguments[4]:L"");
    if(count==3&&std::wcscmp(arguments[1],L"--apply-release-profile")==0)return ReleaseProfile(arguments[2]);
    // Isolated smoke fixtures use an event instead of terminating a test process.
    if(count==3&&std::wcscmp(arguments[1],L"--hold-test-event")==0) {
        const HANDLE event=OpenEventW(SYNCHRONIZE,FALSE,arguments[2]);if(!event)return 5;
        const DWORD result=WaitForSingleObject(event,300000);CloseHandle(event);
        return result==WAIT_OBJECT_0?0:5;
    }
    return 5;
}
