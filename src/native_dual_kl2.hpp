#pragma once
#include <cstdint>
namespace NativeDualKL2 {
using LogCallback=void(*)(const char*);
using SimulationCallback=void(*)(std::uintptr_t player);
enum class Reason : unsigned {None,Disabled,GameplayStale,Scene,Tracking,Context,Inventory,Ownership,Reference,NativeAttach,Postcondition,Selection,SourceChanged,Ammo,Rate,RenderedShot,Controller,FireMode};
const char* ReasonName(Reason);
const char* ControllerRejectName(unsigned);
struct Stats {
    bool installed=false,enabled=false,pinned=false,dualEquipped=false;
    std::uint64_t controlCalls=0,transferAttempts=0,transfers=0,transferRejected=0;
    std::uint64_t returnTransfers=0;
    std::uint64_t handGuardKeptLeft=0,handGuardRejectedRight=0;
    std::uint32_t handGuardCaller=0,handGuardReference=0;
    unsigned handGuardSide=2,handGuardDecision=0;
    std::uint64_t pickupApplied=0,pickupRejected=0;unsigned pickupHand=2;
    std::uint64_t pickupQueued=0;bool pickupPending=false;unsigned pickupRequestedHand=2;std::uint32_t pickupRequestTick=0;
    std::uint64_t pickupRestored=0;
    std::uint64_t switchAttempts=0,rightSwitches=0,switchRejected=0,getterOverrides=0;
    std::uint64_t leftFireAttempts=0,leftFireRequests=0,leftFireRejected=0,leftTriggerReleases=0;
    std::int32_t leftAmmoBefore=-1,leftAmmoAfter=-1;
    std::uint32_t leftFireTick=0;
    std::uint32_t leftFireMode=0;
    std::uint32_t leftItemState=0;
    float leftFireRateSeconds=0;
    bool leftTriggerHeld=false,leftTriggerBlocked=true,leftFireEligible=false;
    std::uint32_t gameplayEpoch=0,gameplayObservedEpoch=0,gameplayActivationTick=0,leftInputTick=0;
    bool gameplayReleaseRequired=true;
    bool filteredLeftFire=false,filteredInputFresh=false;
    std::uint32_t filteredInputTick=0;
    bool controllerQualified=false;
    std::uintptr_t controller=0,controllerItem=0,controllerModel=0;
    std::uint32_t controllerVtable=0,controllerOwner=0,controllerAlternateOwner=0;
    unsigned controllerReject=0;
    Reason leftFireReason=Reason::None;
    std::uint32_t tick=0,scene=0,recenterAck=UINT32_MAX,thread=0;
    std::uintptr_t player=0,left=0,right=0;
    std::uint32_t leftSelection=0,rightSelection=0,leftReference=0,rightReference=0;
    Reason reason=Reason::None;
};
bool Install(bool enabled,LogCallback log);
// One exact owned simulation callback shared with read-only aim collision.
// The receiver must qualify its own current scene/source/recenter context.
void SetSimulationCallback(SimulationCallback callback);
bool SimulationAvailable();
bool SimulationCallbackActive(std::uintptr_t player);
// Worker publication only: native commands execute in the owned native
// ControlWeapons/ChangeWeapon simulation callbacks, never on the worker.
void SetGameplayActive(bool active);
Stats Snapshot();
}
