#pragma once
#include "native_weapon_kl2_math.hpp"

namespace ShoulderStock {
using namespace NativeCameraMath;
struct Frame {
    CameraPose eye{};
    Basis tracking{};
    float length=0;
    unsigned side=1;
};
struct Contact {
    Vec3 buttMetres{};
    std::uint32_t tick=0;
    bool valid=false;
    float strength=0;
    Vec3 raw{};
};
// A turn with the stick rotates the whole tracking space. Looking around
// without moving the controllers must not turn the stock or steer the gun.
inline Frame FromHead(const CameraPose& eye,Quat head,unsigned side,unsigned category){
    Quat q;
    if(!NormalizeQuaternion(head,q)||side>1||!ValidatePose(eye,.05f))return {};
    const auto inverse=Conjugate(q);
    const auto axis=[&](Vec3 v){return MapTracking(eye.basis,Rotate(inverse,v));};
    return {eye,{axis({0,0,-1}),axis({0,1,0}),axis({1,0,0})},category==2?.215f:.27f,side};
}
inline float Fade(float x,float full,float end){
    const float t=std::clamp((end-x)/(end-full),0.f,1.f);
    return t*t*(3.f-2.f*t);
}
// Extend the physical hand line backwards to estimate a butt contact.
// Only within the shoulder pocket, damp its small lateral excursions and
// use the longer butt-to-front-hand lever. The first sample introduces no
// bias. Never pin a wrist, filter the front controller or target a world point.
inline Vec3 Steer(Contact& contact,const Frame* frame,Vec3 rear,Vec3 line,float units,std::uint32_t now){
    const auto bypass=[&](){contact={};return line;};
    if(!frame||frame->side>1||!ValidatePose(frame->eye,.05f)||!ValidateBasis(frame->tracking,.05f)||
       !std::isfinite(units)||units<1||units>1000||!Finite(rear)||!Finite(line)||
       !std::isfinite(frame->length)||frame->length<.1f||frame->length>.4f)return bypass();
    const float span=NativeArmMath::Length(line);
    Vec3 right;
    if(span<.14f*units||span>.9f*units||!NativeArmMath::Unit(Cross({0,1,0},frame->eye.basis.forward),right))
        return bypass();
    const auto direction=Scale(line,1.f/span);
    const auto butt=Subtract(Scale(Subtract(rear,frame->eye.position),1.f/units),Scale(direction,frame->length));
    const auto pocket=Add({0,-.14f,0},Add(Scale(right,frame->side?.115f:-.115f),Scale(Cross(right,{0,1,0}),-.04f)));
    const float fit=Fade(NativeArmMath::Length(Subtract(butt,pocket)),.105f,.215f)*
        Fade(1.f-Dot(direction,frame->eye.basis.forward),.22f,.55f);
    if(!(fit>0))return bypass();
    const auto local=NativeWeaponKL2Math::Inverse(frame->tracking,butt);
    const auto drift=Subtract(local,contact.buttMetres);
    const auto age=now-contact.tick;
    // Filter small excursions, releasing the constraint as the player
    // sweeps the barrel. Measure motion between raw samples, not against
    // the filtered contact. The latter would depend on the frame rate.
    const float length=NativeArmMath::Length(drift);
    const float speed=age?NativeArmMath::Length(Subtract(local,contact.raw))*1000.f/age:0.f;
    const float steady=Fade(speed,.48f,1.45f);
    const float retain=contact.valid&&age<=100?
        std::exp(-float(age)/88.f)*Fade(length,.015f,.055f)*steady:0.f;
    contact={Subtract(local,Scale(drift,retain)),now,true,fit*steady,local};
    if(retain<=0)return line;
    const auto lever=Scale(direction,span/units+frame->length);
    const auto correction=Scale(NativeWeaponKL2Math::Transform(frame->tracking,drift),fit*retain);
    Vec3 adjusted;
    if(!NativeArmMath::Unit(Add(lever,correction),adjusted))return bypass();
    return Scale(adjusted,span);
}
}
