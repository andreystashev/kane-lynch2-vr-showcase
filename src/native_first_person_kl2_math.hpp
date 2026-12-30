#pragma once
#include "native_camera_kl2_math.hpp"

// A VR head is independent of the third-person boom's auto-orbit and of the
// animated camera orientation. Keep the CURRENT verified anatomical eye,
// including crouch/lean XYZ, with a fixed yaw reference. A standing root axis
// is only the fallback before that eye is available: retaining it afterwards
// leaves the camera behind the animated head. Add HMD tracking once later.
namespace NativeFirstPersonKL2Math {
using namespace NativeCameraMath;
struct State {
    bool valid=false,calibrated=false,crouched=false;
    std::uintptr_t player=0,source=0;
    std::int32_t origin=0;
    std::uint32_t tick=0;
    Basis basis{};
    float units=100.f,standingHeight=170.f,height=170.f,targetHeight=170.f;
};
inline bool Base(State& state,std::uintptr_t player,std::uintptr_t source,std::int32_t origin,
                 std::uint32_t tick,const CameraPose& root,const CameraPose& nativeCamera,
                 const Vec3* head,float units,float fallbackHeight,CameraPose& output,bool lockHeading=true) {
    if(!player||!source||!ValidatePose(root)||!ValidatePose(nativeCamera)||
       !std::isfinite(units)||units<1.f||units>1000.f||
       !std::isfinite(fallbackHeight)||fallbackHeight<.5f*units||fallbackHeight>2.5f*units)return false;
    const bool reset=!state.valid||state.player!=player||state.source!=source||state.origin!=origin||state.units!=units;
    State next=reset?State{}:state;
    if(reset) {
        CameraPose yaw;
        if(!NativeCameraKL2Math::YawOnlyBase(nativeCamera,yaw))return false;
        next.valid=true;next.player=player;next.source=source;next.origin=origin;
        next.basis=yaw.basis;next.units=units;
        next.standingHeight=next.height=next.targetHeight=fallbackHeight;
    }
    if(!lockHeading) {
        CameraPose yaw;if(!NativeCameraKL2Math::YawOnlyBase(nativeCamera,yaw))return false;
        next.basis=yaw.basis;
    }
    Vec3 position=Add(root.position,{0.f,next.height,0.f});
    if(head&&Finite(*head)) {
        const float measured=head->y-root.position.y;
        const float dx=head->x-root.position.x,dz=head->z-root.position.z;
        if(measured>=.5f*units&&measured<=2.5f*units&&dx*dx+dz*dz<=2.25f*units*units) {
            if(!next.calibrated) {
                // Starting a mission while crouched must not permanently
                // establish crouched eye level as the standing reference.
                next.crouched=measured<fallbackHeight-.28f*units;
                next.standingHeight=next.crouched?fallbackHeight:measured;
                next.calibrated=true;
            } else {
                // Posture is diagnostic only. Never delay or discard a real
                // head displacement to keep an old standing/crouched axis.
                if(!next.crouched&&measured<next.standingHeight-.28f*units) {
                    next.crouched=true;
                } else if(next.crouched&&measured>next.standingHeight-.12f*units) {
                    next.crouched=false;
                }
            }
            next.height=next.targetHeight=measured;position=*head;
        }
    }
    next.tick=tick;
    CameraPose result{next.basis,position};
    if(!ValidatePose(result))return false;
    state=next;output=result;return true;
}

struct RecoilAnchorState {
    bool valid=false,active=false;
    std::uintptr_t player=0,model=0;
    std::uint32_t recenterAck=UINT32_MAX,tick=0,shotTick=0;
    float units=100.f;
    Vec3 root{},offset{},heldOffset{};
};
// The ordinary path keeps every current anatomical coordinate. Only a
// verified local native firing-origin event can briefly exclude its animation
// recoil from the eye. Preserve the pre-shot anatomical offset (not a fixed
// standing axis), keep current root locomotion, and blend back after 120ms.
// A real posture change, teleport, missing reference or identity change
// immediately returns control to the current original skeleton.
inline bool RecoilAnchor(RecoilAnchorState& state,std::uintptr_t player,std::uintptr_t model,
                         std::uint32_t recenterAck,std::uint32_t now,const CameraPose& root,
                         Vec3 anatomicalHead,float units,std::uint32_t actualShotTick,
                         Vec3& output,float* suppressionWeight=nullptr) {
    if(!player||!model||!ValidatePose(root,.05f)||!Finite(anatomicalHead)||
       !std::isfinite(units)||units<1.f||units>1000.f)return false;
    const auto live=Subtract(anatomicalHead,root.position);
    if(live.y<.5f*units||live.y>2.5f*units||live.x*live.x+live.z*live.z>2.25f*units*units)return false;
    const auto travel=Subtract(root.position,state.root);
    const bool reset=!state.valid||state.player!=player||state.model!=model||state.recenterAck!=recenterAck||state.units!=units||
        recenterAck==UINT32_MAX||now-state.tick>250||Dot(travel,travel)>.25f*units*units;
    RecoilAnchorState next=reset?RecoilAnchorState{}:state;
    if(reset) {
        next.valid=true;next.player=player;next.model=model;next.recenterAck=recenterAck;next.units=units;
        next.offset=next.heldOffset=live;next.shotTick=actualShotTick;
    }
    const bool freshShot=actualShotTick&&now-actualShotTick<220&&recenterAck!=UINT32_MAX;
    if(!reset&&freshShot&&actualShotTick!=next.shotTick) {
        if(!next.active)next.heldOffset=next.offset;
        next.active=true;next.shotTick=actualShotTick;
    }
    if(next.active&&std::fabs(live.y-next.heldOffset.y)>.28f*units)next.active=false;
    float weight=0.f;
    if(next.active) {
        const auto age=now-next.shotTick;
        if(age>=220)next.active=false;
        else weight=age<=120?1.f:1.f-float(age-120)/100.f;
    }
    const auto offset=Add(Scale(next.heldOffset,weight),Scale(live,1.f-weight));
    const auto result=Add(root.position,offset);
    if(!Finite(result))return false;
    next.offset=offset;next.root=root.position;next.tick=now;
    state=next;output=result;if(suppressionWeight)*suppressionWeight=weight;return true;
}
inline bool MovementYaw(const CameraPose& nativeCamera,const CameraPose& renderedEye,float& yaw) {
    if(!ValidatePose(nativeCamera)||!ValidatePose(renderedEye))return false;
    const auto& forward=renderedEye.basis.forward;
    const auto& r=nativeCamera.basis.right;const auto& f=nativeCamera.basis.forward;
    // Solve the actual projected native R/F axes. Removing pitch/roll first
    // silently invents an orthonormal input frame on sloping/rolled cameras.
    const float determinant=r.x*f.z-r.z*f.x;
    if(!std::isfinite(determinant)||std::fabs(determinant)<1e-4f||
       forward.x*forward.x+forward.z*forward.z<1e-6f)return false;
    const float x=(forward.x*f.z-forward.z*f.x)/determinant;
    const float z=(r.x*forward.z-r.z*forward.x)/determinant;
    if(!std::isfinite(x)||!std::isfinite(z)||x*x+z*z<1e-6f)return false;
    yaw=std::atan2(x,z);return true;
}
}
