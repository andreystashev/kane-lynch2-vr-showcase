#pragma once
#include "native_weapon_kl2_ownership.hpp"

// Local player virtual4B4 (18AF50) schedules65F270, which calls34C040
// AFTER its reload action returns and sets owner+979. Rejecting only the
// action Start is too late. The adapter gates this request before that caller
// state changes, only for a separately qualified manual mechanism.
namespace ReloadNativeRequestKL2 {
namespace W=NativeWeaponKL2Ownership;
namespace Layout=Kl2NativeStartLayout;
constexpr std::uint32_t RequestRva=0x18AF50,RequestSlot=0x4B4;
struct Source {std::uintptr_t player=0,item=0,model=0;std::uint32_t reference=0;};
template<class Matcher> bool Profile(Matcher match,const Layout::Layout& profile=Layout::Standard){
    const auto& p=profile.manualReload;
    const unsigned char request[]={0x51,0x53,0x55,0x56,0x57,0x8D,0x44,0x24,0x10,0x50,0x8B,0xF9};
    unsigned char schedule[]={0xe8,0,0,0,0};
    unsigned char postAction[]={0x57,0x8b,0xce,0xe8,0,0,0,0,0x8b,0xce,0xe8,0,0,0,0};
    constexpr unsigned char latch[]={0xc6,0x86,0x79,9,0,0,1};
    const std::uint32_t scheduleCall=p.schedule-(p.request+0x35);
    const std::uint32_t prepareCall=p.prepareRequest-(p.postAction+8);
    const std::uint32_t latchCall=p.latchRequest-(p.postAction+15);
    std::memcpy(schedule+1,&scheduleCall,4);
    std::memcpy(postAction+4,&prepareCall,4);
    std::memcpy(postAction+11,&latchCall,4);
    return match(p.request,request,sizeof(request))&&match(p.request+0x30,schedule,sizeof(schedule))&&
        match(p.postAction,postAction,sizeof(postAction))&&match(p.latchRequest+0x28,latch,sizeof(latch));
}
template<class Reader> bool Capture(std::uintptr_t image,std::uintptr_t expectedPlayer,std::uintptr_t requestItem,Reader read,Source& output,
                                    const Layout::Layout& profile=Layout::Standard){
    output={};std::uintptr_t player=0;std::uint32_t vt=0,request=0,itemVt=0,model=0,modelVt=0,reference=0,afterReference=0,afterModel=0;
    if(!W::CurrentPlayer(image,read,player,profile.player)||player!=expectedPlayer||!W::HeldBy(image,player,requestItem,1,read,profile)||
       !W::Read(player,vt,read)||vt!=image+profile.player.playerType||!W::Read(vt+RequestSlot,request,read)||request!=image+profile.manualReload.request||
       !W::Read(requestItem,itemVt,read)||(itemVt!=image+profile.weapon.baseType&&itemVt!=image+profile.weapon.friendlyType)||
       !W::Read(requestItem+0xC4,model,read)||!W::Read(model,modelVt,read)||(modelVt!=image+profile.weapon.baseTemplate&&modelVt!=image+profile.weapon.friendlyTemplate)||
       !W::Read(requestItem+0x54,reference,read)||!reference||!W::Read(requestItem+0x54,afterReference,read)||afterReference!=reference||
       !W::Read(requestItem+0xC4,afterModel,read)||afterModel!=model||!W::HeldBy(image,player,requestItem,1,read,profile))return false;
    output={player,requestItem,model,reference};return true;
}
}
