#pragma once
#include "native_hands_kl2.hpp"
#include "hands_ipc.hpp"
namespace NativeThrowableKL2 {
using LogCallback=void(*)(const char*);
struct Stats {
    bool installed=false;
    std::uint64_t heldFrames=0,rendered=0,renderRejected=0,throwsTracked=0,throwsRejected=0;
    std::uint64_t gestureThrows=0,directTakes=0;
    std::uintptr_t item=0,component=0;unsigned hand=2;
    unsigned heldMask=0,releaseCount[2]{},renderCount[2]{};
    std::uint32_t carried[2]{};
    unsigned takeReject=0,takeAttempts=0,lastRenderReject=0;
    bool directProfile=false,releaseCaptured=false;
    float launchSpeed=0,travelMetres=0,horizontalMetres=0;
    std::uint64_t renderReasons[9]{};
    std::uint64_t carryTracked=0,carryRejected=0;
    float origin[3]{},direction[3]{};
};
bool Install(LogCallback log);
bool TryTake(std::uintptr_t player,unsigned side,const NativeHandsKL2::VisualFrame& frame,
             const NativeCameraMath::CameraPose& wrist,std::uint32_t item,std::uint32_t component);
struct Portable {
    unsigned hand=2;
    std::uint32_t item=0,component=0;
    NativeCameraMath::CameraPose socket{};
};
struct Pair {
    Portable hand[2]{};
    unsigned Mask() const {return (hand[0].item?1u:0u)|(hand[1].item?2u:0u);}
};
Pair CurrentCarry(std::uintptr_t player);
void CarryTick(std::uintptr_t player,const HandsIPC::Frame& input,const HandsIPC::Releases& releases);
struct Interaction {bool reserved=false,use=false;};
Interaction GripAction(std::uintptr_t player);
bool Holding(std::uintptr_t player,std::uint64_t generation);
unsigned DrawHands(std::uintptr_t player,std::uint64_t generation);
std::uintptr_t HeldRoot(std::uintptr_t player,std::uint64_t generation,std::uintptr_t& other);
bool Transform(std::uintptr_t player,std::uint64_t generation,std::uintptr_t entry,std::uintptr_t geometry,
               const NativeCameraMath::CameraPose* raw,NativeCameraMath::CameraPose& output);
// Exact owned ThrowObject action only, including native follow-through.
bool Throwing(std::uintptr_t player);
bool ArmTarget(std::uintptr_t player,std::uint32_t reference,std::uint64_t pair,float units,
               const NativeCameraMath::CameraPose& centre,const NativeCameraMath::CameraPose& controller,
               NativeCameraMath::CameraPose& output);
struct AnimationStats {bool profile=false,active=false;std::uint32_t tick=0;std::uint64_t applied=0,returned=0;std::uintptr_t item=0,action=0;float weight=0,deltaMetres=0;};
AnimationStats Animation();
Stats Snapshot();
}
