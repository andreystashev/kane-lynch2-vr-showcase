#pragma once
#include "native_camera_math.hpp"
#include <algorithm>
namespace NativeRoomscaleMath {
using namespace NativeCameraMath;
inline Vec3 Yaw(Vec3 p,float angle){return Rotate(Quat{0,std::sin(angle*.5f),0,std::cos(angle*.5f)},p);}
inline Vec3 TrackingWorld(const Basis& b,Vec3 p,float units){return Scale(Add(Add(Scale(b.right,p.x),Scale(b.up,p.y)),Scale(b.forward,-p.z)),units);}
inline Vec3 WorldTracking(const Basis& b,Vec3 p,float units){return {Dot(p,b.right)/units,Dot(p,b.up)/units,-Dot(p,b.forward)/units};}
inline float Smooth(float p){p=std::clamp(p,0.f,1.f);return p*p*(3.f-2.f*p);}
// Main already expresses this sample relative to the mission/XR origin.
inline bool Displacement(Vec3 calibrated,float units,float nativeCrouchMetres,Vec3& output){
    if(!Finite(calibrated)||Dot(calibrated,calibrated)>400.f||
       !std::isfinite(units)||units<1||units>1000||
       !std::isfinite(nativeCrouchMetres)||nativeCrouchMetres<0)return false;
    if(calibrated.y<0)calibrated.y=(std::min)(0.f,calibrated.y+nativeCrouchMetres);
    output=calibrated;return true;
}
inline float ContactFade(Vec3 desired,Vec3 safe,float units){
    const float penetration=std::sqrt(Dot(Subtract(desired,safe),Subtract(desired,safe)))/units;
    return Smooth(penetration/.06f);
}
inline float Fade(float current,float target,float seconds,float releaseRate=6.f){
    const float step=std::clamp(seconds,0.f,.05f)*(target>current?12.f:releaseRate);
    return current+std::clamp(target-current,-step,step);
}
}
