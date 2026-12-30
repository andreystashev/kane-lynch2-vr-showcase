#pragma once
#include "physical_reload_kl2.hpp"

// One acquisition volume shared by the mechanism and foregrip arbitration.
// Pistol handling keeps its accepted capsule; long guns use the whole real
// moving part plus hand clearance, rather than a point beside the foregrip.
namespace ReloadSlideCaptureKL2 {
using namespace NativeCameraMath;
inline bool Contains(Vec3 point,float units,unsigned category,bool needsChamber,
    Vec3 a,Vec3 b,float radius,const CameraPose& box,Vec3 half,bool boxValid,float maxClearance=.085f){
    if(!Finite(point)||!Finite(a)||!Finite(b)||!std::isfinite(units)||units<1||units>1000||!std::isfinite(radius))return false;
    if(category!=0&&boxValid){
        if(!ValidatePose(box,.05f)||!Finite(half)||half.x<=0||half.y<=0||half.z<=0)return false;
        const auto p=Scale(NativeWeaponKL2Math::Inverse(box.basis,Subtract(point,box.position)),1.f/units);
        half=Scale(half,1.f/units);
        const Vec3 outside{std::max(0.f,std::fabs(p.x)-half.x),std::max(0.f,std::fabs(p.y)-half.y),std::max(0.f,std::fabs(p.z)-half.z)};
        if(!std::isfinite(maxClearance)||maxClearance<=0)return false;
        const float clearance=std::min(needsChamber?.085f:.065f,maxClearance);
        return Dot(outside,outside)<=clearance*clearance;
    }
    const auto ab=Subtract(b,a);const float length=Dot(ab,ab);
    const float t=length>.0001f?std::clamp(Dot(Subtract(point,a),ab)/length,0.f,1.f):0.f;
    const auto d=Scale(Subtract(point,Add(a,Scale(ab,t))),1.f/units);
    radius=std::clamp(radius,.02f,.08f);return Dot(d,d)<radius*radius;
}
}
