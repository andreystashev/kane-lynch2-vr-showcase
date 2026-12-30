#pragma once
#include "native_weapon_kl2_ownership.hpp"
#include "native_camera_kl2_anchor.hpp"
namespace NativeLocomotionKL2Ownership {
namespace W=NativeWeaponKL2Ownership;
struct State {std::uint32_t vtable=0,id=0,flags=0;bool covered=false;};
// A player owns registered movement objects even while they are inactive.
// Only +6B4 (native vslot+5DC) is the currently executing movement identity.
template<class Reader> bool Capture(std::uintptr_t image,std::uintptr_t player,std::uintptr_t movement,Reader read,State& output,
                                     const Kl2NativeStartLayout::Movement& profile=Kl2NativeStartLayout::Standard.movement){
    State next;std::uint32_t current=0,owner=0,integrate=0,after=0;
    if(!W::Read(player+0x6B4,current,read)||current!=movement||
       !W::Read(movement,next.vtable,read)||!W::Read(movement+0x38,owner,read)||owner!=player||
       !W::Read(movement+0x44,next.id,read)||
       !W::Read(std::uintptr_t(next.vtable)+0x78,integrate,read)||integrate!=image+profile.integrate||
       !W::Read(player+0x438,next.flags,read))return false;
    const bool coverType=next.vtable==image+profile.coverType;
    if(coverType!=(next.id==8))return false;
    if(!W::Read(player+0x6B4,after,read)||after!=current||
       !W::Read(movement,after,read)||after!=next.vtable||
       !W::Read(movement+0x38,after,read)||after!=player)return false;
    next.covered=coverType;output=next;return true;
}
// Current local mover proof is supplied by the GPU player's existing ownership
// gate. Use its actual entity geometry, never a render-pose root for camera XYZ.
template<class Reader> bool GroundRoot(std::uintptr_t image,std::uintptr_t player,Reader read,
                                      NativeCameraMath::CameraPose& root,State& motion,
                                      const Kl2NativeStartLayout::Movement& profile=Kl2NativeStartLayout::Standard.movement){
    State next;NativeCameraMath::CameraPose pose;std::uint32_t movement=0,geometry=0,owner=0,after=0;
    if(!W::Read(player+0x6B4,movement,read)||!Capture(image,player,movement,read,next,profile)||next.vtable!=image+profile.groundType||(next.flags&0x800)||
       !W::Read(player+4,geometry,read)||!W::Read(geometry+0x60,owner,read)||owner!=player||
       !NativeCameraKL2Anchor::World(geometry,read,pose)||!W::Read(player+4,after,read)||after!=geometry||
       !W::Read(player+0x6B4,after,read)||after!=movement)return false;
    root=pose;motion=next;return true;
}

}
