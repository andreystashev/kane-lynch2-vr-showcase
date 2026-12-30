#pragma once
#include "native_camera_math.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdint>

// Flat native UI is authored in monitor clip coordinates. Identical clip X/Y
// in asymmetric eye frusta are NOT the same viewing ray. Reproject that UI
// onto one head-local plane before the real shader upload, preserving native
// atlas/font geometry, alpha, clip W and native depth.
namespace NativeHudKL2Math {
struct Plane {
    float scaleX=1.f,scaleY=1.f,offsetX=0.f,offsetY=0.f;
    float tangentX=0.f,tangentY=0.f;
};
struct Rect {std::int32_t left=0,top=0,right=0,bottom=0;};
// KL2 draws monitor UI into full-size and reduced-resolution scene targets.
// Authorize only a complete viewport of a same-aspect target. Scissor pixels
// must be transformed in that target's dimensions, never IPC capture pixels.
inline bool SceneViewport(unsigned mainWidth,unsigned mainHeight,unsigned targetWidth,unsigned targetHeight,
                          unsigned x,unsigned y,unsigned width,unsigned height) {
    if(mainWidth<16||mainHeight<16||mainWidth>65536||mainHeight>65536||
       targetWidth<16||targetHeight<16||targetWidth>mainWidth||targetHeight>mainHeight||
       x||y||!width||!height||width>targetWidth||height>targetHeight||
       targetWidth-width>1||targetHeight-height>1)return false;
    const auto a=std::uint64_t(targetWidth)*mainHeight,b=std::uint64_t(targetHeight)*mainWidth;
    // Permit a single pixel of native integer render-size rounding.
    const auto error=a>b?a-b:b-a;
    return error<=std::max(mainWidth,mainHeight);
}
// Only for packets already proved by native producer, owner, slot, stamp and
// payload. KL2 also renders this UI in a centred letterbox on the main target.
// A partial atlas/shadow viewport cannot qualify through the generic UI path.
inline bool OwnedSceneViewport(unsigned mainWidth,unsigned mainHeight,unsigned targetWidth,unsigned targetHeight,
                               unsigned x,unsigned y,unsigned width,unsigned height){
    if(SceneViewport(mainWidth,mainHeight,targetWidth,targetHeight,x,y,width,height))return true;
    if(mainWidth<16||mainHeight<16||mainWidth>65536||mainHeight>65536||
       targetWidth!=mainWidth||targetHeight!=mainHeight||width<mainWidth/2||height<mainHeight/2||
       x>targetWidth||y>targetHeight||width>targetWidth-x||height>targetHeight-y)return false;
    const auto centred=[](unsigned margin,unsigned span,unsigned target){
        return std::abs(static_cast<int>(2*margin+span)-static_cast<int>(target))<=1;
    };
    return centred(x,width,targetWidth)&&centred(y,height,targetHeight);
}
inline bool PatchScissor(const Rect& source,unsigned width,unsigned height,const Plane& plane,Rect& output) {
    if(!width||!height||width>65536||height>65536||source.left<0||source.top<0||
       source.right<=source.left||source.bottom<=source.top||
       static_cast<unsigned>(source.right)>width||static_cast<unsigned>(source.bottom)>height||
       !std::isfinite(plane.scaleX)||!std::isfinite(plane.scaleY)||!std::isfinite(plane.offsetX)||
       !std::isfinite(plane.offsetY)||plane.scaleX<=0.f||plane.scaleY<=0.f)return false;
    if(plane.scaleX==1.f&&plane.scaleY==1.f&&plane.offsetX==0.f&&plane.offsetY==0.f){output=source;return true;}
    const auto x=[&](std::int32_t pixel){return ((2.0*pixel/width-1.0)*plane.scaleX+plane.offsetX+1.0)*width*.5;};
    const auto y=[&](std::int32_t pixel){return (1.0-((1.0-2.0*pixel/height)*plane.scaleY+plane.offsetY))*height*.5;};
    Rect next;
    next.left=static_cast<std::int32_t>(std::clamp(std::floor(x(source.left)),0.0,double(width)));
    next.right=static_cast<std::int32_t>(std::clamp(std::ceil(x(source.right)),0.0,double(width)));
    next.top=static_cast<std::int32_t>(std::clamp(std::floor(y(source.top)),0.0,double(height)));
    next.bottom=static_cast<std::int32_t>(std::clamp(std::ceil(y(source.bottom)),0.0,double(height)));
    if(next.left>=next.right||next.top>=next.bottom)return false;
    output=next;return true;
}

inline bool Build(const float fov[2][4],const float eyeOffset[3],unsigned eye,
                  float aspect,float distanceMetres,float coverage,Plane& output) {
    if(eye>1||!fov||!eyeOffset||!NativeCameraMath::ValidFov(fov[0])||
       !NativeCameraMath::ValidFov(fov[1])||!std::isfinite(aspect)||aspect<.5f||aspect>4.f||
       !std::isfinite(distanceMetres)||distanceMetres<.5f||distanceMetres>10.f||
       !std::isfinite(coverage)||coverage<.25f||coverage>.95f)return false;
    for(unsigned i=0;i<3;++i)
        if(!std::isfinite(eyeOffset[i])||std::fabs(eyeOffset[i])>.2f)return false;
    const float eyeDistance=distanceMetres+eyeOffset[2]; // tracking forward is -Z
    if(eyeDistance<.25f)return false;
    const float horizontal=std::min({fov[0][0],fov[0][1],fov[1][0],fov[1][1]})*coverage;
    const float vertical=std::min({fov[0][2],fov[0][3],fov[1][2],fov[1][3]})*coverage;
    Plane result;
    result.tangentY=std::min(vertical,horizontal/aspect);
    result.tangentX=result.tangentY*aspect;
    const float width=fov[eye][0]+fov[eye][1],height=fov[eye][2]+fov[eye][3];
    result.scaleX=2.f*result.tangentX*distanceMetres/(width*eyeDistance);
    result.scaleY=2.f*result.tangentY*distanceMetres/(height*eyeDistance);
    result.offsetX=(fov[eye][0]-fov[eye][1])/width-2.f*eyeOffset[0]/(width*eyeDistance);
    result.offsetY=(fov[eye][3]-fov[eye][2])/height-2.f*eyeOffset[1]/(height*eyeDistance);
    for(float value:{result.scaleX,result.scaleY,result.offsetX,result.offsetY,
                     result.tangentX,result.tangentY})if(!std::isfinite(value))return false;
    output=result;return true;
}

// Transform the complete authored layout, never separate draw batches. Moving
// columns independently made adjacent labels overlap and separated shadows.
// Apply after the fullscreen gate; hand/world packets have separate paths.
inline void ReadableLayout(Plane& plane){
    constexpr float scale=.70f;
    plane.scaleX*=scale;plane.scaleY*=scale;
    plane.tangentX*=scale;plane.tangentY*=scale;
}
inline void PanelLayout(Plane& plane,std::uint32_t vtable){
    // Roster shrinks towards its authored top-left corner; the middle intro
    // shrinks about its centre. Both retain the common readable HUD plane.
    const float scale=vtable==0x7BDF6C?.68f:.82f;
    if(vtable==0x7BDF6C){plane.offsetX-=plane.scaleX*(1-scale);plane.offsetY+=plane.scaleY*(1-scale);}
    plane.scaleX*=scale;plane.scaleY*=scale;
}

inline bool UprightBasis(const NativeCameraMath::CameraPose& eye,NativeCameraMath::Basis& output){
    using namespace NativeCameraMath;
    if(!ValidatePose(eye,.05f))return false;
    auto right=Cross({0,1,0},eye.basis.forward);float length=std::sqrt(Dot(right,right));
    if(length<1e-4f){right=eye.basis.right;right.y=0;length=std::sqrt(Dot(right,right));}
    if(!std::isfinite(length)||length<1e-4f)return false;
    right=Scale(right,1/length);output={eye.basis.forward,Cross(eye.basis.forward,right),right};return ValidateBasis(output,.05f);
}
// Rotate the entire authored layout about one anchor into a world-upright
// billboard. Frustum asymmetry and non-square projection are preserved; Z/W
// and the native material remain untouched. HMD view itself is never changed.
inline bool LevelRows(float* rows,const NativeCameraMath::CameraPose& eye,const float* projection,float anchorX,float anchorY){
    using namespace NativeCameraMath;Basis level;
    if(!rows||!projection||!UprightBasis(eye,level)||!std::isfinite(anchorX)||!std::isfinite(anchorY)||
       !std::isfinite(projection[0])||!std::isfinite(projection[5])||projection[0]<=0||projection[5]<=0)return false;
    const float a=Dot(level.right,eye.basis.right),b=Dot(level.up,eye.basis.right)*projection[0]/projection[5];
    const float c=Dot(level.right,eye.basis.up)*projection[5]/projection[0],d=Dot(level.up,eye.basis.up);
    float next[16];std::memcpy(next,rows,sizeof next);
    for(unsigned i=0;i<4;++i){const float x=rows[i]-rows[12+i]*anchorX,y=rows[4+i]-rows[12+i]*anchorY;
        next[i]=a*x+b*y+rows[12+i]*anchorX;next[4+i]=c*x+d*y+rows[12+i]*anchorY;}
    for(float value:next)if(!std::isfinite(value))return false;std::memcpy(rows,next,sizeof next);return true;
}
inline bool LevelScissor(Rect& rect,unsigned width,unsigned height,const NativeCameraMath::CameraPose& eye,const float* projection,float anchorX,float anchorY){
    if(!width||!height||rect.right<=rect.left||rect.bottom<=rect.top)return false;
    float rows[16]{};rows[0]=rows[5]=rows[10]=rows[15]=1;
    if(!LevelRows(rows,eye,projection,anchorX,anchorY))return false;
    double loX=INFINITY,loY=INFINITY,hiX=-INFINITY,hiY=-INFINITY;
    for(auto x:{rect.left,rect.right})for(auto y:{rect.top,rect.bottom}){
        const double nx=2.*x/width-1,ny=1-2.*y/height;
        const double px=(rows[0]*nx+rows[1]*ny+rows[3]+1)*width*.5,py=(1-rows[4]*nx-rows[5]*ny-rows[7])*height*.5;
        loX=std::min(loX,px);hiX=std::max(hiX,px);loY=std::min(loY,py);hiY=std::max(hiY,py);
    }
    Rect next{std::int32_t(std::clamp(std::floor(loX),0.,double(width))),std::int32_t(std::clamp(std::floor(loY),0.,double(height))),
              std::int32_t(std::clamp(std::ceil(hiX),0.,double(width))),std::int32_t(std::clamp(std::ceil(hiY),0.,double(height)))};
    if(next.right<=next.left||next.bottom<=next.top)return false;rect=next;return true;
}

// Native shader matrices are uploaded transposed: four dot-product rows.
// Composition in clip space also works when the matrix includes a local UI
// transform. No assumptions about native vertex coordinates or UI z are made.
inline bool PatchRows(float* rows,const Plane& plane) {
    if(!rows)return false;
    float result[16];std::memcpy(result,rows,sizeof(result));
    for(unsigned i=0;i<16;++i)if(!std::isfinite(result[i]))return false;
    for(unsigned i=0;i<4;++i) {
        result[i]=rows[i]*plane.scaleX+rows[12+i]*plane.offsetX;
        result[4+i]=rows[4+i]*plane.scaleY+rows[12+i]*plane.offsetY;
    }
    for(float value:result)if(!std::isfinite(value))return false;
    std::memcpy(rows,result,sizeof(result));return true;
}

// SpriteManager writes one six-index block per sorted quad. Draw groups and
// extra material passes retain that allocation's first index. Qualify only
// the quads belonging to this indexed draw, so a full-screen pause background
// cannot disable stereo correction for a separate text/material batch.
inline bool BatchRange(std::uint32_t firstIndex,std::uint32_t startIndex,
                       std::uint32_t primitiveCount,std::size_t sortedCount,
                       std::size_t& begin,std::size_t& end) {
    if(startIndex<firstIndex||!primitiveCount||primitiveCount%2)return false;
    const auto offset=std::uint64_t(startIndex)-firstIndex;
    if(offset%6)return false;
    const auto from=offset/6,count=std::uint64_t(primitiveCount)/2;
    if(from>=sortedCount||count>sortedCount-from)return false;
    begin=static_cast<std::size_t>(from);end=static_cast<std::size_t>(from+count);return true;
}

// Portable position extracted from the actual bound D3D vertex declaration;
// KL2 native SpriteManager source records are 32 bytes, with colour first.
struct Vertex {float x=0.f,y=0.f,z=0.f,w=1.f;};
inline bool WidenThinRule(float* rows,const Vertex* quad,std::size_t count,unsigned width,unsigned height) {
    if(!rows||!quad||count!=4||!width||!height)return false;
    float low[2]={INFINITY,INFINITY},high[2]={-INFINITY,-INFINITY};
    for(unsigned i=0;i<4;++i){
        const auto& p=quad[i];
        const float w=rows[12]*p.x+rows[13]*p.y+rows[14]*p.z+rows[15]*p.w;
        if(!std::isfinite(w)||w<=0)return false;
        for(unsigned axis=0;axis<2;++axis){
            const float* r=rows+4*axis;
            const float v=(r[0]*p.x+r[1]*p.y+r[2]*p.z+r[3]*p.w)/w;
            if(!std::isfinite(v))return false;
            low[axis]=std::min(low[axis],v);high[axis]=std::max(high[axis],v);
        }
    }
    const float px[2]={(high[0]-low[0])*width*.5f,(high[1]-low[1])*height*.5f};
    const unsigned axis=px[0]<px[1]?0:1;
    if(px[axis]<.001f||px[axis]>=1.5f||px[1-axis]<12.f||px[1-axis]<10.f*px[axis])return false;
    const float scale=1.5f/px[axis],mid=(low[axis]+high[axis])*.5f;
    for(unsigned i=0;i<4;++i)rows[4*axis+i]=scale*rows[4*axis+i]+(1.f-scale)*mid*rows[12+i];
    return true;
}
// The actual bound transposed projection must be a centred monitor frustum.
// Its native near distance is measured from the current matrix, not borrowed
// from another title or inferred from the unrelated animated fog payload.
inline bool MonitorProjection(const float* rows,float& nearDistance) {
    if(!rows)return false;
    for(unsigned i=0;i<16;++i)if(!std::isfinite(rows[i]))return false;
    for(unsigned i:{1u,2u,3u,4u,6u,7u,8u,9u,12u,13u,15u})
        if(std::fabs(rows[i])>1e-5f)return false;
    if(rows[0]<=.05f||rows[0]>=20.f||rows[5]<=.05f||rows[5]>=20.f||
       std::fabs(rows[10]-1.f)>1e-5f||std::fabs(rows[14]-1.f)>1e-5f||
       rows[11]>-.1f||rows[11]<-20.f)return false;
    nearDistance=-rows[11];return true;
}
inline bool InterfacePlane(const Vertex* vertices,std::size_t count,float nearDistance) {
    if(!vertices||!count||count%4||!std::isfinite(nearDistance)||nearDistance<=0.f)return false;
    const float z=vertices[0].z;
    if(!std::isfinite(z)||z<=nearDistance*1.001f||z>nearDistance*8.f)return false;
    bool visible=false;
    for(std::size_t i=0;i<count;i+=4) {
        float minX=vertices[i].x,maxX=minX,minY=vertices[i].y,maxY=minY;
        for(unsigned j=0;j<4;++j) {
            const auto& v=vertices[i+j];
            if(!std::isfinite(v.x)||!std::isfinite(v.y)||!std::isfinite(v.z)||
               !std::isfinite(v.w)||std::fabs(v.w-1.f)>1e-5f||std::fabs(v.z-z)>.002f)return false;
            minX=std::min(minX,v.x);maxX=std::max(maxX,v.x);minY=std::min(minY,v.y);maxY=std::max(maxY,v.y);
        }
        visible=visible||(maxX-minX>1e-7f&&maxY-minY>1e-7f);
    }
    return visible;
}
inline bool FullScreenQuad(const Vertex* quad,const float* rows) {
    if(!quad||!rows)return false;
    float minX=1e9f,maxX=-1e9f,minY=1e9f,maxY=-1e9f;
    for(unsigned vertex=0;vertex<4;++vertex) {
        const auto& p=quad[vertex];
        const float w=p.x*rows[12]+p.y*rows[13]+p.z*rows[14]+p.w*rows[15];
        if(!std::isfinite(w)||w<=1e-6f)return false;
        const float x=(p.x*rows[0]+p.y*rows[1]+p.z*rows[2]+p.w*rows[3])/w;
        const float y=(p.x*rows[4]+p.y*rows[5]+p.z*rows[6]+p.w*rows[7])/w;
        if(!std::isfinite(x)||!std::isfinite(y))return false;
        minX=std::min(minX,x);maxX=std::max(maxX,x);
        minY=std::min(minY,y);maxY=std::max(maxY,y);
    }
    return minX<=-.95f&&maxX>=.95f&&minY<=-.95f&&maxY>=.95f;
}
}
