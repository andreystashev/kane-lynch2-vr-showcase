#pragma once
#include "native_reticle_kl2_math.hpp"
namespace NativeWeaponIconKL2Math {
using namespace NativeCameraMath;
struct Bounds {float loX=0,hiX=0,loY=0,hiY=0;};
// Project the native layout onto an actual world plane. The previous affine
// clip-space scaling could not follow pitch/translation without shearing its
// layers. All layers use the same reference and world axes, including W.
inline bool PlacePanel(const float* native,const NativeHudKL2Math::Vertex* vertices,std::size_t count,
    const CameraPose& eye,const float* p,Vec3 centre,Vec3 right,Vec3 up,float metres,float units,
    unsigned width,unsigned height,float* output,const Bounds* reference=nullptr,Bounds* captured=nullptr,bool ownedLayout=false,float pictureAspect=0,float maxHeight=0){
    float nearDistance=0;if(!native||!vertices||!count||count>8192||count%4||!p||!output||!width||!height||
        !ValidatePose(eye,.05f)||!Finite(centre)||!Finite(right)||!Finite(up)||
        !std::isfinite(metres)||metres<.03f||metres>.5f||!std::isfinite(units)||units<1||units>1000||
        std::fabs(Dot(right,right)-1)>.05f||std::fabs(Dot(up,up)-1)>.05f||std::fabs(Dot(right,up))>.05f||
        (!ownedLayout&&(!NativeHudKL2Math::MonitorProjection(native,nearDistance)||!NativeHudKL2Math::InterfacePlane(vertices,count,nearDistance))))return false;
    Bounds own{INFINITY,-INFINITY,INFINITY,-INFINITY};
    for(std::size_t n=0;n<count;++n){const auto& v=vertices[n];const float w=v.x*native[12]+v.y*native[13]+v.z*native[14]+native[15];if(!std::isfinite(w)||w<=0)return false;
        const float x=(v.x*native[0]+v.y*native[1]+v.z*native[2]+native[3])/w,y=(v.x*native[4]+v.y*native[5]+v.z*native[6]+native[7])/w;
        if(!std::isfinite(x)||!std::isfinite(y))return false;own.loX=std::min(own.loX,x);own.hiX=std::max(own.hiX,x);own.loY=std::min(own.loY,y);own.hiY=std::max(own.hiY,y);
    }
    if(captured)*captured=own;const auto& b=reference?*reference:own;const float dx=b.hiX-b.loX,dy=b.hiY-b.loY;
    if(!std::isfinite(dx)||!std::isfinite(dy)||dx<1e-5f||dy<1e-5f)return false;
    // A duplicated native slot supplies geometry for different pictures.
    // Preserve each resource's authored aspect instead of stretching the
    // short pistol silhouette over the selected rifle's original rectangle.
    if(maxHeight>0&&pictureAspect<=0)metres=std::min(metres,maxHeight*dx*width/(dy*height));
    const float sx=metres*units/dx;
    const float sy=pictureAspect>0?metres*units/(std::clamp(pictureAspect,1.f,6.f)*dy):sx*float(height)/width;
    const auto origin=Subtract(Subtract(Subtract(centre,eye.position),Scale(right,sx*(b.loX+b.hiX)*.5f)),Scale(up,sy*(b.loY+b.hiY)*.5f));
    float view[3][4]{},rows[16]{};
    const Vec3 axes[]={eye.basis.right,eye.basis.up,eye.basis.forward};
    for(unsigned k=0;k<3;++k)for(unsigned i=0;i<4;++i)view[k][i]=Dot(right,axes[k])*sx*native[i]+Dot(up,axes[k])*sy*native[4+i]+Dot(origin,axes[k])*native[12+i];
    const auto& first=vertices[0];const float oldW=first.x*native[12]+first.y*native[13]+first.z*native[14]+native[15];
    const float depth=(first.x*native[8]+first.y*native[9]+first.z*native[10]+native[11])/oldW;
    for(unsigned i=0;i<4;++i){rows[i]=view[0][i]*p[0]+view[1][i]*p[4]+view[2][i]*p[8]+native[12+i]*p[12];
        rows[4+i]=view[0][i]*p[1]+view[1][i]*p[5]+view[2][i]*p[9]+native[12+i]*p[13];
        rows[12+i]=view[0][i]*p[3]+view[1][i]*p[7]+view[2][i]*p[11]+native[12+i]*p[15];rows[8+i]=depth*rows[12+i];}
    for(float v:rows)if(!std::isfinite(v))return false;std::memcpy(output,rows,sizeof rows);return true;
}
inline bool Place(const float* native,const NativeHudKL2Math::Vertex* vertices,std::size_t count,
                  const CameraPose& eye,const float* projection,Vec3 centre,float metres,float units,
                  unsigned width,unsigned height,float* output,const Bounds* reference=nullptr,Bounds* captured=nullptr){
    float nearDistance=0;
    if(!native||!projection||!output||!vertices||!count||count>8192||count%4||!width||!height||!ValidatePose(eye,.05f)||!Finite(centre)||
       !std::isfinite(units)||units<1||units>1000||!std::isfinite(metres)||metres<.03f||metres>.5f||
       !NativeHudKL2Math::MonitorProjection(native,nearDistance)||!NativeHudKL2Math::InterfacePlane(vertices,count,nearDistance))return false;
    float loX=INFINITY,hiX=-INFINITY,loY=INFINITY,hiY=-INFINITY;
    for(std::size_t i=0;i<count;++i){const auto& v=vertices[i];
        const float w=v.x*native[12]+v.y*native[13]+v.z*native[14]+native[15];
        if(!std::isfinite(w)||w<=0)return false;
        const float x=(v.x*native[0]+v.y*native[1]+v.z*native[2]+native[3])/w;
        const float y=(v.x*native[4]+v.y*native[5]+v.z*native[6]+native[7])/w;
        if(!std::isfinite(x)||!std::isfinite(y)||std::fabs(x)>4||std::fabs(y)>4)return false;
        loX=(std::min)(loX,x);hiX=(std::max)(hiX,x);loY=(std::min)(loY,y);hiY=(std::max)(hiY,y);
    }
    if(captured)*captured={loX,hiX,loY,hiY};
    if(reference){loX=reference->loX;hiX=reference->hiX;loY=reference->loY;hiY=reference->hiY;}
    if(!std::isfinite(loX)||!std::isfinite(hiX)||!std::isfinite(loY)||!std::isfinite(hiY)||hiX-loX<1e-5f||hiY-loY<1e-5f)return false;
    const auto point=[&](Vec3 at,float& x,float& y){
        const auto d=Subtract(at,eye.position);const Vec3 c{Dot(d,eye.basis.right),Dot(d,eye.basis.up),Dot(d,eye.basis.forward)};
        const float w=c.x*projection[3]+c.y*projection[7]+c.z*projection[11]+projection[15];
        if(!std::isfinite(w)||w<=0)return false;
        x=(c.x*projection[0]+c.y*projection[4]+c.z*projection[8]+projection[12])/w;
        y=(c.x*projection[1]+c.y*projection[5]+c.z*projection[9]+projection[13])/w;
        return std::isfinite(x)&&std::isfinite(y)&&std::fabs(x)<4&&std::fabs(y)<4;
    };
    const float aspect=(hiX-loX)*width/((hiY-loY)*height);
    if(!std::isfinite(aspect)||aspect<.1f||aspect>10)return false;
    float x=0,y=0,edgeX=0,unused=0,edgeY=0;
    if(!point(centre,x,y)||!point(Add(centre,Scale(eye.basis.right,metres*units*.5f)),edgeX,unused)||
       !point(Add(centre,Scale(eye.basis.up,metres*units*.5f/aspect)),unused,edgeY))return false;
    const float sx=2*(edgeX-x)/(hiX-loX),sy=2*(edgeY-y)/(hiY-loY);
    if(!std::isfinite(sx)||!std::isfinite(sy)||sx<=0||sy<=0||sx>16||sy>16)return false;
    float rows[16];std::memcpy(rows,native,sizeof rows);
    const float dx=x-sx*(loX+hiX)*.5f,dy=y-sy*(loY+hiY)*.5f;
    for(unsigned i=0;i<4;++i){rows[i]=native[i]*sx+native[12+i]*dx;rows[4+i]=native[4+i]*sy+native[12+i]*dy;}
    for(float value:rows)if(!std::isfinite(value))return false;
    if(!NativeHudKL2Math::LevelRows(rows,eye,projection,x,y))return false;
    std::memcpy(output,rows,sizeof rows);return true;
}
}
