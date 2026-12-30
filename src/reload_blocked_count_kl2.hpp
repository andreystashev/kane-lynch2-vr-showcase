#pragma once
#include "kl2_native_start_layout.hpp"
#include <cstddef>
#include <cstdint>

// Native Update88AD0 decrements count AFTER calling Fire, regardless of Fire's
// return. A blocked manual chamber therefore needs one matching count-write
// guard. This token authorizes no shot and never reads or writes trigger E4.
namespace ReloadBlockedCountKL2 {
namespace Layout=Kl2NativeStartLayout;
constexpr std::uint32_t FireReturnRva=Layout::Standard.reload.fireCall+0xc,CountReturnRva=Layout::Standard.reload.fireCall+0x2d;
constexpr std::uint32_t CountSetterRva=Layout::Standard.reload.setCount,FFCountSetterRva=Layout::Standard.reload.setFriendlyCount;
constexpr std::uint32_t MaximumAgeMs=150;
template<class Match>bool Profile(Match match,const Layout::Reload& p=Layout::Standard.reload){
    const unsigned char fire[]={0x8B,0x16,0x8B,0x82,0x40,3,0,0,0x8B,0xCE,0xFF,0xD0};
    const unsigned char after[]={0x80,0xBE,0x34,1,0,0,0,0x74,0x2E,0x8B,0x3E,0x8B,0x97,0xFC,2,0,0,0x8B,0xCE,0xFF,0xD2,0x48,0x50,0x8B,0x87,0,3,0,0,0x8B,0xCE,0xFF,0xD0};
    const unsigned char primitive[]={0x8B,0x44,0x24,4,0x35,0xEB,0xBE,0xEB,0xBE,0x89,0x81,0xDC,0,0,0,0xC2,4,0};
    // Both FF branches tail-jump to the primitive, preserving CountReturnRva.
    unsigned char wrapper[]={0x8B,0x44,0x24,4,0x85,0xC0,0x7D,0x0D,0xC7,0x44,0x24,4,0,0,0,0,0xE9,0,0,0,0,0x89,0x44,0x24,4,0xE9,0,0,0,0};
    const std::uint32_t cappedJump=p.setCount-(p.setFriendlyCount+21);
    const std::uint32_t normalJump=p.setCount-(p.setFriendlyCount+30);
    std::memcpy(wrapper+17,&cappedJump,sizeof(cappedJump));
    std::memcpy(wrapper+26,&normalJump,sizeof(normalJump));
    return match(p.fireCall,fire,sizeof(fire))&&match(p.fireCall+sizeof(fire),after,sizeof(after))&&
        match(p.setCount,primitive,sizeof(primitive))&&match(p.setFriendlyCount,wrapper,sizeof(wrapper));
}
struct State {
    // Keep this token thread-local. The next Fire decision must clear it
    // before allowing a shot: Update can skip count write when item+134==0.
    std::uintptr_t image=0,player=0,item=0;std::uint32_t scene=0,reference=0,tick=0;int count=0;bool armed=false;
    bool Arm(std::uintptr_t module,std::uintptr_t actor,std::uintptr_t weapon,std::uint32_t epoch,std::uint32_t ref,int rounds,std::uint32_t now,std::uintptr_t caller,
             std::uint32_t fireReturn=FireReturnRva){
        *this={};if(!module||!actor||!weapon||!epoch||!ref||rounds<=0||rounds>10000||caller!=module+fireReturn)return false;
        image=module;player=actor;item=weapon;scene=epoch;reference=ref;count=rounds;tick=now;armed=true;return true;
    }
    bool Suppress(std::uintptr_t module,std::uintptr_t actor,std::uintptr_t weapon,std::uint32_t epoch,std::uint32_t ref,int current,int requested,std::uint32_t now,std::uintptr_t caller,
                  std::uint32_t countReturn=CountReturnRva){
        const bool matches=armed&&image==module&&player==actor&&item==weapon&&scene==epoch&&reference==ref&&
            now-tick<=MaximumAgeMs&&current==count&&requested==count-1&&caller==module+countReturn;
        // One native write attempt consumes the token, even when it belongs
        // to a different command. A later legitimate shot must never inherit it.
        *this={};return matches;
    }
};
}
