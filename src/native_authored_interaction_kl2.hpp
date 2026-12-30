#pragma once
#include "native_weapon_kl2_ownership.hpp"

// Native player virtual+388 (RVA36EA90) reads player+19C -> manager+4,
// the currently executing action. Exact KL2 action classes only; no key,
// controller pose, generic movement flag or proximity infers an interaction.
namespace NativeAuthoredInteractionKL2 {
enum class Kind {None,AirlockEnter,AirlockComplete,AirlockAbort,KickDoor,Vault};
struct Snapshot {Kind kind=Kind::None;std::uintptr_t player=0,manager=0,action=0;std::uint32_t vtable=0;};
inline Kind Class(std::uintptr_t image,std::uint32_t vtable,unsigned& ownerOffset,
                  const Kl2NativeStartLayout::Interaction& profile=Kl2NativeStartLayout::Standard.interaction){
    ownerOffset=8;
    if(vtable==image+profile.airlockEnter)return Kind::AirlockEnter;
    if(vtable==image+profile.airlockComplete)return Kind::AirlockComplete;
    if(vtable==image+profile.airlockAbort)return Kind::AirlockAbort;
    if(vtable==image+profile.kickDoor){ownerOffset=0xC;return Kind::KickDoor;}
    if(vtable==image+profile.vault)return Kind::Vault;
    return Kind::None;
}
template<class Reader> bool Current(std::uintptr_t image,std::uintptr_t expectedPlayer,Reader read,Snapshot& out,
                                    const Kl2NativeStartLayout::Layout& profile=Kl2NativeStartLayout::Standard){
    namespace W=NativeWeaponKL2Ownership;
    std::uintptr_t player=0;std::uint32_t manager=0,action=0,vtable=0,owner=0,currentManager=0,currentAction=0;
    unsigned ownerOffset=0;
    if(!W::CurrentPlayer(image,read,player,profile.player)||player!=expectedPlayer||
       !W::Read(player+0x19C,manager,read)||!manager||!W::Read(manager+4,action,read)||!action||
       !W::Read(action,vtable,read))return false;
    const auto kind=Class(image,vtable,ownerOffset,profile.interaction);
    if(kind==Kind::None||!W::Read(action+ownerOffset,owner,read)||owner!=player||
       !W::Read(player+0x19C,currentManager,read)||currentManager!=manager||
       !W::Read(manager+4,currentAction,read)||currentAction!=action)return false;
    out={kind,player,manager,action,vtable};return true;
}
}
