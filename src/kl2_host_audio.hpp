#pragma once
#include "kl2_audio_ipc.hpp"
#include <string>

// Publishing is independent of diagnostics. Only this small identity/device
// hint crosses processes; no default audio policy or VR compositor is changed.
namespace Kl2HostAudio {
using Query=std::wstring(*)(void*);
class Publisher {
public:
    Publisher()=default;
    Publisher(const Publisher&)=delete;Publisher& operator=(const Publisher&)=delete;
    ~Publisher(){Close();}
    bool Open(DWORD gamePid,LONG kind,const std::wstring& runtime,Query query,void* context,DWORD interval=2000){
        Close();if(!gamePid||(kind!=1&&kind!=2))return false;
        wchar_t name[100]{};Kl2AudioIPC::Name(name,100,gamePid);
        mapping_=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Kl2AudioIPC::Shared),name);
        if(!mapping_)return false;
        shared_=static_cast<Kl2AudioIPC::Shared*>(MapViewOfFile(mapping_,FILE_MAP_ALL_ACCESS,0,0,sizeof(Kl2AudioIPC::Shared)));
        if(!shared_){Close();return false;}
        *shared_=Kl2AudioIPC::Shared{};shared_->gamePid=gamePid;
        frame_={};frame_.hostPid=static_cast<LONG>(GetCurrentProcessId());frame_.kind=kind;
        std::wcsncpy(frame_.runtime,runtime.c_str(),127);
        query_=query;context_=context;interval_=interval?interval:2000;
        // A missing optional query still publishes runtime identity, allowing
        // the guard to explain/wait rather than substitute the PC speakers.
        if(query_){stop_=CreateEventW(nullptr,TRUE,FALSE,nullptr);
            if(stop_)worker_=CreateThread(nullptr,0,&Worker,this,0,nullptr);}
        Tick(GetTickCount());return true;
    }
    void Tick(DWORD now){
        if(!shared_)return;AcquireSRWLockShared(&lock_);auto frame=frame_;ReleaseSRWLockShared(&lock_);
        frame.tick=static_cast<LONG>(now);Kl2AudioIPC::Publish(shared_,frame);
    }
    void Close(){
        if(stop_)SetEvent(stop_);
        if(worker_){WaitForSingleObject(worker_,INFINITE);CloseHandle(worker_);worker_=nullptr;}
        if(stop_){CloseHandle(stop_);stop_=nullptr;}
        if(shared_){Kl2AudioIPC::Publish(shared_,Kl2AudioIPC::Frame{});UnmapViewOfFile(shared_);shared_=nullptr;}
        if(mapping_){CloseHandle(mapping_);mapping_=nullptr;}
        query_=nullptr;context_=nullptr;
    }
private:
    static DWORD WINAPI Worker(void* context){auto& self=*static_cast<Publisher*>(context);
        do{
            const auto endpoint=self.query_(self.context_);
            AcquireSRWLockExclusive(&self.lock_);
            std::wmemset(self.frame_.guid,0,128);
            if(endpoint.size()<128&&endpoint.find(L'\0')==std::wstring::npos)
                std::wmemcpy(self.frame_.guid,endpoint.c_str(),endpoint.size());
            ReleaseSRWLockExclusive(&self.lock_);
        }while(WaitForSingleObject(self.stop_,self.interval_)==WAIT_TIMEOUT);
        return 0;
    }
    HANDLE mapping_=nullptr,stop_=nullptr,worker_=nullptr;Kl2AudioIPC::Shared* shared_=nullptr;
    SRWLOCK lock_=SRWLOCK_INIT;Kl2AudioIPC::Frame frame_{};
    Query query_=nullptr;void* context_=nullptr;DWORD interval_=2000;
};
}
