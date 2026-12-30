#pragma once
#include "native_weapon_kl2_ownership.hpp"

// Original reload End340300 clears owner+979 at340366. Suppressing that End
// also suppresses this input-latch cleanup. The adapter may carry this exact
// cleanup only after a matched owned suppressed Start/End, then wait for a
// fresh physical trigger release. Never manufacture a shot or alter ammo.
namespace ReloadNativeCleanupKL2 {
namespace W=NativeWeaponKL2Ownership;
namespace Layout=Kl2NativeStartLayout;
constexpr std::uint32_t ClearOffset=0x979,ClearRva=0x340366,LifetimeMs=30000;
struct Ticket {
    std::uintptr_t player=0,item=0,model=0;
    std::uint32_t reference=0,scene=0,endedTick=0;bool active=false;
};
struct Candidate {std::uintptr_t address=0;std::uint8_t expected=1;};
template<class Matcher> bool Profile(Matcher match,const Layout::Layout& profile=Layout::Standard){
    const auto& p=profile.manualReload;
    const unsigned char owner[]={0x8B,0x6E,8,0x0F,0xBE,0x85,0x1E,9,0,0,0x53,0x50};
    const unsigned char clear[]={0x88,0x9D,0x79,9,0,0};
    const unsigned char gate[]={0x80,0xBE,0x79,9,0,0,0,0x75,0x18};
    return match(profile.reload.end+0x3a,owner,sizeof(owner))&&match(profile.reload.end+0x66,clear,sizeof(clear))&&
        match(p.clearGate,gate,sizeof(gate));
}
template<class Reader> bool Capture(std::uintptr_t image,const Ticket& ticket,
    std::uint32_t scene,std::uint32_t now,bool triggerReleased,Reader read,Candidate& output,
    const Layout::Layout& profile=Layout::Standard){
    output={};
    if(!ticket.active||!triggerReleased||!ticket.player||!ticket.item||!ticket.model||!ticket.reference||!ticket.scene||ticket.scene!=scene||now-ticket.endedTick>LifetimeMs)return false;
    std::uintptr_t player=0;std::uint32_t ref=0,model=0,vt=0,modelVt=0,state=0,manager=0,action=0,bits=0,afterRef=0,afterModel=0;
    std::uint8_t latch=0,disabled=1,firing=1;
    if(!W::CurrentPlayer(image,read,player,profile.player)||player!=ticket.player||!W::HeldBy(image,player,ticket.item,1,read,profile)||
       !W::Read(ticket.item+0x54,ref,read)||ref!=ticket.reference||!W::Read(ticket.item+0xC4,model,read)||model!=ticket.model||
       !W::Read(ticket.item,vt,read)||(vt!=image+profile.weapon.baseType&&vt!=image+profile.weapon.friendlyType)||
       !W::Read(model,modelVt,read)||(modelVt!=image+profile.weapon.baseTemplate&&modelVt!=image+profile.weapon.friendlyTemplate)||
       !W::Read(ticket.item+0x50,state,read)||state!=1||!W::Read(ticket.item+0xED,disabled,read)||disabled||
       !W::Read(ticket.item+0xEF,firing,read)||firing||!W::Read(player+0x818,bits,read)||(bits&4)||
       !W::Read(player+0x19C,manager,read)||!manager||!W::Read(manager+4,action,read)||action||
       !W::Read(player+ClearOffset,latch,read)||latch!=1||!W::Read(ticket.item+0x54,afterRef,read)||afterRef!=ref||
       !W::Read(ticket.item+0xC4,afterModel,read)||afterModel!=model||!W::HeldBy(image,player,ticket.item,1,read,profile))return false;
    output={player+ClearOffset,1};return true;
}
}
