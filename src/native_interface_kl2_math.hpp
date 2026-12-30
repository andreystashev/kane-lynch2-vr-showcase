#pragma once
#include "native_world_markers_kl2.hpp"
#include "native_hud_kl2_math.hpp"
namespace NativeInterfaceKL2Math {
using namespace NativeCameraMath;
struct MarkerBounds {float loX=0,hiX=0,loY=0,hiY=0;};
struct NavigationCentre {CameraPose pose{};std::uintptr_t player=0;std::uint64_t pair=0;std::uint32_t ack=UINT32_MAX,scene=0,tick=0;};
inline bool Centre(NavigationCentre& sample,std::uintptr_t player,std::uint64_t pair,std::uint32_t ack,std::uint32_t scene,std::uint32_t now,const CameraPose& pose,CameraPose& output){
    if(!player||!scene||ack==UINT32_MAX||!ValidatePose(pose))return false;
    if(sample.player!=player||sample.pair!=pair||sample.ack!=ack||sample.scene!=scene||now-sample.tick>100)
        sample={pose,player,pair,ack,scene,now};
    output=sample.pose;return true;
}
inline bool Navigation(const CameraPose& head,Vec3 world,float* output){
    if(!output||!ValidatePose(head)||!Finite(world))return false;
    Vec3 right=head.basis.right,forward=head.basis.forward;right.y=0;forward.y=0;
    const auto d=Subtract(world,head.position);
    // Native character coordinates are Y-up. Pitch must not turn a horizontal
    // compass arrow over when looking down at the controller.
    const float f=std::sqrt(Dot(forward,forward));
    if(f>.05f)forward=Scale(forward,1/f);
    else {const float r=std::sqrt(Dot(right,right));if(r<.05f)return false;forward=Cross(Scale(right,1/r),{0,1,0});}
    right=Cross({0,1,0},forward);
    const float x=Dot(d,right),y=Dot(d,forward),length=std::hypot(x,y);
    if(!std::isfinite(length)||length<.001f)return false;
    // Native bearing is (forward,right): its zero angle points along +X.
    output[0]=y/length;output[1]=x/length;return true;
}
// Build the marker in the tangent plane of its own world ray. With a
// stationary head origin, turning the headset cannot rotate or resize that
// plane. The per-eye homogeneous projection retains correct stereo parallax.
inline bool WorldMarkerRows(const float* native,const CameraPose& eye,const float* p,Vec3 world,Vec3 centre,
                            float anchorX,float anchorY,float tangentX,float tangentY,float depth,float* output){
    const auto ray=Subtract(world,centre);
    const float distance=std::sqrt(Dot(ray,ray));
    if(!std::isfinite(distance)||distance<.001f)return false;
    const auto forward=Scale(ray,1/distance);
    auto right=Cross({0,1,0},forward);
    const float horizontal=std::sqrt(Dot(right,right));
    // Above/below the viewer an upright bearing is undefined. Use a fixed
    // world axis so crossing the pole cannot borrow a different eye's yaw.
    right=horizontal>.001f?Scale(right,1/horizontal):Cross({0,0,1},forward);
    const auto up=Cross(forward,right);
    const auto x=Scale(right,distance*tangentX),y=Scale(up,distance*tangentY);
    const auto origin=Subtract(Subtract(Subtract(world,eye.position),Scale(x,anchorX)),Scale(y,anchorY));
    const auto clip=[&](Vec3 v,unsigned axis){
        return Dot(v,eye.basis.right)*p[axis]+Dot(v,eye.basis.up)*p[4+axis]+Dot(v,eye.basis.forward)*p[8+axis];
    };
    float rows[16]{};
    for(unsigned axis:{0u,1u,3u}){
        const float dx=clip(x,axis),dy=clip(y,axis),at=clip(origin,axis)+p[12+axis];
        for(unsigned i=0;i<4;++i)rows[axis*4+i]=dx*native[i]+dy*native[4+i]+at*native[12+i];
    }
    for(unsigned i=0;i<4;++i)rows[8+i]=depth*rows[12+i];
    for(float v:rows)if(!std::isfinite(v))return false;
    std::memcpy(output,rows,sizeof rows);return true;
}

inline bool Marker(const float* native,const NativeHudKL2Math::Vertex* vertices,std::size_t count,
                   const CameraPose& eye,const float* projection,Vec3 world,unsigned width,unsigned height,float* output,const Vec3* nativeAnchor=nullptr,bool clipAnchor=false,bool edgeGuide=false,const MarkerBounds* reference=nullptr,MarkerBounds* captured=nullptr,bool fixedLoot=false,bool rasterSquareLoot=false,const Vec3* centre=nullptr,float lootRemoved=0){
    float nearDistance=0;NativeWorldMarkersKL2::Pixel point;
    if(!output||!vertices||!count||count>256||count%4||!NativeHudKL2Math::MonitorProjection(native,nearDistance)||
       !NativeWorldMarkersKL2::Project(eye,projection,width,height,{world,0xFFFFFFFFu,
           centre&&!edgeGuide?NativeWorldMarkersKL2::Kind::Hit:NativeWorldMarkersKL2::Kind::Direction},point))return false;
    // World labels use native depth for distance scaling; they are not the
    // near-plane monitor HUD. Keep finite planar validation without its 8x
    // near-depth limit, which used to discard distant targets and names.
    const float z=vertices[0].z;
    if(!std::isfinite(z)||z<=nearDistance*1.001f)return false;
    double x=0,y=0;float loX=INFINITY,hiX=-INFINITY,loY=INFINITY,hiY=-INFINITY;
    for(std::size_t i=0;i<count;++i){const auto& v=vertices[i];if(!std::isfinite(v.x)||!std::isfinite(v.y)||!std::isfinite(v.z)||!std::isfinite(v.w)||std::fabs(v.w-1)>1e-5f||std::fabs(v.z-z)>.002f)return false;const float w=v.x*native[12]+v.y*native[13]+v.z*native[14]+native[15];
        if(!std::isfinite(w)||w<=1e-4f)return false;
        const float vx=(v.x*native[0]+v.y*native[1]+v.z*native[2]+native[3])/w,vy=(v.x*native[4]+v.y*native[5]+v.z*native[6]+native[7])/w;
        if(!std::isfinite(vx)||!std::isfinite(vy))return false;
        x+=vx;y+=vy;loX=std::min(loX,vx);hiX=std::max(hiX,vx);loY=std::min(loY,vy);hiY=std::max(hiY,vy);
    }
    float anchorX=float(x/count),anchorY=float(y/count);
    if(nativeAnchor&&clipAnchor){if(!Finite(*nativeAnchor))return false;anchorX=nativeAnchor->x;anchorY=nativeAnchor->y;}
    else if(nativeAnchor){const auto& a=*nativeAnchor;const float w=a.x*native[12]+a.y*native[13]+a.z*native[14]+native[15];
        if(!Finite(a)||!std::isfinite(w)||w<=1e-4f)return false;
        anchorX=(a.x*native[0]+a.y*native[1]+a.z*native[2]+native[3])/w;anchorY=(a.x*native[4]+a.y*native[5]+a.z*native[6]+native[7])/w;
    }
    // A close loot label must not expand across the headset viewport.
    const float aspectCorrection=float(width)/height*projection[0]/projection[5];
    if(!std::isfinite(aspectCorrection)||aspectCorrection<.1f||aspectCorrection>10.f)return false;
    const MarkerBounds own{loX,hiX,loY,hiY};const auto& bounds=reference?*reference:own;
    if(!std::isfinite(bounds.loX)||!std::isfinite(bounds.hiX)||!std::isfinite(bounds.loY)||!std::isfinite(bounds.hiY)||bounds.hiX<=bounds.loX||bounds.hiY<=bounds.loY)return false;
    const float scale=std::min({edgeGuide?.45f:.30f,(edgeGuide?.22f:.16f)/std::max((bounds.hiX-bounds.loX)*aspectCorrection,1e-5f),(edgeGuide?.10f:.075f)/std::max(bounds.hiY-bounds.loY,1e-5f)});
    float sx=scale*aspectCorrection,sy=scale;
    if(fixedLoot){
        // The game animates cash sprite size with distance/collection state.
        // Cancel that scale: the original square dollar artwork occupies a
        // constant two degrees in each eye, without growing under a player.
        constexpr float tangentDiameter=.03491013f;
        if(count!=4||hiX-loX<1e-7f||hiY-loY<1e-7f||!std::isfinite(lootRemoved)||lootRemoved<0||lootRemoved>=.999f)return false;
        const float fullHeight=(hiY-loY)/(1-lootRemoved);
        sx=tangentDiameter*projection[0]/(hiX-loX);sy=tangentDiameter*projection[5]/fullHeight;
        if(rasterSquareLoot)sy=tangentDiameter*projection[0]*width/(float(height)*fullHeight);
        anchorX=float(x/count);anchorY=loY+.5f*fullHeight;
    }
    if(centre&&!edgeGuide){
        const auto& v=vertices[0];
        const float w=v.x*native[12]+v.y*native[13]+v.z*native[14]+native[15];
        const float depth=(v.x*native[8]+v.y*native[9]+v.z*native[10]+native[11])/w;
        if(!WorldMarkerRows(native,eye,projection,world,*centre,anchorX,anchorY,sx/projection[0],sy/projection[5],depth,output))return false;
        if(captured)*captured=own;
        return true;
    }
    float nx=2*(point.x+.5f)/width-1,ny=1-2*(point.y+.5f)/height;
    if(edgeGuide){const float extent=std::max(std::fabs(nx),std::fabs(ny));if(extent<1e-5f)return false;nx*=.65f/extent;ny*=.65f/extent;}
    const float dx=nx-anchorX*sx,dy=ny-anchorY*sy;
    float rows[16];std::memcpy(rows,native,sizeof rows);
    for(unsigned i=0;i<4;++i){rows[i]=native[i]*sx+native[12+i]*dx;rows[4+i]=native[4+i]*sy+native[12+i]*dy;}
    for(float v:rows)if(!std::isfinite(v))return false;
    if(!NativeHudKL2Math::LevelRows(rows,eye,projection,nx,ny))return false;
    std::memcpy(output,rows,sizeof rows);if(captured)*captured=own;return true;
}
// ZGameplayTrackerDisplay chooses its stock edge art from cached monitor NDC.
// Recompute that UI-only cache from a fresh HMD view, before the native draw
// decides which icon to emit. Points beyond the readable border use arrows.
inline bool TrackerPosition(const CameraPose& head,const float* projection,Vec3 world,Vec3& output){
    if(!projection||!ValidatePose(head)||!Finite(world))return false;
    const auto d=Subtract(world,head.position);
    const float x=Dot(d,head.basis.right),y=Dot(d,head.basis.up),z=Dot(d,head.basis.forward);
    if(!std::isfinite(projection[0])||!std::isfinite(projection[5])||projection[0]<=0||projection[5]<=0)return false;
    float nx=x*projection[0],ny=y*projection[5];
    if(z>1e-4f){nx/=z;ny/=z;}
    else {const float extent=std::max(std::fabs(nx),std::fabs(ny));if(extent<1e-5f){nx=0;ny=-2;}else {nx*=2/extent;ny*=2/extent;}}
    if(!std::isfinite(nx)||!std::isfinite(ny))return false;
    const float extent=std::max(std::fabs(nx),std::fabs(ny));
    if(extent>.72f&&z>1e-4f){const float scale=std::min(10000.f,extent/.72f)/extent;nx*=scale;ny*=scale;}
    output={nx,ny,6};return true;
}
inline bool CoverRecord(unsigned record){return record>=3&&record<=8;}
}
