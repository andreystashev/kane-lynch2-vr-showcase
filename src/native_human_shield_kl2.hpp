#pragma once
#include "native_weapon_kl2_ownership.hpp"
#include "native_body_math.hpp"

namespace NativeHumanShieldKL2 {
// Ordinary NPC shield only. +438/800 is generic MSG_DRAGSTART, not proof.
// The native paired action factory takes victim from player+A84; its start
// sets A54 bit2, and release/execute/throw act on carrier+10 and victim+14.
constexpr auto kNpcActorVtableRva=Kl2NativeStartLayout::Standard.interaction.shieldVictim;
struct Snapshot {
    bool active=false;
    std::uintptr_t player=0,victim=0,carrierGeometry=0,victimGeometry=0;
    std::uint32_t victimVtable=0,dragFlags=0;
    std::uint16_t state=0;
    bool dragFlagsKnown=false;
};
template<class Reader> bool State(std::uintptr_t player,Reader read,std::uint16_t& state,std::uint32_t& victim){
    namespace W=NativeWeaponKL2Ownership;
    std::uint32_t window[0x34/4]{};
    if(W::Read(player+0xA54,window,read)){
        state=static_cast<std::uint16_t>(window[0]);victim=window[0x30/4];return true;
    }
    return W::Read(player+0xA54,state,read)&&W::Read(player+0xA84,victim,read);
}
// Caller has freshly proved that player is the owned GPU actor. No cached
// worker boolean or generic dragging flag can authorize the render bypass.
template<class Reader> bool CaptureOwned(std::uintptr_t image,std::uintptr_t player,Reader read,Snapshot& out,
                                         const Kl2NativeStartLayout::Layout& profile=Kl2NativeStartLayout::Standard){
    namespace W=NativeWeaponKL2Ownership;
    std::uint32_t carrier[2]{},victimHead[2]{},victim=0,owner=0,method=0;
    std::uint16_t state=0;
    if(!W::Read(player,carrier,read)||carrier[0]!=image+profile.player.playerType||
       !State(player,read,state,victim)||!(state&2)||!victim||victim==player||
       !W::Read(victim,victimHead,read)||victimHead[0]!=image+profile.interaction.shieldVictim||
       !W::Read(std::uintptr_t(victimHead[0])+0x88,method,read)||method!=image+profile.interaction.shieldVictimState||
       !W::Read(std::uintptr_t(victimHead[0])+0x130,method,read)||method!=image+profile.interaction.shieldVictimMethod||
       !W::Read(std::uintptr_t(carrier[1])+0x60,owner,read)||owner!=player||
       !W::Read(std::uintptr_t(victimHead[1])+0x60,owner,read)||owner!=victim)return false;
    // Retire a relation which changed while its independent ends were read.
    std::uint32_t currentCarrier[2]{},currentVictim[2]{},current=0;std::uint16_t currentState=0;
    if(!State(player,read,currentState,current)||currentState!=state||current!=victim||
       !W::Read(player,currentCarrier,read)||currentCarrier[0]!=carrier[0]||currentCarrier[1]!=carrier[1]||
       !W::Read(victim,currentVictim,read)||currentVictim[0]!=victimHead[0]||currentVictim[1]!=victimHead[1]||
       !W::Read(std::uintptr_t(carrier[1])+0x60,owner,read)||owner!=player||
       !W::Read(std::uintptr_t(victimHead[1])+0x60,owner,read)||owner!=victim)return false;
    Snapshot next;next.active=true;next.player=player;next.victim=victim;next.carrierGeometry=carrier[1];
    next.victimGeometry=victimHead[1];next.victimVtable=victimHead[0];next.state=state;
    next.dragFlagsKnown=W::Read(player+0x438,next.dragFlags,read);
    out=next;return true;
}
// Worker-side exact current-player context, e.g. a bounded20ms poll. Return
// false clears the caller's publication; output is transactional on rejection.
template<class Reader> bool Capture(std::uintptr_t image,Reader read,Snapshot& out){
    std::uintptr_t player=0,current=0;Snapshot next;
    if(!NativeWeaponKL2Ownership::CurrentPlayer(image,read,player)||!CaptureOwned(image,player,read,next)||
       !NativeWeaponKL2Ownership::CurrentPlayer(image,read,current)||current!=player)return false;
    out=next;return true;
}
inline bool PreserveRoot(const Snapshot& pair,std::uintptr_t player,const NativeCameraMath::CameraPose& raw,
                         NativeBodyMath::FollowState& follow,NativeCameraMath::CameraPose& out){
    if(!pair.active||!player||pair.player!=player||!pair.victim||pair.victim==player||
       !NativeCameraMath::ValidatePose(raw,.05f))return false;
    out=raw;follow={};return true;
}
}
