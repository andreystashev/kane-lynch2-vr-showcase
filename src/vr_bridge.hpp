#pragma once
#include "vr_ipc.hpp"
struct IDirect3DDevice9;
struct IDirect3DSurface9;

namespace VRBridge {
using LogCallback=void(*)(const char*);
struct Stats {
    bool requested,running,ready;
    LONG error,submitted,visible,hmdPresent;
    std::uint32_t leftSequence,rightSequence;
    float ipdMeters;
    bool gpuRequested=false,gpuActive=false;
    unsigned shared9PollUs=0,shared9PairLimit=0;
    std::uint64_t shared9Paced=0,shared9WaitUs=0;
    std::uint64_t reservationLeft=0,reservationRight=0,guardedReady=0,slotContention=0;
    std::uint64_t allWriting=0,allReading=0,mixedOccupancy=0,otherOccupancy=0;
    std::uint64_t gpuCopies=0,gpuBusy=0,gpuFailures=0;
    unsigned gpuRetiredGenerations=0;
    unsigned gpuPhysicalTextures=0;
    std::uint64_t gpuSharedTextureBytes=0;
    std::uint64_t cpuPixelMappingBytes=0;
    const char* gpuReason="disabled";
    long gpuCreateResult=0;
};
// Live tracking sample published by the host (LibOVR space: x right, y up,
// z backward; forward is -z). Valid for 250 ms after trackingTick.
struct Tracking {
    bool valid;
    float orientation[4]; // x,y,z,w
    float position[3];    // metres from the recentered floor origin
    DWORD tick;
    double sensorTime;   // LibOVR sampling clock, coherent with orientation/position
    LONG recenterAck;    // tracking origin ID, read in the same seqlock as the pose
    float turnYaw;
};
void Initialize(const wchar_t* folder,LogCallback log);
bool Requested();
void Request(bool enable);
void Tick();
void SetPanelSize(unsigned widthMm,unsigned distanceMm);
void SetInputContext(LONG context);
void SetMovementYaw(float radians,bool goalValid=false,float goalYaw=0);
bool Ready();
// Copies the host-published per-eye offset (metres) and FOV tangents.
bool EyeConfig(int eye,float* offset,float* fov);
// Latest host tracking sample; valid=false while the host is silent.
Tracking HeadPose();
// Asks the host to ovr_RecenterTrackingOrigin; ack increments on completion.
void RequestRecenter();
long RecenterAck();
void SetNativeMenuReady(bool ready);
void SetGameplayState(bool coverKnown,bool covered,bool weaponLeft,bool humanShield=false,bool sniperAim=false,
    bool stanceKnown=false,bool crouched=false,unsigned pickupMask=0,unsigned recoveryKey=0,bool vaultAction=false,bool nativeTraversal=false,unsigned escapePrompts=0,bool weaponPrompt=false,bool propUse=false);
unsigned ReadEscapeActions();
bool GameplayHudVisible();
struct SecondaryFireInput {bool valid=false,pressed=false;DWORD tick=0;};
// Filtered Touch input only. Raw tracking/controller triggers must never
// bypass the host mapper's calibration, focus or menu consumption.
SecondaryFireInput ReadSecondaryFire();
SecondaryFireInput ReadVault();
bool ReadRecovery();
struct PickupInput {bool valid=false;unsigned hand=2;DWORD tick=0;unsigned eject=2;};
PickupInput ReadPickup();
unsigned ConsumeMenuCommand();
void SetGPUTransport(bool enable);
void SetSharedD3D9Transport(bool enable);
void SetSharedD3D9EarlyPoll(bool enable,unsigned intervalUs=1000);
void RenderProgress(IDirect3DDevice9* device);
bool RenderIdle(bool poll);
void SetShared9PairLimit(unsigned hz);
void PaceShared9(bool gameplay,bool loading=false);
int PublishGPU(IDirect3DDevice9* device,IDirect3DSurface9* back,unsigned mask,const VRIPC::EyeMetadata& metadata,bool nativePair);
void InvalidateGPU();
bool Publish(unsigned eye,const VRIPC::EyeMetadata& metadata,const std::uint8_t* pixels,
             std::uint32_t sourceStride=0,bool forceOpaque=false);
Stats Snapshot();
}
