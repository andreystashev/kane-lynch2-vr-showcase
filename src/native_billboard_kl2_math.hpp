#pragma once
#include "native_hud_kl2_math.hpp"
#include <cstddef>
#include <cstring>
namespace NativeBillboardKL2Math {
// Native type1 stores centre/size/angle/colour in 24 bytes. Type6 stores
// centre, UVs and four view-local corner offsets in 116 bytes. Their CPU
// expansion faces the current camera, so the corners otherwise roll with it.
inline bool Level(void* records,std::size_t count,unsigned kind,const NativeCameraMath::CameraPose& eye){
    using namespace NativeCameraMath;Basis level;
    if(!records||!count||count>2048||(kind!=1&&kind!=6)||!NativeHudKL2Math::UprightBasis(eye,level))return false;
    const float cosine=Dot(level.right,eye.basis.right),sine=Dot(level.up,eye.basis.right);
    const float angle=std::atan2(sine,cosine);auto* bytes=static_cast<unsigned char*>(records);
    const auto get=[&](std::size_t at){float value;std::memcpy(&value,bytes+at,4);return value;};
    const auto put=[&](std::size_t at,float value){std::memcpy(bytes+at,&value,4);};
    const unsigned stride=kind==1?0x18:0x74;
    // Validate the complete copy before changing any record.
    for(std::size_t n=0;n<count;++n){const auto at=n*stride;
        for(unsigned axis=0;axis<3;++axis)if(!std::isfinite(get(at+axis*4)))return false;
        if(kind==1){if(!std::isfinite(get(at+0x10)))return false;}
        else{const float sx=get(at+0x5C),sy=get(at+0x60);
            if(!std::isfinite(sx)||!std::isfinite(sy)||std::fabs(sx)<1e-6f||std::fabs(sy)<1e-6f)return false;
            // An arbitrary tilted 3D quad is not a camera-facing billboard.
            const float z=get(at+0x34);if(!std::isfinite(z))return false;
            for(unsigned c=0;c<4;++c)if(!std::isfinite(get(at+0x2C+c*12))||!std::isfinite(get(at+0x30+c*12))||
                !std::isfinite(get(at+0x34+c*12))||std::fabs(get(at+0x34+c*12)-z)>.001f)return false;
        }
    }
    for(std::size_t n=0;n<count;++n){const auto at=n*stride;
        if(kind==1)put(at+0x10,get(at+0x10)+angle);
        else{const float sx=get(at+0x5C),sy=get(at+0x60);
            for(unsigned c=0;c<4;++c){const auto corner=at+0x2C+c*12;const float x=get(corner)*sx,y=get(corner+4)*sy;
                put(corner,(cosine*x+sine*y)/sx);put(corner+4,(cosine*y-sine*x)/sy);}
        }
    }
    return true;
}
}
