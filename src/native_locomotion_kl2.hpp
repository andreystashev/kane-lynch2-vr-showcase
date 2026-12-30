#pragma once
#include <cstdint>
#include "native_camera_math.hpp"
namespace NativeLocomotionKL2 {
using LogCallback=void(*)(const char*);
struct Stats {bool installed=false;std::uint64_t walkApplied=0,crouchApplied=0,runApplied=0;float rawSpeed=0,scaledSpeed=0;bool motionKnown=false,covered=false,stanceKnown=false,crouched=false;
    std::uint64_t coverYawApplied=0,coverDirectionApplied=0,coverFacingApplied=0,coverDirectionRejected=0;
    bool cabinActive=false;std::uint64_t cabinSteps=0,cabinRejected=0;
    std::uintptr_t cabinParent=0,cabinCarrier=0;float cabinPosition[3]{};
    bool vaultAvailable=false;std::uint64_t vaultAttempts=0,vaultAccepted=0,vaultRejected=0;
    std::uintptr_t player=0,movement=0;std::uint32_t movementVtable=0,movementId=0;};
bool Install(unsigned walkPercent,unsigned crouchPercent,unsigned runPercent,LogCallback log);
Stats Snapshot();
void SimulationTick(std::uintptr_t player);
bool VaultActionAvailable(std::uintptr_t player);
bool VaultInProgress(std::uintptr_t player);
void SetVaultMode(bool enabled);
struct RoomRequest {
    std::uintptr_t player=0;std::uint32_t scene=0,reference=0,tick=0;
    NativeCameraMath::CameraPose base{};NativeCameraMath::Vec3 root{},tracking{};
    float units=100,nativeCrouchMetres=0;
};
// Render composes tracking with a fresh local wall certificate from simulation.
bool RoomscaleEye(const RoomRequest& request,NativeCameraMath::Vec3& offset,float* fade=nullptr);
struct RoomStats {std::uint64_t requests=0,certificates=0,blocked=0,queries=0,motion=0,rejected=0,penetrated=0;float leanMetres=0,stepMetres=0,fade=0;};
RoomStats RoomscaleStats();
struct RoomFadeDiagnostic {unsigned reason=0;float planeSideMetres=0,certificateErrorMetres=0,target=0;};
RoomFadeDiagnostic RoomFade();
}
