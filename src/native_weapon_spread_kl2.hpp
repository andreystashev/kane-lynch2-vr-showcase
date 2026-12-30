#pragma once
#include <algorithm>
#include "native_weapon_kl2_ownership.hpp"
#include <cmath>
#include <cstring>

namespace NativeWeaponSpreadKL2 {
namespace Owner=NativeWeaponKL2Ownership;
namespace Layout=Kl2NativeStartLayout;

// Standard FF Fire passes a cone angle (degrees) as stack argument 9.
// The constructor stores it at +20. After setting the projectile target,
// the native projectile applies this angle to its own random rotation.
// Reject only the modifier if that path is absent in another edition.
template<class Read> bool Qualified(const Read& read,std::uint32_t base) {
    constexpr unsigned char store[]={0xd9,0x44,0x24,0x24,0x8a,0x4c,0x24,0x14,0xd9,0x58,0x20};
    constexpr unsigned char load[]={0xd9,0x47,0x20,0x51,0x8b,0xce,0xd9,0x1c,0x24};
    constexpr unsigned char angle[]={0xd9,0x44,0x24,0x70,0xd9,0xc0,0xdd,0x05};
    constexpr unsigned char rotation[]={0x8b,0x4e,0x24,0x8b,0x01,0x8b,0x80,0x84,0,0,0,
        0x8d,0x54,0x24,0x24,0x52,0xff,0xd0,0x5e,0x83,0xc4,0x68,0xc2,4,0};
    double radians=0;
    return Layout::Bytes(read,Layout::Standard.weaponIntegration.shotParameters+0x1a,store)&&
        Layout::Bytes(read,0x1a8ce3,load)&&Layout::DirectCall(read,0x1a8cec,0x29a8a0)&&
        Layout::Bytes(read,0x29a8c7,angle)&&Layout::Pointer(read,0x29a8cf,base,0x7699b0)&&
        read(0x7699b0,&radians,sizeof(radians))&&radians==.01745329238474369&&
        Layout::Bytes(read,0x29aa01,rotation);
}

// Called only inside the exact, thread-local FF Fire scope. Verify the
// constructor's target pointer and template against the rendered gun again.
template<class Read> bool OwnedCategory(std::uintptr_t image,std::uintptr_t player,std::uintptr_t weapon,
        unsigned side,const Owner::ShotSource& source,std::uint32_t target,std::uint32_t model,
        const Read& read,std::uint32_t& category) {
    std::uintptr_t local=0;Owner::ShotSource current;
    return target==weapon+0xc8&&model==source.model&&
        Owner::CurrentPlayer(image,read,local)&&player==local&&Owner::HeldBy(image,player,weapon,side,read)&&
        Owner::CaptureShotSource(image,weapon,read,current)&&current.root==source.root&&current.model==model&&
        current.marker==source.marker&&current.markerGeometry==source.markerGeometry&&
        Owner::Read(current.model+0xac,category,read);
}

// The standard inventory's short Zastava (29, W_SMG_Zastawam_85_01)
// reports rifle category 4. The AK74 (32) stays on the rifle curve.
inline bool Compact(unsigned category,unsigned selection){
    return category==2||(category==4&&selection==29);
}
// Keep native bloom and recovery, with diminishing growth on sustained
// bursts. A confirmed support grip gives a further 30% reduction.
inline bool Reduce(std::uint32_t& bits,std::uint32_t category,bool supported,float shoulder=0,unsigned selection=0) {
    // Exclude pumps (5), shotguns (6), launchers, props and unknown templates.
    if(category>4&&(category<15||category>17))return false;
    float degrees=0;
    static_assert(sizeof(degrees)==sizeof(bits));
    std::memcpy(&degrees,&bits,sizeof(bits));
    if(!std::isfinite(degrees)||degrees<=0.f||degrees>90.f)return false;
    // Compress large third-person bloom most strongly on SMGs. A real
    // support grip and steady stock contact are separate conditions.
    const bool smg=Compact(category,selection);
    const float stock=supported&&category>=2&&std::isfinite(shoulder)?std::clamp(shoulder,0.f,1.f):0.f;
    const float scale=(smg?.25f:.54f)*(supported?.70f:1.f)*(1.f-.28f*stock);
    const float reduced=degrees*scale/(1.f+degrees/(smg?5.f:7.f));
    if(!(reduced>0.f&&reduced<degrees))return false;
    std::memcpy(&bits,&reduced,sizeof(bits));return true;
}
}
