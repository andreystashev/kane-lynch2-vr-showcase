#pragma once
#include "native_hud_kl2_math.hpp"
#include <cstddef>

// Translate only an exact authored native reticle batch. UV/colour/material,
// weapon-driven arrangement remain native; requested VR size scales the batch
// around its shared contact, without changing the contact or atlas.
namespace NativeReticleKL2Math {
using namespace NativeCameraMath;
// Native SpriteEmit's descriptor jump table442EE4 copies0x74-byte quads
// only for kinds6/8. Kind3 retains a borrowed geometry pointer instead.
inline bool CopiedQuadMaterial(std::uint32_t kind){return kind==6||kind==8;}
inline bool Translate(const float* native,const NativeHudKL2Math::Vertex* vertices,std::size_t count,
                      const CameraPose& eye,const float* projection,Vec3 target,float* output,float sizeScale=1.f,float sourceAspect=0.f){
    float nearDistance=0;
    if(!output||!projection||!ValidatePose(eye,.05f)||!Finite(target)||!std::isfinite(sizeScale)||sizeScale<.25f||sizeScale>2.f||!vertices||!count||count>16||count%4||
       !NativeHudKL2Math::MonitorProjection(native,nearDistance)||
       !NativeHudKL2Math::InterfacePlane(vertices,count,nearDistance))return false;
    for(unsigned i=0;i<16;++i)if(!std::isfinite(projection[i]))return false;
    if(!std::isfinite(sourceAspect)||sourceAspect<0.f)return false;
    float verticalScale=sizeScale;
    if(sourceAspect>0.f){
        if(projection[0]<=.01f||projection[5]<=.01f)return false;
        // Native proportions are measured in monitor pixels. Preserve that
        // shape in eye angles, where the two projection axes may differ.
        verticalScale*=projection[5]/(projection[0]*sourceAspect);
    }
    const auto d=Subtract(target,eye.position);
    const Vec3 c{Dot(d,eye.basis.right),Dot(d,eye.basis.up),Dot(d,eye.basis.forward)};
    const float x=c.x*projection[0]+c.y*projection[4]+c.z*projection[8]+projection[12];
    const float y=c.x*projection[1]+c.y*projection[5]+c.z*projection[9]+projection[13];
    const float w=c.x*projection[3]+c.y*projection[7]+c.z*projection[11]+projection[15];
    if(!std::isfinite(w)||w<=1e-4f||!std::isfinite(x)||!std::isfinite(y)||std::fabs(x/w)>4||std::fabs(y/w)>4)return false;
    // The native helper repeats uniformly rotated authored quads. Their equal
    // centre mean is the native aiming origin also for the three-arm shape;
    // a bounding-box centre would bias odd counts. No black-pixel/atlas guess.
    double centreX=0,centreY=0;
    for(std::size_t at=0;at<count;++at){const auto& v=vertices[at];
        const float nx=v.x*native[0]+v.y*native[1]+v.z*native[2]+native[3];
        const float ny=v.x*native[4]+v.y*native[5]+v.z*native[6]+native[7];
        const float nw=v.x*native[12]+v.y*native[13]+v.z*native[14]+native[15];
        if(!std::isfinite(nw)||nw<=1e-4f||std::fabs(nx/nw)>4||std::fabs(ny/nw)>4)return false;
        centreX+=nx/nw;centreY+=ny/nw;
    }
    const float dx=x/w-sizeScale*float(centreX/count),dy=y/w-verticalScale*float(centreY/count);
    float rows[16];std::memcpy(rows,native,sizeof(rows));
    for(unsigned i=0;i<4;++i){rows[i]=sizeScale*native[i]+native[12+i]*dx;rows[4+i]=verticalScale*native[4+i]+native[12+i]*dy;}
    for(float value:rows)if(!std::isfinite(value))return false;
    std::memcpy(output,rows,sizeof(rows));return true;
}
}
