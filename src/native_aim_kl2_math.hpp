#pragma once
#include "aim_ray_math.hpp"
#include <array>
#include <cstring>
namespace NativeAimKL2Math {
using namespace NativeCameraMath;
constexpr std::uint32_t MaximumAgeMs=50,MinimumQueryIntervalMs=16;
constexpr std::uint32_t RenderAgeMs=90;
constexpr float RayMetres=100.f;
struct Pose {
    std::uintptr_t player=0,weapon=0;
    std::uint32_t scene=0,recenterAck=UINT32_MAX,tick=0;
    std::uint64_t pairId=0;
    unsigned side=2;
    float units=0;
    Vec3 muzzle{},direction{};
};
struct Query {
    Vec3 start{},delta{},resultVector{};
    float fraction=1;
    std::array<unsigned char,0x14> unknown28{};
    std::uint32_t reference=0;
    std::array<unsigned char,0x24> unknown40{};
    std::uint8_t flags=1;
    std::array<unsigned char,3> unknown65{};
    std::uint32_t reference68=0,resultFlags=0;
};
static_assert(sizeof(Query)==0x70&&offsetof(Query,fraction)==0x24&&offsetof(Query,reference)==0x3C&&offsetof(Query,flags)==0x64,"native ROOM plain ray ABI");
inline bool Valid(const Pose& p,std::uint32_t now,std::uint32_t maxAge=MaximumAgeMs){Vec3 unit;
    return p.player&&p.weapon&&p.scene&&p.recenterAck!=UINT32_MAX&&p.side<2&&p.tick&&now-p.tick<=maxAge&&
        std::isfinite(p.units)&&p.units>=1&&p.units<=1000&&Finite(p.muzzle)&&AimRayMath::Unit(p.direction,unit);
}
inline bool Prepare(const Pose& p,std::uint32_t now,Query& query){
    Vec3 unit;if(!Valid(p,now)||!AimRayMath::Unit(p.direction,unit))return false;
    query={};query.start=p.muzzle;query.delta=Scale(unit,RayMetres*p.units);return Finite(query.delta);
}
inline bool Hit(const Query& before,const Query& after,std::uintptr_t result,Vec3& output){
    if(!(result&0xFF)||std::memcmp(&before.start,&after.start,sizeof(Vec3))||std::memcmp(&before.delta,&after.delta,sizeof(Vec3))||
       !Finite(after.start)||!Finite(after.delta)||!std::isfinite(after.fraction)||after.fraction<0||after.fraction>1)return false;
    const auto point=Add(after.start,Scale(after.delta,after.fraction));if(!Finite(point))return false;output=point;return true;
}
inline bool SameSource(const Pose& a,const Pose& b){return a.player==b.player&&a.weapon==b.weapon&&a.scene==b.scene&&
    a.recenterAck==b.recenterAck&&a.side==b.side&&a.units==b.units;}
inline bool Match(const Pose& queried,std::uint32_t queryTick,Vec3 point,const Pose& current,std::uint32_t now){
    // The simulation queries a pose produced by the previous render. Its age
    // matters when sampled by the query. The resulting contact and the current
    // weapon pose have their own independent freshness checks at display time.
    if(!Valid(queried,queryTick)||!Valid(current,now)||!queryTick||now-queryTick>MaximumAgeMs||!SameSource(queried,current))return false;
    const auto shift=Subtract(queried.muzzle,current.muzzle);float distance=0;
    return Dot(shift,shift)<=.0001f*current.units*current.units&&
        AimRayMath::OnRay(current.muzzle,current.direction,point,current.units,distance);
}
// Keep the actual queried world position between stereo pairs. A new muzzle
// may connect to it only if the old and current rays still agree visually.
inline bool RenderContact(const Pose& queried,std::uint32_t queryTick,Vec3 point,const Pose& current,
                          std::uint32_t now,Vec3& direction){
    float distance=0;
    if(!queryTick||now-queryTick>RenderAgeMs||!SameSource(queried,current)||
       !Valid(queried,queryTick)||!Valid(current,now,RenderAgeMs)||
       !AimRayMath::OnRay(queried.muzzle,queried.direction,point,current.units,distance))return false;
    const auto shift=Subtract(queried.muzzle,current.muzzle);
    if(Dot(shift,shift)>.12f*.12f*current.units*current.units)return false;
    Vec3 aim,previous;
    if(!AimRayMath::Unit(current.direction,aim)||!AimRayMath::Unit(queried.direction,previous))return false;
    const auto delta=Subtract(point,current.muzzle);
    const float length=std::sqrt(Dot(delta,delta));
    if(length<=.001f*current.units||length>100.001f*current.units)return false;
    const auto toPoint=Scale(delta,1.f/length);
    constexpr float cosineOneDegree=.9998477f;
    if(Dot(aim,previous)<cosineOneDegree||Dot(aim,toPoint)<cosineOneDegree)return false;
    direction=toPoint;return true;
}
inline bool ReticlePoint(const Pose& current,std::uint32_t now,const Pose& queried,std::uint32_t queryTick,
                         Vec3 contact,Vec3& output,bool& hasContact){
    Vec3 axis;
    if(!Valid(current,now,RenderAgeMs)||!AimRayMath::Unit(current.direction,axis))return false;
    Vec3 toContact;
    hasContact=RenderContact(queried,queryTick,contact,current,now,toContact);
    if(hasContact){output=contact;return true;}
    // Keep the native crosshair on the current direction when a surface
    // sample has not arrived. A recent distance keeps the depth continuous.
    float distance=RayMetres*current.units,previous=0;
    if(queryTick&&now-queryTick<=RenderAgeMs&&SameSource(queried,current)&&
       AimRayMath::OnRay(queried.muzzle,queried.direction,contact,current.units,previous))
        distance=std::clamp(previous,.06f*current.units,distance);
    output=Add(current.muzzle,Scale(axis,distance));return Finite(output);
}
inline bool NearbyPair(std::uint64_t sample,std::uint64_t current){
    return sample&&sample<=current&&current-sample<=2;
}
// Diagnostic slots are native inventory sides; weaponHand is the physical
// controller after a visual transfer. Never use one as the other's index.
inline unsigned RayHand(unsigned side,unsigned primary,bool physicalInventory){
    if(side>1||primary>1)return 2;
    return side==1?primary:physicalInventory?1u-primary:0u;
}
inline unsigned SelectSide(const Pose (&p)[2],const bool (&owned)[2],std::uintptr_t player,
                           std::uint64_t pair,std::uint32_t ack,std::uint32_t now,
                           unsigned physicalHand,bool dual,bool leftOnly,std::uint32_t maxAge=MaximumAgeMs,
                           unsigned primary=1){
    if(!player||!pair||ack==UINT32_MAX||physicalHand>1||primary>1||(dual&&leftOnly))return 2;
    bool good[2]{};
    for(unsigned side=0;side<2;++side)good[side]=owned[side]&&Valid(p[side],now,maxAge)&&p[side].side==side&&
        p[side].player==player&&p[side].pairId==pair&&p[side].recenterAck==ack;
    if(good[0]&&good[1]&&p[0].weapon==p[1].weapon)return 2;
    if(dual)return good[0]&&good[1]?(physicalHand==primary?1u:0u):2u;
    if(leftOnly)return good[0]&&!good[1]&&physicalHand==0?0:2;
    return good[0]!=good[1]?(good[1]?1:0):2;
}
}
