#pragma once
#include "native_camera_math.hpp"
#include <cstdint>
namespace NativeLocomotionKL2Cover {
using namespace NativeCameraMath;
constexpr std::uintptr_t kYawGetter=0x4768C0,kDirectionGetter=0x11B380;
constexpr std::uintptr_t kYawCaller=0x449768,kDirectionCaller=0x4497CA;
constexpr std::uintptr_t kFacingGetter=0x24E490,kFacingCaller=0x4F3FA;
inline bool ForwardInput(Vec3 input){
    return Finite(input)&&std::fabs(input.x)<1e-6f&&std::fabs(input.y)<1e-6f&&std::fabs(input.z-1.f)<1e-6f;
}
inline bool Horizontal(const CameraPose& eye,Vec3& output){
    if(!ValidatePose(eye))return false;
    const Vec3 forward{eye.basis.forward.x,0.f,eye.basis.forward.z};
    const float length2=Dot(forward,forward);
    // Near-vertical looking has no stable horizontal cover direction.
    if(!std::isfinite(length2)||length2<.04f)return false;
    output=Scale(forward,1.f/std::sqrt(length2));return true;
}
inline bool Yaw(const CameraPose& eye,const Basis& native,Basis& output){
    Vec3 forward;
    if(!Horizontal(eye,forward)||!Finite(native.forward)||!Finite(native.up)||!Finite(native.right))return false;
    const float handedness=Dot(Cross(native.forward,native.up),native.right);
    if(!std::isfinite(handedness)||std::fabs(std::fabs(handedness)-1.f)>.05f)return false;
    // This getter is a native rotation matrix, not camera F/U/R. Preserve
    // its handedness instead of silently mirroring the scanner's yaw basis.
    output={forward,{0,1,0},Scale(Cross(forward,{0,1,0}),handedness>0?1.f:-1.f)};
    return true;
}
inline bool Direction(const CameraPose& eye,Vec3 native,Vec3& output){
    Vec3 forward;if(!Horizontal(eye,forward)||!Finite(native))return false;
    const float length2=Dot(native,native);
    if(!std::isfinite(length2)||length2>100000000.f)return false;
    // Retain analog magnitude; an idle zero must become a real direction so
    // the scanner cannot fall back to its last backwards/sideways movement.
    output=Scale(forward,length2>1e-8f?std::sqrt(length2):1.f);return true;
}
}
