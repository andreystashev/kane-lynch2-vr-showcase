#pragma once
#include "native_camera_math.hpp"
#include <array>
#include <algorithm>
#include <cstdint>
namespace AimRayMath {
using namespace NativeCameraMath;
constexpr std::uint32_t BeamColour=0x38E83232,BeamEndColour=0x28E83232,CompareColour=0x35FFB347,HitColour=0x90F03C3C;
constexpr float MaximumMuzzlePreviewMetres=.75f;
struct Vertex {float x=0,y=0,z=0;std::uint32_t colour=0;};
struct Geometry {std::array<Vertex,12> lines{};std::array<Vertex,36> dot{};unsigned lineVertices=0,dotVertices=0;};
// The last 36 vertices form a unit disc at z=1. Ribbons occupy the
// preceding 0, 6 or 12 vertices, so both fit a single triangle list.
inline constexpr auto UnitBatch(){
    constexpr float h=.8660254037844386f;
    constexpr float ring[12][2]={{1,0},{h,.5f},{.5f,h},{0,1},{-.5f,h},{-h,.5f},
        {-1,0},{-h,-.5f},{-.5f,-h},{0,-1},{.5f,-h},{h,-.5f}};
    std::array<Vertex,48> batch{};
    for(unsigned i=0;i<12;++i){
        const unsigned j=(i+1)%12;
        batch[12+i*3]={0,0,1,HitColour};
        batch[13+i*3]={ring[i][0],ring[i][1],1,HitColour};
        batch[14+i*3]={ring[j][0],ring[j][1],1,HitColour};
    }
    return batch;
}
inline constexpr auto Template=UnitBatch();
struct SpotTransform {
    Vec3 centre{0,0,1};
    float rx=1,ry=1;
    // D3D's row-vector WORLD matrix uses (rx,0,0), (0,ry,0), centre.
    // Keep the actual Z of each ribbon corner for perspective and clipping.
    Vertex Local(Vertex v)const{
        const float z=v.z/centre.z;
        return {(v.x-z*centre.x)/rx,(v.y-z*centre.y)/ry,z,v.colour};
    }
    Vertex Camera(Vertex v)const{
        return {v.x*rx+v.z*centre.x,v.y*ry+v.z*centre.y,v.z*centre.z,v.colour};
    }
};
inline bool Unit(Vec3 input,Vec3& result){const float n=Dot(input,input);
    if(!Finite(input)||!std::isfinite(n)||n<.81f||n>1.21f)return false;result=Scale(input,1.f/std::sqrt(n));return true;}
// A caller must supply a fresh native collision certificate. Geometry cannot
// turn a hard beam range (or a previous projectile contact) into a hit point.
inline bool OnRay(Vec3 muzzle,Vec3 direction,Vec3 point,float units,float& distance){
    Vec3 axis;if(!Unit(direction,axis)||!Finite(muzzle)||!Finite(point)||!std::isfinite(units)||units<1||units>1000)return false;
    const auto delta=Subtract(point,muzzle);const float along=Dot(delta,axis);
    const auto lateral=Subtract(delta,Scale(axis,along));
    if(!std::isfinite(along)||along<=.001f*units||along>100.001f*units||Dot(lateral,lateral)>.0001f*units*units)return false;
    distance=along;return true;
}
inline Geometry Build(const CameraPose& eye,const float* projection,Vec3 muzzle,Vec3 shot,Vec3 wrist,
                      float units,unsigned width,unsigned height,const Vec3* nativeHit=nullptr,float muzzlePreviewMetres=0,SpotTransform* gpu=nullptr){
    if(gpu)*gpu={};
    Geometry out;Vec3 axis,compare;
    if(!ValidatePose(eye,.05f)||!projection||!Unit(shot,axis)||!Unit(wrist,compare)||!Finite(muzzle)||
       !std::isfinite(units)||units<1||units>1000||!width||!height)return out;
    for(unsigned i=0;i<16;++i)if(!std::isfinite(projection[i]))return out;
    const auto camera=[&](Vec3 p){const auto d=Subtract(p,eye.position);return Vec3{Dot(d,eye.basis.right),Dot(d,eye.basis.up),Dot(d,eye.basis.forward)};};
    float hitDistance=0;const bool hit=nativeHit&&OnRay(muzzle,axis,*nativeHit,units,hitDistance);
    const float preview=std::clamp(muzzlePreviewMetres,0.f,MaximumMuzzlePreviewMetres)*units;
    if(!hit&&(!std::isfinite(preview)||preview<=0))return out;
    const auto line=[&](Vec3 endpoint,std::uint32_t startColour,std::uint32_t endColour){
        Vec3 a=camera(muzzle),b=camera(endpoint);
        const float nearZ=.06f*units;
        if(!Finite(a)||!Finite(b)||projection[0]<=.01f||projection[5]<=.01f||(a.z<nearZ&&b.z<nearZ))return;
        if(a.z<nearZ){a=Add(a,Scale(Subtract(b,a),(nearZ-a.z)/(b.z-a.z)));a.z=nearZ;}
        if(b.z<nearZ){b=Add(b,Scale(Subtract(a,b),(nearZ-b.z)/(a.z-b.z)));b.z=nearZ;}
        const float dx=(b.x/b.z-a.x/a.z)*projection[0]*width,dy=(b.y/b.z-a.y/a.z)*projection[5]*height;
        const float length=std::sqrt(dx*dx+dy*dy);
        if(!std::isfinite(length)||length<1e-4f)return;
        // A small angular ribbon survives resolution changes; a subpixel floor
        // avoids D3D9's one-pixel line rasterizer and its unstable edge coverage.
        const float half=std::max(.65f,float(height)*.00055f);
        const float nx=-dy/length,ny=dx/length;
        const auto corner=[&](Vec3 p,float sign,std::uint32_t colour){return Vertex{p.x+sign*nx*half*2*p.z/(width*projection[0]),
            p.y+sign*ny*half*2*p.z/(height*projection[5]),p.z,colour};};
        const auto al=corner(a,-1,startColour),ar=corner(a,1,startColour),bl=corner(b,-1,endColour),br=corner(b,1,endColour);
        for(const auto& vertex:{al,ar,br,al,br,bl})out.lines[out.lineVertices++]=vertex;
    };
    // End at the certificate itself, including its bounded sub-centimetre
    // lateral tolerance; projecting it back onto the axis separates line/dot.
    line(hit?*nativeHit:Add(muzzle,Scale(axis,preview)),BeamColour,BeamEndColour);
    if(Dot(axis,compare)<.99999f)line(Add(muzzle,Scale(compare,hit?hitDistance:preview)),CompareColour,CompareColour);
    if(hit){const auto centre=camera(*nativeHit);const float nearZ=.06f*units;
        if(centre.z>=nearZ&&projection[0]>.01f&&projection[5]>.01f){
            // A small angular spot survives downsampling to the headset.
            // The pixel floor applies only at low render resolutions.
            const float radius=(std::max)(3.f,float(height)*.00165f);
            const float rx=radius*2.f*centre.z/(width*projection[0]);
            const float ry=radius*2.f*centre.z/(height*projection[5]);
            if(!Finite(centre)||!std::isfinite(rx)||!std::isfinite(ry))return out;
            if(!(rx>0&&ry>0))return out;
            const SpotTransform transform{centre,rx,ry};
            if(gpu){
                for(unsigned i=0;i<out.lineVertices;++i){
                    const auto local=transform.Local(out.lines[i]);
                    if(!Finite(Vec3{local.x,local.y,local.z}))return {};
                    out.lines[i]=local;
                }
                *gpu=transform;
            }else{
                for(unsigned i=0;i<36;++i)out.dot[i]=transform.Camera(Template[12+i]);
            }
            out.dotVertices=36;
        }
    }
    return out;
}
}
