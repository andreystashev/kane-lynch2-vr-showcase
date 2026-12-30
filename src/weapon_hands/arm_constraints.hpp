#pragma once
#include "native_rig_math.hpp"

namespace WeaponHandsArm {
using namespace NativeCameraMath;
struct Reach {
    Vec3 shoulder{};float radius=0;
};
inline bool FromJoints(const NativeArmMath::Joints& joints,float units,Reach& output){
    const float a=NativeArmMath::Length(Subtract(joints.elbow,joints.shoulder));
    const float b=NativeArmMath::Length(Subtract(joints.wrist,joints.elbow));
    if(!Finite(joints.shoulder)||!std::isfinite(units)||units<1||units>1000||
       !std::isfinite(a)||!std::isfinite(b)||a<.1f*units||a>.65f*units||b<.1f*units||b>.65f*units)return false;
    // Stay inside the two-bone solver's straight-arm singularity margin.
    output={joints.shoulder,a+b-std::min(a,b)*.02f};return true;
}
inline bool ProjectBall(Vec3& point,Vec3 centre,float radius){
    const auto delta=Subtract(point,centre);const auto distance=NativeArmMath::Length(delta);
    if(!std::isfinite(distance)||!Finite(centre)||!std::isfinite(radius)||radius<=0)return false;
    if(distance>radius)point=Add(centre,Scale(delta,radius/distance));return true;
}
// The weapon and both wrists are one rigid constraint. Fit its translation
// into both anatomical reach balls, allowing at most 8cm controller error.
// No limb scaling, shoulder/body dragging, or hand sliding along the weapon.
inline bool Fit(const CameraPose& primary,const CameraPose& supportSocket,
                const Reach& gun,const Reach& supporting,float units,CameraPose& output,float& correctionMetres){
    if(!ValidatePose(primary,.05f)||!ValidatePose(supportSocket,.05f)||
       !std::isfinite(units)||units<1||units>1000||!Finite(gun.shoulder)||!Finite(supporting.shoulder)||
       !std::isfinite(gun.radius)||!std::isfinite(supporting.radius)||gun.radius<=0||supporting.radius<=0)return false;
    const auto offset=NativeRigMath::Transform(primary.basis,supportSocket.position);
    const auto otherCentre=Subtract(supporting.shoulder,offset);
    const float epsilon=.0001f*units;
    if(NativeArmMath::Length(Subtract(gun.shoulder,otherCentre))>gun.radius+supporting.radius+epsilon)return false;
    auto point=primary.position;
    for(unsigned i=0;i<32;++i){if(!ProjectBall(point,gun.shoulder,gun.radius)||!ProjectBall(point,otherCentre,supporting.radius))return false;}
    const auto correction=NativeArmMath::Length(Subtract(point,primary.position))/units;
    if(!std::isfinite(correction)||correction>.08f||
       NativeArmMath::Length(Subtract(point,gun.shoulder))>gun.radius+epsilon||
       NativeArmMath::Length(Subtract(point,otherCentre))>supporting.radius+epsilon)return false;
    output=primary;output.position=point;correctionMetres=correction;return true;
}
}
