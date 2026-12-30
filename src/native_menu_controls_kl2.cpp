#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "MinHook.h"
#include "native_menu_controls_kl2.hpp"
#include "native_menu_kl2.hpp"
#include "native_virtual_slots.hpp"
#include "vr_bridge.hpp"
#include "profile.hpp"
#include <atomic>
#include <cstring>

namespace NativeMenuControlsKL2 {
namespace {
using Update=void(__thiscall*)(void*);
using Queue=int(__cdecl*)(unsigned,unsigned,void*);
Update original=nullptr;
std::uintptr_t image=0;
std::atomic<bool> installed{false};
std::atomic<DWORD> readyTick{0};
std::atomic<std::uint64_t> calls{0},readyFrames{0},queued{0},full{0},rejected{0};
std::atomic<std::uintptr_t> lastInput{0},lastReceiver{0};
bool Read(std::uintptr_t at,void* output,std::size_t bytes) {
    SIZE_T got=0;return at>=0x10000&&bytes<=64&&at<=UINT32_MAX-bytes&&
        ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(at),output,bytes,&got)&&got==bytes;
}
bool Match(std::uintptr_t rva,const unsigned char* expected,std::size_t bytes) {
    unsigned char actual[64]{};return bytes<=sizeof(actual)&&Read(image+rva,actual,bytes)&&!std::memcmp(actual,expected,bytes);
}
void __fastcall UpdateHook(void* self,void*) {
    original(self);++calls;
    const auto input=reinterpret_cast<std::uintptr_t>(self);
    std::uint32_t vt=0,receiver=0,count=0;DWORD focused=0;
    GetWindowThreadProcessId(GetForegroundWindow(),&focused);
    const auto menu=NativeMenuKL2::Observe(image,Read);
    // This is the game's own UI update thread and exact activated Wintel
    // receiver, not an arbitrary window or a worker-thread virtual call.
    const bool ready=VRBridge::Ready()&&focused==GetCurrentProcessId()&&menu.valid&&menu.open&&
        Read(input,&vt,4)&&vt==image+0x7B7D50&&Read(input+0x1CC,&receiver,4)&&receiver&&
        Read(receiver,&vt,4)&&vt>=image+0x710000&&vt<image+0x8D7000&&
        Read(receiver+0x1DC,&count,4)&&count<=5;
    VRBridge::SetNativeMenuReady(ready);
    if(!ready){readyTick=0;++rejected;return;}
    readyTick=GetTickCount();++readyFrames;lastInput=input;lastReceiver=receiver;
    if(count==5){++full;return;}
    const unsigned command=VRBridge::ConsumeMenuCommand();if(!command)return;
    std::uint32_t current=0;
    if(!Read(input+0x1CC,&current,4)||current!=receiver){++rejected;return;}
    // Native cdecl Queue(message,param,target), used by ZMenuInputWintel.
    // It appends one packed word to the receiver's five-message input queue.
    if(reinterpret_cast<Queue>(image+0x25CA50)(command,0x200,reinterpret_cast<void*>(receiver)))++queued;
    else ++full;
}
}
bool Install(void(*log)(const char*)) {
    if(installed)return true;
    wchar_t path[MAX_PATH]{};char hash[65]{};
    GameEdition edition=GameEdition::Unsupported;
    if(!GetModuleFileNameW(nullptr,path,MAX_PATH)||!HashSupportedGameFile(path,hash,&edition))return false;
    image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const unsigned char update[]={0x83,0xEC,0x28,0x56,0x8B,0xF1,0x8B,0x86,0xD0,1,0,0};
    const unsigned char queue[]={0x8B,0x44,0x24,0x0C,0x8B,0x88,0xDC,1,0,0,0x83,0xF9,5,0x7C,3};
    const unsigned char caller[]={0x52,0x68,0,2,0,0,0x68,0x88,0,0,0,0xE8,0x9F,0xF7,0x0F,0,0x83,0xC4,0x0C};
    std::uint32_t virtualUpdate=0;
    if(!Match(0x15D190,update,sizeof(update))||!Match(0x25CA50,queue,sizeof(queue))||
       !Match(0x15D2A1,caller,sizeof(caller))||!Read(image+0x7B7D50+8,&virtualUpdate,4)||virtualUpdate!=image+0x15D190)return false;
    void* target=reinterpret_cast<void*>(image+0x15D190);
    if(edition==GameEdition::Steam){
        original=reinterpret_cast<Update>(target);
        const std::array<NativeVirtualSlots::Slot,1> slots{{{
            reinterpret_cast<void**>(image+0x7B7D50+8),target,reinterpret_cast<void*>(&UpdateHook)}}};
        if(!NativeVirtualSlots::Install(slots))return false;
        installed=true;if(log)log("Native KL2 Steam menu: virtual UI update dispatch; original method instructions preserved.");return true;
    }
    if(MH_CreateHook(target,reinterpret_cast<void*>(&UpdateHook),reinterpret_cast<void**>(&original))!=MH_OK)return false;
    if(MH_QueueEnableHook(target)!=MH_OK||MH_ApplyQueued()!=MH_OK){MH_RemoveHook(target);return false;}
    installed=true;if(log)log("Native KL2 menu: exact UI-thread receiver queue enabled for controller navigation.");return true;
}
Stats Snapshot() {
    Stats s;s.installed=installed;s.ready=readyTick&&GetTickCount()-readyTick.load()<=250;
    s.calls=calls;s.readyFrames=readyFrames;s.queued=queued;s.full=full;s.rejected=rejected;
    s.input=lastInput;s.receiver=lastReceiver;return s;
}
}
