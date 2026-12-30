#pragma once
#include "vr_ipc.hpp"
#include <cstring>
// CPU pixels are an optional side-channel. The x86 GPU path maps only the
// 512-byte control/eye metadata, never a dormant 63MiB image arena.
namespace CPUFrame {
constexpr std::uint32_t Magic=0x43564C32,Version=1;
struct alignas(64) Shared {
    std::uint32_t magic,version,bytes,pid,epoch;
    std::uint32_t reserved[11];
    alignas(64) std::uint8_t pixels[2][VRIPC::kMaxImageBytes];
};
static_assert(offsetof(Shared,pixels)==64,"CPU side-channel header ABI");
inline void Name(wchar_t* out,std::size_t count,DWORD pid,unsigned epoch){
    swprintf(out,count,L"Local\\KaneLynch2VR-CPU-%lu-%u",pid,epoch);
}
struct Writer {
    HANDLE mapping=nullptr;Shared* shared=nullptr;DWORD pid=0;unsigned epoch=0;
    Writer()=default;Writer(const Writer&)=delete;Writer& operator=(const Writer&)=delete;
    ~Writer(){Close();}
    void Close(){if(shared)UnmapViewOfFile(shared);if(mapping)CloseHandle(mapping);shared=nullptr;mapping=nullptr;pid=epoch=0;}
    bool Open(DWORD process,unsigned generation){
        if(shared&&pid==process&&epoch==generation)return true;
        Close();if(!process||!generation)return false;
        wchar_t name[128]{};Name(name,128,process,generation);
        mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Shared),name);
        if(!mapping)return false;
        if(GetLastError()==ERROR_ALREADY_EXISTS){Close();SetLastError(ERROR_ALREADY_EXISTS);return false;}
        shared=static_cast<Shared*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(Shared)));
        if(!shared){Close();return false;}
        // New page-file sections are zeroed by Windows. Touch only metadata;
        // individual eye writes initialize exactly the committed image bytes.
        std::memset(shared,0,offsetof(Shared,pixels));
        shared->magic=Magic;shared->version=Version;shared->bytes=sizeof(Shared);shared->pid=process;shared->epoch=generation;
        MemoryBarrier();pid=process;epoch=generation;return true;
    }
};
struct Reader {
    HANDLE mapping=nullptr;const Shared* shared=nullptr;DWORD pid=0;unsigned epoch=0;
    Reader()=default;Reader(const Reader&)=delete;Reader& operator=(const Reader&)=delete;
    ~Reader(){Close();}
    void Close(){if(shared)UnmapViewOfFile(shared);if(mapping)CloseHandle(mapping);shared=nullptr;mapping=nullptr;pid=epoch=0;}
    bool Open(DWORD process,unsigned generation){
        if(shared&&pid==process&&epoch==generation)return true;
        Close();if(!process||!generation)return false;
        wchar_t name[128]{};Name(name,128,process,generation);
        mapping=OpenFileMappingW(FILE_MAP_READ,FALSE,name);if(!mapping)return false;
        shared=static_cast<const Shared*>(MapViewOfFile(mapping,FILE_MAP_READ,0,0,sizeof(Shared)));
        if(!shared||shared->magic!=Magic||shared->version!=Version||shared->bytes!=sizeof(Shared)||shared->pid!=process||shared->epoch!=generation){Close();return false;}
        pid=process;epoch=generation;return true;
    }
};
}
