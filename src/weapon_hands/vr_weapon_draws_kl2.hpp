#pragma once
#include "native_dual_kl2_ownership.hpp"
#include "vr_inventory_kl2.hpp"
#include <array>
#include <mutex>

// Render observations are hints. Only the simulation can take ownership.
// Never cache a pointer as permission to draw or pick up another generation.
namespace VrWeaponDrawsKL2 {
using VrInventoryKL2::Item;
namespace D = NativeDualKL2Ownership;
namespace W = NativeWeaponKL2Ownership;
struct Seen {
    Item gun{};
    std::uintptr_t player=0,root=0;
    std::uint32_t scene=0,tick=0;
    bool Fresh(std::uintptr_t actor,std::uint32_t epoch,std::uint32_t now) const {
        return gun && player==actor && epoch && scene==epoch && now-tick<=450;
    }
};
using List=std::array<Seen,32>;
inline std::mutex lock;
inline List loose{};
inline Seen hands[2]{};
inline unsigned cursor=0;
inline List Targets(){
    std::lock_guard<std::mutex> guard(lock);
    return loose;
}
inline void MarkHand(unsigned h,Seen draw){
    std::lock_guard<std::mutex> guard(lock);
    hands[h]=draw;
}
inline unsigned Drawn(std::uintptr_t player,std::uint32_t scene,std::uint32_t now,const Item (&pair)[2]){
    std::lock_guard<std::mutex> guard(lock);
    unsigned mask=0;
    for(unsigned h=0;h<2;++h)
        if(hands[h].Fresh(player,scene,now)&&hands[h].gun==pair[h])mask|=1u<<h;
    return mask;
}
template<class Reader,class Eye>
bool Observe(std::uintptr_t image,std::uintptr_t player,std::uint32_t scene,std::uint32_t tick,
             std::uintptr_t root,std::uint32_t owner,Reader read,Eye eye){
    if(!player||!scene||!owner)return false;
    std::uint32_t item[2]{},state=0,actor=0,flags=0,ref=0;
    if(!W::Read(owner,item,read)||item[1]!=root||
       (item[0]!=image+W::kFFWeaponVtableRva&&item[0]!=image+W::kBaseWeaponVtableRva)||
       !W::Read(owner+0x50,state,read)||state!=1||!W::Read(owner+0x5c,actor,read)||actor||
       !W::Read(root+0x3c,flags,read)||(flags&0x400)||!W::Firearm(image,owner,read)||
       !D::Reference(image,owner,root,read,ref)||!eye())return false;
    const Seen draw{{owner,ref},player,root,scene,tick};
    std::lock_guard<std::mutex> guard(lock);
    for(auto& old:loose)if(old.gun.address==owner){old=draw;return true;}
    loose[cursor++%loose.size()]=draw;
    return true;
}

// Walk a small rotating sample of the actual geometry hierarchies. Reuse
// the head pass's links. Static scenery is probed at most once per cooldown
// unless its cache bucket was reused. No world pool scan or game mutation.
struct Survey {
    struct Probe {std::uintptr_t geometry=0;std::uint32_t tick=0;};
    std::array<Probe,4096> probes{};
    std::uint64_t generation=0;
    std::uint32_t tick=0,scene=0;
    unsigned remaining=0,positions=0;
    NativeCameraMath::CameraPose camera{};
    float units=0;
    template<class Reader,class Eye>
    void Visit(std::uintptr_t image,std::uintptr_t player,std::uintptr_t geometry,
               const NativeGeometryKL2::Prefix& prefix,Reader read,Eye eye,std::uintptr_t pose){
        if(!remaining||!geometry)return;
        auto& probe=probes[((geometry>>4)^(geometry>>16))&4095];
        if(probe.geometry==geometry&&tick-probe.tick<135)return;
        if(positions&&pose&&units>0){
            --positions;
            NativeCameraMath::Vec3 p;
            if(W::Read(pose+offsetof(NativeCameraMath::CameraPose,position),p,read)){
                const auto d=NativeCameraMath::Subtract(p,camera.position);
                if(NativeCameraMath::Dot(d,d)>16.f*units*units){
                    probe={geometry,tick};
                    return;
                }
            }
        }
        probe={geometry,tick};
        --remaining;
        for(unsigned depth=0;geometry&&depth<8;++depth){
            std::uint32_t parent=0,owner=0;
            if(const auto* link=prefix.At(depth,geometry,generation)){
                owner=link->owner;parent=link->parent;
            }else{
                std::uint32_t links[5]{};
                if(!W::Read(geometry+0x50,links,read))break;
                parent=links[0];owner=links[4];
            }
            if(owner&&Observe(image,player,scene,tick,geometry,owner,read,eye))break;
            if(geometry==parent)break;
            geometry=parent;
        }
    }
};
}
