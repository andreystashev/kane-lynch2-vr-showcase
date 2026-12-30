#pragma once
#include "native_camera_math.hpp"
#include "hand_transfer.hpp"
#include <algorithm>
#include <cstdint>

namespace NativeWeaponKL2Optic {
using namespace NativeCameraMath;
struct Proximity {bool valid=false,enter=false,stay=false;float distance=0,angle=0;};
inline Proximity EvaluateDirections(Vec3 head,Vec3 physicalForward,Vec3 physicalUp,Vec3 controller,Vec3 worldHeadForward,Vec3 worldGunForward){
    Proximity p;if(!Finite(head)||!Finite(physicalForward)||!Finite(physicalUp)||!Finite(controller)||!Finite(worldHeadForward)||!Finite(worldGunForward))return p;
    const float h=Dot(worldHeadForward,worldHeadForward),u=Dot(physicalUp,physicalUp),g=Dot(worldGunForward,worldGunForward);
    if(!std::isfinite(h)||!std::isfinite(g)||h<.0001f||g<.0001f||std::fabs(Dot(physicalForward,physicalForward)-1)>.025f||
       std::fabs(u-1)>.025f||std::fabs(Dot(physicalForward,physicalUp))>.025f)return p;
    const auto delta=Subtract(controller,head);p.distance=std::sqrt(Dot(delta,delta));
    p.angle=std::acos(std::clamp(Dot(worldHeadForward,worldGunForward)/std::sqrt(h*g),-1.f,1.f))*57.2957795f;
    if(!std::isfinite(p.distance)||!std::isfinite(p.angle))return {};
    const float vertical=std::fabs(Dot(delta,physicalUp)),front=Dot(delta,physicalForward);
    p.valid=true;p.enter=p.distance<=.32f&&vertical<=.18f&&front>=-.08f&&p.angle<=25;
    p.stay=p.distance<=.45f&&vertical<=.25f&&front>=-.10f&&p.angle<=40;return p;
}
inline Proximity Evaluate(Vec3 head,Vec3 headForward,Vec3 headUp,Vec3 controller,Vec3 gunForward){
    if(std::fabs(Dot(gunForward,gunForward)-1)>.025f)return {};
    return EvaluateDirections(head,headForward,headUp,controller,headForward,gunForward);
}
struct Key {
    std::uintptr_t player=0,item=0,root=0,model=0,marker=0,markerGeometry=0;
    std::uint32_t scene=0,recenter=UINT32_MAX;
    unsigned physicalHand=2;
    bool Valid()const{return player&&item&&root&&model&&marker&&markerGeometry&&recenter!=UINT32_MAX&&physicalHand<2;}
};
inline bool Same(const Key& a,const Key& b){return a.player==b.player&&a.item==b.item&&a.root==b.root&&a.model==b.model&&
    a.marker==b.marker&&a.markerGeometry==b.markerGeometry&&a.scene==b.scene&&a.recenter==b.recenter&&a.physicalHand==b.physicalHand;}
struct Input {
    Key key;
    bool gameplay=false,fresh=false,sniper=false,reloadKnown=false,reloading=false,reloadPressed=false;
    std::uint32_t now=0;
    Proximity proximity;
};
struct Gesture {
    Key owner;
    bool requested=false,pending=false,blocked=false;
    std::uint32_t since=0;
    void Reset(){*this={};}
    bool Tick(const Input& in){
        if(!Same(owner,in.key)){Reset();owner=in.key;}
        const bool lowered=in.fresh&&in.proximity.valid&&!in.proximity.stay;
        if(lowered)blocked=false;
        if(in.reloading||in.reloadPressed)blocked=true;
        if(!in.key.Valid()||!in.gameplay||!in.fresh||!in.sniper||!in.reloadKnown||in.reloading||in.reloadPressed||!in.proximity.valid){
            requested=false;pending=false;return false;
        }
        const bool change=requested?!in.proximity.stay:(!blocked&&in.proximity.enter);
        if(!change){pending=false;return requested;}
        if(!pending){pending=true;since=in.now;return requested;}
        if(std::uint32_t(in.now-since)<(requested?180u:120u))return requested;
        pending=false;requested=!requested;return requested;
    }
};
// Recompute the exact ordinary rendered/Fire ray from the CURRENT solved
// wrist and an immutable authored socket. Never reuse the previous frame's
// muzzle/target merely because it supplied the same canonical socket.
inline bool Aim(const CameraPose& currentWrist,const CameraPose& canonicalGrip,const CameraPose& marker,
                unsigned physical,unsigned native,float units,bool barrel,Vec3& muzzle,Vec3& target){
    if(physical>1||native>1||!ValidatePose(currentWrist,.05f)||!ValidatePose(canonicalGrip,.05f))return false;
    const auto wrist=NativeHandTransfer::Wrist(currentWrist,physical,native);
    const auto item=NativeHandTransfer::Item(currentWrist,canonicalGrip,physical,native);
    CameraPose attachment;Vec3 m,t;
    if(!NativeWeaponKL2Math::Shot(wrist,wrist,item,marker,units,attachment,m,t,barrel))return false;
    muzzle=m;target=t;return true;
}
// Preserve the ordinary tracked optical centre. Only render-view orientation
// looks toward the actual frozen aim target; rifle roll does not bank horizon.
inline bool View(const CameraPose& physicalCentre,Vec3 target,CameraPose& output){
    if(!ValidatePose(physicalCentre,.05f)||!Finite(target))return false;
    auto forward=Subtract(target,physicalCentre.position);const float length=std::sqrt(Dot(forward,forward));
    if(!std::isfinite(length)||length<.01f)return false;forward=Scale(forward,1.f/length);
    auto right=Cross({0,1,0},forward);float side=std::sqrt(Dot(right,right));
    if(side<.0001f){right=Subtract(physicalCentre.basis.right,Scale(forward,Dot(physicalCentre.basis.right,forward)));side=std::sqrt(Dot(right,right));}
    if(!std::isfinite(side)||side<.0001f)return false;right=Scale(right,1.f/side);
    CameraPose next{{forward,Cross(forward,right),right},physicalCentre.position};
    if(!ValidatePose(next,.05f))return false;output=next;return true;
}
}
