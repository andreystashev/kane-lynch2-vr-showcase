#pragma once
#include <windows.h>
#include <cstdint>
#include <cstring>
#include "native_camera_math.hpp"
#include "native_weapon_kl2_ownership.hpp"

// One FF Fire call that composes the muzzle-flash position (+118 / +1A8).
// Shell ejection (+110 / +1AC), smoke, foreign effects and vector addition
// elsewhere retain native code. Installed once with the weapon adapters,
// before the VR bridge enables controller input.
namespace NativeWeaponFxKL2 {
constexpr std::uintptr_t Site=0x0CC8DD,Add=0x2A4D0;

// The ballistic marker (+1A4) and the visible muzzle flash marker (+1A8)
// have different authored offsets. The FF caller below uses the latter.
template<class Reader> bool FlashSocket(std::uintptr_t image,std::uintptr_t model,Reader read,NativeCameraMath::CameraPose& output){
    namespace O=NativeWeaponKL2Ownership;
    std::uint32_t vt=0,marker=0,geometry=0,owner=0,after=0;
    NativeCameraMath::CameraPose pose;
    if(!O::Read(model,vt,read)||(vt!=image+O::kBaseTemplateVtableRva&&vt!=image+O::kFFTemplateVtableRva)||
       !O::Read(model+0x1A8,marker,read)||!marker||!O::Read(marker+4,geometry,read)||!geometry||
       !O::Read(geometry+0x60,owner,read)||owner!=marker||!read(geometry,&pose,sizeof pose)||
       !NativeCameraMath::ValidatePose(pose,.05f)||!O::Read(model+0x1A8,after,read)||after!=marker)return false;
    output=pose;return true;
}
template<class Reader> bool Profile(std::uintptr_t image,Reader read){
    unsigned char call[5]{},prefix[12]{};
    const unsigned char expected[]={0x8D,0x54,0x24,0x60,0x8D,0x4C,0x24,0x70};
    const unsigned char helper[]={0x83,0xEC,8,0x89,0x14,0x24,0x89,0x4C,0x24,4};
    std::int32_t relative=0;
    if(!read(image+Site,call,5)||call[0]!=0xE8||!read(image+Site-8,prefix,8)||std::memcmp(prefix,expected,8)||
       !read(image+Add,prefix,sizeof helper)||std::memcmp(prefix,helper,sizeof helper))return false;
    std::memcpy(&relative,call+1,4);return std::uint32_t(image+Site+5+relative)==std::uint32_t(image+Add);
}
template<class Reader> bool Install(std::uintptr_t image,void* hook,Reader read){
    if(!hook||!Profile(image,read))return false;
    unsigned char next[5]={0xE8};const auto delta=std::uint32_t(reinterpret_cast<std::uintptr_t>(hook)-(image+Site+5));
    std::memcpy(next+1,&delta,4);auto* site=reinterpret_cast<void*>(image+Site);DWORD old=0;
    if(!VirtualProtect(site,5,PAGE_EXECUTE_READWRITE,&old))return false;
    std::memcpy(site,next,5);FlushInstructionCache(GetCurrentProcess(),site,5);
    DWORD unused=0;VirtualProtect(site,5,old,&unused);return true;
}
}
