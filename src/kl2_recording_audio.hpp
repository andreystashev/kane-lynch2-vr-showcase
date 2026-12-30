#pragma once
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <string>

// Volatile audio routing information only. The recorder reads this once at
// clip start, even when the optional audio status log is disabled.
namespace Kl2Playback {
struct Shared {
    std::uint32_t magic, version, bytes, gamePid;
    volatile LONG sequence;
    DWORD tick;
    char device[488];
};
static_assert(sizeof(Shared)==512, "Recorder playback ABI");

class Publisher {
    HANDLE handle_=nullptr;
    Shared* data_=nullptr;
public:
    explicit Publisher(DWORD pid) {
        const auto name=L"Local\\KaneLynch2VR-Playback-"+std::to_wstring(pid);
        handle_=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Shared),name.c_str());
        if(!handle_||GetLastError()==ERROR_ALREADY_EXISTS)return;
        data_=static_cast<Shared*>(MapViewOfFile(handle_,FILE_MAP_WRITE,0,0,sizeof(Shared)));
        if(!data_)return;
        data_->magic=0x32414c50;
        data_->version=1;
        data_->bytes=sizeof(Shared);
        data_->gamePid=pid;
    }
    Publisher(const Publisher&)=delete;
    Publisher& operator=(const Publisher&)=delete;
    ~Publisher() {
        if(data_){Publish(false,{});UnmapViewOfFile(data_);}
        if(handle_)CloseHandle(handle_);
    }
    void Publish(bool verified,const std::string& id) {
        if(!data_)return;
        InterlockedIncrement(&data_->sequence);
        std::memset(data_->device,0,sizeof(data_->device));
        const bool valid=verified&&!id.empty()&&id.size()<sizeof(data_->device);
        if(valid)std::memcpy(data_->device,id.data(),id.size());
        data_->tick=valid?GetTickCount():0;
        InterlockedIncrement(&data_->sequence);
    }
};
}
