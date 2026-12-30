#pragma once
#include <windows.h>
#include <psapi.h>
#include <algorithm>
#include <cstdio>
#include <cstdint>
#include <cerrno>
#include <io.h>
#include <string>

// Runs on a dedicated host worker, outside both the game's 2GB address space
// and the compositor loop. A duplicated HANDLE keeps the original process
// object alive; a reused PID can never redirect diagnostics to another game.
namespace GameProcessLog {
struct AddressSpace {std::uint64_t free=0,largestFree=0,committed=0,reserved=0;bool valid=false;};
inline AddressSpace SampleAddressSpace(HANDLE process){
    AddressSpace out;std::uintptr_t at=0;SYSTEM_INFO system{};GetSystemInfo(&system);
    const auto end=std::min<std::uintptr_t>(0x80000000ull,reinterpret_cast<std::uintptr_t>(system.lpMaximumApplicationAddress)+1);
    while(at<end){
        MEMORY_BASIC_INFORMATION region{};
        if(!VirtualQueryEx(process,reinterpret_cast<const void*>(at),&region,sizeof(region)))return out;
        const auto base=reinterpret_cast<std::uintptr_t>(region.BaseAddress);
        const std::uintptr_t next=base+region.RegionSize;
        if(next<=at||next<base)return out;
        const std::uint64_t bytes=std::min(next,end)-at;
        if(region.State==MEM_FREE){out.free+=bytes;out.largestFree=std::max(out.largestFree,bytes);}
        else if(region.State==MEM_COMMIT)out.committed+=bytes;
        else if(region.State==MEM_RESERVE)out.reserved+=bytes;
        at=next;
    }
    out.valid=true;return out;
}
class Recorder {
    HANDLE process_=nullptr,stop_=nullptr,worker_=nullptr;
    std::wstring directory_;
    DWORD interval_=5000;
    static void Flush(FILE* file,bool durable=false){
        const DWORD savedError=GetLastError();const int savedErrno=errno;
        std::fflush(file);
        if(durable){
            const auto descriptor=_get_osfhandle(_fileno(file));
            if(descriptor!=-1)FlushFileBuffers(reinterpret_cast<HANDLE>(descriptor));
        }
        errno=savedErrno;SetLastError(savedError);
    }
    void Prefix(FILE* file,const char* event){
        SYSTEMTIME utc{};GetSystemTime(&utc);
        std::fprintf(file,"{\"event\":\"%s\",\"utc\":\"%04u-%02u-%02uT%02u:%02u:%02u.%03uZ\",\"pid\":%lu,",
            event,utc.wYear,utc.wMonth,utc.wDay,utc.wHour,utc.wMinute,utc.wSecond,utc.wMilliseconds,GetProcessId(process_));
    }
    void Memory(FILE* file){
        const auto tick=GetTickCount();
        const auto space=SampleAddressSpace(process_);PROCESS_MEMORY_COUNTERS_EX memory{};memory.cb=sizeof(memory);
        const bool known=K32GetProcessMemoryInfo(process_,reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory),sizeof(memory))!=FALSE;
        Prefix(file,"memory");std::fprintf(file,"\"sampleTick\":%lu,\"samplerThread\":%lu,\"memoryKnown\":%s,\"privateBytes\":%llu,\"addressSpaceKnown\":%s,\"addressSpaceLimit\":2147483648,\"freeBytes\":%llu,\"largestFreeBytes\":%llu,\"committedBytes\":%llu,\"reservedBytes\":%llu}\n",
            tick,GetCurrentThreadId(),known?"true":"false",static_cast<unsigned long long>(memory.PrivateUsage),space.valid?"true":"false",
            static_cast<unsigned long long>(space.free),static_cast<unsigned long long>(space.largestFree),
            static_cast<unsigned long long>(space.committed),static_cast<unsigned long long>(space.reserved));
        Flush(file);
    }
    void Exit(FILE* file){
        DWORD code=0;const bool known=GetExitCodeProcess(process_,&code)!=FALSE;
        Prefix(file,"exit");std::fprintf(file,"\"exitCodeKnown\":%s,\"exitCode\":%lu,\"exitCodeHex\":\"0x%08lX\"}\n",known?"true":"false",code,code);
        Flush(file,true);
    }
    void Run(){
        FILETIME created{},ended{},kernel{},user{};
        if(!GetProcessTimes(process_,&created,&ended,&kernel,&user))return;
        const auto identity=(std::uint64_t(created.dwHighDateTime)<<32)|created.dwLowDateTime;
        const auto logs=directory_+L"logs";CreateDirectoryW(logs.c_str(),nullptr);
        const auto path=logs+L"\\process-"+std::to_wstring(GetProcessId(process_))+L"-"+std::to_wstring(identity)+L".jsonl";
        FILE* file=_wfopen(path.c_str(),L"ab");if(!file)return;
        Prefix(file,"attach");std::fprintf(file,"\"creationFileTime\":%llu,\"samplerThread\":%lu}\n",
            static_cast<unsigned long long>(identity),GetCurrentThreadId());Flush(file,true);
        HANDLE waits[]={stop_,process_};
        bool memoryLimitReported=false;
        // Honor cancellation or an already-exited process before the first
        // VAS walk; neither requires another memory sample.
        DWORD result=WaitForMultipleObjects(2,waits,FALSE,0);
        for(;;){
            if(result==WAIT_OBJECT_0+1){Exit(file);break;}
            if(result==WAIT_OBJECT_0){
                // DLL cleanup may precede native ExitProcess. Preserve the
                // original bounded grace, on shutdown only and on this worker.
                if(WaitForSingleObject(process_,1000)==WAIT_OBJECT_0)Exit(file);
                else{Prefix(file,"detach");std::fprintf(file,"\"exitCodeKnown\":false,\"reason\":\"host_stopped_while_game_alive\"}\n");Flush(file,true);}
                break;
            }
            if(result!=WAIT_TIMEOUT){
                Prefix(file,"detach");std::fprintf(file,"\"exitCodeKnown\":false,\"reason\":\"process_wait_failed\"}\n");Flush(file,true);break;
            }
            if(!memoryLimitReported){
                const auto bytes=_ftelli64(file);
                // Stop both periodic writes and VAS walks at the byte cap.
                // Lifecycle records remain writable after the cap, including
                // when an already-exited retained process is opened again.
                if(bytes<0||static_cast<std::uint64_t>(bytes)>MemoryLogLimit-1024){
                    Prefix(file,"memory_limit");std::fprintf(file,"\"memoryLogLimitBytes\":%llu,\"reason\":\"periodic_memory_budget_reached\"}\n",
                        static_cast<unsigned long long>(MemoryLogLimit));
                    Flush(file,true);memoryLimitReported=true;
                }else Memory(file);
            }
            result=WaitForMultipleObjects(2,waits,FALSE,memoryLimitReported?INFINITE:interval_);
        }
        std::fclose(file);
    }
    static DWORD WINAPI Worker(void* context){static_cast<Recorder*>(context)->Run();return 0;}
    void Release(){
        if(worker_){CloseHandle(worker_);worker_=nullptr;}
        if(stop_){CloseHandle(stop_);stop_=nullptr;}
        if(process_){CloseHandle(process_);process_=nullptr;}
        directory_.clear();
    }
public:
    static constexpr std::uint64_t MemoryLogLimit=16ull*1024*1024;
    Recorder()=default;
    Recorder(const Recorder&)=delete;Recorder& operator=(const Recorder&)=delete;
    ~Recorder(){Finish();}
    // Open only starts the worker; log setup/sampling are best effort there.
    // The caller may immediately close its original process handle.
    bool Open(HANDLE retained,const std::wstring& directory,DWORD interval=5000){
        if(worker_||!retained||directory.empty())return false;
        if(!DuplicateHandle(GetCurrentProcess(),retained,GetCurrentProcess(),&process_,0,FALSE,DUPLICATE_SAME_ACCESS))return false;
        stop_=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        if(!stop_){Release();return false;}
        directory_=directory;interval_=interval?interval:5000;
        worker_=CreateThread(nullptr,0,&Worker,this,0,nullptr);
        if(!worker_){Release();return false;}
        return true;
    }
    void Finish(){
        if(stop_)SetEvent(stop_);
        // This join belongs after the compositor loop (or at destruction),
        // never to a frame's pacing path. No worker may outlive its recorder.
        if(worker_)WaitForSingleObject(worker_,INFINITE);
        Release();
    }
};
}
