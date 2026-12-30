#pragma once
#include "native_camera_math.hpp"
#include <cstdint>

// Diagnostic A/B only. Mode1 preserves one native nearby branch's output;
// mode2 reference-converts the native pair onto the frozen rendered aim ray.
// Both leave the target, camera, colliders, and native damage logic unchanged.
namespace NativeWeaponKL2Nearby {
using Vec3=NativeCameraMath::Vec3;
struct Request {
    bool ffFire=false,traceOwned=false,currentSource=false;
    bool categoryKnown=false;
    std::uint32_t category=0;
    std::uintptr_t weapon=0,tracedWeapon=0;
    std::uint32_t callerRva=0;
    float distance=0,unitsPerMetre=0;
    Vec3 muzzle{},target{},nativeResult{};
};
struct Policy {
    // Captured once at Fire entry. Worker changes affect the next shot only.
    bool enabled=false;
    Policy()=default;
    explicit Policy(bool configured):enabled(configured){}
    bool Preserve(const Request& request)const {
        using namespace NativeCameraMath;
        if(!enabled||!request.ffFire||!request.traceOwned||!request.currentSource||!request.categoryKnown||request.category==14||
           !request.weapon||request.weapon!=request.tracedWeapon||request.callerRva!=0xCBDF9||
           request.distance!=-150.f||!std::isfinite(request.unitsPerMetre)||request.unitsPerMetre<=0||
           !Finite(request.muzzle)||!Finite(request.target)||!Finite(request.nativeResult))return false;
        const auto displacement=Subtract(request.nativeResult,request.muzzle),forward=Subtract(request.target,request.muzzle);
        const float lengthSquared=Dot(displacement,displacement),forwardSquared=Dot(forward,forward);
        if(!std::isfinite(lengthSquared)||!std::isfinite(forwardSquared)||forwardSquared<=1e-8f)return false;
        const float length=std::sqrt(lengthSquared);
        if(length<149.5f||length>150.5f||length/request.unitsPerMetre>1.51f)return false;
        constexpr float cosOneDegree=.9998476951563913f;
        const float backDot=-Dot(displacement,forward)/std::sqrt(lengthSquared*forwardSquared);
        return std::isfinite(backDot)&&backDot>=cosOneDegree;
    }
};
struct Projected {
    bool pending=false;
    Request first;
    Vec3 base{},direction{},nativeFirst{};
    void Clear(){*this={};}
    static bool Scope(const Request& r){return r.ffFire&&r.traceOwned&&r.currentSource&&r.categoryKnown&&r.category!=14&&
        r.weapon&&r.weapon==r.tracedWeapon&&std::isfinite(r.unitsPerMetre)&&r.unitsPerMetre>0&&
        NativeCameraMath::Finite(r.muzzle)&&NativeCameraMath::Finite(r.target)&&NativeCameraMath::Finite(r.nativeResult);}
    static bool Basis(const Request& r,Vec3 d,Vec3& green){using namespace NativeCameraMath;
        if(!Scope(r)||!Finite(d))return false;
        const auto aim=Subtract(r.target,r.muzzle);const float aa=Dot(aim,aim),dd=Dot(d,d);
        if(!std::isfinite(aa)||!std::isfinite(dd)||aa<=1e-8f||std::fabs(dd-1.f)>.002f)return false;
        green=Scale(aim,1.f/std::sqrt(aa));
        return Dot(d,green)/std::sqrt(dd)>=.9998476951563913f;
    }
    bool First(const Request& r,Vec3 preBase,Vec3 d){using namespace NativeCameraMath;Clear();Vec3 green;
        if(r.callerRva!=0xCBDDF||!std::isfinite(r.distance)||std::fabs(r.distance)>150.5f||!Finite(preBase)||!Basis(r,d,green))return false;
        const auto relative=Subtract(preBase,r.muzzle);const float axial=Dot(relative,green);
        const auto lateral=Subtract(relative,Scale(green,axial)),nativeError=Subtract(r.nativeResult,Add(preBase,Scale(d,r.distance)));
        const float corridor=r.unitsPerMetre*.002f,limit=r.unitsPerMetre*3.01f;
        if(Dot(relative,relative)>limit*limit||Dot(lateral,lateral)>corridor*corridor||Dot(nativeError,nativeError)>corridor*corridor)return false;
        first=r;base=preBase;direction=d;nativeFirst=r.nativeResult;pending=true;return true;
    }
    bool Final(const Request& r,Vec3 d,Vec3& output){using namespace NativeCameraMath;
        const auto saved=*this;Clear();Vec3 green;
        if(!saved.pending||r.callerRva!=0xCBDF9||r.distance!=-150.f||!Basis(r,d,green)||
           r.weapon!=saved.first.weapon||r.unitsPerMetre!=saved.first.unitsPerMetre||
           Dot(Subtract(r.muzzle,saved.first.muzzle),Subtract(r.muzzle,saved.first.muzzle))!=0||
           Dot(Subtract(r.target,saved.first.target),Subtract(r.target,saved.first.target))!=0)return false;
        const auto directionError=Subtract(d,saved.direction);
        const auto nativeError=Subtract(r.nativeResult,Add(r.muzzle,Scale(d,-150.f)));
        const float corridor=r.unitsPerMetre*.002f;
        if(Dot(directionError,directionError)>1e-8f||Dot(nativeError,nativeError)>corridor*corridor)return false;
        // Reference-convert the native projection from the actual pre-first
        // base. A previous accepted pair may already have moved that base.
        const float offset=Dot(Subtract(saved.base,r.muzzle),green)+Dot(saved.direction,green)*(saved.first.distance-150.f);
        if(!std::isfinite(offset)||offset>0||offset< -r.unitsPerMetre*3.01f)return false;
        const auto result=Add(r.muzzle,Scale(green,offset));if(!Finite(result))return false;
        output=result;return true;
    }
};
}
