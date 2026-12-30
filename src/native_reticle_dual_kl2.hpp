#pragma once
#include "vr_inventory_kl2.hpp"
#include <array>
#include <cstdint>
#include <cstring>

namespace NativeReticleDualKL2 {
// KL2 builds two four-quad strips for the face and again for its shadow.
// Store only data. Pointers to the strips are attached at emission time.
struct Strip {
    std::uint32_t count=0,format=0,texture=0;
    std::array<unsigned char,4*0x74> bytes{};
};
// Isolate the complete native crosshair update, including spread history.
// The four descriptors reference inline arrays in the owning display.
struct alignas(16) Display {
    unsigned char bytes[0x8b0]{};
    static constexpr unsigned header[4]={0x30,0x3c,0x3e8,0x3f4};
    static constexpr unsigned data[4]={0x48,0x218,0x400,0x5d0};
    void Reset(bool continuous){
        if(!continuous)std::memset(bytes+0x8a8,0,4);
        for(unsigned i=0;i<4;i++){
            const auto ptr=static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(bytes+data[i]));
            std::memset(bytes+header[i],0,4);
            std::memcpy(bytes+header[i]+8,&ptr,4);
        }
    }
    bool Extract(unsigned layer,Strip& out)const{
        out={};
        if(layer>=4)return false;
        std::uint32_t words[3],texture;
        std::memcpy(words,bytes+header[layer],sizeof words);
        std::memcpy(&texture,bytes+0x7a0+layer*4,4);
        if(!texture||!words[0]||words[0]>4||
           words[2]!=static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(bytes+data[layer])))return false;
        out.count=words[0];out.format=words[1];out.texture=texture;
        std::memcpy(out.bytes.data(),bytes+data[layer],words[0]*0x74);
        return true;
    }
};
inline bool WeaponQuery(std::uintptr_t site){
    switch(site){
    // The main reticle asks the common weapon getter. The spread
    // factor and its two stance branches query the right slot directly.
    case 0x46a13d:case 0xc644b:
    case 0x83e8e:case 0x83eba:case 0x83eda:case 0x83f21:
    case 0x840d5:case 0x84101:case 0x84125:case 0x8416c:return true;
    default:return false;
    }
}
struct Geometry {
    Strip strips[4]{};
    VrInventoryKL2::Item guns[2]{};
    std::uintptr_t display=0,player=0;
    std::uint32_t scene=0,tick=0,ownership=0;
    unsigned primary=2;
    bool Current(const VrInventoryKL2::View& inv,std::uintptr_t surface,std::uint32_t room,std::uint32_t now)const{
        return surface&&surface==display&&inv.player==player&&player&&scene==room&&now-tick<=150&&
            inv.held==3&&primary<2&&inv.primary==primary&&inv.ownershipTick==ownership&&
            guns[0]&&guns[1]&&guns[0]!=guns[1]&&inv.slots.hand[0]==guns[0]&&inv.slots.hand[1]==guns[1];
    }
};
// A queued sprite may be consumed after the active wrist has switched.
// Follow the firearm that supplied this shape, never the new primary slot.
inline unsigned TargetIndex(std::uintptr_t source, std::uintptr_t first, std::uintptr_t second,
                            bool dual, bool secondary) {
    if (!source) return secondary ? (dual ? 1u : 2u) : 0u;
    if (source == first) return 0;
    return dual && source == second ? 1u : 2u;
}
inline unsigned Layer(std::uint32_t site){
    switch(site){
        case 0x366428:return 0;
        case 0x36647d:return 1;
        case 0x366452:return 2;
        case 0x3664a7:return 3;
        default:return 4;
    }
}
inline bool ValidShape(unsigned count,float radius){
    return count&&count<=4&&std::isfinite(radius)&&std::fabs(radius)<=4096.f;
}
}
