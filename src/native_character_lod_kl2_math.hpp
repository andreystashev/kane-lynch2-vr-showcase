#pragma once
#include "native_camera_kl2_math.hpp"
#include <cmath>
#include <cstddef>
#include <cstdint>

// Keep native asset LOD references separate from the HMD visibility
// frustum. No mask is invented: the native selector, streaming prepare and
// primitive enumeration all run with the same corrected stack-local scale.
namespace NativeCharacterLodKL2Math {
constexpr std::uintptr_t kBatchRva=0x96EB0,kBatchCallerRva=0x279690;
constexpr std::uintptr_t kEntryRva=0x4A0400,kEntryCallerRva=0x96F16;
constexpr std::uintptr_t kDetailBuilderCallerRva=0x279280,kCameraEntryVtableRva=0x79A048;
constexpr std::uintptr_t kActorVtableRva=0x7B3BAC,kPlayerVtableRva=0x7B45F4,kCameraVtableRva=0x79BEB4;
constexpr double kReferenceHalfFov=.5881759524345398;
constexpr double kNativeScaleMultiplier=.009999999776482582;
inline bool Address(std::uintptr_t at,std::size_t size) {
    return at>=0x10000&&size<=UINT32_MAX&&at<=UINT32_MAX-size;
}
inline bool LodScale(float fov,float& output) {
    if(!std::isfinite(fov)||fov<.05f||fov>3.1f)return false;
    // These float round trips match the pinned x87 producer278E94..278EDF.
    const float half=fov*.5f;
    const float tangent=static_cast<float>(std::tan(static_cast<double>(half)));
    const float reference=static_cast<float>(std::tan(kReferenceHalfFov));
    const float scale=static_cast<float>(double(tangent)*kNativeScaleMultiplier/double(reference));
    if(!std::isfinite(scale)||scale<=0.f)return false;
    output=scale;return true;
}
struct Token {
    std::uintptr_t space=0,source=0;
    std::uint32_t tick=0;
    float nativeScale=0,trackedScale=0,nativeFov=0,trackedFov=0;
    bool valid=false;
};
inline bool Arm(std::uintptr_t space,const NativeCameraKL2Math::Space& native,
                const NativeCameraKL2Math::Space& tracked,std::uint32_t now,Token& output) {
    Token next;
    if(!Address(space,sizeof(native))||!native.sourceCamera||native.sourceCamera!=tracked.sourceCamera||
       native.orthographic||tracked.orthographic||native.planeCount<6||native.planeCount>12||
       native.planeCount!=tracked.planeCount||
       !LodScale(native.horizontalFov,next.nativeScale)||!LodScale(tracked.horizontalFov,next.trackedScale))return false;
    next.space=space;next.source=native.sourceCamera;next.tick=now;
    next.nativeFov=native.horizontalFov;next.trackedFov=tracked.horizontalFov;next.valid=true;
    output=next;return true;
}
struct BatchRequest {
    std::uintptr_t callerRva=0,cameraPosition=0,source=0;
    std::uint32_t now=0;float scale=0;
    bool enabled=false,sourceQualified=false;
};
inline bool MatchingScale(float value,float expected){
    return std::isfinite(value)&&std::isfinite(expected)&&expected>0&&
        std::fabs(value-expected)<=std::fmax(1e-7f,expected*2e-5f);
}
inline bool DetailEligible(const Token& token,std::uintptr_t callerRva,std::uintptr_t space,
                           std::uintptr_t source,std::uint32_t now,float scale){
    return token.valid&&callerRva==kDetailBuilderCallerRva&&space==token.space&&source==token.source&&
        now-token.tick<250&&MatchingScale(scale,token.trackedScale);
}
inline bool Consume(Token& pending,const BatchRequest& request,Token& output) {
    const Token candidate=pending;pending={};
    if(!request.enabled||!candidate.valid||request.callerRva!=kBatchCallerRva||
       !request.sourceQualified||request.source!=candidate.source||
       !Address(request.cameraPosition,0x44+sizeof(NativeCameraKL2Math::Space))||
       request.cameraPosition+0x44!=candidate.space||
       request.now-candidate.tick>=250||!std::isfinite(request.scale)||
       std::fabs(request.scale-candidate.trackedScale)>std::fmax(1e-7f,candidate.trackedScale*2e-5f))return false;
    output=candidate;return true;
}
inline bool BonesType(std::uintptr_t image,std::uint32_t vt) {
    const auto rva=std::uintptr_t(vt)-image;
    return rva==0x790C88||rva==0x790CC4||rva==0x799FD0||rva==0x79A00C;
}
// These exact ordinary environment types dispatch selector120E20 and
// prepare17ED50. Camera/light/deformer/custom types are deliberately absent.
inline bool EnvironmentType(std::uintptr_t image,std::uint32_t vt) {
    const auto rva=std::uintptr_t(vt)-image;
    return rva==0x790C4C||rva==0x799ED4||rva==0x790DB8;
}
inline bool EnvironmentSelector(std::uint32_t override) {return !override;}
// Some props provide LOD0 and LOD2 but no LOD1. A one-bit request for that
// missing middle level must not erase a prop visible on both sides of it.
// Prefer the closest more detailed authored level, otherwise the closest
// coarser one. Zero/force-all/invalid masks preserve native rejection policy.
inline unsigned AvailableEnvironmentMask(unsigned selected,unsigned available){
    if(!selected||selected>128||(selected&(selected-1))||!available||available>255||(selected&available))return selected;
    for(unsigned bit=selected>>1;bit;bit>>=1)if(bit&available)return bit;
    for(unsigned bit=selected<<1;bit<=128;bit<<=1)if(bit&available)return bit;
    return selected;
}
// Optional sampled diagnostic only. Match selector120E20's float product,
// clamp to255.5 and truncation; never select/replace a native asset mask.
inline bool EnvironmentIndex(float distance,float scale,unsigned& output) {
    const float product=distance*scale;
    if(!std::isfinite(distance)||distance<0||!std::isfinite(scale)||scale<=0||
       !std::isfinite(product)||product<0)return false;
    output=static_cast<unsigned>(std::trunc(std::min(product,255.5f)));return true;
}
inline bool OrdinarySelector(std::uint32_t override,unsigned gpuIndex,const std::uint32_t (&instances)[2]) {
    return !override&&gpuIndex<2&&!instances[gpuIndex];
}
template<class T,class Reader> inline bool Read(std::uintptr_t at,T& out,Reader read) {
    return Address(at,sizeof(out))&&read(at,&out,sizeof(out));
}
struct Body {std::uintptr_t geometry=0,actor=0;};
enum class BonesOwner {Unknown,Npc,Player,Prop};
// Every ordinary Bones selector uses the same character LUT, including
// animated props. Ownership chooses the independent setting; it must not
// leave a non-NPC mesh on the HMD FOV. Player and actor-only branches retain
// their previous policy. Two bounded reads, no negative identity cache.
template<class Reader> BonesOwner ClassifyBonesOwner(std::uintptr_t image,std::uintptr_t geometry,
                                                     Reader read,Body& output) {
    std::uint32_t owner=0,header[2]{};
    if(!Read(geometry+0x60,owner,read)||!Address(owner,sizeof(header))||
       !read(owner,header,sizeof(header)))return BonesOwner::Unknown;
    if(header[0]==image+kPlayerVtableRva)return BonesOwner::Player;
    if(header[0]==image+kActorVtableRva){
        if(header[1]!=geometry)return BonesOwner::Unknown;
        output={geometry,owner};return BonesOwner::Npc;
    }
    return header[0]>=0x10000?BonesOwner::Prop:BonesOwner::Unknown;
}
inline bool BonesProp(BonesOwner owner,unsigned flags){
    // 29AADB gates actor-specific near-level occlusion on bit80. The named
    // sharks in the retained trace have flags3 and use the ordinary path.
    return owner==BonesOwner::Prop&&!(flags&0x80);
}
template<class Reader> bool QualifyBodyLinks(std::uintptr_t image,std::uintptr_t geometry,
                                           Reader read,Body& output) {
    return ClassifyBonesOwner(image,geometry,read,output)==BonesOwner::Npc;
}
template<class Reader> bool QualifyBody(std::uintptr_t image,std::uintptr_t entry,
                                      std::uint32_t knownVtable,Reader read,Body& output) {
    if(!BonesType(image,knownVtable))return false;
    std::uint32_t vt=0,geometry=0,selector=0,prepare=0,override=0;
    if(!Read(entry,vt,read)||vt!=knownVtable||
       !Read(vt+0x2C,selector,read)||selector!=image+0x29AA20||
       !Read(vt+4,prepare,read)||prepare!=image+0xB460||
       !Read(entry+0x1C,override,read)||override||
       !Read(entry+0x198,geometry,read))return false;
    return QualifyBodyLinks(image,geometry,read,output);
}
struct Scope {
    bool active=false;float originalScale=0,correctedScale=0;
    Token token{};
    bool characterEnabled=true,environmentEnabled=false;
};
struct ScopedBatch {
    Scope& current;Scope previous;
    ScopedBatch(Scope& scope,const Scope& next):current(scope),previous(scope){current=next;}
    ~ScopedBatch(){current=previous;}
    ScopedBatch(const ScopedBatch&)=delete;ScopedBatch& operator=(const ScopedBatch&)=delete;
};
struct ScopedScale {
    float& value;float previous;
    ScopedScale(float& scale,float replacement):value(scale),previous(scale){value=replacement;}
    ~ScopedScale(){value=previous;}
    ScopedScale(const ScopedScale&)=delete;ScopedScale& operator=(const ScopedScale&)=delete;
};
inline bool EntryEligible(const Scope& scope,std::uintptr_t callerRva,float scale) {
    return scope.active&&callerRva==kEntryCallerRva&&std::isfinite(scale)&&scale==scope.originalScale;
}
}
