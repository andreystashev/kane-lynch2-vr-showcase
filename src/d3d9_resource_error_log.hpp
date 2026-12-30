#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstring>
#include <string>
#include "d3d9_resource_error.hpp"
#include "game_process_log.hpp"

// Worker-owned durable publication of the render callbacks' fixed snapshots.
// No instance is opened unless the caller explicitly enables session logging.
namespace D3D9ResourceErrorLog {
struct PreserveErrors {
    DWORD win32=GetLastError();int crt=errno;
    ~PreserveErrors(){errno=crt;SetLastError(win32);}
};
struct Buffer {
    char* output;std::size_t capacity,used=0;bool okay=true;
    template<class... Args> bool Append(const char* format,Args... args) noexcept {
        if(!okay||used>=capacity)return false;
        const int size=std::snprintf(output+used,capacity-used,format,args...);
        if(size<0||static_cast<std::size_t>(size)>=capacity-used){okay=false;return false;}
        used+=static_cast<std::size_t>(size);return true;
    }
};
inline bool Valid(const D3D9Capture::ResourceErrorRecord& record) noexcept {
    return record.serial&&record.result<0&&record.argumentCount<=record.arguments.size()&&
        static_cast<std::uint32_t>(record.kind)<=static_cast<std::uint32_t>(D3D9Capture::ResourceErrorKind::Query);
}
// A pure fixed-buffer formatter, also usable by the status publisher. No time,
// memory sampling, allocation, file operation or native pointer dereference.
inline std::size_t FormatRecordJSON(char* output,std::size_t capacity,
    const D3D9Capture::ResourceErrorRecord& record,const D3D9Capture::ResourceErrorSnapshot& snapshot) noexcept {
    PreserveErrors saved;
    if(!output||!capacity||!Valid(record))return 0;
    const bool rvaKnown=snapshot.nativeRangeConfigured&&snapshot.nativeImageBase&&snapshot.nativeImageBytes&&
        record.caller>=snapshot.nativeImageBase&&record.caller-snapshot.nativeImageBase<snapshot.nativeImageBytes;
    char rva[32]="null";
    if(rvaKnown)std::snprintf(rva,sizeof(rva),"%llu",static_cast<unsigned long long>(record.caller-snapshot.nativeImageBase));
    Buffer text{output,capacity};
    text.Append("{\"operation\":\"%s\",\"result\":%ld,\"resultHex\":\"0x%08lX\",\"serial\":%llu,\"nativeSerial\":%llu,\"caller\":%llu,\"callerHex\":\"0x%llX\",\"callerRvaKnown\":%s,\"callerRva\":%s,\"device\":%llu,\"deviceHex\":\"0x%llX\",\"thread\":%lu,\"tick\":%lu,\"argumentCount\":%lu,\"arguments\":[",
        D3D9Capture::ResourceErrorKindName(record.kind),static_cast<long>(record.result),
        static_cast<unsigned long>(static_cast<std::uint32_t>(record.result)),
        static_cast<unsigned long long>(record.serial),static_cast<unsigned long long>(record.nativeSerial),
        static_cast<unsigned long long>(record.caller),static_cast<unsigned long long>(record.caller),rvaKnown?"true":"false",rva,
        static_cast<unsigned long long>(record.device),static_cast<unsigned long long>(record.device),
        static_cast<unsigned long>(record.thread),static_cast<unsigned long>(record.tick),static_cast<unsigned long>(record.argumentCount));
    for(std::uint32_t i=0;i<record.argumentCount;++i)
        text.Append("%s%llu",i?",":"",static_cast<unsigned long long>(record.arguments[i]));
    text.Append("%s","]}");return text.okay?text.used:0;
}
struct FileOps {
    BOOL(WINAPI* write)(HANDLE,LPCVOID,DWORD,LPDWORD,LPOVERLAPPED)=::WriteFile;
    BOOL(WINAPI* flush)(HANDLE)=::FlushFileBuffers;
};
struct CallerModuleObservation {
    bool known=false;
    DWORD error=ERROR_SUCCESS;
    std::uintptr_t base=0;
    std::uint32_t bytes=0;
    std::uint64_t rva=0;
    char basename[1024]{};
};
// Span conversion used only by the worker's module observer. The private path
// is never copied to a record; unknown/truncated/invalid UTF-16 stays unknown.
inline bool ModuleBasenameUTF8(const wchar_t* path,std::size_t characters,char* output,std::size_t capacity) noexcept {
    PreserveErrors saved;
    if(!path||!characters||characters>32767||!output||!capacity||capacity>INT_MAX)return false;
    output[0]=0;std::size_t start=0;
    for(std::size_t i=0;i<characters;++i){if(!path[i])return false;if(path[i]==L'\\'||path[i]==L'/')start=i+1;}
    if(start==characters)return false;
    const auto count=static_cast<int>(characters-start);
    const int needed=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,path+start,count,nullptr,0,nullptr,nullptr);
    if(needed<=0||static_cast<std::size_t>(needed)>=capacity)return false;
    const int written=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,path+start,count,output,needed,nullptr,nullptr);
    if(written!=needed){output[0]=0;return false;}output[written]=0;return true;
}
// Worker-only FROM_ADDRESS takes an ordinary owned reference, not FLAG_PIN.
// Keep it through all queries and balance it on every return. The resulting
// module describes this later observation, not a proved module at call time.
inline CallerModuleObservation ObserveCallerModule(std::uintptr_t caller) noexcept {
    PreserveErrors saved;CallerModuleObservation out;
    if(!caller){out.error=ERROR_INVALID_ADDRESS;return out;}
    HMODULE module=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,reinterpret_cast<LPCWSTR>(caller),&module)){
        out.error=GetLastError();return out;
    }
    struct Reference {HMODULE module;~Reference(){FreeLibrary(module);}} reference{module};
    MODULEINFO info{};
    if(!K32GetModuleInformation(GetCurrentProcess(),module,&info,sizeof(info))){out.error=GetLastError();return out;}
    const auto base=reinterpret_cast<std::uintptr_t>(info.lpBaseOfDll);
    if(base!=reinterpret_cast<std::uintptr_t>(module)||!info.SizeOfImage||caller<base||caller-base>=info.SizeOfImage){
        out.error=ERROR_INVALID_ADDRESS;return out;
    }
    wchar_t path[32768];
    const auto characters=GetModuleFileNameW(module,path,static_cast<DWORD>(sizeof(path)/sizeof(path[0])));
    if(!characters||characters>=sizeof(path)/sizeof(path[0])){
        out.error=characters?ERROR_INSUFFICIENT_BUFFER:GetLastError();return out;
    }
    if(!ModuleBasenameUTF8(path,characters,out.basename,sizeof(out.basename))){out.error=ERROR_NO_UNICODE_TRANSLATION;return out;}
    out.base=base;out.bytes=info.SizeOfImage;out.rva=caller-base;out.known=true;return out;
}
// Pure formatting only. The optional worker metadata must never be resolved
// by FormatRecordJSON or by a render callback.
inline std::size_t FormatCallerModuleJSON(char* output,std::size_t capacity,const CallerModuleObservation& module) noexcept {
    PreserveErrors saved;if(!output||!capacity)return 0;Buffer text{output,capacity};
    if(module.known&&(!module.base||!module.bytes||module.rva>=module.bytes||!module.basename[0]))return 0;
    if(!module.known){
        text.Append("{\"known\":false,\"timing\":\"worker_after_failure\",\"basename\":null,\"base\":null,\"bytes\":null,\"rva\":null,\"queryWin32Error\":%lu}",static_cast<unsigned long>(module.error));
    }else{
        text.Append("%s","{\"known\":true,\"timing\":\"worker_after_failure\",\"basename\":\"");
        std::size_t n=0;
        for(;n<sizeof(module.basename)&&module.basename[n];++n){
            const auto c=static_cast<unsigned char>(module.basename[n]);
            if(c=='"'||c=='\\')text.Append("\\%c",c);
            else if(c<32)text.Append("\\u%04x",unsigned(c));
            else text.Append("%c",c);
        }
        if(n==sizeof(module.basename))return 0;
        text.Append("\",\"base\":%llu,\"bytes\":%lu,\"rva\":%llu,\"queryWin32Error\":0}",
            static_cast<unsigned long long>(module.base),static_cast<unsigned long>(module.bytes),static_cast<unsigned long long>(module.rva));
    }
    return text.okay?text.used:0;
}
class Recorder {
    HANDLE file_=INVALID_HANDLE_VALUE;
    FileOps io_{};
    DWORD pid_=0,error_=ERROR_SUCCESS;
    bool failed_=false;
    std::uint32_t nativeSeen_=0,written_=0,extras_=0;
    std::uint64_t serials_[64]{};
    char version_[64*6+1]{};
    bool Seen(std::uint64_t serial)const noexcept {
        for(std::uint32_t i=0;i<written_;++i)if(serials_[i]==serial)return true;
        return false;
    }
    bool Pending(const D3D9Capture::ResourceErrorRecord& record,bool first)const noexcept {
        if(!Valid(record)||Seen(record.serial))return false;
        if(first)return record.nativeSerial>=1&&record.nativeSerial<=32&&
            !(nativeSeen_&(std::uint32_t(1)<<(record.nativeSerial-1)));
        // Reserve 32 places for first-native records, even if an early native
        // publisher is delayed while overflow/foreign records become visible.
        return extras_<32&&(!record.nativeSerial||record.nativeSerial>32);
    }
    void Fail(DWORD error) noexcept {
        if(!failed_){failed_=true;error_=error?error:ERROR_WRITE_FAULT;}
    }
public:
    static constexpr std::uint32_t MaxEvents=64;
    static constexpr std::size_t LineCapacity=4096;
    explicit Recorder(FileOps io={}) noexcept:io_(io){}
    Recorder(const Recorder&)=delete;Recorder& operator=(const Recorder&)=delete;
    ~Recorder(){PreserveErrors saved;if(file_!=INVALID_HANDLE_VALUE)CloseHandle(file_);}
    bool Ready()const noexcept{return file_!=INVALID_HANDLE_VALUE&&!failed_;}
    bool Failed()const noexcept{return failed_;}
    DWORD LastError()const noexcept{return error_;}
    std::uint32_t WrittenEvents()const noexcept{return written_;}
    bool Open(const std::wstring& path,DWORD pid,const char* version) noexcept {return Open(path.c_str(),pid,version);}
    bool Open(const wchar_t* path,DWORD pid,const char* version) noexcept {
        PreserveErrors saved;
        if(file_!=INVALID_HANDLE_VALUE||failed_)return false;
        if(!path||!*path||!pid||!version||!io_.write||!io_.flush){Fail(ERROR_INVALID_PARAMETER);return false;}
        std::size_t used=0,n=0;
        for(;n<64&&version[n];++n){
            const auto c=static_cast<unsigned char>(version[n]);
            if(c=='"'||c=='\\'){version_[used++]='\\';version_[used++]=static_cast<char>(c);}
            else if(c<32||c>=127){std::snprintf(version_+used,sizeof(version_)-used,"\\u%04x",unsigned(c));used+=6;}
            else version_[used++]=static_cast<char>(c);
        }
        if(n==64){Fail(ERROR_INVALID_PARAMETER);return false;}
        version_[used]=0;pid_=pid;
        file_=CreateFileW(path,GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file_==INVALID_HANDLE_VALUE){Fail(GetLastError());return false;}
        return true;
    }
    // Call only from the owning session worker. Fail closed after any partial
    // write/flush failure; no written counter or seen bit claims durability.
    void Poll(const D3D9Capture::ResourceErrorSnapshot& snapshot) noexcept {
        PreserveErrors saved;
        if(!Ready()||written_==MaxEvents)return;
        const auto count=snapshot.count<snapshot.records.size()?snapshot.count:static_cast<std::uint32_t>(snapshot.records.size());
        bool pending=false;
        for(std::uint32_t i=0;i<count;++i)pending=pending||Pending(snapshot.records[i],true);
        const bool latestFirst=snapshot.latestNative.nativeSerial>=1&&snapshot.latestNative.nativeSerial<=32;
        pending=pending||(snapshot.latestNative.nativeSerial&&Pending(snapshot.latestNative,latestFirst))||
            (!snapshot.latest.nativeSerial&&Pending(snapshot.latest,false));
        if(!pending)return; // No sampling, WriteFile or Flush on empty polls.
        const DWORD observedTick=GetTickCount();SYSTEMTIME utc{};GetSystemTime(&utc);
        GameProcessLog::AddressSpace space{};PROCESS_MEMORY_COUNTERS_EX memory{};memory.cb=sizeof(memory);
        bool memoryKnown=false;
        // Never sample a PID-only remote target. The logger is installed in the
        // current game; mismatched fixture/foreign PID records say unknown.
        if(pid_==GetCurrentProcessId()){
            space=GameProcessLog::SampleAddressSpace(GetCurrentProcess());
            memoryKnown=K32GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory),sizeof(memory))!=FALSE;
        }
        const auto write=[&](const D3D9Capture::ResourceErrorRecord& record,bool first){
            if(!Ready()||!Pending(record,first))return;
            char line[LineCapacity];Buffer text{line,sizeof(line)};
            text.Append("{\"event\":\"d3d9_resource_error\",\"pid\":%lu,\"version\":\"%s\",\"workerObservedUtc\":\"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ\",\"workerObservedTick\":%lu,\"record\":",
                static_cast<unsigned long>(pid_),version_,utc.wYear,utc.wMonth,utc.wDay,utc.wHour,utc.wMinute,utc.wSecond,utc.wMilliseconds,static_cast<unsigned long>(observedTick));
            const auto recordBytes=text.okay?FormatRecordJSON(line+text.used,sizeof(line)-text.used,record,snapshot):0;
            if(!recordBytes){Fail(ERROR_INSUFFICIENT_BUFFER);return;}text.used+=recordBytes;
            auto module=pid_==GetCurrentProcessId()?ObserveCallerModule(record.caller):CallerModuleObservation{};
            if(pid_!=GetCurrentProcessId())module.error=ERROR_INVALID_PARAMETER;
            char moduleJSON[2048];auto moduleBytes=FormatCallerModuleJSON(moduleJSON,sizeof(moduleJSON),module);
            if(!moduleBytes){ // Optional metadata cannot suppress the first failure.
                module={};module.error=ERROR_INSUFFICIENT_BUFFER;moduleBytes=FormatCallerModuleJSON(moduleJSON,sizeof(moduleJSON),module);
            }
            text.Append(",\"callerModuleObserved\":%.*s",static_cast<int>(moduleBytes),moduleJSON);
            text.Append(",\"postFailureMemory\":{\"timing\":\"worker_after_failure\",\"addressSpaceKnown\":%s,\"addressSpaceLimit\":2147483648,\"freeBytes\":%llu,\"largestFreeBytes\":%llu,\"committedBytes\":%llu,\"reservedBytes\":%llu,\"privateBytesKnown\":%s,\"privateBytes\":%llu}}\r\n",
                space.valid?"true":"false",static_cast<unsigned long long>(space.free),static_cast<unsigned long long>(space.largestFree),
                static_cast<unsigned long long>(space.committed),static_cast<unsigned long long>(space.reserved),memoryKnown?"true":"false",static_cast<unsigned long long>(memory.PrivateUsage));
            if(!text.okay){Fail(ERROR_INSUFFICIENT_BUFFER);return;}
            DWORD done=0;
            if(!io_.write(file_,line,static_cast<DWORD>(text.used),&done,nullptr)){Fail(GetLastError());return;}
            if(done!=text.used){Fail(ERROR_WRITE_FAULT);return;}
            if(!io_.flush(file_)){Fail(GetLastError());return;}
            serials_[written_++]=record.serial;
            if(first)nativeSeen_|=std::uint32_t(1)<<(record.nativeSerial-1);else ++extras_;
        };
        for(std::uint32_t i=0;i<count;++i)write(snapshot.records[i],true);
        if(snapshot.latestNative.nativeSerial)write(snapshot.latestNative,latestFirst);
        if(!snapshot.latest.nativeSerial)write(snapshot.latest,false);
    }
};
}
