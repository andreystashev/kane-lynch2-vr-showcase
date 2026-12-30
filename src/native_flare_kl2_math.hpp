#pragma once
#include "native_camera_math.hpp"
#include <cstdint>
#include <cstring>
#include <vector>
namespace NativeFlareKL2Math {
inline bool PatchAtlas(const void* bytes,std::size_t size,unsigned offsetRegister,std::vector<std::uint32_t>& output){
    if(!bytes||size<64||size>4096||size%4||offsetRegister>1)return false;
    std::vector<std::uint32_t> code(size/4);std::memcpy(code.data(),bytes,size);
    if(code.front()!=0xFFFF0300||code.back()!=65535)return false;
    const std::uint32_t wanted[]={0x04000004,0x80030000,0x90E40001,0x80000000,0xA0E40000+offsetRegister};
    const std::uint32_t replacement[]={0x02000001,0x80030007,0xA0EE0006,
        0x03000002,0x80030006,0x90E40001,0x80000007,
        0x0400005A,0x80010000,0x80E40006,0xA0E40006,0x80550007,
        0x0400005A,0x80020000,0x80E40006,0xA0E40007,0x80550007,
        0x0300000B,0x80030000,0x80E40000,0xA0AA0007,
        0x0300000A,0x80030000,0x80E40000,0xA0FF0007,
        0x04000004,0x80030000,0x80E40000,0x80550007,0xA0E40000+offsetRegister};
    std::size_t match=0;unsigned matches=0;
    for(std::size_t at=1;at<code.size();){const auto t=code[at];if(t==65535)break;
        const auto n=(t&65535)==65534?1+((t>>16)&32767):1+((t>>24)&15);
        if(n<2||n>code.size()-at)return false;if(n==5&&!std::memcmp(code.data()+at,wanted,sizeof wanted)){match=at;++matches;}at+=n;
    }if(matches!=1)return false;
    code.erase(code.begin()+match,code.begin()+match+5);code.insert(code.begin()+match,std::begin(replacement),std::end(replacement));output=std::move(code);return true;
}
// Level both the atlas and the procedural streak coordinates. The original
// bloom/depth sample coordinates and shade vector are left untouched.
inline bool Patch(const void* bytes,std::size_t size,std::vector<std::uint32_t>& output){
    if(!bytes||size<64||size>4096||size%4)return false;
    const std::uint32_t wanted[]={0x04000004,0x80030000,0x90E40000,0x80000000,0xA0E40002};
    const std::uint32_t replacement[]={
        0x02000001,0x80030007,0xA0EE0006, // keep -.5/.5 in temps: one constant register per instruction
        0x03000002,0x80030006,0x90E40000,0x80000007,
        0x0400005A,0x80010000,0x80E40006,0xA0E40006,0x80550007,
        0x0400005A,0x80020000,0x80E40006,0xA0E40007,0x80550007,
        0x0300000B,0x80030000,0x80E40000,0xA0AA0007, // clamp inside this atlas tile
        0x0300000A,0x80030000,0x80E40000,0xA0FF0007,
        0x04000004,0x80030000,0x80E40000,0x80550007,0xA0E40002};
    const std::uint32_t shape[]={0x03000002,0x80030002,0x80EE0001,0x80EE0001};
    const std::uint32_t levelShape[]={
        0x02000001,0x80040007,0xA0AA0004, // SM3 permits one constant source register per instruction
        0x0400005A,0x80010002,0x80EE0001,0xA0E40006,0x80AA0007,
        0x0400005A,0x80020002,0x80EE0001,0xA0E40007,0x80AA0007,
        0x03000002,0x80030002,0x80E40002,0x80E40002};
    std::vector<std::uint32_t> code(size/4);std::memcpy(code.data(),bytes,size);
    if(code.front()!=0xFFFF0300||code.back()!=0x0000FFFF)return false;
    std::size_t match=0,shapeMatch=0;unsigned matches=0,shapes=0;
    for(std::size_t at=1;at<code.size();){const auto token=code[at],op=token&65535u;
        if(token==0xFFFF)break;
        const auto step=op==0xFFFE?1+((token>>16)&32767u):1+((token>>24)&15u);
        if(step<2||step>code.size()-at)return false;
        if(step==5&&!std::memcmp(code.data()+at,wanted,sizeof wanted)){match=at;++matches;}
        if(step==4&&!std::memcmp(code.data()+at,shape,sizeof shape)){shapeMatch=at;++shapes;}
        at+=step;
    }
    if(matches!=1||shapes!=1||shapeMatch<match+5)return false;
    code.erase(code.begin()+shapeMatch,code.begin()+shapeMatch+4);code.insert(code.begin()+shapeMatch,std::begin(levelShape),std::end(levelShape));
    code.erase(code.begin()+match,code.begin()+match+5);code.insert(code.begin()+match,std::begin(replacement),std::end(replacement));
    output=std::move(code);return true;
}
// Screen-space derivative of a world-vertical line through the light.
// Off-axis lights also depend on pitch: the world vertical vanishing point
// is not generally above the middle of the render target.
inline bool ProjectedUp(const NativeCameraMath::CameraPose& eye,const float* p,float nx,float ny,float& cosine,float& sine){
    if(!p||p[0]<=.01f||p[5]<=.01f)return false;
    const float r=eye.basis.right.y,u=eye.basis.up.y,f=eye.basis.forward.y;
    const float w=r*p[3]+u*p[7]+f*p[11];
    const float x=(r*p[0]+u*p[4]+f*p[8]-nx*w)/p[0];
    const float y=(r*p[1]+u*p[5]+f*p[9]-ny*w)/p[5];
    const float length=std::hypot(x,y);
    if(!std::isfinite(length)||length<.001f)return false;
    cosine=y/length;sine=x/length;
    return true;
}
inline bool Constants(const NativeCameraMath::CameraPose& eye,float (&out)[8]){
    using namespace NativeCameraMath;if(!ValidatePose(eye,.05f))return false;
    auto right=Cross({0,1,0},eye.basis.forward);const float length=std::sqrt(Dot(right,right));
    if(!std::isfinite(length)||length<.001f)return false;right=Scale(right,1/length);
    const float cosine=Dot(right,eye.basis.right),sine=Dot(Cross(eye.basis.forward,right),eye.basis.right);
    const float values[]={cosine,sine,-.5f,.5f,-sine,cosine,.0001f,.9999f};std::memcpy(out,values,sizeof values);return true;
}
}
