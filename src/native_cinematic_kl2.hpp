#pragma once
#include <windows.h>
#include <atomic>
#include "native_virtual_slots.hpp"
#include "native_cinematic_kl2_math.hpp"
namespace NativeCinematicKL2 {
using Log=void(*)(const char*);
using UpdateMethod=std::uintptr_t(__thiscall*)(void*);
inline std::uintptr_t image=0;inline UpdateMethod original=nullptr;
inline std::atomic<bool> installed{false};inline std::atomic<std::uintptr_t> observed{0},source{0};
inline std::atomic<DWORD> tick{0};inline std::atomic<std::uint64_t> updates{0};
inline bool Read(std::uintptr_t at,void* out,std::size_t n){SIZE_T got=0;return at>=0x10000&&n<=64&&at<=UINT32_MAX-n&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(at),out,n,&got)&&got==n;}
inline std::uintptr_t __fastcall Update(void* self,void*){
    const auto result=original(self);const auto error=GetLastError();
    NativeCinematicKL2Math::Owner owner;const auto route=reinterpret_cast<std::uintptr_t>(self);
    if(NativeCinematicKL2Math::Capture(image,route,Read,owner)){observed=route;source=owner.camera;tick=GetTickCount();++updates;}
    else if(observed.load()==route){observed=0;source=0;tick=0;}
    SetLastError(error);return result;
}
inline bool Snapshot(NativeCinematicKL2Math::Owner& output){
    if(!installed)return false;const auto now=GetTickCount(),sample=tick.load();const auto route=observed.load();
    if(!sample||now-sample>250||!route)return false;NativeCinematicKL2Math::Owner owner;
    if(!NativeCinematicKL2Math::Capture(image,route,Read,owner)||source.load()!=owner.camera||observed.load()!=route||tick.load()!=sample)return false;
    output=owner;return true;
}
inline bool Active(){NativeCinematicKL2Math::Owner owner;return Snapshot(owner);}
inline bool Install(std::uintptr_t module,Log log){
    if(installed)return true;image=module;
    const unsigned char entry[]={0x81,0xEC,0x70,0x01,0x00,0x00},ownerLoad[]={0x8B,0x75,0x24},transform[]={0x8B,0x4D,0x24,0x8B,0x11,0x8B,0x92,0x8C,0x00,0x00,0x00};
    const auto match=[&](std::uintptr_t rva,const auto& bytes){unsigned char found[16]{};return Read(image+rva,found,sizeof(bytes))&&!std::memcmp(found,bytes,sizeof(bytes));};
    if(!match(0x390370,entry)||!match(0x390877,ownerLoad)||!match(0x3908A4,transform))return false;
    original=reinterpret_cast<UpdateMethod>(image+0x390370);
    const std::array<NativeVirtualSlots::Slot,1> slots{{{reinterpret_cast<void**>(image+0x7A9948),reinterpret_cast<void*>(original),reinterpret_cast<void*>(&Update)}}};
    if(!NativeVirtualSlots::Install(slots))return false;installed=true;
    if(log)log("Experimental VR cutscenes: typed camera observer installed; authored camera path retained, no script/actor state writes.");return true;
}
}
