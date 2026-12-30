#pragma once
#include "native_weapon_kl2_ownership.hpp"

// The original game uses +E4 as its prepared/chamber gate (slot2F0) AND
// checks it inside the firing update. It is not the physical controller
// trigger. Never mirror our journal into this byte during ammo Apply: an
// outstanding native burst can fire immediately. Complete only the original
// prepare method when the exact owned gun has no outstanding firing work.
namespace ReloadNativeReadyKL2 {
namespace W=NativeWeaponKL2Ownership;
namespace Layout=Kl2NativeStartLayout;
constexpr std::uint32_t GetterRva=0x41C1A0,BaseCompleteRva=0x259AD0,FFCompleteRva=0x49E040;
struct Candidate {std::uintptr_t item=0,complete=0;std::uint32_t reference=0;int count=0;};
template<class Matcher> bool Profile(Matcher match,const Layout::Layout& profile=Layout::Standard){
    const auto& p=profile.manualReload;
    const unsigned char getter[]={0x8A,0x81,0xE4,0,0,0,0xC3};
    const unsigned char base[]={0x56,0x8B,0xF1,0x8B,0x06,0x8B,0x90,0xFC,2,0,0,0xFF,0xD2,0x85,0xC0,
        0x74,0x19,0x80,0x7C,0x24,8,0,0x74,0x12,0x8B,0x06,0x8B,0x90,0xF4,2,0,0,0x6A,1,0x8B,0xCE,0xFF,0xD2,0x5E,0xC2,4,0,
        0x8B,0x06,0x8B,0x90,0xF4,2,0,0,0x6A,0,0x8B,0xCE,0xFF,0xD2,0x5E,0xC2,4,0};
    unsigned char ff[]={0x8B,0x44,0x24,4,0x56,0x50,0x8B,0xF1,0xE8,0x83,0xBA,0xDB,0xFF,
        0x8B,0xB6,0x64,1,0,0,0x85,0xF6,0x74,0x1C,0x56,0xE8,0x83,0xED,2,0,0x83,0xC4,4,0x85,0xC0,
        0x74,0x0F,0x8B,0x48,4,0x68,0,8,0,0,0x6A,0,0xE8,0x1D,0x22,0xBA,0xFF,0x5E,0xC2,4,0};
    const unsigned char setter[]={0x8A,0x44,0x24,4,0x88,0x81,0xE4,0,0,0,0xC2,4,0};
    const unsigned char count[]={0x8B,0x81,0xDC,0,0,0,0x35,0xEB,0xBE,0xEB,0xBE,0xC3};
    const auto relative=[&](unsigned offset,std::uint32_t target){
        const std::uint32_t displacement=target-(p.completeFriendly+offset+4);
        std::memcpy(ff+offset,&displacement,sizeof(displacement));
    };
    relative(9,p.complete);relative(25,p.resolveFriendly);relative(47,p.notifyFriendly);
    return match(p.readyGetter,getter,sizeof(getter))&&match(p.complete,base,sizeof(base))&&
        match(p.completeFriendly,ff,sizeof(ff))&&match(p.readySetter,setter,sizeof(setter))&&
        match(profile.reload.getCount,count,sizeof(count));
}
template<class Reader> bool Capture(std::uintptr_t image,std::uintptr_t player,std::uintptr_t item,
                                  std::uint32_t reference,bool journalReady,Reader read,Candidate& out,
                                  const Layout::Layout& profile=Layout::Standard){
    out={};if(!journalReady||!reference)return false;
    std::uintptr_t current=0;std::uint32_t vt=0,getter=0,complete=0,setter=0,countGetter=0,ref=0,afterRef=0,state=0,raw=0,pending=0;
    std::uint8_t prepared=0,disabled=0,firing=0;
    if(!W::CurrentPlayer(image,read,current,profile.player)||current!=player||!W::HeldBy(image,player,item,1,read,profile)||
       !W::Read(item+0x54,ref,read)||ref!=reference||!W::Read(item,vt,read)||
       (vt!=image+profile.weapon.baseType&&vt!=image+profile.weapon.friendlyType)||
       !W::Read(vt+0x2F0,getter,read)||getter!=image+profile.manualReload.readyGetter||
       !W::Read(vt+0x2F8,complete,read)||complete!=image+(vt==image+profile.weapon.baseType?profile.manualReload.complete:profile.manualReload.completeFriendly)||
       !W::Read(vt+0x2F4,setter,read)||setter!=image+profile.manualReload.readySetter||!W::Read(vt+0x2FC,countGetter,read)||countGetter!=image+profile.reload.getCount||
       !W::Read(item+0x50,state,read)||state!=1||!W::Read(item+0xDC,raw,read)||
       !W::Read(item+0xE4,prepared,read)||prepared||!W::Read(item+0xE8,pending,read)||pending||
       !W::Read(item+0xED,disabled,read)||disabled||!W::Read(item+0xEF,firing,read)||firing||
       !W::Read(item+0x54,afterRef,read)||afterRef!=ref||!W::HeldBy(image,player,item,1,read,profile))return false;
    const auto count=int(raw^0xBEEBBEEBu);if(count<=0||count>10000)return false;
    out={item,complete,ref,count};return true;
}
}
