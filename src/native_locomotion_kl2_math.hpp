#pragma once
#include "native_camera_math.hpp"
#include <cstdint>
namespace NativeLocomotionKL2Math {
using NativeCameraMath::Vec3;
inline bool FreshFeedback(std::uint32_t capturedScene,std::uint32_t currentScene,std::uint32_t tick,std::uint32_t now,bool active){
    return active&&capturedScene&&capturedScene==currentScene&&tick&&now-tick<150;
}
inline bool ScaleHorizontal(Vec3 native,bool crouched,bool walkModifier,unsigned walk,unsigned crouch,Vec3& result,unsigned run=100){
    if(!NativeCameraMath::Finite(native)||std::fabs(native.x)>10000||std::fabs(native.z)>10000||
       walk<100||walk>250||crouch<30||crouch>100||run<100||run>130)return false;
    const float scale=crouched?float(crouch)/100.f:walkModifier?float(walk)/100.f:float(run)/100.f;
    if(scale==1.f||native.x*native.x+native.z*native.z<1e-8f)return false;
    result={native.x*scale,native.y,native.z*scale};return NativeCameraMath::Finite(result);
}
}
