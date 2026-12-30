#pragma once
#include "native_weapon_kl2_ownership.hpp"
#include <cstdint>
#include <cstring>
#include <initializer_list>

// UI eligibility only. It never writes an actor, template, native resource or
// camera, and it is not permission to fire or draw an unqualified GPU batch.
namespace NativeReticleKL2Eligibility {
namespace O=NativeWeaponKL2Ownership;
constexpr std::uint32_t DisplayVtable=0x7BDC14,Caller=0x4E9913;
enum class Reason:unsigned {NativeOn,Override,Inactive,Scope,Owner,Context,Source,Asset,Mask,Shape,Changed};
inline const char* Name(Reason r){switch(r){case Reason::NativeOn:return "native_on";case Reason::Override:return "vr_stance_override";
    case Reason::Inactive:return "inactive";case Reason::Scope:return "not_native_update";case Reason::Owner:return "owner";
    case Reason::Context:return "native_action_busy";case Reason::Source:return "held_source";case Reason::Asset:return "native_asset";
    case Reason::Mask:return "native_mask";case Reason::Shape:return "shape";case Reason::Changed:return "tuple_changed";}return "unknown";}
struct Snapshot {
    std::uintptr_t player=0,item=0,model=0;
    std::uint32_t mask=0,actorFlags=0,resources[4]{};
    unsigned side=2,shape=0;
};
template<class Reader> bool Preferred(std::uintptr_t player,Reader read,std::uintptr_t& item,unsigned& selected){
    std::uint32_t raw=0;std::uint8_t enabled=0;
    for(const auto side:{1u,0u}){const auto hand=player+O::kHandOffset[side];
        if(!O::Read(hand+0x60,raw,read)||!O::Read(hand+0x64,enabled,read))return false;
        if(raw&&enabled){item=raw;selected=side;return true;}}
    return false;
}
template<class Reader> bool Capture(std::uintptr_t image,std::uintptr_t display,std::uintptr_t expectedPlayer,
                                   Reader read,Snapshot& output,Reason& reason){
    Snapshot out;std::uint32_t vt=0,owner=0;
    reason=Reason::Owner;
    if(!expectedPlayer||!O::Read(display,vt,read)||vt!=image+DisplayVtable||!O::Read(display+0x10,owner,read)||owner!=expectedPlayer||
       !O::CurrentPlayer(image,read,out.player)||out.player!=expectedPlayer)return false;
    // Retain native early action/sprint exclusions. Adapt only its later
    // stance/ADS mask, not scripted actions, invalid guns or loading/menu state.
    std::uint32_t action50=0,action58=0,action5C=0;reason=Reason::Context;
    if(!O::Read(out.player+0x818,out.actorFlags,read)||(out.actorFlags&1)||
       !O::Read(out.player+0xD50,action50,read)||action50||!O::Read(out.player+0xD58,action58,read)||action58||
       !O::Read(out.player+0xD5C,action5C,read)||action5C)return false;
    // Native46A130 asks player4D4 (right) first and4D0 (left) second. An
    // unqualified occupied right slot is not permission to invent a left alias.
    reason=Reason::Source;
    if(!Preferred(out.player,read,out.item,out.side))return false;
    O::ShotSource source;
    if(out.side>1||!O::HeldBy(image,out.player,out.item,out.side,read)||!O::CaptureShotSourceWindow(image,out.item,read,source))return false;
    out.model=source.model;reason=Reason::Mask;
    if(!O::Read(out.model+0x21C,out.mask,read)||!out.mask||(out.mask&~0x7Fu))return false;
    std::uint8_t count=0;reason=Reason::Shape;
    if(!O::Read(out.model+0x220,count,read)||!count||count>4)return false;out.shape=count;
    reason=Reason::Asset;
    if(!O::Address(display+0x7A0,sizeof(out.resources))||!read(display+0x7A0,out.resources,sizeof(out.resources))||!out.resources[0])return false;
    // Native3663A0 unconditionally emits the matching shadow after each active
    // primary. Retaining only a primary while its shadow is missing would let
    // original code dereference an invalid7A8/7AC resource.
    std::uint32_t records[4][3]{};
    for(unsigned n=0;n<4;++n)if(n==0||n==2||out.resources[1]){
        auto& record=records[n];
        if(!O::Address(out.resources[n],sizeof(record))||!read(out.resources[n],record,sizeof(record))||!record[0]||
           !record[1]||record[1]>16384||!record[2]||record[2]>16384)return false;
    }
    // Recheck relationships after the bounded reads. No false-read result is
    // cached as an asset/ownership decision across native updates.
    reason=Reason::Changed;Snapshot after;std::uint32_t mask=0,resources[4]{},flags=0,busy=0;std::uint8_t shape=0;
    O::ShotSource afterSource;
    if(!O::Read(display,vt,read)||vt!=image+DisplayVtable||!O::Read(display+0x10,owner,read)||owner!=expectedPlayer||
       !O::CurrentPlayer(image,read,after.player)||after.player!=out.player||!O::HeldBy(image,out.player,out.item,out.side,read)||
       !Preferred(out.player,read,after.item,after.side)||after.item!=out.item||after.side!=out.side||
       !O::CaptureShotSourceWindow(image,out.item,read,afterSource)||source.root!=afterSource.root||source.model!=afterSource.model||
       source.marker!=afterSource.marker||source.markerGeometry!=afterSource.markerGeometry||
       !O::Read(out.model+0x21C,mask,read)||mask!=out.mask||!O::Read(out.model+0x220,shape,read)||shape!=out.shape||
       !read(display+0x7A0,resources,sizeof(resources))||std::memcmp(resources,out.resources,sizeof(resources))||
       !O::Read(out.player+0x818,flags,read)||flags!=out.actorFlags||
       !O::Read(out.player+0xD50,busy,read)||busy||!O::Read(out.player+0xD58,busy,read)||busy||
       !O::Read(out.player+0xD5C,busy,read)||busy)return false;
    for(unsigned n=0;n<4;++n)if(n==0||n==2||out.resources[1]){std::uint32_t afterRecord[3]{};
        if(!read(out.resources[n],afterRecord,sizeof(afterRecord))||std::memcmp(records[n],afterRecord,sizeof(afterRecord)))return false;}
    output=out;reason=Reason::Override;return true;
}
inline bool Override(bool nativeResult,bool enabled,bool vrScene,bool updateScope,std::uint32_t caller,
                     std::uint32_t updateScene,std::uint32_t currentScene,bool sourceQualified){
    return !nativeResult&&enabled&&vrScene&&updateScope&&caller==Caller&&updateScene&&updateScene==currentScene&&sourceQualified;
}
}
