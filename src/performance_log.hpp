#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "profile.hpp"
#include "release_policy.hpp"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <limits>
#include <string>

// Adapted from the sibling Blood Money status recorder. Only the diagnostics
// worker calls this after atomic status publication, never a render callback.
namespace PerformanceLog {
inline std::string Quote(const std::string& text){
    std::string out="\"";constexpr char hex[]="0123456789abcdef";
    for(unsigned char c:text){if(c=='"'||c=='\\'){out+='\\';out+=char(c);}
        else if(c<32){out+="\\u00";out+=hex[c>>4];out+=hex[c&15];}else out+=char(c);}
    return out+'"';
}
inline std::string Utf8(const std::wstring& text){
    const int n=WideCharToMultiByte(CP_UTF8,0,text.data(),int(text.size()),nullptr,0,nullptr,nullptr);
    if(n<=0)return {};std::string result(n,'\0');WideCharToMultiByte(CP_UTF8,0,text.data(),int(text.size()),result.data(),n,nullptr,nullptr);return result;
}
inline std::string Compact(const std::string& text){
    std::string out;bool string=false,escape=false;
    for(char c:text){
        if(string){out+=c;if(escape)escape=false;else if(c=='\\')escape=true;else if(c=='"')string=false;}
        else if(c=='"'){string=true;out+=c;}else if(c!=' '&&c!='\t'&&c!='\r'&&c!='\n')out+=c;
    }return out;
}
// Validate a complete bounded object before embedding it in JSONL. In addition
// to rejecting torn writes, only top-level identity fields may match a PID.
class Json {
    const std::string& s;std::size_t at=0;std::string wanted;
    bool found=false,duplicate=false;std::uint64_t integer=0;
    void Space(){while(at<s.size()&&(s[at]==' '||s[at]=='\n'||s[at]=='\r'||s[at]=='\t'))++at;}
    bool Take(char c){Space();if(at==s.size()||s[at]!=c)return false;++at;return true;}
    bool String(std::string* value=nullptr){
        if(!Take('"'))return false;
        while(at<s.size()){
            unsigned char c=s[at++];if(c=='"')return true;if(c<32)return false;
            if(c=='\\'){
                if(at==s.size())return false;c=s[at++];
                if(c=='u'){for(unsigned i=0;i<4;++i){if(at==s.size())return false;
                    const char h=s[at++];if(!((h>='0'&&h<='9')||(h>='a'&&h<='f')||(h>='A'&&h<='F')))return false;}c='?';}
                else if(c!='"'&&c!='\\'&&c!='/'&&c!='b'&&c!='f'&&c!='n'&&c!='r'&&c!='t')return false;
            }
            if(value)*value+=char(c);
        }return false;
    }
    bool Number(){
        if(at<s.size()&&s[at]=='-')++at;
        if(at==s.size())return false;
        if(s[at]=='0')++at;else {if(s[at]<'1'||s[at]>'9')return false;while(at<s.size()&&s[at]>='0'&&s[at]<='9')++at;}
        if(at<s.size()&&s[at]=='.'){++at;const auto start=at;while(at<s.size()&&s[at]>='0'&&s[at]<='9')++at;if(start==at)return false;}
        if(at<s.size()&&(s[at]=='e'||s[at]=='E')){++at;if(at<s.size()&&(s[at]=='+'||s[at]=='-'))++at;
            const auto start=at;while(at<s.size()&&s[at]>='0'&&s[at]<='9')++at;if(start==at)return false;}
        return true;
    }
    bool Value(unsigned depth){
        Space();if(at==s.size()||depth>24)return false;
        if(s[at]=='{')return Object(depth);
        if(s[at]=='['){++at;Space();if(Take(']'))return true;do{if(!Value(depth+1))return false;Space();if(Take(']'))return true;}while(Take(','));return false;}
        if(s[at]=='"')return String();
        for(const char* word:{"true","false","null"}){const std::size_t n=std::strlen(word);if(s.compare(at,n,word)==0){at+=n;return true;}}
        return Number();
    }
    bool Object(unsigned depth){
        if(!Take('{'))return false;Space();if(Take('}'))return true;
        do{
            std::string key;if(!String(&key)||!Take(':'))return false;Space();const auto first=at;
            if(!Value(depth+1))return false;
            if(!depth&&key==wanted){
                if(found)duplicate=true;found=true;integer=0;
                if(first==at)return false;
                for(std::size_t i=first;i<at;++i){const char c=s[i];if(c<'0'||c>'9'||integer>(std::numeric_limits<std::uint64_t>::max()-unsigned(c-'0'))/10)return false;integer=integer*10+unsigned(c-'0');}
            }
            Space();if(Take('}'))return true;
        }while(Take(','));return false;
    }
public:
    explicit Json(const std::string& bytes):s(bytes){}
    bool Unsigned(const char* key,std::uint64_t& value){
        wanted=key;if(!Object(0))return false;Space();if(at!=s.size()||!found||duplicate)return false;value=integer;return true;
    }
};
inline std::wstring Join(const std::wstring& directory,const std::wstring& name){
    if(directory.empty()||directory.size()+name.size()+2>32700)return {};
    return directory+(directory.back()==L'\\'||directory.back()==L'/'?L"":L"\\")+name;
}
inline std::uint64_t FileTicks(FILETIME time){return (std::uint64_t(time.dwHighDateTime)<<32)|time.dwLowDateTime;}
inline std::string Snapshot(const std::wstring& path,const char* pidKey,DWORD pid,DWORD now,bool checkTick,FILETIME* written=nullptr){
    const HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE)return "null";
    LARGE_INTEGER size{};FILETIME stamp{},clock{};GetSystemTimeAsFileTime(&clock);
    // A long firefight adds recent shot details to the game snapshot.
    // Retain the smaller host bound and the existing log rotation budget.
    const LONGLONG maxBytes=checkTick?128*1024:64*1024;
    bool ok=GetFileSizeEx(file,&size)&&size.QuadPart>0&&size.QuadPart<=maxBytes&&GetFileTime(file,nullptr,nullptr,&stamp);
    ok=ok&&FileTicks(clock)>=FileTicks(stamp)&&FileTicks(clock)-FileTicks(stamp)<=30000000;
    std::string bytes(ok?std::size_t(size.QuadPart):0,'\0');DWORD got=0;
    ok=ok&&ReadFile(file,bytes.data(),DWORD(bytes.size()),&got,nullptr)&&got==bytes.size();CloseHandle(file);
    std::uint64_t identity=0,tick=0;
    if(!ok||!Json(bytes).Unsigned(pidKey,identity)||identity!=pid||
       (checkTick&&(!Json(bytes).Unsigned("updatedTick",tick)||tick>MAXDWORD||now-DWORD(tick)>3000)))return "null";
    if(written)*written=stamp;return Compact(bytes);
}
inline bool ProcessMatches(DWORD pid,FILETIME written,const std::wstring& expected){
    HANDLE process=OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);if(!process)return false;
    FILETIME created{},exit{},kernel{},user{};wchar_t path[32768]{};DWORD length=32768;
    const bool valid=WaitForSingleObject(process,0)==WAIT_TIMEOUT&&GetProcessTimes(process,&created,&exit,&kernel,&user)&&
        FileTicks(created)<=FileTicks(written)&&QueryFullProcessImageNameW(process,0,path,&length)&&!_wcsicmp(path,expected.c_str());
    CloseHandle(process);return valid;
}
inline std::string HostSnapshot(const std::wstring& directory,DWORD gamePid,DWORD now){
    FILETIME written{};const auto bytes=Snapshot(Join(directory,L"KaneLynch2VRHost-status.json"),"gamePid",gamePid,now,false,&written);
    std::uint64_t hostPid=0;
    return bytes!="null"&&Json(bytes).Unsigned("hostPid",hostPid)&&hostPid<=MAXDWORD&&
        (ProcessMatches(DWORD(hostPid),written,Join(directory,L"KaneLynch2VRHost.exe"))||
         ProcessMatches(DWORD(hostPid),written,Join(directory,L"KaneLynch2OpenXRHost.exe")))?bytes:"null";
}
inline std::string Utc(SYSTEMTIME time){char text[48]{};std::snprintf(text,sizeof(text),"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",time.wYear,time.wMonth,time.wDay,time.wHour,time.wMinute,time.wSecond,time.wMilliseconds);return text;}
class Recorder {
    HANDLE file_=INVALID_HANDLE_VALUE;
    std::wstring path_;
    std::string session_;
    std::uint64_t bytes_=0,limit_=16ull*1024*1024,started_=0,last_=0,sequence_=0;
    unsigned parts_=4;
    bool failed_=false;
    void Close(const char* reason){
        if(file_==INVALID_HANDLE_VALUE)return;
        const std::string end="{\"event\":\"end\",\"reason\":"+Quote(reason)+"}\n";DWORD written=0;
        WriteFile(file_,end.data(),DWORD(end.size()),&written,nullptr);FlushFileBuffers(file_);CloseHandle(file_);file_=INVALID_HANDLE_VALUE;
    }
    bool Raw(const std::string& text){
        DWORD written=0;if(file_==INVALID_HANDLE_VALUE||!WriteFile(file_,text.data(),DWORD(text.size()),&written,nullptr)||written!=text.size()){
            Close("write_error");failed_=true;return false;
        }bytes_+=written;return true;
    }
    bool Part(){
        file_=CreateFileW(path_.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        bytes_=0;return file_!=INVALID_HANDLE_VALUE&&Raw(session_);
    }
    bool Rotate(){
        Close("rotation");
        // All targets derive from this recorder's CREATE_NEW session stem.
        // Only its own bounded archive files can be replaced; no old session
        // discovery, recursive moves/deletes or render-thread filesystem work.
        for(unsigned i=parts_-1;i>0;--i){const auto from=i==1?path_:path_+L"."+std::to_wstring(i-1);const auto to=path_+L"."+std::to_wstring(i);
            if(!MoveFileExW(from.c_str(),to.c_str(),MOVEFILE_REPLACE_EXISTING)&&GetLastError()!=ERROR_FILE_NOT_FOUND)return false;
        }
        if(parts_==1){ // Keep one bounded file by replacing only our own stem.
            file_=CreateFileW(path_.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,TRUNCATE_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
            bytes_=0;return file_!=INVALID_HANDLE_VALUE&&Raw(session_);
        }
        return Part();
    }
    bool Open(const std::wstring& directory,DWORD pid,const char* version,const std::wstring& outputFolder){
        const auto logs=outputFolder.empty()?Join(directory,L"logs"):outputFolder;
        if(!CreateDirectoryW(logs.c_str(),nullptr)&&GetLastError()!=ERROR_ALREADY_EXISTS)return false;
        SYSTEMTIME time{};GetSystemTime(&time);wchar_t name[160]{};
        for(unsigned i=0;i<16;++i){std::swprintf(name,160,L"performance-%04u%02u%02uT%02u%02u%02u-%03u-%lu-%u.jsonl",time.wYear,time.wMonth,time.wDay,time.wHour,time.wMinute,time.wSecond,time.wMilliseconds,pid,i);
            path_=Join(logs,name);file_=CreateFileW(path_.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
            if(file_!=INVALID_HANDLE_VALUE)break;if(GetLastError()!=ERROR_FILE_EXISTS)return false;
        }
        if(file_==INVALID_HANDLE_VALUE)return false;
        wchar_t exe[32768]{},module[32768]{},configured[32]{};char exeHash[65]{},moduleHash[65]{};
        GetModuleFileNameW(nullptr,exe,32768);HashFile(exe,exeHash);
        if(const auto d3d=GetModuleHandleW(L"d3d9.dll")){GetModuleFileNameW(d3d,module,32768);HashFile(module,moduleHash);}
        GetPrivateProfileStringW(L"Launcher",L"Renderer",L"Original",configured,32,Join(directory,L"vr.ini").c_str());
        started_=GetTickCount64();sequence_=0;bytes_=0;
        session_="{\"event\":\"session\",\"formatVersion\":1,\"version\":"+Quote(version)+",\"utc\":"+Quote(Utc(time))+",\"gamePid\":"+std::to_string(pid)+
            ",\"gameExeSha256\":"+Quote(exeHash)+",\"d3d9Module\":"+Quote(Utf8(module))+",\"d3d9ModuleSha256\":"+Quote(moduleHash)+
            ",\"configuredRenderer\":"+Quote(Utf8(configured))+",\"sampling\":\"one-second status windows; source frames and stereo pairs differ; CPU scopes overlap\"}\n";
        return Raw(session_);
    }
public:
    Recorder()=default;Recorder(const Recorder&)=delete;Recorder& operator=(const Recorder&)=delete;
    ~Recorder(){Close("worker_exit");}
    const std::wstring& Path()const{return path_;}
    bool Failed()const{return failed_;}
    bool Active()const{return file_!=INVALID_HANDLE_VALUE;}
    // Worker-only export of a completed bounded shot record, once per serial.
    bool Event(const std::string& json){
        std::uint64_t serial=0;
        if(!Active()||json.size()>65536||!Json(json).Unsigned("serial",serial)||!serial)return false;
        const auto line=Compact(json)+"\n";
        if(bytes_+line.size()>limit_&&!Rotate()){Close("rotation_error");failed_=true;return false;}
        return Raw(line);
    }
    void Tick(const std::wstring& directory,DWORD pid,const char* version,std::uint64_t now=GetTickCount64(),
              const std::wstring& outputFolder={}){
        const auto ini=Join(directory,L"vr.ini");
        if(!Kl2ReleasePolicy::Read(ini).performance){Close("disabled");failed_=false;return;}
        if(failed_|| (file_!=INVALID_HANDLE_VALUE&&now-last_<1000))return;
        limit_=std::clamp(GetPrivateProfileIntW(L"Diagnostics",L"PerformanceMaxMegabytes",16,ini.c_str()),1u,64u)*1024ull*1024;
        parts_=std::clamp(GetPrivateProfileIntW(L"Diagnostics",L"PerformanceSegments",4,ini.c_str()),1u,8u);
        // Configuration and host identity still belong to the package. When
        // supplied, the component folder holds this process's own status and
        // output, independent of another game's live compatibility snapshot.
        const auto game=Snapshot(Join(outputFolder.empty()?directory:outputFolder,L"KaneLynch2VR-status.json"),"pid",pid,DWORD(now),true);if(game=="null")return;
        if(file_==INVALID_HANDLE_VALUE&&!Open(directory,pid,version,outputFolder)){failed_=true;return;}
        const auto host=HostSnapshot(directory,pid,DWORD(now));SYSTEMTIME time{};GetSystemTime(&time);
        const auto line="{\"event\":\"sample\",\"utc\":"+Quote(Utc(time))+",\"sequence\":"+std::to_string(++sequence_)+",\"elapsedMs\":"+std::to_string(GetTickCount64()-started_)+",\"game\":"+game+",\"host\":"+host+"}\n";
        if(bytes_+line.size()>limit_&&!Rotate()){Close("rotation_error");failed_=true;return;}
        if(Raw(line)){
            if(!FlushFileBuffers(file_)){Close("flush_error");failed_=true;return;}
            last_=now;
        }
    }
};
}
