#pragma once
#include "native_hook_phase.hpp"
#include "native_virtual_slots.hpp"
#include "native_weapon_kl2_context.hpp"
#include <atomic>
#include <cstring>

extern "C" {
__attribute__((used)) inline void* kl2PhaseMessageOriginal=nullptr;
__attribute__((used)) inline void* kl2PhaseCameraOriginal=nullptr;
__attribute__((used)) inline void* kl2PhaseLoadingOriginal=nullptr;
inline void* kl2PhaseCameraMessageOriginal=nullptr;
}
namespace NativeScriptPhase {
inline bool supported=false,installed=false;
inline std::atomic<unsigned> errors{0},suspends{0},resumes{0};
inline std::atomic<std::uintptr_t> camera{0};
inline std::atomic<std::uintptr_t> list{0};
inline std::atomic<DWORD> unsafeTick{0};
inline std::atomic<DWORD> cameraDispatchTick{0},messageId{0},cameraMessageId{0};
inline std::atomic<unsigned> inFlight{0};
inline std::uintptr_t image=0;
inline bool Read(std::uintptr_t at,void* out,std::size_t n){SIZE_T got=0;return at>=0x10000&&n<=64&&at<=UINT32_MAX-n&&
    ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),out,n,&got)&&got==n;}
inline void Block(){
    const DWORD error=GetLastError();
    unsafeTick=GetTickCount();
    const bool before=KL2NativePhaseAllowed()!=FALSE;
    if(KL2NativePhaseAllow(FALSE)!=MH_OK){++errors;SetLastError(error);return;}
    if(before)++suspends;
    SetLastError(error);
}
inline bool ActiveCamera(std::uintptr_t at){
    std::uint32_t vt=0;unsigned char active=0;
    return Read(at,&vt,4)&&vt==image+0x7A98E4&&Read(at+0x54,&active,1)&&active!=0;
}
inline bool ActiveList(std::uintptr_t at){std::uint32_t vt=0,flags=0;unsigned char active=0;
    return Read(at,&vt,4)&&vt==image+0x7A7EFC&&Read(at+0x34,&active,1)&&active!=0&&Read(at+0x18,&flags,4)&&(flags&0x10)!=0;}
inline DWORD RoutFlags(std::uintptr_t at){DWORD flags=0;Read(at+0x18,&flags,4);return flags;}
struct Guard {
    Guard(){++inFlight;Block();}
    ~Guard(){const DWORD error=GetLastError();unsafeTick=GetTickCount();--inFlight;SetLastError(error);}
};
inline bool Gameplay(){return !installed||KL2NativePhaseAllowed()!=FALSE;}
template<class Menu,class Loading> void Tick(const Menu& menu,const Loading& loading){
    if(!installed)return;
    const auto epoch=KL2NativePhaseEpoch();
    std::uintptr_t player=0;NativeWeaponKL2Context::Camera owner;
    const bool safe=!inFlight.load()&&menu.valid&&!menu.open&&loading.valid&&!loading.active&&!ActiveCamera(camera)&&!ActiveList(list)&&
        NativeWeaponKL2Ownership::CurrentPlayer(image,Read,player)&&
        NativeWeaponKL2Context::CaptureCamera(image,player,Read,owner)&&(owner.inputMode&2);
    if(!safe){Block();return;}
    if(!KL2NativePhaseAllowed()&&GetTickCount()-unsafeTick.load()>=500){
        const auto result=KL2NativePhaseResume(epoch);
        if(result==MH_OK)++resumes;else if(result!=MH_ERROR_DISABLED)++errors;
    }
}
}
// Typed virtual dispatch adapters. Native bodies and validation/license checks
// remain original; in-flight calls retain phase ownership through teardown.
using KL2PhaseMessageMethod=std::uintptr_t(__thiscall*)(void*,DWORD,DWORD);
extern "C" inline std::uintptr_t __fastcall KL2PhaseMessage(void* self,void*,DWORD message,DWORD payload){
    NativeScriptPhase::list=reinterpret_cast<std::uintptr_t>(self);NativeScriptPhase::messageId=message;
    NativeScriptPhase::Guard scope;return reinterpret_cast<KL2PhaseMessageMethod>(kl2PhaseMessageOriginal)(self,message,payload);
}
extern "C" inline std::uintptr_t __fastcall KL2PhaseCameraMessage(void* self,void*,DWORD message,DWORD payload){
    NativeScriptPhase::camera=reinterpret_cast<std::uintptr_t>(self);NativeScriptPhase::cameraDispatchTick=GetTickCount();
    NativeScriptPhase::cameraMessageId=message;
    NativeScriptPhase::Guard scope;return reinterpret_cast<KL2PhaseMessageMethod>(kl2PhaseCameraMessageOriginal)(self,message,payload);
}
extern "C" inline std::uintptr_t __fastcall KL2PhaseCamera(void* self,void*){
    NativeScriptPhase::camera=reinterpret_cast<std::uintptr_t>(self);NativeScriptPhase::cameraDispatchTick=GetTickCount();
    const auto original=reinterpret_cast<std::uintptr_t(__thiscall*)(void*)>(kl2PhaseCameraOriginal);
    if(NativeScriptPhase::ActiveCamera(reinterpret_cast<std::uintptr_t>(self))){NativeScriptPhase::Guard scope;return original(self);}
    return original(self);
}
extern "C" inline std::uintptr_t __fastcall KL2PhaseLoading(void* self,void*,DWORD argument){
    NativeScriptPhase::Guard scope;
    return reinterpret_cast<std::uintptr_t(__thiscall*)(void*,DWORD)>(kl2PhaseLoadingOriginal)(self,argument);
}
namespace NativeScriptPhase {
inline bool Install(std::uintptr_t module){
    image=module;supported=true;
    const std::uintptr_t rva[]={0x2F24E0,0x390370,0x165500,0x264E90};
    const unsigned char wanted[4][6]={{0x55,0x8b,0xec,0x83,0xec,0x3c},{0x81,0xec,0x70,1,0,0},{0x6a,0xff,0x68,0xc3,0x5b,0xac},{0x66,0x8b,0x44,0x24,4,0x53}};
    std::array<NativeVirtualSlots::Slot,4> slots;
    const std::uintptr_t entries[]={0x7A7F64,0x7A9948,0x799B64,0x7A994C};
    void* wrappers[]={reinterpret_cast<void*>(&KL2PhaseMessage),reinterpret_cast<void*>(&KL2PhaseCamera),reinterpret_cast<void*>(&KL2PhaseLoading),reinterpret_cast<void*>(&KL2PhaseCameraMessage)};
    for(unsigned i=0;i<4;++i){unsigned char found[6]{};
        if(!Read(image+rva[i],found,6)||std::memcmp(found,wanted[i],i==2?3:6))return false;
        slots[i]={reinterpret_cast<void**>(image+entries[i]),reinterpret_cast<void*>(image+rva[i]),wrappers[i]};}
    std::uint32_t handler=0;if(!Read(image+0x165503,&handler,4)||handler!=image+0x6C5BC3)return false;
    kl2PhaseMessageOriginal=slots[0].original;kl2PhaseCameraOriginal=slots[1].original;kl2PhaseLoadingOriginal=slots[2].original;
    kl2PhaseCameraMessageOriginal=slots[3].original;
    if(!NativeVirtualSlots::Install(slots))return false;
    const auto* dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
    const auto* nt=reinterpret_cast<const IMAGE_NT_HEADERS32*>(image+dos->e_lfanew);
    KL2NativePhaseConfigure(reinterpret_cast<void*>(image),reinterpret_cast<void*>(image+nt->OptionalHeader.SizeOfImage));
    unsafeTick=GetTickCount();installed=true;return true;
}
}
