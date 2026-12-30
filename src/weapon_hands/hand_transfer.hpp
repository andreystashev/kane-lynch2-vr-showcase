#pragma once
#include "native_weapon_kl2_math.hpp"
namespace NativeHandTransfer {
using namespace NativeCameraMath;
inline bool OneHanded(bool typedTemplate,std::uint32_t category){return typedTemplate&&category<=2;}
// Pinned WEAPONTYPE enum: firearms0..7, launcher14 and rifles15..17.
// A visual dominant-hand change does not authorize native dual inventory.
inline bool Transferable(bool typedTemplate,std::uint32_t category){return typedTemplate&&(category<=7||(category>=14&&category<=17));}
struct Key {std::uintptr_t player=0,weapon=0;std::uint32_t reference=UINT32_MAX,scene=0;};
constexpr std::uint32_t HoldMs=2000;
struct State {
    Key key{};std::uint32_t tick=0,holdSince=0;unsigned hand=1;bool pressed[2]{},armed[2]{};bool valid=false,holding=false;
    unsigned Step(Key next,const Vec3 positions[2],const float grips[2],bool eligible,bool reload,std::uint32_t now,unsigned initial=1,bool requireDonorRelease=true){
        const bool known=eligible&&next.player&&next.weapon&&next.reference!=UINT32_MAX&&next.scene&&
            Finite(positions[0])&&Finite(positions[1])&&std::isfinite(grips[0])&&std::isfinite(grips[1])&&
            grips[0]>=0&&grips[0]<=1&&grips[1]>=0&&grips[1]<=1;
        const bool reset=!known||!valid||next.player!=key.player||next.weapon!=key.weapon||
            next.reference!=key.reference||next.scene!=key.scene||now-tick>250;
        if(reset){*this={};key=next;valid=known;hand=known&&initial<2?initial:1;tick=now;pressed[0]=grips[0]>.55f;pressed[1]=grips[1]>.55f;return hand;}
        bool edge[2]{};
        for(unsigned i=0;i<2;++i){const bool down=grips[i]>(pressed[i]?.4f:.55f);edge[i]=down&&!pressed[i];pressed[i]=down;
            if(edge[i])armed[i]=true;else if(!down)armed[i]=false;}
        const auto delta=Subtract(positions[0],positions[1]);
        const unsigned recipient=1-hand;
        const bool closeEnough=Dot(delta,delta)<=.14f*.14f;
        // A brief support grip or reload gesture must never change hands.
        // Start with a fresh receiving grip, keep it near for two seconds,
        // The native inventory path also requires donor release. The visual
        // production path preserves its existing both-grips-held hand-off.
        if(reload||!closeEnough||!pressed[recipient]||!armed[recipient]){
            holding=false;holdSince=0;if(reload||!closeEnough)armed[recipient]=false;
        }else{
            if(!holding){holding=true;holdSince=now;}
            if((!requireDonorRelease||!pressed[hand])&&now-holdSince>=HoldMs){hand=recipient;armed[0]=armed[1]=false;holding=false;holdSince=0;}
        }
        tick=now;return hand;
    }
};
// Wrist finger axis is common; palm/thumb axes are mirrored between hands.
inline CameraPose Wrist(CameraPose pose,unsigned physical,unsigned authored){
    if(physical!=authored){pose.basis.forward=Scale(pose.basis.forward,-1);pose.basis.up=Scale(pose.basis.up,-1);}
    return pose;
}
inline CameraPose Item(const CameraPose& physicalWrist,const CameraPose& authoredSocket,unsigned physical,unsigned authored,
                       const CameraPose* palmMapping=nullptr){
    if(physical!=authored&&palmMapping)
        return NativeWeaponKL2Math::ToWorld(physicalWrist,NativeWeaponKL2Math::ToWorld(*palmMapping,authoredSocket));
    // A rigid contact has ONE transform for orientation and translation.
    // ControllerTarget already encodes the opposite wrist's half-turn about
    // its finger axis. Reversing only socket Y left an extra 2*socket.Z offset.
    return NativeWeaponKL2Math::ToWorld(Wrist(physicalWrist,physical,authored),authoredSocket);
}
// Keep the exact item-local support contact when the primary hand changes.
// Convert the other wrist's basis too; position-only mirroring twists its arm.
inline CameraPose SupportSocket(const CameraPose& canonical,const CameraPose& grip,unsigned physical,unsigned authored,
                                const CameraPose* palmMapping=nullptr){
    if(physical==authored)return canonical;
    if(palmMapping)return NativeWeaponKL2Math::ToWorld(NativeWeaponKL2Math::ToWorld(*palmMapping,canonical),*palmMapping);
    const CameraPose identity{{{0,0,1},{0,1,0},{1,0,0}},{}};
    return Wrist(NativeWeaponKL2Math::ToWorld(Item(identity,grip,physical,authored),
        NativeWeaponKL2Math::ToLocal(grip,canonical)),1u-physical,1u-authored);
}
}
