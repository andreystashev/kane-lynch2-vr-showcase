#pragma once
#include "native_camera_math.hpp"
#include "stereo_render_math.hpp"
#include <cstdint>
#include <algorithm>
namespace NativeCinematicKL2Math {
using namespace NativeCameraMath;
struct Owner {std::uintptr_t script=0,camera=0,geometry=0;};
template<class T,class Reader> bool Read(std::uintptr_t at,T& value,Reader read){return at>=0x10000&&at<=UINT32_MAX-sizeof(T)&&read(at,&value,sizeof(T));}
// ZRoutCamera update390877 and3908A4 use self+24 as the camera receiving
// native FOV/transform updates. Observe the actual object, never infer from an
// absent player anchor or a short-lived change in player input mode.
template<class Reader> bool Capture(std::uintptr_t image,std::uintptr_t script,Reader read,Owner& output){
    std::uint32_t vt=0,camera=0,geometry=0,backlink=0,after=0;unsigned char active=0;
    if(!image||!Read(script,vt,read)||vt!=image+0x7A98E4||!Read(script+0x54,active,read)||!active||
       !Read(script+0x24,camera,read)||!Read(camera,vt,read)||vt!=image+0x79BEB4||
       !Read(camera+4,geometry,read)||!geometry||!Read(std::uintptr_t(geometry)+0x60,backlink,read)||backlink!=camera||
       !Read(script,after,read)||after!=image+0x7A98E4||!Read(script+0x54,active,read)||!active||
       !Read(script+0x24,after,read)||after!=camera||!Read(camera+4,after,read)||after!=geometry)return false;
    output={script,camera,geometry};return true;
}
struct Tracking {
    std::uintptr_t script=0,camera=0;std::uint32_t reference=UINT32_MAX,tick=0;
    bool valid=false;Quat orientation{};Vec3 position{};
    float lastYaw=0,neckYaw=0;
    void Limit(Quat& rotation,Vec3& lean){
        const auto look=Rotate(rotation,{0,0,-1});
        // Unwrap the seam before limiting the output. Looking forward again
        // must restore centre even after looking beyond the neck limit.
        const float yaw=std::atan2(-look.x,-look.z);
        const float delta=std::remainder(yaw-lastYaw,6.2831853f);
        lastYaw=yaw;
        neckYaw+=delta;
        const auto yawQ=[](float a){return Quat{0,std::sin(.5f*a),0,std::cos(.5f*a)};};
        auto tilt=Multiply(yawQ(-yaw),rotation);
        if(tilt.w<0)tilt={-tilt.x,-tilt.y,-tilt.z,-tilt.w};
        if(tilt.w<.9238795f){
            const float k=.3826834f/std::sqrt(tilt.x*tilt.x+tilt.y*tilt.y+tilt.z*tilt.z);
            tilt={tilt.x*k,tilt.y*k,tilt.z*k,.9238795f};
        }
        rotation=Multiply(yawQ(std::clamp(neckYaw,-1.22173f,1.22173f)),tilt);
        const float length=std::sqrt(Dot(lean,lean));
        if(length>.065f)lean=Scale(lean,.065f/length);
    }
    bool Delta(const Owner& owner,std::uint32_t ack,std::uint32_t now,Quat head,Vec3 at,Vec3 eye,float units,StereoRenderMath::Mat4 output,bool character=false){
        Quat normalized;if(!owner.script||!owner.camera||ack==UINT32_MAX||!NormalizeQuaternion(head,normalized)||!Finite(at)||!Finite(eye)||!std::isfinite(units)||units<1||units>1000)return false;
        if(!valid||script!=owner.script||(!character&&camera!=owner.camera)||reference!=ack||now-tick>250){
            lastYaw=neckYaw=0;
            script=owner.script;camera=owner.camera;reference=ack;orientation=normalized;position=at;valid=true;
        }
        camera=owner.camera;tick=now;Quat relative;Vec3 lean;if(!RelativeTrackingPose(normalized,at,orientation,position,relative,lean))return false;
        if(character)Limit(relative,lean);
        const float length=std::sqrt(Dot(lean,lean));if(length>.18f)lean=Scale(lean,.18f/length);
        // Full entry reference, no gameplay turn yaw, camera dolly or player-body
        // anchor. Stereo eye offsets and authored camera motion remain intact.
        return StereoRenderMath::CameraViewDelta(relative,lean,eye,0.f,units,output);
    }
};
}
