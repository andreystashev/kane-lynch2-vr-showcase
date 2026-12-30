#pragma once
#include "native_weapon_kl2_ownership.hpp"
#include "native_camera_math.hpp"

namespace ReloadCachedPartKL2 {
// Slots7/8 bind a previously derived WORLD rather than invoking slot6 again.
// The render state's extra must still refer to that exact rigid entry. This
// supplements fresh MeshFromEntry ownership; it never authorizes an item.
template<class Reader,class Remap> bool Apply(std::uintptr_t image,std::uintptr_t entry,std::uintptr_t state,
    std::uintptr_t source,unsigned index,const NativeCameraMath::CameraPose& rendered,
    NativeCameraMath::CameraPose& output,Reader read,Remap remap,
    std::uint32_t rigidType=Kl2NativeStartLayout::Standard.skeleton.rigidGeometryType){
    namespace O=NativeWeaponKL2Ownership;
    std::uint32_t vt=0,extra=0,packetEntry=0;
    if(index>1||source!=entry+0xE0+index*0x30||!O::Read(entry,vt,read)||vt!=image+rigidType||
       !O::Read(state+0x14,extra,read)||!O::Read(extra+0xC,packetEntry,read)||packetEntry!=entry)return false;
    return remap(entry,extra,rendered,output);
}
}
