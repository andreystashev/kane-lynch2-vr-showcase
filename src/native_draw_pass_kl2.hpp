#pragma once
#include "native_camera_math.hpp"
#include <cstdint>
#include <cstring>

namespace NativeDrawPassKL2 {
struct Context {
    bool active=false,firstPerson=false;
    std::uintptr_t state=0;
    std::uint64_t generation=0,currentGeneration=0;
    unsigned eye=2;
    bool shadowMaterial=false;
};
// Positive allowlist: the actual render state must still contain precisely
// the eye VIEW/P installed by the qualified native camera packet. Different
// shadow/auxiliary/UI cameras retain their native draws, even if perspective.
inline bool OwnEye(const Context& c,std::uintptr_t actualState,const NativeCameraMath::CameraPose& actualView,
                   const float* actualProjection,const NativeCameraMath::CameraPose& eyeView,const float* eyeProjection){
    if(!c.active||!c.firstPerson||c.shadowMaterial||!c.state||actualState!=c.state||!c.generation||c.generation!=c.currentGeneration||
       c.eye>1||!actualProjection||!eyeProjection)return false;
    const float* a=reinterpret_cast<const float*>(&actualView);const float* e=reinterpret_cast<const float*>(&eyeView);
    for(unsigned i=0;i<12;++i)if(!std::isfinite(a[i])||!std::isfinite(e[i]))return false;
    for(unsigned i=0;i<16;++i)if(!std::isfinite(actualProjection[i])||!std::isfinite(eyeProjection[i]))return false;
    return !std::memcmp(&actualView,&eyeView,sizeof(eyeView))&&!std::memcmp(actualProjection,eyeProjection,16*sizeof(float));
}
}
