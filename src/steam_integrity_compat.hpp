#pragma once
#include "native_original_view.hpp"
#include "kl2_regional_vr.hpp"
#include <MinHook.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>

// The native digest algorithms, contexts, expected digests and comparison
// remain original. Only copies containing this module's recorded mutations
// use their original byte values. Unknown changes remain visible to the game.
namespace NativeSteamIntegrityCompat {
struct Stats {
    bool installed=false;
    unsigned calls=0,passthrough=0,normalizedCalls=0,normalizedBytes=0,rejected=0,maxDepth=0;
    unsigned normalizedChunks=0,outsideImage=0,unchanged=0,nestedPassthrough=0,installFailure=0;
};
namespace Detail {
constexpr std::uintptr_t ImageBase=0x400000,ImageSize=0x134E000;
constexpr unsigned FamilyCount=7,ChunkBytes=16384,ScratchDepth=4;
using Update=void(__thiscall*)(void*,const void*,DWORD);
inline std::array<Update,FamilyCount> originals{};
inline std::atomic<bool> installed{false};
inline std::atomic<unsigned> calls{0},passthrough{0},normalizedCalls{0},normalizedBytes{0},rejected{0},maxDepth{0};
inline std::atomic<unsigned> normalizedChunks{0},outsideImage{0},unchanged{0},nestedPassthrough{0},installFailure{0};
inline thread_local unsigned depth=0;
alignas(16) inline thread_local unsigned char scratch[ScratchDepth][ChunkBytes]{};
struct QualifiedMethod {std::uintptr_t rva;std::array<unsigned char,24> signature;};
// All 197 decoded table loops use one of these six CRC updates. The seventh
// is the shared MD5 update used by the separate original MD5 range workers.
inline constexpr QualifiedMethod methods[FamilyCount]={
    {0x064040,{0x53,0x55,0x8B,0x6C,0x24,0x10,0x56,0x57,0x8B,0x7C,0x24,0x14,0x8D,0x64,0x24,0x00,0x83,0xFD,0x07,0x77,0x07,0xFF,0x24,0xAD}},
    {0x08C2A0,{0x56,0x57,0x8B,0x7C,0x24,0x10,0x33,0xD2,0x85,0xFF,0x8B,0xF1,0x76,0x24,0x55,0x8B,0x6C,0x24,0x10,0x0F,0xB6,0x0C,0x2A,0x8B}},
    {0x3890E0,{0x56,0x57,0x8B,0x7C,0x24,0x10,0x33,0xD2,0x85,0xFF,0x8B,0xF1,0x76,0x27,0x55,0x8B,0x6C,0x24,0x10,0x0F,0xB6,0x0C,0x2A,0x8B}},
    {0x3C9560,{0x53,0x55,0x8B,0x6C,0x24,0x10,0x56,0x57,0x8B,0x7C,0x24,0x14,0x8D,0x64,0x24,0x00,0x83,0xFD,0x07,0x77,0x07,0xFF,0x24,0xAD}},
    {0x4AE490,{0x56,0x57,0x8B,0x7C,0x24,0x10,0x33,0xD2,0x85,0xFF,0x8B,0xF1,0x76,0x27,0x55,0x8B,0x6C,0x24,0x10,0x0F,0xB6,0x0C,0x2A,0x8B}},
    {0x4F1440,{0x53,0x55,0x8B,0x6C,0x24,0x10,0x56,0x57,0x8B,0x7C,0x24,0x14,0x8D,0x64,0x24,0x00,0x83,0xFD,0x07,0x77,0x07,0xFF,0x24,0xAD}},
    {0x1BC460,{0x8B,0x44,0x24,0x08,0x8B,0x54,0x24,0x04,0x50,0x52,0x51,0xE8,0x10,0x2B,0x4D,0x00,0x83,0xC4,0x0C,0xC2,0x08,0x00,0xCC,0xCC}},
};
constexpr QualifiedMethod At(unsigned family,std::uintptr_t rva){return {rva,methods[family].signature};}
inline constexpr QualifiedMethod regionalMethods[FamilyCount]={
    At(0,0x11F750),At(1,0x1EE6E0),At(2,0x169FC0),At(3,0x074540),At(4,0x491190),At(5,0x160DE0),
    {0x1D24C0,{0x8B,0x44,0x24,0x08,0x8B,0x54,0x24,0x04,0x50,0x52,0x51,0xE8,0x00,0xCB,0x4B,0x00,0x83,0xC4,0x0C,0xC2,0x08,0x00,0xCC,0xCC}},
};
inline const QualifiedMethod* Profile(const ExecutableIdentity& identity){
    if(identity.IsSteam())return methods;
    if(Kl2RegionalVR::Accepts(identity))return regionalMethods;
    return nullptr;
}
#ifdef KL2_STEAM_INTEGRITY_FIXTURE
// The private fixture keeps its loader/TLS headers intact. Its authentic
// file metadata is supplied separately; runtime qualification uses live PE.
inline const IMAGE_NT_HEADERS32* fixtureMetadata=nullptr;
#endif
inline void Maximum(unsigned value){
    auto previous=maxDepth.load(std::memory_order_relaxed);
    while(previous<value&&!maxDepth.compare_exchange_weak(previous,value,std::memory_order_relaxed)){}
}
template<unsigned Index>inline void Pass(void* context,const void* source,DWORD bytes,DWORD error){
    ++passthrough;SetLastError(error);originals[Index](context,source,bytes);
}
struct Depth {Depth(){++depth;}~Depth(){const DWORD error=GetLastError();--depth;SetLastError(error);}};
template<unsigned Index>void __fastcall Hook(void* context,void*,const void* source,DWORD bytes){
    const DWORD error=GetLastError();++calls;
    const auto first=reinterpret_cast<std::uintptr_t>(source);
    if(!bytes||first<ImageBase||first>=ImageBase+ImageSize||bytes>ImageBase+ImageSize-first){
        ++outsideImage;Pass<Index>(context,source,bytes,error);return;
    }
    const auto ctx=reinterpret_cast<std::uintptr_t>(context);
    constexpr unsigned contextBytes=Index<2?0x404:Index<6?4:0x58;
    if(ctx>UINTPTR_MAX-contextBytes||(ctx<first+bytes&&first<ctx+contextBytes)||depth>=ScratchDepth){
        ++rejected;if(depth>=ScratchDepth)++nestedPassthrough;
        Pass<Index>(context,source,bytes,error);return;
    }
    auto* copy=scratch[depth];Maximum(depth+1);Depth scope;
    const auto* input=static_cast<const unsigned char*>(source);
    // Snapshot every image chunk while the mutation registry is locked.
    // Probing then reading the live pointer could race hook publication even
    // when the probe reported no own mutations. Unknown bytes are copied too.
    DWORD nativeError=error;unsigned changed=0;
    for(DWORD offset=0;offset<bytes;){
        const DWORD size=bytes-offset<ChunkBytes?bytes-offset:ChunkBytes;
        const unsigned count=NativeOriginalView::CopyNormalized(input+offset,copy,size);
        if(count){changed+=count;normalizedBytes.fetch_add(count,std::memory_order_relaxed);++normalizedChunks;}
        SetLastError(nativeError);originals[Index](context,copy,size);nativeError=GetLastError();offset+=size;
    }
    if(changed)++normalizedCalls;else ++unchanged;
    SetLastError(nativeError);
}
inline bool InstallImage(std::uintptr_t module,const wchar_t* path){
    if(installed.load())return module==ImageBase;
    ExecutableIdentity identity;
    const auto* profile=(module==ImageBase&&path&&InspectExecutable(path,identity))?Profile(identity):nullptr;
    if(!profile){
        ++rejected;installFailure=1;return false;
    }
    const auto* dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(module);
    const auto* nt=reinterpret_cast<const IMAGE_NT_HEADERS32*>(module+dos->e_lfanew);
#ifdef KL2_STEAM_INTEGRITY_FIXTURE
    if(fixtureMetadata)nt=fixtureMetadata;
#endif
    if(dos->e_magic!=IMAGE_DOS_SIGNATURE||nt->Signature!=IMAGE_NT_SIGNATURE||
       nt->FileHeader.Machine!=IMAGE_FILE_MACHINE_I386||nt->OptionalHeader.ImageBase!=ImageBase||
       nt->OptionalHeader.SizeOfImage!=ImageSize){++rejected;installFailure=2;return false;}
    for(unsigned i=0;i<FamilyCount;++i)if(std::memcmp(reinterpret_cast<const void*>(module+profile[i].rva),profile[i].signature.data(),profile[i].signature.size())){
        ++rejected;installFailure=3;return false;
    }
    void* targets[FamilyCount]{};
    void* detours[]={reinterpret_cast<void*>(&Hook<0>),reinterpret_cast<void*>(&Hook<1>),reinterpret_cast<void*>(&Hook<2>),
        reinterpret_cast<void*>(&Hook<3>),reinterpret_cast<void*>(&Hook<4>),reinterpret_cast<void*>(&Hook<5>),reinterpret_cast<void*>(&Hook<6>)};
    unsigned created=0;
    for(;created<FamilyCount;++created){
        targets[created]=reinterpret_cast<void*>(module+profile[created].rva);
        if(MH_CreateHook(targets[created],detours[created],reinterpret_cast<void**>(&originals[created]))!=MH_OK)break;
    }
    bool okay=created==FamilyCount;
    for(unsigned i=0;okay&&i<created;++i)okay=MH_QueueEnableHook(targets[i])==MH_OK;
    if(okay)okay=MH_ApplyQueued()==MH_OK;
    if(!okay){
        for(unsigned i=0;i<created;++i){MH_DisableHook(targets[i]);MH_RemoveHook(targets[i]);}
        ++rejected;installFailure=4;return false;
    }
    installFailure=0;installed=true;return true;
}
}
inline bool Install(std::uintptr_t module){
    wchar_t path[MAX_PATH]{};
    if(module!=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr))||
       !GetModuleFileNameW(nullptr,path,MAX_PATH)){++Detail::rejected;Detail::installFailure=1;return false;}
    return Detail::InstallImage(module,path);
}
#ifdef KL2_STEAM_INTEGRITY_FIXTURE
inline bool InstallFixture(std::uintptr_t module,const wchar_t* path,const IMAGE_NT_HEADERS32* metadata){
    Detail::fixtureMetadata=metadata;const bool result=Detail::InstallImage(module,path);Detail::fixtureMetadata=nullptr;return result;
}
#endif
inline bool Installed(){return Detail::installed.load();}
inline Stats Snapshot(){Stats s;s.installed=Installed();
    s.calls=Detail::calls;s.passthrough=Detail::passthrough;s.normalizedCalls=Detail::normalizedCalls;
    s.normalizedBytes=Detail::normalizedBytes;s.rejected=Detail::rejected;s.maxDepth=Detail::maxDepth;
    s.normalizedChunks=Detail::normalizedChunks;s.outsideImage=Detail::outsideImage;s.unchanged=Detail::unchanged;
    s.nestedPassthrough=Detail::nestedPassthrough;s.installFailure=Detail::installFailure;return s;}
}
