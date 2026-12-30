#pragma once
#include "native_camera_math.hpp"
#include <algorithm>
#include <cstdint>
#include <vector>

// These markers begin with native world positions, not monitor HUD positions.
// Each actual eye projects the same world point exactly once.
namespace NativeWorldMarkersKL2 {
using namespace NativeCameraMath;
enum class Kind {Hit,Direction};
struct Marker {Vec3 world{};std::uint32_t color=0xFFFFFFFFu;Kind kind=Kind::Hit;};
struct Identity {std::uintptr_t player=0;std::uint32_t tick=0,scene=0;unsigned count=0;bool replaced=false;};
inline bool Fresh(const Identity& token,std::uintptr_t player,std::uint32_t scene,std::uint32_t now,
                  unsigned maximum,bool requireReplaced=true) {
    return player&&token.player==player&&scene&&token.scene==scene&&now-token.tick<=200&&
        token.count<=maximum&&(!requireReplaced||token.replaced);
}
inline std::uint32_t HitColor(float life,float duration) {
    if(!std::isfinite(life)||!std::isfinite(duration)||life<=0||duration<=0)return 0;
    const auto alpha=static_cast<std::uint32_t>(std::clamp(life/duration,0.f,1.f)*255.f);
    return (alpha<<24)|0xFFFFFFu;
}
struct Pixel {float x=0,y=0;bool clamped=false;};
struct Vertex {float x=0,y=0,z=0,rhw=1;std::uint32_t color=0;};
inline bool Project(const CameraPose& eye,const float* projection,unsigned width,unsigned height,
                    const Marker& marker,Pixel& out) {
    if(!projection||!width||!height||width>16384||height>16384||!ValidatePose(eye)||!Finite(marker.world))return false;
    for(unsigned i=0;i<16;++i)if(!std::isfinite(projection[i]))return false;
    const auto d=Subtract(marker.world,eye.position);
    const Vec3 p{Dot(d,eye.basis.right),Dot(d,eye.basis.up),Dot(d,eye.basis.forward)};
    const float x=p.x*projection[0]+p.y*projection[4]+p.z*projection[8]+projection[12];
    const float y=p.x*projection[1]+p.y*projection[5]+p.z*projection[9]+projection[13];
    const float w=p.x*projection[3]+p.y*projection[7]+p.z*projection[11]+projection[15];
    if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(w))return false;
    float nx=0,ny=0;bool clamp=false;
    if(w>1e-4f){nx=x/w;ny=y/w;}
    else {
        if(marker.kind!=Kind::Direction)return false;
        nx=p.x;ny=p.y;
        if(std::fabs(nx)+std::fabs(ny)<1e-4f)ny=-1;
        clamp=true;
    }
    if(marker.kind==Kind::Hit&&(std::fabs(nx)>1.05f||std::fabs(ny)>1.05f))return false;
    if(marker.kind==Kind::Direction) {
        const float extent=std::max(std::fabs(nx),std::fabs(ny));
        if(clamp||extent>.9f){if(extent<1e-5f)return false;nx*=.9f/extent;ny*=.9f/extent;clamp=true;}
    }
    if(!std::isfinite(nx)||!std::isfinite(ny))return false;
    out={(nx+1)*float(width)*.5f-.5f,(1-ny)*float(height)*.5f-.5f,clamp};return true;
}
inline void Segment(float ax,float ay,float bx,float by,float thick,std::uint32_t color,std::vector<Vertex>& out) {
    const float dx=bx-ax,dy=by-ay,length=std::hypot(dx,dy);if(length<1e-5f)return;
    const float x=-dy*thick*.5f/length,y=dx*thick*.5f/length;
    const Vertex a{ax+x,ay+y,0,1,color},b{bx+x,by+y,0,1,color},c{bx-x,by-y,0,1,color},d{ax-x,ay-y,0,1,color};
    out.insert(out.end(),{a,b,c,a,c,d});
}
inline bool Glyph(const CameraPose& eye,const float* p,unsigned width,unsigned height,const Marker& m,std::vector<Vertex>& out) {
    if(m.kind!=Kind::Hit)return false; // Hide navigation triangles in VR.
    Pixel pixel;if(!Project(eye,p,width,height,m,pixel))return false;
    // The compositor maps image pixels back to eye tangents. A square
    // glyph in a wide backbuffer can be tall in the headset.
    const float scaleX=float(width)*p[0],scaleY=float(height)*p[5];
    if(scaleX<=0||scaleY<=0)return false;
    const float ratio=scaleX/scaleY;
    if(!std::isfinite(ratio)||ratio<.1f||ratio>10.f)return false;
    const float size=std::clamp(float(height)*.002f,2.5f,6.f);
    const auto first=out.size();
    Segment(-size,-size,size,size,1.f,m.color,out);
    Segment(-size,size,size,-size,1.f,m.color,out);
    for(auto i=first;i<out.size();++i){
        out[i].x=pixel.x+out[i].x*ratio;
        out[i].y=pixel.y+out[i].y;
    }
    return true;
}
}
