#pragma once
#include "native_camera_math.hpp"
#include <algorithm>
namespace NativeHeadClearanceKL2Math {
using namespace NativeCameraMath;
struct State {bool valid=false,contact=false,fitted=false;Vec3 previous{},point{},outward{};};
struct Surface {bool valid=false;Vec3 point{},outward{};std::uintptr_t carrier=0;CameraPose carrierFrame{};};
inline bool Behind(const Surface& s,Vec3 eye,float units,float* signedSide=nullptr){
    if(!s.valid||!Finite(s.point)||!Finite(s.outward)||!Finite(eye)||!std::isfinite(units)||units<1||units>1000||
       std::fabs(Dot(s.outward,s.outward)-1.f)>.01f)return false;
    const float side=Dot(Subtract(eye,s.point),s.outward);if(signedSide)*signedSide=side/units;
    return side<-.005f*units;
}
inline float Length(Vec3 p){return std::sqrt(Dot(p,p));}
inline bool Unit(Vec3 p,Vec3& output){const float length=Length(p);if(!Finite(p)||length<.00001f)return false;output=Scale(p,1.f/length);return true;}
template<class Trace>bool FitPlane(Vec3 start,Vec3 end,float fraction,float units,Trace trace,State& plane){
    const auto delta=Subtract(end,start);const float distance=Length(delta);
    plane.point=Add(start,Scale(delta,fraction));plane.fitted=false;
    if(!Unit(Scale(delta,-1),plane.outward))return false;
    Vec3 tangent,vertical;
    if((!Unit(Cross(delta,{0,1,0}),tangent)&&!Unit(Cross(delta,{1,0,0}),tangent))||
       !Unit(Cross(delta,tangent),vertical))return false;
    const Vec3 offsets[]={Scale(tangent,.015f*units),Scale(vertical,.015f*units)};Vec3 points[2];
    for(unsigned i=0;i<2;++i){
        float hit=1;auto offset=offsets[i];
        if(!trace(Add(start,offset),Add(end,offset),hit))return false;
        if(hit>=1){offset=Scale(offset,-1);if(!trace(Add(start,offset),Add(end,offset),hit))return false;}
        if(hit>=1)return true;
        points[i]=Add(Add(start,offset),Scale(delta,hit));
    }
    Vec3 normal;
    if(Unit(Cross(Subtract(points[0],plane.point),Subtract(points[1],plane.point)),normal)&&std::fabs(Dot(normal,delta))/distance>.15f){
        if(Dot(normal,delta)>0)normal=Scale(normal,-1);
        plane.outward=normal;plane.fitted=true;
    }
    return true;
}
template<class Trace>bool Ahead(Vec3 eye,Vec3 advance,float units,Trace trace,State& plane){
    const auto end=Add(eye,advance);float fraction=1;
    return trace(eye,end,fraction)&&(fraction>=1||FitPlane(eye,end,fraction,units,trace,plane));
}
inline bool WallCorrection(const Surface& wall,Vec3 eye,float units,Vec3& correction){
    if(!wall.valid||wall.carrier||std::fabs(wall.outward.y)>.35f)return false;
    Vec3 horizontal;
    if(!Unit({wall.outward.x,0,wall.outward.z},horizontal))return false;
    const float side=Dot(Subtract(eye,wall.point),wall.outward);
    const float shift=(.075f*units-side)/Dot(horizontal,wall.outward);
    if(!std::isfinite(shift)||shift<0||shift>.20f*units)return false;
    correction=Scale(horizontal,shift);return true;
}
// Track only motion of the actual eye. A remembered surface is revalidated
// from a local outside witness projected alongside the current head, so going
// around a doorway releases it without returning to an invisible actor.
template<class Trace>bool Probe(State& state,Vec3 eye,float units,Trace trace,float& fade,bool& penetrated,bool proximity=true){
    if(!Finite(eye)||!std::isfinite(units)||units<1||units>1000)return false;
    auto next=state;if(next.valid&&Length(Subtract(eye,next.previous))>.75f*units)next={};float target=0;bool inside=false;
    const auto ray=[&](Vec3 a,Vec3 b,float& f){return trace(a,b,f)&&std::isfinite(f)&&f>=0&&f<=1;};
    if(next.valid&&!next.contact){
        const auto delta=Subtract(eye,next.previous);const float distance=Length(delta);
        if(distance>.001f*units&&distance<.75f*units){float fraction=1;
            if(!ray(next.previous,eye,fraction))return false;
            if(fraction<1){
                // Three nearby contacts distinguish the wall plane from the
                // approach direction, including a diagonal or a doorway.
                if(!FitPlane(next.previous,eye,fraction,units,ray,next))return false;
                next.contact=true;
            }
        }
    }
    if(next.contact){
        const float side=Dot(Subtract(eye,next.point),next.outward);
        if(side>=.10f*units)next.contact=false;
        else{
            const auto witness=Add(eye,Scale(next.outward,(std::max)(0.f,.03f*units-side)));
            const auto probeEnd=Add(eye,Scale(next.outward,-(std::max)(0.f,side+.008f*units)));
            float fraction=1;
            if(!ray(witness,probeEnd,fraction))return false;
            if(fraction<1){
                const auto hit=Add(witness,Scale(Subtract(probeEnd,witness),fraction));
                // A different surface around a corner cannot keep an old
                // plane alive merely because some other wall intersects ray.
                if(proximity&&std::fabs(Dot(Subtract(hit,next.point),next.outward))>.015f*units){next.contact=false;next.fitted=false;}
                else if(side<.015f*units){inside=proximity?(next.fitted&&side<-.005f*units):side<0;target=inside?1.f:(proximity?.55f:.8f);}
            }
            else next.contact=false;
        }
    }
    if(proximity){
    const Vec3 directions[]={{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};float nearest=.08f;
    for(auto direction:directions){float fraction=1;if(!ray(eye,Add(eye,Scale(direction,.08f*units)),fraction))return false;
        nearest=(std::min)(nearest,fraction*.08f);}
    const float p=std::clamp((.065f-nearest)/.04f,0.f,1.f);target=(std::max)(target,.55f*p*p*(3.f-2.f*p));
    if(!inside)target=(std::min)(.55f,target);
    }
    next.valid=true;next.previous=eye;state=next;fade=target;penetrated=inside;return true;
}
}
