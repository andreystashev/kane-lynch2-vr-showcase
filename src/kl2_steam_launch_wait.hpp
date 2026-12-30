#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstdint>
#include <string>

// Adapted from Hitman2's proven ShowInterstitials diagnostic. This observes
// only bytes appended after THIS Steam request's baseline, never old waits.
// It is a hint for the user, never authority to accept a prompt or inject PID.
namespace Kl2SteamLaunchWait {
constexpr size_t MaximumRead=128*1024,MaximumRecord=16*1024;
enum class Pending {None,Interstitial,CreatingProcess,Other};
struct State {bool found=false;std::uint64_t action=0;Pending pending=Pending::None;};
inline void ParseLine(const std::string& line,State& state){
    const std::string marker="GameAction [AppID 28000, ActionID ";
    const auto at=line.find(marker);if(at==std::string::npos)return;
    auto cursor=at+marker.size();const auto digits=cursor;std::uint64_t action=0;
    while(cursor<line.size()&&line[cursor]>='0'&&line[cursor]<='9'&&cursor-digits<10){action=action*10+unsigned(line[cursor]-'0');++cursor;}
    if(cursor==digits||line.compare(cursor,14,"] : LaunchApp ")!=0)return;
    // Late output from an older launch action cannot resurrect its prompt.
    if(state.found&&action<state.action)return;
    cursor+=14;state={true,action,Pending::None};
    const std::string waiting="waiting for user response to ";
    if(line.compare(cursor,waiting.size(),waiting)!=0)return;
    cursor+=waiting.size();const auto stop=line.find_first_of(" \t\r\"",cursor);
    const auto task=line.substr(cursor,stop==std::string::npos?std::string::npos:stop-cursor);
    state.pending=task=="ShowInterstitials"?Pending::Interstitial:task=="CreatingProcess"?Pending::CreatingProcess:Pending::Other;
}
struct Watch {
    std::wstring path;bool known=false,dropPartial=false;
    DWORD volume=0,indexHigh=0,indexLow=0;std::uint64_t offset=0;
    State state;std::string partial;
};
struct File {
    HANDLE value=INVALID_HANDLE_VALUE;BY_HANDLE_FILE_INFORMATION identity{};LARGE_INTEGER size{};
    explicit File(const std::wstring& path){
        value=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(value!=INVALID_HANDLE_VALUE&&(!GetFileInformationByHandle(value,&identity)||!GetFileSizeEx(value,&size)||size.QuadPart<0)){CloseHandle(value);value=INVALID_HANDLE_VALUE;}
    }
    ~File(){if(value!=INVALID_HANDLE_VALUE)CloseHandle(value);}
    explicit operator bool()const{return value!=INVALID_HANDLE_VALUE;}
};
inline void Baseline(Watch& watch,File& file){
    watch.known=true;watch.volume=file.identity.dwVolumeSerialNumber;watch.indexHigh=file.identity.nFileIndexHigh;watch.indexLow=file.identity.nFileIndexLow;
    watch.offset=static_cast<std::uint64_t>(file.size.QuadPart);watch.state={};watch.partial.clear();watch.dropPartial=false;
    if(watch.offset){
        LARGE_INTEGER end{};end.QuadPart=file.size.QuadPart-1;char last=0;DWORD count=0;
        watch.dropPartial=!SetFilePointerEx(file.value,end,nullptr,FILE_BEGIN)||!ReadFile(file.value,&last,1,&count,nullptr)||count!=1||last!='\n';
    }
}
inline Watch Begin(const std::wstring& client){
    Watch watch;const auto slash=client.find_last_of(L"\\/");if(slash==std::wstring::npos)return watch;
    watch.path=client.substr(0,slash+1)+L"logs\\console_log.txt";File file(watch.path);if(file)Baseline(watch,file);return watch;
}
inline void Consume(Watch& watch,const std::string& bytes){
    size_t start=0;
    if(watch.dropPartial){const auto end=bytes.find('\n');if(end==std::string::npos)return;start=end+1;watch.dropPartial=false;}
    watch.partial.append(bytes,start,std::string::npos);
    size_t consumed=0;
    for(;;){const auto end=watch.partial.find('\n',consumed);if(end==std::string::npos)break;
        if(end-consumed<=MaximumRecord)ParseLine(watch.partial.substr(consumed,end-consumed),watch.state);
        else watch.state={};
        consumed=end+1;
    }
    if(consumed)watch.partial.erase(0,consumed);
    if(watch.partial.size()>MaximumRecord){watch.partial.clear();watch.dropPartial=true;watch.state={};}
}
inline State Poll(Watch& watch){
    if(watch.path.empty())return {};
    File file(watch.path);
    if(!file){watch.known=false;watch.state={};watch.partial.clear();return {};}
    if(!watch.known||file.identity.dwVolumeSerialNumber!=watch.volume||file.identity.nFileIndexHigh!=watch.indexHigh||
       file.identity.nFileIndexLow!=watch.indexLow||std::uint64_t(file.size.QuadPart)<watch.offset){
        // A reopened/rotated/truncated file may contain historical records.
        // Re-baseline at EOF rather than mistaking them for this request.
        Baseline(watch,file);return watch.state;
    }
    auto start=watch.offset;const auto end=std::uint64_t(file.size.QuadPart);if(start==end)return watch.state;
    if(end-start>MaximumRead){start=end-MaximumRead;watch.partial.clear();watch.dropPartial=true;watch.state={};}
    LARGE_INTEGER position{};position.QuadPart=static_cast<LONGLONG>(start);DWORD count=0;
    std::string bytes(static_cast<size_t>(end-start),'\0');
    if(!SetFilePointerEx(file.value,position,nullptr,FILE_BEGIN)||!ReadFile(file.value,bytes.data(),static_cast<DWORD>(bytes.size()),&count,nullptr)){
        watch.known=false;watch.state={};watch.partial.clear();return {};
    }
    bytes.resize(count);watch.offset=start+count;Consume(watch,bytes);return watch.state;
}
}
