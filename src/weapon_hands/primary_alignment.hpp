#pragma once
#include "native_weapon_kl2_math.hpp"

// A controller defines a pointing ray, whereas the native wrist is an
// anatomical joint. Long-gun sockets can include an authored wrist/barrel
// angle. Resolve that angle from the SAME retained socket and muzzle marker;
// rotate the whole wrist target before IK, never the gun away from its hand.
namespace PrimaryGripAlignment {
using namespace NativeCameraMath;
struct Result {
    CameraPose wrist{};
    Vec3 pointerRay{},beforeRay{},afterRay{};
    float beforeDegrees=0,afterDegrees=0;
    unsigned category=UINT32_MAX;
};
inline bool Applicable(unsigned category){return (category>=2&&category<=7)||(category>=14&&category<=17);}
// Preserve the native wrist pivot and roll. A positive adjustment moves
// both hands toward controller up/right, independent of mirrored anatomy.
inline CameraPose Trim(CameraPose wrist,unsigned side,int pitchTenths,int yawTenths){
    if(side>1||(!pitchTenths&&!yawTenths)||!ValidatePose(wrist,.05f))return wrist;
    constexpr float radians=.001745329252f;
    const float pitch=std::clamp(pitchTenths,-150,150)*radians;
    const float yaw=std::clamp(yawTenths,-150,150)*radians;
    const float sign=side?-1.f:1.f;
    const auto& b=wrist.basis;
    const auto horizontal=Add(Scale(b.right,std::cos(yaw)),Scale(b.forward,sign*std::sin(yaw)));
    const auto aim=Add(Scale(horizontal,std::cos(pitch)),Scale(b.up,-sign*std::sin(pitch)));
    Quat q;
    if(!NativeRigMath::Align(b.right,aim,q))return wrist;
    wrist.basis={Rotate(q,b.forward),Rotate(q,b.up),Rotate(q,b.right)};
    return wrist;
}
inline bool Ray(const CameraPose& wrist,const CameraPose& socket,const CameraPose& marker,float units,Vec3& ray){
    const auto item=NativeWeaponKL2Math::ToWorld(wrist,socket);
    CameraPose attachment;Vec3 muzzle,target;bool qualified=false;
    if(!NativeWeaponKL2Math::Shot(wrist,wrist,item,marker,units,attachment,muzzle,target,true,&qualified)||!qualified)return false;
    return NativeArmMath::Unit(Subtract(target,muzzle),ray);
}
inline bool Align(unsigned category,const CameraPose& physical,const CameraPose& socket,
                  const CameraPose& marker,float units,Result& output,bool alignSidearm=false){
    if((!Applicable(category)&&!(alignSidearm&&category<=1))||!ValidatePose(physical,.05f)||!ValidatePose(socket,.05f)||!ValidatePose(marker,.05f))return false;
    Result next;next.category=category;next.pointerRay=physical.basis.right;
    if(!Ray(physical,socket,marker,units,next.beforeRay))return false;
    const auto cosine=std::clamp(Dot(next.beforeRay,next.pointerRay),-1.f,1.f);
    // Reuse Shot's exact signed-axis qualification; an unrelated sideways
    // marker or an equip/cover transient cannot become a calibration.
    if(cosine<.8660254f)return false;
    Quat swing;if(!NativeRigMath::Align(next.beforeRay,next.pointerRay,swing))return false;
    next.wrist=physical;
    next.wrist.basis={Rotate(swing,physical.basis.forward),Rotate(swing,physical.basis.up),Rotate(swing,physical.basis.right)};
    if(!ValidatePose(next.wrist,.05f)||!Ray(next.wrist,socket,marker,units,next.afterRay)||
       Dot(next.afterRay,next.pointerRay)<.99999f)return false;
    next.beforeDegrees=std::acos(cosine)*57.2957795f;
    next.afterDegrees=std::acos(std::clamp(Dot(next.afterRay,next.pointerRay),-1.f,1.f))*57.2957795f;
    output=next;return true;
}
}
