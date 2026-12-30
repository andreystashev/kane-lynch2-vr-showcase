#pragma once
#include "native_weapon_kl2_ownership.hpp"
#include "native_camera_math.hpp"
#include <cstddef>
#include <cstring>
#include <cstdint>

// KL2 x86 wire fields are DWORDs even in the x64 portable fixture. All
// offsets below are confirmed by pinned kl2.exe instructions, not KL1 values.
namespace NativeHandsKL2Profile {
namespace Layout=Kl2NativeStartLayout;
template<class Read> bool SkeletonSites(const Read& read,std::uint32_t base,const Layout::Layout& p){
    using Layout::Bytes;using Layout::Pointer;
    const auto& s=p.skeleton;
    constexpr unsigned char model[]={0x51,0x53,0x8b,0xd9,0x8b,0x83,0xd0,4,0,0,0x8d,0x48,0x30,0x55,0x8b,0xd1};
    constexpr unsigned char palette0[]={0x51,0x56,0x8b,0xf1,0xd9,0x86,0x94,1,0,0};
    constexpr unsigned char palette1[]={0x51,0x53,0x56,0x8b,0xf1,0xd9,0x86,0x94,1,0,0};
    constexpr unsigned char palette2[]={0x56,0x8b,0xf1,0x80,0xbe,0x40,1,0,0,0,0x75,0x17};
    constexpr unsigned char consumer[]={0x8b,0xbe,0xcc,3,0,0};
    constexpr unsigned char lookup[]={0x53,0x8a,0x5c,0x24,8,0x84,0xdb,0x75,7,0x83,0xc8,0xff,0x5b};
    constexpr unsigned char roleLoad[]={0x8b,0x41,4,0x8b,0x0d},roleRead[]={0x8b,0x40,0x68,0x8b,0x49,0x18};
    constexpr unsigned char name[]={0x53,0x55,0x56,0x8b,0xf1,0x8b,6,0x8b,0x90,0x8c,2,0,0};
    if(!Bytes(read,s.modelSpace,model)||!Bytes(read,s.paletteBinder[0],palette0)||!Bytes(read,s.paletteBinder[1],palette1)||
       !Bytes(read,s.paletteBinder[2],palette2)||!Bytes(read,s.paletteConsumer,consumer)||
       !Bytes(read,s.boneLookup,lookup)||!Bytes(read,s.boneLookup+0x10,roleLoad)||
       !Pointer(read,s.boneLookup+0x15,base,s.boneRoleTable)||!Bytes(read,s.boneLookup+0x19,roleRead)||
       !Bytes(read,s.boneByName,name)||!Pointer(read,p.player.playerType+0x280,base,s.boneByName)||
       !Pointer(read,s.paletteConsumer+12,base,s.lastPalette)||!Pointer(read,s.paletteStore+2,base,s.lastPalette))return false;
    for(unsigned i=0;i<3;++i)
        if(!Pointer(read,s.bonesType+0x18+i*4,base,s.paletteBinder[i]))return false;
    return true;
}
template<class Read> bool GeometrySites(const Read& read,std::uint32_t base,const Layout::Layout& p){
    using Layout::Bytes;using Layout::Pointer;
    const auto& s=p.skeleton;
    constexpr unsigned char entry[]={0xa1},geom0[]={0x83,0xec,0x30,0x53,0x56,0x57,0x8b,0xf9};
    constexpr unsigned char geom1[]={0x8b,0x54,0x24,8,0x83,0xec,0x30};
    constexpr unsigned char geom2[]={0x56,0x8b,0xf1,0x80,0xbe,0x40,1,0,0,0,0x75,0x17};
    if(!Bytes(read,s.geometryBinder[0],entry)||!Pointer(read,s.geometryBinder[0]+1,base,p.camera.gpuIndex)||
       !Bytes(read,s.geometryBinder[0]+5,geom0)||!Bytes(read,s.geometryBinder[1],entry)||
       !Pointer(read,s.geometryBinder[1]+1,base,p.camera.gpuIndex)||!Bytes(read,s.geometryBinder[1]+5,geom1)||
       !Bytes(read,s.geometryBinder[2],geom2))return false;
    for(unsigned i=0;i<3;++i)
        if(!Pointer(read,s.geometryType+0x18+i*4,base,s.geometryBinder[i]))return false;
    return true;
}
template<class Read> bool AttachmentSites(const Read& read,std::uint32_t base,const Layout::Layout& p){
    const auto& s=p.skeleton;
    constexpr unsigned char append[]={0x83,0xec,0x44,0x53,0x8b,0xd9,0x8b,0x53,0x14,0x83,0xfa,0x0c};
    constexpr unsigned char stride[]={0x40,0x83,0xc1,0x44,0x3b,0xc2};
    constexpr unsigned char actor[]={0x8b,0x8e,0x88,0,0,0,0x57};
    return Layout::Bytes(read,s.appendAttachment,append)&&Layout::Bytes(read,s.appendAttachment+0x29,stride)&&
        Layout::Bytes(read,s.attachActor+0x67,actor)&&Layout::DirectCall(read,s.attachActor+0x6e,s.appendAttachment)&&
        Layout::Pointer(read,p.player.playerType+0x250,base,s.attachActor)&&GeometrySites(read,base,p);
}

// All three pinned Bones binders access this+140 or this+194. The
// neighbouring geometry field is borrowed only on that exact page while
// the original virtual call is still in scope. Never chase links this way.
inline bool PaletteEntryPage(std::uintptr_t entry) {
    return !(entry&3)&&NativeWeaponKL2Ownership::Address(entry,0x19c)&&
        ((entry+0x140)>>12)==((entry+0x19b)>>12);
}

struct PaletteBinding {
    std::uint64_t generation,epoch;
    std::uintptr_t entry,cache;
    unsigned count;
    bool shadow;
    bool Identical(const PaletteBinding& next,const void* uploaded,const void* rows)const{
        return generation&&generation==next.generation&&epoch==next.epoch&&entry&&entry==next.entry&&
            cache&&cache==next.cache&&count>0&&count<=128&&count==next.count&&shadow==next.shadow&&
            uploaded&&rows&&!std::memcmp(uploaded,rows,count*12*sizeof(float));
    }
};

struct OwnedDraw {
    std::uintptr_t player=0,model=0,cache=0,rest=0,parents=0;
    unsigned modelCount=0,paletteCount=0;
    NativeCameraMath::CameraPose root{};
};
template<class Reader> bool Resolve(std::uintptr_t image,std::uintptr_t entry,
                                    std::uintptr_t state,Reader read,OwnedDraw& output,
                                    const Layout::Layout& profile=Layout::Standard,bool window=false) {
    namespace W=NativeWeaponKL2Ownership;
    std::uintptr_t player=0;
    std::uint32_t vt=0,model=0,geometry=0,owner=0;
    std::uint32_t cache=0,rest=0,parents=0,modelCount=0,count=0,index=0,instances=0,bound=0;
    if(!image||!entry||!W::CurrentPlayer(image,read,player,profile.player,window)||
       !W::Read(player+0x70,model,read)||!model)return false;
    // One snapshot of this Bones entry. Do not save it across calls.
    // A short or split allocation retains the original narrow reads.
    unsigned char fields[0x26C];
    const bool have=window&&W::Address(entry,sizeof fields)&&read(entry,fields,sizeof fields);
    const auto at=[&](std::uintptr_t address,auto& value){
        if(have&&address>=entry&&address-entry<=sizeof fields-sizeof(value)){
            std::memcpy(&value,fields+(address-entry),sizeof value);
            return true;
        }
        return read(address,&value,sizeof(value));
    };
    if(!at(entry,vt)||vt!=image+profile.skeleton.bonesType||
       !at(entry+0x198,geometry)||!W::Read(geometry+0x60,owner,read)||owner!=player||
       !at(entry+0x258,cache)||!cache||!at(entry+0x268,count)||count<2||
       !W::Read(model+0x4A0,modelCount,read)||modelCount>128||count>modelCount||
       !W::Read(model+4,rest,read)||!rest||!W::Read(model+0x10,parents,read)||!parents||
       !W::Read(image+profile.camera.gpuIndex,index,read)||index>1||
       !at(entry+0x15C+index*4,instances)||instances)return false;
    OwnedDraw next;
    if(!at(entry+0x20+index*sizeof(next.root),next.root)||!NativeCameraMath::ValidatePose(next.root,.05f))return false;
    if(state&&(!W::Read(state+0x3CC,bound,read)||bound!=cache+0x90))return false;
    next.player=player;next.model=model;next.cache=cache;next.rest=rest;next.parents=parents;
    next.modelCount=modelCount;next.paletteCount=count;output=next;return true;
}
}
