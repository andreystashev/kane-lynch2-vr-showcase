#pragma once

#include "native_flare_kl2_math.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace NativeSmearKL2Math {
struct Coordinates {
    std::array<float,8> gather{},composite{};
};

inline bool LevelCoordinates(const NativeCameraMath::CameraPose& eye,const float* projection,Coordinates& out){
    float rotation[8]{};
    if(!projection||!std::isfinite(projection[0])||!std::isfinite(projection[5])||
       projection[0]<=0||projection[5]<=0||!NativeFlareKL2Math::Constants(eye,rotation))return false;
    const float c=rotation[0],s=rotation[1],ratio=projection[0]/projection[5];
    if((std::fabs(s)<.0001f&&c>.9999f)||ratio<.2f||ratio>5.f)return false;
    const float across=s*ratio,along=s/ratio;
    const float width=std::fabs(c)+std::fabs(across),height=std::fabs(c)+std::fabs(along);
    const auto row=[](float x,float y){return std::array<float,4>{x,y,.5f*(1-x-y),0};};
    const auto write=[&](auto& matrix,auto x,auto y){
        std::copy(x.begin(),x.end(),matrix.begin());
        std::copy(y.begin(),y.end(),matrix.begin()+4);
    };
    // Both maps pivot around the texture centre. Expand the scan footprint
    // to cover all corners of the rolled view and use the inverse at lookup.
    write(out.gather,row(c*width,-across*height),row(along*width,c*height));
    write(out.composite,row(c/width,across/width),row(-along/height,c/height));
    return true;
}

// Patch the game's exact already-qualified PS 3.0 bytecode. The 16 max scan
// taps keep their thresholds/weights. Only their source UVs and the matching
// column lookup are transformed. r26/r27 and c13/c14 are unused in both.
inline bool Patch(const void* bytes,std::size_t size,bool gather,std::vector<std::uint32_t>& output){
    if(!bytes||size<64||size>4096||size%4)return false;
    std::vector<std::uint32_t> code(size/4),result;
    std::memcpy(code.data(),bytes,size);
    if(code.front()!=0xffff0300u||code.back()!=0xffffu)return false;
    result.reserve(code.size()+260);
    result.push_back(code.front());
    unsigned taps=0,phase=0;
    const auto append=[&](std::initializer_list<std::uint32_t> data){result.insert(result.end(),data);};
    const auto uv=[&](std::uint32_t source,std::uint32_t one){
        append({0x02000001,0x8003001a,source,0x02000001,0x8004001a,one,
                0x03000008,0x8001001b,0x80e4001a,0xa0e4000d,
                0x03000008,0x8002001b,0x80e4001a,0xa0e4000e});
    };
    for(std::size_t at=1;at+1<code.size();){
        const auto token=code[at],op=token&65535u;
        const auto n=op==0xfffe?1+((token>>16)&32767u):1+((token>>24)&15u);
        if(n<2||n>code.size()-at-1)return false;
        if(gather&&token==0x03000042&&code[at+3]==0xa0e40800){
            uv(code[at+2],0xa0ff0005);
            code[at+2]=0x80e4001b;++taps;
        }
        if(!gather&&token==0x03000005&&code[at+1]==0x80020000&&
           code[at+2]==0xa0ff000a&&code[at+3]==0x90550000){
            uv(0x90e40000,0xa000000b);
            code[at+3]=0x8055001b;++phase;
        }
        if(!gather&&token==0x03000042&&code[at+2]==0x80ee0000&&code[at+3]==0xa0e40805){
            if(phase!=1)return false;
            append({0x02000001,0x8002001b,0xa0aa000b});
            code[at+2]=0x80e4001b;++taps;
        }
        result.insert(result.end(),code.begin()+at,code.begin()+at+n);
        at+=n;
    }
    if(gather?taps!=16:taps!=1||phase!=1)return false;
    result.push_back(0xffffu);output=std::move(result);return true;
}
}
