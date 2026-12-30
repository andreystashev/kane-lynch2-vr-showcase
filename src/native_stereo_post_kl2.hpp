#pragma once
#include "kl2_native_start_layout.hpp"
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

// Both native player views own a ZPostFilterWintelD3D. Transfer the authored
// grading parameters to the second filter while it is borrowed for VR. Each
// filter continues uploading its own LUT textures.
namespace NativeStereoPostKL2 {
using Address=std::uintptr_t;
inline constexpr unsigned scalarOffsets[]={0x14,0x2c,0x5c,0x60,0x64,0x68,0x6c,0x70};
using Table=std::array<std::uint8_t,256>;
using Curve=std::array<std::uint8_t,1024>;
struct Grade {
    float scalars[sizeof(scalarOffsets)/sizeof(*scalarOffsets)]{};
    std::uint32_t tableMask=0;
    Table table{};
    Curve curves[4][3]{};
};
inline Address Field(Address object,unsigned offset){return *reinterpret_cast<const Address*>(object+offset);}
inline bool Known(Address object,Address image,std::uint32_t type=Kl2NativeStartLayout::Standard.stereo.postType){
    return object&&Field(object,0)==image+type;
}
inline void DirtyCurve(Address object,unsigned bank,unsigned channel){
    const auto method=Field(Field(object,0),0x34+channel*4);
    reinterpret_cast<void(__thiscall*)(void*,unsigned)>(method)(reinterpret_cast<void*>(object),bank);
}
inline void CommitTable(Address object){
    const auto method=Field(Field(object,0),0x58);
    reinterpret_cast<void(__thiscall*)(void*)>(method)(reinterpret_cast<void*>(object));
}
class Lease {
    Address owner=0;
    Grade original{},applied{};
    template<class Bytes> static bool Replace(void* dest,const Bytes& desired){
        if(!std::memcmp(dest,desired.data(),desired.size()))return false;
        std::memcpy(dest,desired.data(),desired.size());return true;
    }
    static void Snapshot(Address post,Grade& grade){
        for(unsigned i=0;i<std::size(scalarOffsets);++i)std::memcpy(&grade.scalars[i],reinterpret_cast<void*>(post+scalarOffsets[i]),4);
        // When the derived mask is zero the engine has no active 256-byte LUT.
        // Its inactive storage need not have been initialized by the scene.
        grade.tableMask=static_cast<std::uint32_t>(Field(post,0x3228));
        if(grade.tableMask)std::memcpy(grade.table.data(),reinterpret_cast<void*>(post+0xdd),grade.table.size());
        else grade.table.fill(0);
        std::memcpy(grade.curves,reinterpret_cast<void*>(post+0x1f0),sizeof(grade.curves));
    }
    void Apply(const Grade& grade,bool restoring){
        for(unsigned i=0;i<std::size(scalarOffsets);++i){
            auto* dest=reinterpret_cast<float*>(owner+scalarOffsets[i]);
            if(std::isfinite(grade.scalars[i])&&(!restoring||!std::memcmp(dest,&applied.scalars[i],4)))std::memcpy(dest,&grade.scalars[i],4);
        }
        for(unsigned bank=0;bank<4;++bank)for(unsigned channel=0;channel<3;++channel){
            auto* dest=reinterpret_cast<void*>(owner+0x1f0+bank*0xc00+channel*0x400);
            if(restoring&&std::memcmp(dest,applied.curves[bank][channel].data(),sizeof(Curve)))continue;
            if(Replace(dest,grade.curves[bank][channel]))DirtyCurve(owner,bank,channel);
        }
        auto* table=reinterpret_cast<void*>(owner+0xdd);
        if(!restoring||!std::memcmp(table,applied.table.data(),sizeof(Table))){
            const bool changed=Replace(table,grade.table);
            if(changed||Field(owner,0x3228)!=grade.tableMask)CommitTable(owner);
        }
    }
public:
    void Update(Address left,Address right,Address image,
                std::uint32_t type=Kl2NativeStartLayout::Standard.stereo.postType){
        if(left==right||!Known(left,image,type)||!Known(right,image,type))return;
        if(owner!=right){owner=right;Snapshot(owner,original);}
        Snapshot(left,applied);
        Apply(applied,false);
    }
    void Release(Address liveRight,Address image,
                 std::uint32_t type=Kl2NativeStartLayout::Standard.stereo.postType){
        if(owner&&liveRight==owner&&Known(liveRight,image,type))Apply(original,true);
        owner=0;
    }
};
}
