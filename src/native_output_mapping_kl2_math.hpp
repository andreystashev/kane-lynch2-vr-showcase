#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

// Native output can place a complete tracked view inside a letterboxed or
// pillarboxed backbuffer. Describe that placement to the compositor without
// changing the native projection, image pixels or the user's game settings.
namespace NativeOutputMappingKL2Math {
struct Rect {std::int32_t left=0,top=0,right=0,bottom=0;};

// FOV entries are positive left/right/up/down tangents. The destination must
// describe the entire rendered view, not a cropped source or an arbitrary UI
// blit. Its native ownership and successful copy are qualified by the caller.
// Failure preserves output; full-buffer placement preserves every input bit.
inline bool PlanOutputFov(const float renderFov[4],std::uint32_t bufferWidth,
                          std::uint32_t bufferHeight,const Rect& destination,float outputFov[4]) {
    if(!renderFov||!outputFov||!bufferWidth||!bufferHeight||
       destination.left<0||destination.top<0||destination.right<=destination.left||
       destination.bottom<=destination.top||
       std::uint32_t(destination.right)>bufferWidth||std::uint32_t(destination.bottom)>bufferHeight)return false;
    for(unsigned i=0;i<4;++i)
        if(!std::isfinite(renderFov[i])||renderFov[i]<=0.f||renderFov[i]>10.f)return false;
    float planned[4];std::memcpy(planned,renderFov,sizeof(planned));
    const auto axis=[&](unsigned first,unsigned second,std::uint32_t extent,
                        std::int32_t begin,std::int32_t end) {
        if(begin==0&&std::uint32_t(end)==extent)return true;
        const double fullSpan=(double(renderFov[first])+renderFov[second])*extent/(double(end)-begin);
        const double a=renderFov[first]+double(begin)/extent*fullSpan;
        const double b=renderFov[second]+(double(extent)-end)/extent*fullSpan;
        if(!std::isfinite(a)||!std::isfinite(b)||a<=0.||b<=0.||a>10.||b>10.)return false;
        planned[first]=static_cast<float>(a);planned[second]=static_cast<float>(b);
        return std::isfinite(planned[first])&&std::isfinite(planned[second])&&
               planned[first]>0.f&&planned[second]>0.f;
    };
    if(!axis(0,1,bufferWidth,destination.left,destination.right)||
       !axis(2,3,bufferHeight,destination.top,destination.bottom))return false;
    std::memcpy(outputFov,planned,sizeof(planned));return true;
}

// Late overlays draw directly into the full output buffer, after the native
// image copy. Map their row-major, row-vector projection into the same image
// rectangle. Z and W columns remain untouched: depth and perspective divide
// retain their native values. This is a local overlay projection only.
inline bool PlanOutputProjection(const float renderProjection[16],std::uint32_t bufferWidth,
                                 std::uint32_t bufferHeight,const Rect& destination,float outputProjection[16]) {
    if(!renderProjection||!outputProjection||!bufferWidth||!bufferHeight||
       destination.left<0||destination.top<0||destination.right<=destination.left||
       destination.bottom<=destination.top||
       std::uint32_t(destination.right)>bufferWidth||std::uint32_t(destination.bottom)>bufferHeight)return false;
    for(unsigned i=0;i<16;++i)if(!std::isfinite(renderProjection[i]))return false;
    float planned[16];std::memcpy(planned,renderProjection,sizeof(planned));
    const auto column=[&](unsigned index,double scale,double offset) {
        for(unsigned row=0;row<4;++row){
            const unsigned at=row*4+index;
            const double value=scale*renderProjection[at]+offset*renderProjection[row*4+3];
            if(!std::isfinite(value)||std::fabs(value)>std::numeric_limits<float>::max())return false;
            planned[at]=static_cast<float>(value);
        }
        return true;
    };
    if(destination.left!=0||std::uint32_t(destination.right)!=bufferWidth){
        const double scale=(double(destination.right)-destination.left)/bufferWidth;
        const double offset=(double(destination.left)+destination.right)/bufferWidth-1.;
        if(!column(0,scale,offset))return false;
    }
    if(destination.top!=0||std::uint32_t(destination.bottom)!=bufferHeight){
        const double scale=(double(destination.bottom)-destination.top)/bufferHeight;
        const double offset=1.-(double(destination.top)+destination.bottom)/bufferHeight;
        if(!column(1,scale,offset))return false;
    }
    std::memcpy(outputProjection,planned,sizeof(planned));return true;
}
} // namespace NativeOutputMappingKL2Math
