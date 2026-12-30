#pragma once
#include "native_weapon_kl2_ownership.hpp"

namespace NativeWeaponWorldEntryKL2 {
constexpr std::uintptr_t Binder=0x1500C0,Return=0x1501A7,GeomVtable=0x799ED4;
constexpr unsigned HookBytes=5,BinderBytes=0x142;
constexpr std::uint64_t BinderBodyFingerprint=0x48f1238a7e0c230dull;

template<class Reader> bool Qualified(std::uintptr_t image,unsigned pageSize,Reader read){
    if(pageSize!=4096)return false;
    unsigned char code[BinderBytes];
    if(!read(image+Binder,code,sizeof code))return false;
    // The HEAD adapter can replace the initial pose-index load with a
    // five-byte MinHook jump. Pin the remaining native body, including
    // the EDI assignment, both source paths and the shared return site.
    const unsigned char indexLoad[HookBytes]={0xa1,0x80,0x4d,0xef,0x00};
    if(code[0]!=0xe9&&std::memcmp(code,indexLoad,HookBytes))return false;
    std::uint64_t hash=14695981039346656037ull;
    for(unsigned i=HookBytes;i<BinderBytes;++i){hash^=code[i];hash*=1099511628211ull;}
    return hash==BinderBodyFingerprint;
}

inline bool Inline(const void* source,std::uintptr_t entry,unsigned poseIndex){
    // Geom's pinned binder either pushes this inline WORLD or a separate
    // stack pose for a billboard. Both branches share the native call site.
    // Keep the vtable, pose and inspected fields within one mapped page.
    return poseIndex<=1&&!(entry&3)&&NativeWeaponKL2Ownership::Address(entry,0x1A8)&&
        (entry&4095)<=4096-0x1A8&&
        reinterpret_cast<std::uintptr_t>(source)==entry+0x20+poseIndex*0x30;
}

// The game keeps the SetWorld argument readable until the native binder
// returns. Only borrow DWORDs on that very page for the two exact WORLD
// hypotheses. Never follow a geometry/owner pointer through this reader.
inline bool PosePage(std::uintptr_t entry,std::uintptr_t source,unsigned index,bool rigid){
    return index<2&&!(entry&3)&&NativeWeaponKL2Ownership::Address(entry,0x19c)&&
           source==entry+(rigid?0xe0:0x20)+index*0x30&&(entry&4095)<=4096-0x19c;
}
inline bool CapturePage(std::uintptr_t image,std::uintptr_t entry,NativeWeaponKL2Ownership::MeshEntry& proof,
                        const Kl2NativeStartLayout::Skeleton& layout){
    const auto fields=reinterpret_cast<const volatile std::uint32_t*>(entry);
    if(!NativeWeaponKL2Ownership::MeshEntryType(image,fields[0],layout))return false;
    proof={{fields[0x15c/4],fields[0x160/4]},fields[0x198/4]};
    return true;
}
inline bool Capture(std::uintptr_t image,std::uintptr_t entry,NativeWeaponKL2Ownership::MeshEntry& proof){
    const auto fields=reinterpret_cast<const volatile std::uint32_t*>(entry);
    if(fields[0]!=image+GeomVtable)return false;
    proof={{fields[0x15C/4],fields[0x160/4]},fields[0x198/4]};
    return true;
}
}
