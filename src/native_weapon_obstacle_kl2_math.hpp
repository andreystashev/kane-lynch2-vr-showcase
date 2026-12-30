#pragma once
#include "native_weapon_kl2_math.hpp"
#include <array>
#include "native_head_clearance_kl2_math.hpp"
namespace NativeWeaponObstacleKL2Math {
using namespace NativeCameraMath;
struct Key {
    std::uintptr_t player=0,item=0,root=0,model=0,marker=0,markerGeometry=0,rig=0;
    std::uint32_t scene=0,reference=UINT32_MAX;unsigned hand=2;
};
inline bool Same(const Key& a,const Key& b){return a.player==b.player&&a.item==b.item&&a.root==b.root&&a.model==b.model&&
    a.marker==b.marker&&a.markerGeometry==b.markerGeometry&&a.rig==b.rig&&a.scene==b.scene&&a.reference==b.reference&&a.hand==b.hand;}
struct Request {Key key{};CameraPose wrist{},grip{},marker{},actorRoot{};float units=100;std::uint32_t tick=0;std::uint64_t pair=0;};
struct State {bool valid=false,occluded=false;Request request{};CameraPose safe{};NativeHeadClearanceKL2Math::State barrier{};};
inline bool Valid(const Request& r){return r.key.player&&r.key.item&&r.key.root&&r.key.model&&r.key.marker&&r.key.markerGeometry&&r.key.rig&&
    r.key.scene&&r.key.reference!=UINT32_MAX&&r.key.hand<2&&r.tick&&std::isfinite(r.units)&&r.units>=1&&r.units<=1000&&
    ValidatePose(r.actorRoot,.05f)&&ValidatePose(r.wrist,.05f)&&ValidatePose(r.grip,.05f)&&ValidatePose(r.marker,.05f);}
inline float Distance(Vec3 a,Vec3 b){return std::sqrt(Dot(Subtract(a,b),Subtract(a,b)));}
inline CameraPose Identity(){return {{{0,0,1},{0,1,0},{1,0,0}},{}};}
// Rebuild lift from the CURRENT barrel and world up. A local quaternion from
// an old controller orientation must never send the gun sideways over cover.
inline bool HighReady(const Request& r,float degrees,float retreat,CameraPose& output){
    const auto muzzle=NativeWeaponKL2Math::ToWorld(r.grip,r.marker);
    auto direction=NativeWeaponKL2Math::Transform(r.wrist.basis,Subtract(muzzle.position,r.grip.position));
    const float length=std::sqrt(Dot(direction,direction));if(length<.0001f*r.units)return false;direction=Scale(direction,1.f/length);
    // The model origin can be offset from the sights. Raise the firing
    // axis vertically even when the actor leans or the wrist is rolled.
    Vec3 ray;
    if(NativeWeaponKL2Math::BarrelDirection(r.wrist,NativeWeaponKL2Math::ToWorld(r.wrist,muzzle),r.units,ray)){
        if(!NativeArmMath::Unit(ray,direction))return false;
    }
    constexpr Vec3 up{0,1,0};
    auto axis=Cross(direction,up);const float n=std::sqrt(Dot(axis,axis));
    CameraPose pose=r.wrist;
    if(n>.001f){axis=Scale(axis,1.f/n);const float available=std::acos(std::clamp(Dot(direction,up),-1.f,1.f));
        const float angle=(std::min)(degrees*.01745329252f,available),sine=std::sin(angle*.5f);const Quat q{axis.x*sine,axis.y*sine,axis.z*sine,std::cos(angle*.5f)};
        pose.basis={Rotate(q,pose.basis.forward),Rotate(q,pose.basis.up),Rotate(q,pose.basis.right)};}
    pose.position=Subtract(pose.position,Scale(direction,retreat*r.units));if(!ValidatePose(pose,.05f))return false;output=pose;return true;
}
template<class Trace>bool Solve(State& state,const Request& r,Trace trace,CameraPose& output,bool& blocked){
    if(!Valid(r))return false;
    const auto muzzle=NativeWeaponKL2Math::ToWorld(r.grip,r.marker).position;const float length=Distance(r.grip.position,muzzle);
    if(length<.02f*r.units||length>2.5f*r.units)return false;
    const auto world=[](const CameraPose& p,Vec3 point){return Add(p.position,NativeWeaponKL2Math::Transform(p.basis,point));};
    auto next=state;
    if(!state.valid||!Same(state.request.key,r.key)||state.request.units!=r.units||r.tick-state.request.tick>250)next.barrier={};
    const auto physicalRear=world(r.wrist,r.grip.position);float witnessFade=0;bool behind=false;
    if(!NativeHeadClearanceKL2Math::Probe(next.barrier,physicalRear,r.units,trace,witnessFade,behind,false))return false;
    const auto probe=[&](const CameraPose& pose,float& clearance){
        const auto rear=world(pose,r.grip.position),tip=world(pose,muzzle);const auto direction=Scale(Subtract(tip,rear),1.f/length);
        Vec3 side=Cross(direction,r.actorRoot.basis.up);float n=std::sqrt(Dot(side,side));
        if(n<.001f){side=pose.basis.right;n=1;}side=Scale(side,.006f*r.units/n);
        float hits[3]{};unsigned sample=0;
        for(auto offset:{Vec3{},side,Scale(side,-1)}){auto& hit=hits[sample++];hit=1;
            if(!trace(Add(rear,offset),Add(Add(tip,offset),Scale(direction,.015f*r.units)),hit)||!std::isfinite(hit)||hit<0||hit>1)return false;}
        // One grazing edge cannot divert a clear centre barrel over cover.
        clearance=hits[0]>=.99999f&&(hits[1]>=.99999f||hits[2]>=.99999f)?1.f:(std::min)({hits[0],hits[1],hits[2]});
        if(behind&&Dot(Subtract(rear,next.barrier.point),next.barrier.outward)<.005f*r.units)clearance=0;
        return true;
    };
    float initial=1;if(!probe(r.wrist,initial))return false;
    CameraPose chosen=r.wrist;float chosenClearance=initial;
    // At shallow contact, keep the sights level and bring the hand
    // straight back by the measured overlap (up to 4 cm). Confirm all
    // three rays again before accepting the new barrel position.
    if(initial<.99999f&&!behind){
        const float retreat=(1.f-initial)*(length/r.units+.015f)+.003f;
        if(retreat<=.04f){
            CameraPose pose;float clearance=0;
            if(!HighReady(r,0,retreat,pose)||!probe(pose,clearance))return false;
            if(clearance>=.99999f){chosen=pose;chosenClearance=clearance;}
        }
    }
    if(chosenClearance<.99999f||behind){
        float best=initial,low=0,high=0;bool clear=false;
        // Refine the first clear interval instead of exposing 15-degree steps.
        for(float lift:{15.f,30.f,45.f,60.f,75.f,85.f}){CameraPose pose;float clearance=0;
            if(!HighReady(r,lift,0,pose)||!probe(pose,clearance))return false;
            if(clearance>best){best=clearance;chosen=pose;chosenClearance=clearance;}
            if(clearance>=.99999f){chosen=pose;chosenClearance=clearance;high=lift;clear=true;break;}low=lift;}
        if(clear)for(unsigned i=0;i<4;++i){const float middle=(low+high)*.5f;CameraPose pose;float clearance=0;
            if(!HighReady(r,middle,0,pose)||!probe(pose,clearance))return false;
            if(clearance>=.99999f){high=middle;chosen=pose;chosenClearance=clearance;}else low=middle;}
        if(!clear)for(float retreat:{.02f,.04f,.06f}){CameraPose pose;float clearance=0;
            if(!HighReady(r,85,retreat,pose)||!probe(pose,clearance))return false;
            if(clearance>best||behind){best=clearance;chosen=pose;chosenClearance=clearance;}
            if(clearance>=.99999f){chosen=pose;chosenClearance=clearance;break;}}
    }
    next.occluded=behind&&chosenClearance<.99999f; // diagnostics only: never hide an owned gun
    blocked=next.occluded||Distance(chosen.position,r.wrist.position)>.001f*r.units||Dot(chosen.basis.forward,r.wrist.basis.forward)<.9999f||Dot(chosen.basis.up,r.wrist.basis.up)<.9999f;
    if(!ValidatePose(chosen,.05f))return false;next.valid=true;next.request=r;next.safe=chosen;state=next;output=chosen;return true;
}
}
