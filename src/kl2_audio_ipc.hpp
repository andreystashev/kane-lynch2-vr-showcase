#pragma once
#include <windows.h>
#include <cstdint>
#include <cwchar>

// Independent of stereo/weapon IPC. This is a runtime identity/device hint;
// only the audio guard owns Windows' per-application playback preference.
namespace Kl2AudioIPC {
constexpr std::uint32_t Magic=0x32414c4b,Version=1;
struct Frame {LONG hostPid=0,tick=0,kind=0;wchar_t guid[128]{},runtime[128]{};};
struct Shared {std::uint32_t magic=Magic,version=Version,bytes=sizeof(Shared),gamePid=0;volatile LONG sequence=0;Frame frame{};};
static_assert(sizeof(wchar_t)==2&&sizeof(Frame)==524&&sizeof(Shared)==544,"KL2 audio hint ABI x86/x64");
inline void Name(wchar_t* out,std::size_t count,DWORD pid){swprintf(out,count,L"Local\\KaneLynch2VR-Audio-%lu",pid);}
inline bool Valid(const Shared* shared,DWORD pid){return shared&&pid&&shared->magic==Magic&&shared->version==Version&&shared->bytes==sizeof(Shared)&&shared->gamePid==pid;}
inline void Publish(Shared* shared,const Frame& frame){InterlockedIncrement(&shared->sequence);MemoryBarrier();shared->frame=frame;MemoryBarrier();InterlockedIncrement(&shared->sequence);}
inline bool Read(const Shared* shared,DWORD pid,DWORD now,Frame& frame){
    if(!Valid(shared,pid))return false;
    for(unsigned i=0;i<3;++i){const auto before=shared->sequence;if(!before||(before&1))continue;
        MemoryBarrier();const auto candidate=shared->frame;MemoryBarrier();
        if(before!=shared->sequence||!Valid(shared,pid))continue;
        if(candidate.hostPid<=0||!candidate.tick||(candidate.kind!=1&&candidate.kind!=2)||
           now-static_cast<DWORD>(candidate.tick)>3000||!std::wmemchr(candidate.guid,0,128)||!std::wmemchr(candidate.runtime,0,128))return false;
        frame=candidate;return true;
    }return false;
}
}
