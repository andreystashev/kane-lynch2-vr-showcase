// LaunchVR.exe (x86): starts Kane & Lynch 2: Dog Days and injects
// KaneLynch2VR.dll, following the Blood Money / Contracts launcher's process
// lifecycle and checks.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <cerrno>
#include <climits>
#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>
#include "profile.hpp"
#include "audio_guard.hpp"
#include "game_renderer.hpp"
#include "graphics_profile.hpp"
#include "native_resolution_settings.hpp"
#include "launcher_paths.hpp"
#include "release_policy.hpp"
#include "diagnostic_session.hpp"
#include "kl2_launch_connection.hpp"
#include "steam_launch_preflight.hpp"
#include "kl2_startup_status.hpp"
#include "kl2_steam_launch_wait.hpp"
#include "kl2_compatibility_report.hpp"
#include "kl2_extended_diagnostics.hpp"
#include "kl2_low_violence_panel.hpp"

namespace {
constexpr const wchar_t* kGameExeName=L"KL2.EXE";
enum class ExistingModule { Missing, SamePath, OtherPath, Unavailable };
Kl2Diagnostics::Session launcherDiagnostics;
FILE* launcherLog=nullptr;
std::atomic<std::uint64_t> launcherLogBytes{0};
constexpr std::uint64_t MaximumLauncherLogBytes=32ull*1024*1024;
struct SavedErrors {
    DWORD windows=GetLastError();int crt=errno;
    ~SavedErrors(){errno=crt;SetLastError(windows);}
};
void RecordLaunchText(const char* message,bool important=false) noexcept {
    SavedErrors saved;
    if(important)launcherDiagnostics.Error(message);else launcherDiagnostics.Observe(message);
    if(!launcherLog)return;
    char line[8192]{};const auto result=std::snprintf(line,sizeof(line),"[%lu] %s",GetTickCount(),message);
    if(result<=0)return;
    const auto bytes=std::min<std::uint64_t>(static_cast<unsigned>(result),sizeof(line)-1);
    auto prior=launcherLogBytes.load(std::memory_order_relaxed);
    do{if(prior>MaximumLauncherLogBytes-bytes)return;}
    while(!launcherLogBytes.compare_exchange_weak(prior,prior+bytes,std::memory_order_relaxed));
    const bool written=std::fwrite(line,1,static_cast<std::size_t>(bytes),launcherLog)==bytes;
    if(std::fflush(launcherLog)!=0||!written)launcherDiagnostics.Error("Launcher text log write failed");
}
void RecordLaunchWide(const wchar_t* message,bool important=false) noexcept {
    SavedErrors saved;
    if(!launcherDiagnostics.Ready())return;
    char utf8[8192]{};
    // Bound both the conversion and stack storage. No environment or command
    // line is collected: these are only messages already emitted by this CLI.
    const auto count=std::min<std::size_t>(std::wcslen(message),2047);
    const int bytes=WideCharToMultiByte(CP_UTF8,0,message,static_cast<int>(count),utf8,sizeof(utf8)-1,nullptr,nullptr);
    if(bytes>0){utf8[bytes]=0;RecordLaunchText(utf8,important);}
    else launcherDiagnostics.Error("Launcher wide log formatting failed");
}
int Print(const char* format,...) {
    SavedErrors saved;va_list arguments;va_start(arguments,format);va_list output;va_copy(output,arguments);
    const int result=std::vprintf(format,output);va_end(output);
    if(launcherDiagnostics.Ready()){
        char text[8192]{};const int formatted=std::vsnprintf(text,sizeof(text),format,arguments);
        text[sizeof(text)-1]=0;
        if(formatted>=0)RecordLaunchText(text);else launcherDiagnostics.Error("Launcher log formatting failed");
    }
    va_end(arguments);return result;
}
void PrintLine(const char* message){Print("%s\n",message);}
int PrintWide(FILE* stream,const wchar_t* format,...) {
    SavedErrors saved;va_list arguments;va_start(arguments,format);va_list output;va_copy(output,arguments);
    const int result=std::vfwprintf(stream,format,output);va_end(output);
    if(launcherDiagnostics.Ready()){
        wchar_t text[2048]{};std::vswprintf(text,std::size(text),format,arguments);text[std::size(text)-1]=0;
        RecordLaunchWide(text);
    }
    va_end(arguments);return result;
}
void OpenLauncherDiagnostics(const std::wstring& directory) noexcept {
    SavedErrors saved;
    try {
        if(!Kl2ReleasePolicy::Read(directory+L"vr.ini").logging||
           !launcherDiagnostics.Open(directory,GetCurrentProcessId(),L"launcher","0.7.3",GetCurrentProcess()))return;
        launcherLog=_wfopen(launcherDiagnostics.Path(L"LaunchVR.log").c_str(),L"ab");
        if(!launcherLog)launcherDiagnostics.Error("Launcher text log open failed");
    }catch(...){launcherDiagnostics.Error("Launcher optional diagnostics initialization failed");}
}
void StartLauncherDiagnostics() noexcept {
    SavedErrors saved;wchar_t path[32768]{};
    const auto length=GetModuleFileNameW(nullptr,path,std::size(path));
    auto* tail=std::wcsrchr(path,L'\\');
    if(!length||length>=std::size(path)||!tail)return;
    tail[1]=0;
    try{OpenLauncherDiagnostics(path);}catch(...){launcherDiagnostics.Error("Launcher optional diagnostics path failed");}
}
void CloseLauncherDiagnostics() noexcept {
    SavedErrors saved;
    if(launcherLog){if(std::fclose(launcherLog)!=0)launcherDiagnostics.Error("Launcher text log close failed");launcherLog=nullptr;}
}

std::vector<DWORD> GamePids() {
    std::vector<DWORD> pids;
    HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
    if(snapshot==INVALID_HANDLE_VALUE)return pids;
    PROCESSENTRY32W entry{};entry.dwSize=sizeof(entry);
    if(Process32FirstW(snapshot,&entry))do {
        if(_wcsicmp(entry.szExeFile,kGameExeName)==0)pids.push_back(entry.th32ProcessID);
    }while(Process32NextW(snapshot,&entry));
    CloseHandle(snapshot);return pids;
}
bool Contains(const std::vector<DWORD>& pids,DWORD pid) {
    for(DWORD candidate:pids)if(candidate==pid)return true;
    return false;
}

bool RegularFile(const std::wstring& path) {
    const DWORD attributes=GetFileAttributesW(path.c_str());
    return attributes!=INVALID_FILE_ATTRIBUTES&&!(attributes&FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring NormalizePath(std::wstring path) {
    for(wchar_t& c:path)if(c==L'/')c=L'\\';
    if(path.compare(0,4,L"\\\\?\\")==0)path.erase(0,4);
    return path;
}

bool SamePath(const std::wstring& a,const std::wstring& b) {
    const auto first=NormalizePath(a),second=NormalizePath(b);
    return _wcsicmp(first.c_str(),second.c_str())==0;
}

DWORD ParsePid(const wchar_t* argument) {
    if(!argument||!argument[0]||argument[0]<L'0'||argument[0]>L'9')return 0;
    wchar_t* end=nullptr;errno=0;
    const unsigned long value=wcstoul(argument,&end,10);
    return !errno&&end!=argument&&!*end&&value>0&&value<=ULONG_MAX?static_cast<DWORD>(value):0;
}

ExistingModule InspectModule(DWORD pid,const std::wstring& expected) {
    const auto normalized=NormalizePath(expected);
    const wchar_t* name=wcsrchr(normalized.c_str(),L'\\');
    if(!name)return ExistingModule::Unavailable;
    ++name;
    HANDLE snapshot=INVALID_HANDLE_VALUE;
    for(int attempt=0;attempt<8;++attempt) {
        snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE|TH32CS_SNAPMODULE32,pid);
        if(snapshot!=INVALID_HANDLE_VALUE||GetLastError()!=ERROR_BAD_LENGTH)break;
        Sleep(1);
    }
    if(snapshot==INVALID_HANDLE_VALUE)return ExistingModule::Unavailable;
    MODULEENTRY32W entry{};entry.dwSize=sizeof(entry);
    ExistingModule result=ExistingModule::Missing;
    if(Module32FirstW(snapshot,&entry))do {
        if(_wcsicmp(entry.szModule,name)==0) {
            result=SamePath(entry.szExePath,expected)?ExistingModule::SamePath:ExistingModule::OtherPath;
            if(result==ExistingModule::OtherPath)break;
        }
    }while(Module32NextW(snapshot,&entry));
    else result=ExistingModule::Unavailable;
    CloseHandle(snapshot);return result;
}

bool RemoteLoad(HANDLE process,const wchar_t* path) {
    const SIZE_T size=(wcslen(path)+1)*sizeof(wchar_t);
    void* remote=VirtualAllocEx(process,nullptr,size,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
    if(!remote)return false;
    SIZE_T written=0;
    if(!WriteProcessMemory(process,remote,path,size,&written)||written!=size) {
        VirtualFreeEx(process,remote,0,MEM_RELEASE);return false;
    }
    const auto load=reinterpret_cast<LPTHREAD_START_ROUTINE>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"LoadLibraryW"));
    HANDLE thread=load?CreateRemoteThread(process,nullptr,0,load,remote,0,nullptr):nullptr;
    if(!thread){VirtualFreeEx(process,remote,0,MEM_RELEASE);return false;}
    const DWORD wait=WaitForSingleObject(thread,15000);DWORD result=0;
    if(wait==WAIT_OBJECT_0) {
        GetExitCodeThread(thread,&result);
        VirtualFreeEx(process,remote,0,MEM_RELEASE);
    }
    CloseHandle(thread);return wait==WAIT_OBJECT_0&&result!=0;
}

struct Package {
    std::wstring folder,module;
};
void SaveLaunchError(const Package& package,const std::wstring& error){
    RecordLaunchWide(error.c_str(),true);
    if(Kl2ReleasePolicy::Read(package.folder+L"vr.ini").quiet){std::fwprintf(stderr,L"%ls\n",error.c_str());return;}
    FILE* f=_wfopen((package.folder+L"KaneLynch2VR-launch-error.txt").c_str(),L"wb");if(!f)return;
    const wchar_t bom=0xFEFF;std::fwrite(&bom,sizeof(bom),1,f);std::fwrite(error.data(),sizeof(wchar_t),error.size(),f);std::fclose(f);
}

bool FindPackage(Package& package) {
    wchar_t path[MAX_PATH]{};
    const DWORD length=GetModuleFileNameW(nullptr,path,MAX_PATH);
    wchar_t* tail=wcsrchr(path,L'\\');
    if(!length||length>=MAX_PATH||!tail) {
        PrintLine("Cannot resolve the launcher's directory.");return false;
    }
    package.folder.assign(path,static_cast<size_t>(tail-path+1));
    package.module=package.folder+L"KaneLynch2VR.dll";
    if(!RegularFile(package.module)) {
        PrintWide(stdout,L"Required file is missing beside the launcher: %ls\n",package.module.c_str());return false;
    }
    return true;
}

bool LoadPackage(HANDLE process,DWORD pid,const Package& package) {
    Kl2LaunchConnection::Plan connection;std::wstring connectionError;
    if(!Kl2LaunchConnection::Prepare(package.folder,connection,connectionError)){SaveLaunchError(package,connectionError);return false;}
    const ExistingModule module=InspectModule(pid,package.module);
    if(module==ExistingModule::OtherPath) {
        PrintLine("A KaneLynch2VR.dll from another folder is already loaded. Restart the game using this launcher to avoid duplicate hooks.");return false;
    }
    if(module==ExistingModule::Unavailable) {
        PrintLine("Cannot inspect the game's loaded modules. No DLL loaded.");return false;
    }
    if(module==ExistingModule::Missing&&!RemoteLoad(process,package.module.c_str())) {
        PrintLine("KaneLynch2VR.dll loading failed or timed out. Check KaneLynch2VR.log.");return false;
    }
    if(Kl2ReleasePolicy::Read(package.folder+L"vr.ini").quiet){
        const auto startup=Kl2StartupStatus::Wait(pid,package.folder+L"vr.ini");
        if(startup.state!=Kl2StartupStatus::State::Ready&&startup.state!=Kl2StartupStatus::State::NotRequested){
            SaveLaunchError(package,startup.detail);return false;
        }
    }
    return true;
}

bool SupportedProcess(HANDLE process,const wchar_t* expected=nullptr) {
    wchar_t exe[32768]{};DWORD length=32768;ExecutableIdentity identity;
    if(QueryFullProcessImageNameW(process,0,exe,&length)&&(!expected||SamePath(exe,expected))&&
       InspectExecutable(exe,identity)&&Kl2LowViolencePanel::Accepts(identity)){
        if constexpr(Kl2LowViolencePanel::Enabled)if(!expected)return false;
        if(!expected&&(identity.CanConfirm()||Kl2RegionalVR::Accepts(identity))){
            Kl2SteamLaunch::Plan plan;std::wstring error;
            if(!Kl2SteamLaunch::Prepare(exe,plan,error)){PrintWide(stderr,L"%ls\n",error.c_str());return false;}
        }
        return true;
    }
    PrintWide(stderr,L"%ls\nNo DLLs loaded.\n",Kl2RegionalVR::Report(identity).c_str());return false;
}

void PrintReady() {
    PrintLine("KaneLynch2VR.dll loaded. F9 toggles headset output; VR starts automatically by default.");
}

int SelfTest() {
    const bool ok=ParsePid(L"42")==42&&ParsePid(L"0")==0&&ParsePid(L"-1")==0&&
        ParsePid(L"+42")==0&&ParsePid(L"42junk")==0&&ParsePid(L"4294967296")==0&&
        SamePath(L"C:\\VR\\KaneLynch2VR.dll",L"c:/vr/kanelynch2vr.dll")&&
        SamePath(L"\\\\?\\C:\\VR\\KaneLynch2VR.dll",L"C:\\VR\\KaneLynch2VR.dll")&&
        !SamePath(L"C:\\old\\KaneLynch2VR.dll",L"C:\\VR\\KaneLynch2VR.dll")&&
        IsSupportedSha256(kSupportedSha256)&&IsSupportedSha256(kSupportedSteamSha256)&&IsSupportedSha256(kSupportedSteamVariantSha256)&&
        IsSupportedSteamSha256(kSupportedSteamSha256)&&IsSupportedSteamSha256(kSupportedSteamVariantSha256)&&
        !IsSupportedSteamSha256(kSupportedSha256)&&!IsSupportedSteamSha256(nullptr)&&!IsSupportedSteamSha256("")&&!IsSupportedSteamSha256("changed-exe")&&
        !std::strcmp(SupportedBuildName(kSupportedSteamSha256),SupportedBuildName(kSupportedSteamVariantSha256))&&
        !IsSupportedSha256(nullptr)&&!IsSupportedSha256("")&&!IsSupportedSha256("changed-exe");
    PrintLine(ok?"Launcher PID/path tests passed; no game or VR runtime opened.":"Launcher PID/path tests failed.");
    return ok?0:12;
}

bool RequestSteamGame(const std::wstring& client,DWORD& error){
    auto command=L"\""+client+L"\" -applaunch 28000";
    const auto directory=VrModConnection::Detail::Parent(client);
    STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION steam{};
    // Steam owns authentication/DRM/bootstrap. Never start its game suspended
    // or inject into the bootstrap that asks the client to restart it.
    if(!CreateProcessW(client.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,directory.c_str(),&startup,&steam)) {
        error=GetLastError();return false;
    }
    CloseHandle(steam.hThread);CloseHandle(steam.hProcess);error=0;return true;
}

int LaunchSteam(const Package& package,const std::wstring& exe,const std::wstring& client) {
    const auto before=GamePids();FILETIME requestTime{};GetSystemTimeAsFileTime(&requestTime);
    const auto fileTime=[](FILETIME value){return (ULONGLONG(value.dwHighDateTime)<<32)|value.dwLowDateTime;};
    auto waiting=Kl2SteamLaunchWait::Begin(client);DWORD error=0;
    if(!RequestSteamGame(client,error)){
        SaveLaunchError(package,L"Could not ask Steam to start App 28000. Windows error "+std::to_wstring(error));return 4;
    }
    PrintLine("Steam App 28000 launch requested. Waiting up to 120 seconds. Answer any launch/update prompt in Steam.");std::fflush(stdout);
    const auto started=GetTickCount64();auto nextDiagnostic=started+1000,nextProgress=started+5000;
    Kl2SteamLaunchWait::State reported;
    while(GetTickCount64()-started<120000) {
        for(const auto pid:GamePids()) {
            if(Contains(before,pid))continue;
            HANDLE process=OpenProcess(PROCESS_CREATE_THREAD|PROCESS_QUERY_INFORMATION|PROCESS_VM_OPERATION|PROCESS_VM_WRITE|PROCESS_VM_READ|SYNCHRONIZE,FALSE,pid);
            if(!process)continue;
            FILETIME created{},exited{},kernel{},user{};wchar_t actual[32768]{};DWORD size=32768;
            const bool candidate=GetProcessTimes(process,&created,&exited,&kernel,&user)&&fileTime(created)>=fileTime(requestTime)&&
                QueryFullProcessImageNameW(process,0,actual,&size)&&SamePath(actual,exe)&&WaitForSingleObject(process,0)==WAIT_TIMEOUT;
            if(!candidate){CloseHandle(process);continue;}
            if(!SupportedProcess(process,exe.c_str())){CloseHandle(process);return 7;}
            // Steam owns process creation, so use its first qualified real PID.
            // Waiting for the window/VR first lets DirectSound bind PC speakers
            // before the per-application headset preference can be established.
            if(!Kl2LowViolencePanel::Enabled&&!AudioGuard::Start(pid,package.folder))
                PrintLine("Audio helper unavailable; continuing with the existing Windows audio output.");
            WaitForInputIdle(process,15000);
            if(WaitForSingleObject(process,0)!=WAIT_TIMEOUT){CloseHandle(process);continue;}
            const bool ok=SupportedProcess(process,exe.c_str())&&LoadPackage(process,pid,package);
            CloseHandle(process);
            if(!ok)return 7;
            PrintReady();return 0;
        }
        const auto now=GetTickCount64();
        if(now>=nextDiagnostic){
            nextDiagnostic=now+1000;const auto state=Kl2SteamLaunchWait::Poll(waiting);
            if(state.found&&(!reported.found||reported.action!=state.action||reported.pending!=state.pending)){
                if(state.pending==Kl2SteamLaunchWait::Pending::Interstitial){
                    Print("Steam is waiting for KL2 launch confirmation (App 28000, action %llu, ShowInterstitials). Check the Steam desktop window and headset dashboard, answer the pending prompt, and keep this launcher open. No game process has been matched and the VR mod has not been injected.\n",static_cast<unsigned long long>(state.action));
                }else if(state.pending!=Kl2SteamLaunchWait::Pending::None){
                    Print("Steam is waiting for a user response before creating KL2 (App 28000, action %llu). Check Steam and its headset dashboard. No VR mod has been injected.\n",static_cast<unsigned long long>(state.action));
                }else if(reported.found&&reported.pending!=Kl2SteamLaunchWait::Pending::None){
                    PrintLine("Steam's current launch action has continued; waiting for the official KL2 game process.");
                }
                std::fflush(stdout);reported=state;
            }
        }
        if(now>=nextProgress){
            nextProgress=now+5000;
            if(!waiting.state.found||waiting.state.pending==Kl2SteamLaunchWait::Pending::None){
                Print("Waiting for Steam to create the selected KL2 game (%llu seconds). Complete any Steam desktop or headset launch prompt.\n",static_cast<unsigned long long>((now-started)/1000));std::fflush(stdout);
            }
        }
        Sleep(250);
    }
    const auto state=Kl2SteamLaunchWait::Poll(waiting);
    if(state.found&&state.pending==Kl2SteamLaunchWait::Pending::Interstitial)
        SaveLaunchError(package,L"Steam is still waiting for this App 28000 launch confirmation (ShowInterstitials). Check the Steam desktop window and headset dashboard, answer the pending prompt, then retry. No game process was matched and the VR module was not injected.");
    else if(state.found&&state.pending!=Kl2SteamLaunchWait::Pending::None)
        SaveLaunchError(package,L"Steam still reports a pending user response for this App 28000 launch. Check its desktop and headset prompts, then retry. No game process was matched and no VR module was injected.");
    else SaveLaunchError(package,L"Steam did not create the selected game within 120 seconds. Check Steam sign-in, downloads and desktop/headset launch prompts. The VR module was not injected.");
    return 5;
}

bool HasGameWindow(DWORD pid){
    struct Search {DWORD pid;bool found=false;};
    Search query{pid};
    struct Windows {
        static BOOL CALLBACK Match(HWND window,LPARAM argument){
            auto& query=*reinterpret_cast<Search*>(argument);DWORD owner=0;
            GetWindowThreadProcessId(window,&owner);
            if(owner==query.pid&&IsWindowVisible(window)){query.found=true;return FALSE;}
            return TRUE;
        }
    };
    EnumWindows(Windows::Match,reinterpret_cast<LPARAM>(&query));return query.found;
}

int ObserveCompatibility(DWORD pid,HANDLE process,const std::wstring& game,Kl2CompatibilityReport::Report& report){
    report.Write("{\"event\":\"game_process_seen\"}");
    const auto start=GetTickCount64();
    bool window=false,scanned=false,attempted=false,retried=false;
    while(GetTickCount64()-start<30000){
        const DWORD wait=WaitForSingleObject(process,100);
        if(wait==WAIT_OBJECT_0){
            DWORD code=0;
            if(GetExitCodeProcess(process,&code))report.Write("{\"event\":\"game_exit\",\"exitCode\":"+std::to_string(code)+"}");
            return report.Finish("game_exited",L"The game closed during the check. Share this report and any error shown on screen.");
        }
        if(wait!=WAIT_TIMEOUT)return report.Finish("process_observation_failed",L"Windows stopped providing the game process status. Share the report for review.");
        if(!window&&HasGameWindow(pid)){window=true;report.Write("{\"event\":\"game_window_seen\"}");}
        const auto elapsed=GetTickCount64()-start;
        const bool first=!attempted&&(window||elapsed>=750);
        const bool retry=attempted&&!retried&&elapsed>=3500;
        if(!scanned&&(first||retry)){
            retried=attempted;attempted=true;
            scanned=Kl2CompatibilityReport::ScanProcess(pid,process,game,report);
            if(!scanned)report.Write("{\"event\":\"live_layout_unreadable\"}");
        }
    }
    if(scanned)return report.Finish("observed_startup",L"Startup observation finished. The game was left open. Share this report if your executable still fails Check setup.");
    return report.Finish("live_scan_unavailable",L"The game started, but Windows did not provide the relevant memory. Try again after closing the game, or share the file comparison in this report.");
}

int ObserveOriginal(DWORD pid,HANDLE process,const std::wstring& game,
                    Kl2CompatibilityReport::Report& report,Kl2ExtendedDiagnostics::Checklist& checklist){
    using namespace Kl2ExtendedDiagnostics;
    const auto* profile=checklist.Profile();
    report.Write("{\"event\":\"game_process_seen\",\"mode\":\"original_read_only\"}");
    const auto start=GetTickCount64();
    auto nextSnapshot=start,nextReport=start,nextMapped=start;
    bool window=false,original=false,scanned=false,htmlShown=false;
    std::uint32_t base=0,imageBytes=0;
    unsigned imageAttempts=0;
    std::array<bool,Count> lastObserved{};
    while(GetTickCount64()-start<12*60*1000){
        const DWORD wait=WaitForSingleObject(process,checklist.progress.current.loadingActive==0&&checklist.progress.current.menuDepth==0?45:100);
        if(wait==WAIT_OBJECT_0){
            DWORD code=0;
            if(GetExitCodeProcess(process,&code)){
                checklist.GameExit(code);
                report.Write("{\"event\":\"game_exit\",\"exitCode\":"+std::to_string(code)+
                    ",\"gameplaySeen\":"+Flag(checklist.progress.mission)+"}");
            }
            report.Write(checklist.progress.Evidence());
            return checklist.Finish(report,checklist.Ready()?"original_checklist_observed":"original_game_exited",
                checklist.Ready()?L"The original-game checks were observed. Share the HTML report.":L"The game closed with checks still pending. Share the HTML report and mention any error shown on screen.");
        }
        if(wait!=WAIT_TIMEOUT)return checklist.Finish(report,"process_observation_failed",L"Windows stopped providing the process status.");
        const auto now=GetTickCount64();
        if(!window&&HasGameWindow(pid)){window=true;report.Write("{\"event\":\"game_window_seen\"}");}
        if(now>=nextSnapshot){
            nextSnapshot=now+(original?2000:250);
            Handle modules;
            modules.value=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE|TH32CS_SNAPMODULE32,pid);
            MODULEENTRY32W entry{};entry.dwSize=sizeof(entry);
            if(modules.value!=INVALID_HANDLE_VALUE&&Module32FirstW(modules.value,&entry)&&
               SamePath(entry.szExePath,game)&&entry.modBaseAddr&&entry.modBaseSize&&
               entry.modBaseSize<=Kl2CompatibilityScan::MaxImage){
                const auto candidate=reinterpret_cast<std::uintptr_t>(entry.modBaseAddr);
                const auto bytes=entry.modBaseSize;
                bool hasMod=false;
                do {
                    if(_wcsicmp(entry.szModule,L"KaneLynch2VR.dll")==0){hasMod=true;break;}
                }while(Module32NextW(modules.value,&entry));
                if(hasMod)return checklist.Finish(report,"vr_module_present",L"The VR mod was detected. Close the game and start only this diagnostic tool.");
                if(GetLastError()==ERROR_NO_MORE_FILES&&candidate<=UINT32_MAX-bytes){
                    base=candidate;imageBytes=bytes;
                    if(!original){
                        original=true;checklist.Reading();
                        report.Write("{\"event\":\"original_module_verified\",\"vr_module_present\":false}");
                    }
                }
            }
        }
        if(original){
            struct Readable {std::uint64_t start,end;};
            std::array<Readable,64> regions{};
            std::size_t used=0;
            const auto read=[&](std::uint64_t address,void* out,std::size_t bytes){
                if(address<0x10000||address>UINT32_MAX||!bytes||bytes>4096||bytes>UINT32_MAX-address)return false;
                SIZE_T actual=0;
                const auto limit=address+bytes;
                const auto* at=reinterpret_cast<const void*>(static_cast<std::uintptr_t>(address));
                for(std::size_t i=0;i<used;++i)
                    if(address>=regions[i].start&&limit<=regions[i].end)
                        return ReadProcessMemory(process,at,out,bytes,&actual)&&actual==bytes;
                MEMORY_BASIC_INFORMATION region{};
                if(!VirtualQueryEx(process,at,&region,sizeof(region))||region.State!=MEM_COMMIT||
                   (region.Protect&(PAGE_NOACCESS|PAGE_GUARD))||!(region.Protect&
                   (PAGE_READONLY|PAGE_READWRITE|PAGE_WRITECOPY|PAGE_EXECUTE_READ|PAGE_EXECUTE_READWRITE|PAGE_EXECUTE_WRITECOPY)))
                    return false;
                const auto begin=std::uint64_t(reinterpret_cast<std::uintptr_t>(region.BaseAddress));
                const auto end=begin+region.RegionSize;
                if(address<begin||limit>end)return false;
                if(used<regions.size())regions[used++]={begin,end};
                return ReadProcessMemory(process,at,out,bytes,&actual)&&actual==bytes;
            };
            if(!scanned&&profile&&(window||now-start>=3500)&&now>=nextMapped){
                report.Write("{\"event\":\"original_image_check\",\"attempt\":"+std::to_string(++imageAttempts)+"}");
                const auto rva=[&](std::uint32_t offset,void* out,std::size_t bytes){
                    return offset<imageBytes&&bytes<=imageBytes-offset&&read(std::uint64_t(base)+offset,out,bytes);
                };
                scanned=checklist.CheckMapped(rva,base,report)||imageAttempts>=2;
                nextMapped=now+2500;
            }else if(!scanned&&!profile&&window){
                scanned=true;
                if(!Kl2CompatibilityReport::ScanProcess(pid,process,game,report))
                    report.Write("{\"event\":\"live_layout_unreadable\"}");
            }
            if(profile)checklist.progress.Update(Kl2LowViolenceRun::Observe(base,read,*profile),profile->reload.actionType,now);
        }
        const bool changed=lastObserved!=checklist.progress.observed;
        if(now>=nextReport||changed){
            nextReport=now+3000;
            if(original)report.Write(checklist.progress.Evidence());
            if(original&&(!htmlShown||changed)){
                htmlShown=true;
                if(GetConsoleWindow())std::printf("%s\n",checklist.Next());
            }
            for(unsigned i=0;i<Count;++i){
                if(!lastObserved[i]&&checklist.progress.observed[i])
                    report.Write(std::string("{\"event\":\"original_feature_observed\",\"feature\":\"")+Items[i].id+"\"}");
            }
            lastObserved=checklist.progress.observed;
            checklist.Save(report,original?"Watching the original Steam game.":"Waiting for Windows to expose the game image.",true);
        }
    }
    return checklist.Finish(report,checklist.Ready()?"original_checklist_observed":"original_observation_time_limit",
        L"The 12-minute check ended. The game remains open. Share the HTML report.");
}


int CompatibilityReport(const std::wstring& game,const std::wstring& folder,bool launch,bool extended=false,
                        const std::string& expectedSha={}){
    using namespace Kl2CompatibilityReport;
    Report report;
    if(!VrModConnection::AbsolutePath(folder)){
        PrintText(L"Choose an absolute path to an existing folder for the report.\n");return 4;
    }
    if(!report.Open(folder)){
        const auto code=GetLastError();
        PrintText(L"Could not write the report. Pick a writable folder. Windows error "+std::to_wstring(code)+L".\n");return 4;
    }
    Kl2ExtendedDiagnostics::Checklist checklist(report.path,!expectedSha.empty());
    const auto finish=[&](const char* outcome,const wchar_t* help){
        return extended?checklist.Finish(report,outcome,help):report.Finish(outcome,help);
    };
    if(extended)report.Write("{\"event\":\"extended_report\",\"schema\":1,\"mode\":\"steam_original_read_only\"}");
    report.Write("{\"event\":\"report_started\",\"schema\":1,\"modVersion\":\"0.7.3\",\"reference\":\"steam_3684_standard\",\"windowBytes\":24,\"launchRequested\":"+
        std::string(launch?"true":"false")+"}");
    ExecutableIdentity identity;bool parsed=false;
    if(!ScanDisk(game,report,identity,parsed))return finish("file_unavailable",L"The selected file could not be read. Browse for kl2.exe or use Find game.");
    if(!expectedSha.empty()&&identity.sha256!=expectedSha){
        finish("executable_changed",L"Steam's executable changed. Use Find Steam game to refresh the selected version.");
        return 5;
    }
    if(extended)checklist.CheckFile(game,identity,report);
    auto summary=ExecutableCheckReport(identity);
    summary.erase(std::remove(summary.begin(),summary.end(),L'\r'),summary.end());
    PrintText(summary+L"\n\n");
    if(!parsed)return finish("disk_layout_unreadable",L"The file layout could not be read. Select Steam's kl2.exe with Find game, or share this report.");
    if(!launch)return finish("disk_only",L"The file comparison is ready to share.");
    if(!(identity.IsSteam()||identity.valveSignatureValid))return finish("steam_identity_unverified",
        L"This executable could not be verified for a Steam launch. The file comparison is available. Use Find game to select the installed Steam copy.");

    Kl2SteamLaunch::Plan steam;std::wstring error;
    if(!Kl2SteamLaunch::Prepare(game,steam,error))return finish("steam_preflight_declined",error.c_str());
    Handle lock;lock.value=CreateMutexW(nullptr,FALSE,L"Local\\KaneLynch2VRCompatibilityReport");
    const auto acquired=lock.value?WaitForSingleObject(lock.value,0):WAIT_FAILED;
    if(acquired==WAIT_TIMEOUT)return finish("another_live_check_active",L"Another compatibility check is running. Use its report or try again after it finishes.");
    if(acquired!=WAIT_OBJECT_0&&acquired!=WAIT_ABANDONED)return finish("live_check_unavailable",L"The live check could not start. Share the file comparison in this report.");
    struct Unlock {HANDLE handle;~Unlock(){ReleaseMutex(handle);}} unlock{lock.value};

    const auto inspect=[&](DWORD pid,Handle& process,ULONGLONG earliest){
        process.value=OpenProcess(PROCESS_QUERY_INFORMATION|PROCESS_VM_READ|SYNCHRONIZE,FALSE,pid);
        if(!process.value)return false;
        FILETIME created{},exited{},kernel{},user{};wchar_t actual[32768]{};DWORD length=32768;
        return QueryFullProcessImageNameW(process.value,0,actual,&length)&&SamePath(actual,steam.game)&&
            GetProcessTimes(process.value,&created,&exited,&kernel,&user)&&Kl2Diagnostics::TimeValue(created)>=earliest;
    };
    for(DWORD pid:GamePids()){
        Handle process;
        if(inspect(pid,process,0)&&WaitForSingleObject(process.value,0)==WAIT_TIMEOUT){
            report.Write("{\"event\":\"already_running\"}");
            if(extended)return finish("game_already_running",L"Close the game normally, then run this tool again so it can observe Steam startup.");
            return ObserveCompatibility(pid,process.value,steam.game,report);
        }
    }
    auto waiting=Kl2SteamLaunchWait::Begin(steam.client);
    FILETIME requested{};GetSystemTimeAsFileTime(&requested);DWORD startError=0;
    if(!RequestSteamGame(steam.client,startError)){
        report.Write("{\"event\":\"steam_request_failed\",\"windowsError\":"+std::to_string(startError)+"}");
        return finish("steam_request_failed",L"Windows could not start Steam. Open Steam, sign in and try again.");
    }
    report.Write("{\"event\":\"steam_launch_requested\",\"appId\":28000}");
    PrintText(L"Steam startup is being checked. Complete any game launch prompts in Steam.\n");
    if(extended&&checklist.Save(report,"Waiting for the Steam game to start.",true))
        PrintText(L"Live checklist. Open this file in your browser if you want to follow progress:\n"+checklist.Path()+L"\n");
    const auto start=GetTickCount64();auto nextPoll=start;
    auto previous=Kl2SteamLaunchWait::Pending::None;
    while(GetTickCount64()-start<120000){
        for(DWORD pid:GamePids()){
            Handle process;
            if(inspect(pid,process,Kl2Diagnostics::TimeValue(requested)))
                return extended?ObserveOriginal(pid,process.value,steam.game,report,checklist):ObserveCompatibility(pid,process.value,steam.game,report);
        }
        const auto now=GetTickCount64();
        if(now>=nextPoll){
            nextPoll=now+1000;const auto state=Kl2SteamLaunchWait::Poll(waiting);
            if(state.found&&state.pending!=previous){
                previous=state.pending;
                const char* phase=previous==Kl2SteamLaunchWait::Pending::Interstitial?"interstitial":
                    previous==Kl2SteamLaunchWait::Pending::CreatingProcess?"creating_process":
                    previous==Kl2SteamLaunchWait::Pending::Other?"other_prompt":"continued";
                report.Write(std::string("{\"event\":\"steam_prompt\",\"phase\":\"")+phase+"\"}");
            }
        }
        Sleep(150);
    }
    return finish(previous==Kl2SteamLaunchWait::Pending::None?"game_start_timeout":"steam_prompt_timeout",
        L"The game did not open within two minutes. Check for a Steam prompt or update, then try again. Share this report if it still fails.");
}
}

#if defined(KL2_ORIGINAL_DIAGNOSTICS_GUI)
#include "kl2_diagnostics_window.hpp"

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show){
    int argc=0;
    auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    if(!argv)return 4;
    if(argc==5&&wcscmp(argv[1],L"--observe")==0){
        const std::wstring game=argv[2],folder=argv[3],wideSha=argv[4];
        LocalFree(argv);
        const std::string sha(wideSha.begin(),wideSha.end());
        if(wideSha.size()!=64||wideSha.find_first_not_of(L"0123456789abcdef")!=std::wstring::npos)return 4;
        return CompatibilityReport(game,folder,true,true,sha);
    }
    LocalFree(argv);
    if(argc!=1)return 4;
    const auto co=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE);
    const int result=Kl2DiagnosticsWindow::Window(instance).RunApp(show);
    if(SUCCEEDED(co))CoUninitialize();
    return result;
}
#elif defined(KL2_ORIGINAL_DIAGNOSTICS_TOOL)
int wmain(int argc,wchar_t** argv) {
    using Kl2CompatibilityReport::PrintText;
    if(argc==4&&wcscmp(argv[1],L"--file-only")==0)
        return CompatibilityReport(argv[2],argv[3],false,true);
    const bool customFolder=argc==3&&wcscmp(argv[1],L"--output")==0;
    if(argc!=1&&!customFolder){
        PrintText(L"Run the original-game diagnostic with no arguments, or specify --output <folder>.\n");
        return 1;
    }
    const auto game=Kl2LauncherPaths::Discover();
    const auto folder=customFolder?std::wstring(argv[2]):Kl2LauncherPaths::Folder();
    if(game.empty()){
        PrintText(L"Steam's Kane & Lynch 2 installation could not be found. Install the game in Steam first.\n");
        return 3;
    }
    return CompatibilityReport(game,folder,true,true);
}
#else
int wmain(int argc,wchar_t** argv) {
    struct CloseLog {~CloseLog(){CloseLauncherDiagnostics();}} closeLog;
    if(argc>=2){
        const bool live=std::wcscmp(argv[1],L"--compatibility-report")==0;
        const bool disk=std::wcscmp(argv[1],L"--compatibility-file-report")==0;
        if(live||disk){
            if(argc==4)return CompatibilityReport(argv[2],argv[3],live);
            Kl2CompatibilityReport::PrintText(L"Provide the path to kl2.exe and an existing output folder. See LaunchVR.exe --help.\n");
            return 1;
        }
    }
    StartLauncherDiagnostics();
    if(argc==1||(argc==2&&wcscmp(argv[1],L"--settings")==0)) {
        Package uiPackage;if(!FindPackage(uiPackage))return 3;
        const auto ui=uiPackage.folder+L"KaneLynch2VRSettings.exe";std::wstring command=L"\""+ui+L"\"";
        STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};
        if(!CreateProcessW(ui.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,uiPackage.folder.c_str(),&si,&pi))return 9;
        CloseHandle(pi.hThread);CloseHandle(pi.hProcess);return 0;
    }
    if(argc==2&&wcscmp(argv[1],L"--self-test")==0)return SelfTest();
    if(argc==3&&wcscmp(argv[1],L"--verify-exe")==0) {
        ExecutableIdentity identity;const bool ok=InspectExecutable(argv[2],identity)&&Kl2LowViolencePanel::Accepts(identity);
        auto report=Kl2RegionalVR::Report(identity);report.erase(std::remove(report.begin(),report.end(),L'\r'),report.end());
        if(Kl2LowViolencePanel::Enabled&&ok)report+=L"\nQualified for this flat-panel preview.";
        PrintWide(stdout,L"%ls\nNo game launched or patched.\n",report.c_str());
        return ok?0:2;
    }
    if(argc==2&&(wcscmp(argv[1],L"--help")==0||wcscmp(argv[1],L"-h")==0)) {
        PrintLine("Usage: LaunchVR.exe [--settings | --launch | --resolve-game | --attach PID | --self-test | <kl2.exe>]\nCompatibility: --compatibility-report <kl2.exe> <output-folder> (Steam startup and address report)\n               --compatibility-file-report <kl2.exe> <output-folder> (file comparison only)\nRelative paths for normal launch start at the package directory. Steam App 28000 is discovered by default; GOG may be selected explicitly.");return 0;
    }
    if(argc==2&&wcscmp(argv[1],L"--check-vr")==0) {
        PrintLine("Use KaneLynch2VRHost.exe --check for the headset check.");return 0;
    }
    Package package{};
    if(argc==3&&wcscmp(argv[1],L"--audio-route")==0) {
        const DWORD pid=ParsePid(argv[2]);
        if(!pid||!FindPackage(package))return 1;
        ReadExecutableApproval((package.folder+L"launcher.ini").c_str());
        HANDLE process=OpenProcess(PROCESS_QUERY_INFORMATION|SYNCHRONIZE,FALSE,pid);
        if(!process)return 1;
        if(!SupportedProcess(process)){CloseHandle(process);return 2;}
        const int result=AudioGuard::Run(pid,package.folder,process);CloseHandle(process);return result;
    }
    if(argc==3&&wcscmp(argv[1],L"--attach")==0) {
        if constexpr(Kl2RegionalVR::Enabled){
            PrintLine("Launch this Low Violence VR test through the Steam installation using Save & play.");return 2;
        }
        const DWORD pid=ParsePid(argv[2]);
        if(!pid){PrintLine("--attach requires a positive numeric process ID.");return 1;}
        if(!FindPackage(package))return 3;
        ReadExecutableApproval((package.folder+L"launcher.ini").c_str());
        HANDLE process=OpenProcess(PROCESS_CREATE_THREAD|PROCESS_QUERY_INFORMATION|PROCESS_VM_OPERATION|PROCESS_VM_WRITE|PROCESS_VM_READ,FALSE,pid);
        if(!process){Print("OpenProcess failed: %lu\n",GetLastError());return 1;}
        if(!SupportedProcess(process)){CloseHandle(process);return 2;}
        const bool ok=LoadPackage(process,pid,package);CloseHandle(process);
        if(ok){AudioGuard::Start(pid,package.folder);PrintReady();}
        return ok?0:7;
    }
    if(argc!=2){PrintLine("Use LaunchVR.exe --help for launch options.");return 1;}
    if(!FindPackage(package))return 3;
    ReadExecutableApproval((package.folder+L"launcher.ini").c_str());
    const bool resolve=wcscmp(argv[1],L"--resolve-game")==0;
    const auto game=(resolve||wcscmp(argv[1],L"--launch")==0)?Kl2LauncherPaths::Default(package.folder):Kl2LauncherPaths::Resolve(package.folder,argv[1]);
    const wchar_t* exe=game.c_str();
    if(game.empty()){SaveLaunchError(package,L"Game not found. Use Find game or select kl2.exe in Kane & Lynch 2 VR Settings.");return 1;}
    ExecutableIdentity identity;
    if(!InspectExecutable(exe,identity)||!Kl2LowViolencePanel::Accepts(identity)) {
        auto detail=Kl2RegionalVR::Report(identity);
        if(Kl2LowViolencePanel::Enabled)detail+=L"\r\nThis preview requires the exact signed Low Violence executable from the compatibility report.";
        SaveLaunchError(package,detail);return 2;
    }
    if(resolve){PrintWide(stdout,L"Selected game: %ls\n",exe);Print("Edition: %s\nSHA256: %s\nNo game or settings changed.\n",identity.BuildName(),identity.sha256);return 0;}
    HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);PROCESSENTRY32W entry{};entry.dwSize=sizeof(entry);
    if(snapshot==INVALID_HANDLE_VALUE){PrintLine("Cannot inspect running processes.");return 8;}
    bool running=false;
    if(Process32FirstW(snapshot,&entry))do {
        if(_wcsicmp(entry.szExeFile,kGameExeName)==0){running=true;break;}
    }while(Process32NextW(snapshot,&entry));
    CloseHandle(snapshot);
    if(running){PrintLine("Kane & Lynch is already running. Close it before launching this package, or use --attach PID for the same build.");return 8;}
    Kl2LaunchConnection::Plan connection;std::wstring connectionError;
    if(!Kl2LaunchConnection::Prepare(package.folder,connection,connectionError)){SaveLaunchError(package,connectionError);return 13;}
    Kl2SteamLaunch::Plan steam;
    if constexpr(Kl2LowViolencePanel::Enabled){
        if(!Kl2SteamLaunch::Prepare(game,steam,connectionError)){SaveLaunchError(package,connectionError);return 4;}
        PrintLine("Low Violence preview: starting the Steam game for headset display on a flat VR panel.");
        return LaunchSteam(package,steam.game,steam.client);
    }
    if constexpr(Kl2RegionalVR::Enabled){
        if(!Kl2SteamLaunch::Prepare(game,steam,connectionError)){SaveLaunchError(package,connectionError);return 4;}
        PrintLine("Low Violence VR test: launching through Steam with the game's Original renderer.");
        return LaunchSteam(package,steam.game,steam.client);
    }
    const bool steamEdition=identity.IsSteam();
    if(steamEdition&&!Kl2SteamLaunch::Prepare(game,steam,connectionError)){SaveLaunchError(package,connectionError);return 4;}
    if(Kl2ReleasePolicy::Read(package.folder+L"vr.ini").quiet)SetEnvironmentVariableW(L"DXVK_LOG_LEVEL",L"none");
    GameRenderer::Kind renderer;std::wstring rendererError;
    DeleteFileW((package.folder+L"KaneLynch2VR-launch-error.txt").c_str());
    if(!GameRenderer::Prepare(package.folder,exe,renderer,rendererError)) {
        SaveLaunchError(package,rendererError);
        PrintWide(stderr,L"Renderer: %ls\n",rendererError.c_str());return 10;
    }
    PrintWide(stdout,L"Renderer profile: %ls\n",RendererIdentity::Name(renderer));
    if(!GraphicsProfile::Prepare(package.folder,exe,rendererError)||!NativeResolutionSettings::Prepare(package.folder,exe,rendererError)) {
        SaveLaunchError(package,rendererError);
        PrintWide(stderr,L"Graphics profile: %ls\n",rendererError.c_str());return 11;
    }
    if(steamEdition)return LaunchSteam(package,steam.game,steam.client);
    wchar_t dir[32768]{};wcscpy(dir,exe);wchar_t* tail=wcsrchr(dir,L'\\');
    if(!tail)return 1;*tail=0;
    // Steam may exit this bootstrap and restart the same EXE through its
    // client. Keep polling after bootstrap exit, qualify the new process by
    // full path/hash, and inject only after it has initialized its window.
    const std::vector<DWORD> before=GamePids();
    std::wstring command=L"\""+std::wstring(exe)+L"\"";
    STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};
    // Set only this launcher's child environment; the shell/Windows settings
    // and unrelated games retain their original DXVK configuration.
    if(renderer==GameRenderer::Kind::DXVK) {
        const DWORD required=GetEnvironmentVariableW(L"DXVK_CONFIG",nullptr,0);std::wstring config(required,L'\0');
        if(required){GetEnvironmentVariableW(L"DXVK_CONFIG",config.data(),required);config.resize(required-1);}
        if(!config.empty())config+=L";";config+=L"d3d9.presentInterval = 0";
        SetEnvironmentVariableW(L"DXVK_CONFIG",config.c_str());
    }
    if(!CreateProcessW(exe,command.data(),nullptr,nullptr,FALSE,CREATE_SUSPENDED,nullptr,dir,&si,&pi)) {
        Print("CreateProcess failed: %lu\n",GetLastError());return 4;
    }
    if(!AudioGuard::Start(pi.dwProcessId,package.folder))
        PrintLine("Audio helper unavailable; continuing with the existing Windows audio output.");
    if(ResumeThread(pi.hThread)==DWORD(-1)) {
        Print("Cannot resume the newly created game: %lu\n",GetLastError());
        TerminateProcess(pi.hProcess,4);CloseHandle(pi.hThread);CloseHandle(pi.hProcess);return 4;
    }
    CloseHandle(pi.hThread);WaitForInputIdle(pi.hProcess,15000);
    bool rebound=false;
    for(int attempt=0;attempt<60;++attempt) {
        for(DWORD fresh:GamePids())
            if(fresh!=pi.dwProcessId&&!Contains(before,fresh)) {
                HANDLE candidate=OpenProcess(PROCESS_CREATE_THREAD|PROCESS_QUERY_INFORMATION|PROCESS_VM_OPERATION|PROCESS_VM_WRITE|PROCESS_VM_READ,FALSE,fresh);
                if(!candidate)continue;
                if(!SupportedProcess(candidate,exe)){CloseHandle(candidate);continue;}
                CloseHandle(pi.hProcess);pi.hProcess=candidate;pi.dwProcessId=fresh;
                Print("Game respawned through its client; attaching to PID %lu.\n",fresh);
                AudioGuard::Start(fresh,package.folder);
                rebound=true;break;
            }
        if(rebound)break;
        if(WaitForSingleObject(pi.hProcess,0)==WAIT_TIMEOUT)break;
        Sleep(500);
    }
    if(WaitForSingleObject(pi.hProcess,0)==WAIT_OBJECT_0) {
        CloseHandle(pi.hProcess);
        PrintLine("The game exited during startup. No DLL loaded.");return 5;
    }
    if(!SupportedProcess(pi.hProcess,exe)){CloseHandle(pi.hProcess);return 2;}
    if(rebound)WaitForInputIdle(pi.hProcess,15000);
    // The native frontend XML is parsed immediately after input becomes idle.
    const bool ok=LoadPackage(pi.hProcess,pi.dwProcessId,package);CloseHandle(pi.hProcess);
    if(!ok)return 7;
    PrintReady();return 0;
}
#endif
