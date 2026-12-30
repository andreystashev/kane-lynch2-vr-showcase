#pragma once
#include "kl2_native_start_layout.hpp"
#include "native_camera_math.hpp"
#include <cstddef>
#include <cstdint>

// Read-only interfaces pinned from the Generic ZProjectile -> ROOM ray path.
// A geometry position/target is not promoted to a Havok body's position.
namespace NativeProjectileKL2Collision {
using Vec3=NativeCameraMath::Vec3;
constexpr std::uintptr_t GenericVtable=0x7A925C,RoomRay=0x228A0,ReferenceManager=0xA0FF90;
inline bool Address(std::uintptr_t at,std::size_t size){return at>=0x10000&&size<=UINT32_MAX&&at<=UINT32_MAX-size;}
template<class T,class Read>bool Value(std::uintptr_t at,T& value,Read read){return Address(at,sizeof(value))&&read(at,&value,sizeof(value));}
inline bool RoomType(std::uintptr_t image,std::uintptr_t vt,
                     const Kl2NativeStartLayout::Collision& p=Kl2NativeStartLayout::Standard.collision){
    return vt==image+p.roomTypes[0]||vt==image+p.roomTypes[1]||vt==image+p.roomTypes[2];
}
template<class Read>
bool RaySites(const Read& read,std::uint32_t base,const Kl2NativeStartLayout::Collision& p){
    using Kl2NativeStartLayout::Bytes;using Kl2NativeStartLayout::Pointer;
    constexpr unsigned char room[]={0x8b,0x54,0x24,0x1c,0x83,0xec,0x58,0x83,0xfa,0xff,0x75,5,0xba,0x0a,0,0,0};
    constexpr unsigned char tail[]={0x5e,0x83,0xc4,0x58,0xc2,0x1c,0};
    constexpr unsigned char init[]={0xd9,0xe8,0x8b,0xc1,0x33,0xc9,0xd9,0x58,0x24,0x89,0x48,0x3c,
        0xc6,0x40,0x64,1,0x89,0x48,0x68,0xc3};
    constexpr unsigned char call[]={0x8b,0x88,0xac,0,0,0,0x8b,0x89,0x8c,0,0,0,0x8b,0x11,0x8b,0x46,0x74,
        0x8b,0x92,0x64,2,0,0,0x6a,0xff,0x6a,1,0x6a,1,0x6a,0xff,0x6a,6,0x6a,0,0x50,0xff,0xd2};
    if(!Bytes(read,p.roomRay,room)||!Bytes(read,p.roomRay+0x131,tail)||
       !Bytes(read,p.queryInit,init)||!Bytes(read,p.projectileQuerySite,call))return false;
    for(auto type:p.roomTypes)if(!Pointer(read,type+0x264,base,p.roomRay))return false;
    for(auto type:p.backendTypes)if(!Pointer(read,type+0x2c,base,p.backendRay))return false;
    return true;
}
template<class Read>bool QueryOwner(std::uintptr_t image,std::uintptr_t component,std::uintptr_t owner,
                                  std::uintptr_t geometry,std::uintptr_t query,Read read){
    std::uint32_t vt=0,actualOwner=0,actualGeometry=0,backlink=0,actualQuery=0;
    return Value(component,vt,read)&&vt==image+GenericVtable&&Value(component+0x24,actualOwner,read)&&actualOwner==owner&&
        Value(owner+4,actualGeometry,read)&&actualGeometry==geometry&&Value(geometry+0x60,backlink,read)&&backlink==owner&&
        Value(component+0x74,actualQuery,read)&&actualQuery==query&&Address(query,0x70);
}
struct Reference {
    bool valid=false;
    std::uint32_t reference=0;
    std::uintptr_t entity=0,vtable=0,geometry=0;
};
// A880 resolves a native generation-tagged ZREF to a pool record;396FF0
// returns record+60. No game resolver call or simulation write is needed.
template<class Read>Reference Resolve(std::uintptr_t image,std::uint32_t reference,Read read,
                                      const Kl2NativeStartLayout::Collision& p=Kl2NativeStartLayout::Standard.collision){
    Reference out;out.reference=reference;if(!reference)return out;
    std::uint32_t manager=0,pool=0,stride=0,capacity=0,base=0,generations=0;
    if(!Value(image+p.referenceManager,manager,read)||!Value(manager+0xC,pool,read)||
       !Value(pool+4,stride,read)||stride<0x64||stride>0x1000||!Value(pool+8,capacity,read)||!capacity||
       !Value(pool+0xC,base,read)||!Value(pool+0x10,generations,read))return out;
    const bool direct=(reference&0x40000000)!=0;
    const std::uint32_t index=direct?(reference>>7)&0x7FFFFF:(reference-1)%capacity;
    const auto expected=static_cast<std::uint16_t>((reference-1)/capacity);
    std::uint16_t actual=0;
    if(index>=capacity||(!direct&&(!Value(generations+static_cast<std::uintptr_t>(index)*2,actual,read)||actual!=expected)))return out;
    const auto record=static_cast<std::uint64_t>(base)+static_cast<std::uint64_t>(index)*stride;
    if(record>UINT32_MAX||!Address(static_cast<std::uintptr_t>(record),0x64))return out;
    std::uint32_t entity=0,vt=0,geometry=0,backlink=0;
    if(!Value(static_cast<std::uintptr_t>(record)+0x60,entity,read)||!Value(entity,vt,read)||
       vt<image+0x710000||vt>=image+0x8D7000||!Value(entity+4,geometry,read)||
       !Value(geometry+0x60,backlink,read)||backlink!=entity)return out;
    std::uint32_t currentPool=0,currentBase=0,currentCapacity=0,currentEntity=0;
    if(!Value(manager+0xC,currentPool,read)||currentPool!=pool||!Value(pool+0xC,currentBase,read)||currentBase!=base||
       !Value(pool+8,currentCapacity,read)||currentCapacity!=capacity||
       !Value(static_cast<std::uintptr_t>(record)+0x60,currentEntity,read)||currentEntity!=entity||
       (!direct&&(!Value(generations+static_cast<std::uintptr_t>(index)*2,actual,read)||actual!=expected)))return out;
    out.valid=true;out.entity=entity;out.vtable=vt;out.geometry=geometry;return out;
}
struct Ray {
    bool startValid=false,deltaValid=false,resultVectorValid=false,fractionValid=false,hitReferenceKnown=false,resultFlagsKnown=false;
    Vec3 start{},delta{},resultVector18{};
    float fraction=0;
    std::uint32_t hitReference=0,resultFlags=0;
};
template<class Read>Ray ReadRay(std::uintptr_t query,Read read){
    Ray out;if(!Address(query,0x70))return out;
    out.startValid=Value(query,out.start,read)&&NativeCameraMath::Finite(out.start);
    out.deltaValid=Value(query+0xC,out.delta,read)&&NativeCameraMath::Finite(out.delta);
    out.resultVectorValid=Value(query+0x18,out.resultVector18,read)&&NativeCameraMath::Finite(out.resultVector18);
    out.fractionValid=Value(query+0x24,out.fraction,read)&&std::isfinite(out.fraction);
    out.hitReferenceKnown=Value(query+0x3C,out.hitReference,read);out.resultFlagsKnown=Value(query+0x6C,out.resultFlags,read);return out;
}
}
