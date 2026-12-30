#pragma once
#include "native_rig_math.hpp"
#include "native_weapon_kl2_math.hpp"
#include <array>
#include <cstring>

namespace NativeTrackedShadowKL2Math {
using Palette=std::array<std::array<float,12>,NativeRigMath::MaximumBones>;
struct Key {
    std::uintptr_t player=0,model=0,rest=0,entry=0,cache=0;
    std::uint64_t pair=0,generation=0;
    std::uint32_t reference=UINT32_MAX,scene=0,count=0;
};
inline bool Same(const Key& a,const Key& b){
    return a.player&&a.model&&a.rest&&a.entry&&a.cache&&a.pair&&a.generation&&a.scene&&
        a.reference!=UINT32_MAX&&a.count>1&&a.count<=NativeRigMath::MaximumBones&&
        a.player==b.player&&a.model==b.model&&a.rest==b.rest&&a.entry==b.entry&&a.cache==b.cache&&
        a.pair==b.pair&&a.generation==b.generation&&a.reference==b.reference&&a.scene==b.scene&&a.count==b.count;
}
struct VisualSource {
    std::uintptr_t player=0,model=0,entry=0,cache=0;
    std::uint64_t pair=0,generation=0;
    std::uint32_t reference=UINT32_MAX,tick=0;
};
inline bool FreshVisual(const Key& body,const VisualSource& visual,std::uint32_t now){
    return Same(body,body)&&visual.player==body.player&&visual.model==body.model&&
        visual.entry==body.entry&&visual.cache==body.cache&&visual.pair==body.pair&&
        visual.generation==body.generation&&visual.reference==body.reference&&visual.tick&&now-visual.tick<=100;
}
inline bool CanPrepareCaster(bool typedCaster,const Key& prior,std::uint32_t hintTick,
                             const Key& current,std::uint32_t now){
    return typedCaster&&Same(prior,prior)&&Same(current,current)&&hintTick&&now-hintTick<=250&&
        prior.player==current.player&&prior.model==current.model&&prior.rest==current.rest&&
        prior.entry==current.entry&&prior.cache==current.cache&&prior.count==current.count&&
        prior.reference==current.reference&&prior.scene==current.scene&&prior.pair<=current.pair;
}
inline bool Socket(const NativeWeaponKL2Math::SocketState& source,const NativeWeaponKL2Math::GripKey& key,
                   const NativeCameraMath::CameraPose& raw,float units,std::uint32_t now,std::uint64_t pair,
                   NativeCameraMath::CameraPose& output,NativeWeaponKL2Math::GripObservation& observation,bool acquire){
    auto local=source;
    return NativeWeaponKL2Math::StabilizeTrackedGrip(local,key,raw,units,now,pair,output,observation,acquire,false);
}
// One native child/slide offset, composed from the same caster's solved item
// root. No eye/global wrist or native actor/geometry write is involved.
inline bool Part(const NativeCameraMath::CameraPose& renderedItem,
                 const NativeCameraMath::CameraPose& nativeItem,
                 const NativeCameraMath::CameraPose& nativePart,
                 NativeCameraMath::CameraPose& output){
    if(!NativeCameraMath::ValidatePose(renderedItem,.05f)||!NativeCameraMath::ValidatePose(nativeItem,.05f)||
       !NativeCameraMath::ValidatePose(nativePart,.05f))return false;
    const auto local=NativeWeaponKL2Math::ToLocal(nativeItem,nativePart);
    const auto part=NativeWeaponKL2Math::ToWorld(renderedItem,local);
    if(!NativeCameraMath::ValidatePose(part,.05f))return false;
    output=part;return true;
}
enum class HeadSource {Inline,DerivedCache,NativeRigidResult,UnknownState};
inline bool HeadWorldOffset(std::uintptr_t vtableRva,unsigned index,std::uint32_t instances,HeadSource source,std::uintptr_t& output){
    if(index>1||instances)return false;
    if(vtableRva==0x79A00C){
        if(source==HeadSource::NativeRigidResult){output=0;return true;}
        if(source!=HeadSource::DerivedCache)return false;
        output=0xE0+index*0x30;return true;
    }
    if(vtableRva!=0x799ED4&&vtableRva!=0x799F94&&vtableRva!=0x799FD0)return false;
    output=0x20+index*0x30;return true;
}
// Native HEAD rows in the body caster are intentionally preserved, but its
// WORLD has moved to renderRoot. A separate owned hair/head attachment must
// receive that same body-root delta, not a second arm/head IK transform.
inline bool HeadAttachment(const NativeCameraMath::CameraPose& rawBody,
                           const NativeCameraMath::CameraPose& renderedBody,
                           const NativeCameraMath::CameraPose& nativeAttachment,
                           NativeCameraMath::CameraPose& output){
    return NativeWeaponKL2Math::Remap(rawBody,renderedBody,nativeAttachment,output);
}
// Compose the shadow from the exact same solved palette as the eye, before
// the eye head mask is applied. Original native HEAD/neck/helper rows survive
// only in the caster; tracked arms and body use the draw's solved rows.
inline bool Compose(const Palette& native,const Palette& solved,const std::uint8_t* head,
                    unsigned count,Palette& output){
    if(!head||count<2||count>NativeRigMath::MaximumBones)return false;
    for(unsigned i=0;i<count;++i)for(float value:(head[i]?native[i]:solved[i]))if(!std::isfinite(value))return false;
    Palette next{};
    for(unsigned i=0;i<count;++i)next[i]=head[i]?native[i]:solved[i];
    output=next;return true;
}
}
