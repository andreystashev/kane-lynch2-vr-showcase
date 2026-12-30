#pragma once
#include <cstdint>
#include <cstddef>
#include "physical_reload_kl2.hpp"
namespace NativeReloadKL2 {
using LogCallback=void(*)(const char*);
struct Stats {bool installed=false,active=false;std::uint64_t started=0,updated=0,finished=0,armApplied=0;
    bool physicalEnabled=false,physicalActive=false,physicalConfigured=false,physicalProfile=false,physicalSimulation=false,physicalAvailable=false;unsigned physicalPhase=0;
    std::uint64_t physicalStarted=0,physicalWaiting=0,physicalInserted=0,physicalRejected=0;
    std::uint64_t nativeSuppressed=0,manualRacks=0,magazinePartsHidden=0,slidePartsMoved=0,groundContacts=0,soundsPlayed=0;
    unsigned physicalReject=0,physicalCategory=UINT32_MAX;bool physicalPoseBound=false;};
const char* PhysicalRejectName(unsigned reason);
bool Install(bool enabled,LogCallback log);
bool Active(std::uintptr_t player);
void ArmApplied();
Stats Snapshot();
// Worker permission only; all action decisions remain on the simulation thread.
void SetPhysicalMode(bool enabled,bool available);
void SetRecoverEjectedAmmo(bool recover);
bool PhysicalActive(std::uintptr_t player);
bool BlockPhysicalFire(std::uintptr_t player,std::uintptr_t item,std::uintptr_t nativeCaller=0);
bool ReserveBeltGrip(std::uintptr_t player,std::uintptr_t weapon,std::uint32_t generation,unsigned side,NativeCameraMath::Vec3 delta,bool press,bool aimed,bool nearObject);
bool HandGripActive(std::uintptr_t player,unsigned side);
bool PreferSlideGrip(std::uintptr_t player,std::uintptr_t weapon,unsigned side,const NativeCameraMath::CameraPose& gunWrist,const NativeCameraMath::CameraPose& handWrist);
bool FingerContactEnabled();
void SetFingerContact(std::uintptr_t player,std::uintptr_t rig,std::uintptr_t rest,unsigned side,const NativeCameraMath::CameraPose& wristLocal,float units);
bool HandGripGeometry(std::uintptr_t player,unsigned side,const NativeCameraMath::CameraPose& gunWrist,const NativeCameraMath::CameraPose& handWrist,NativeCameraMath::CameraPose& shape,NativeCameraMath::Vec3& half,bool& slide);
bool ReloadHandTarget(std::uintptr_t player,unsigned side,const NativeCameraMath::CameraPose& gunWrist,NativeCameraMath::CameraPose& wrist);
struct PickupFeedback {std::uintptr_t player=0;std::uint32_t tick=0,pickedTick=0;float unitsPerMetre=100;NativeCameraMath::Vec3 target{};unsigned targetRounds=0,pickedRounds=0;bool targetAvailable=false;std::uint32_t ejectedTick=0;};
PickupFeedback SnapshotPickupFeedback();
bool IndependentEject();
bool EjectOffhand(std::uintptr_t player,std::uintptr_t item,std::uint32_t generation,unsigned hand);
bool ManualEjectAvailable(std::uintptr_t player,std::uintptr_t item,std::uint32_t generation);
bool SuppressReloadHint(std::uintptr_t player,std::uint32_t recenterAck);
PhysicalReloadKL2::Visual PhysicalVisual();
void SimulationTick(std::uintptr_t player);
bool HasDetachedMagazines();
using PartReader=bool(*)(std::uintptr_t,void*,std::size_t);
bool HideDetachedMagazine(std::uintptr_t entry,std::uintptr_t extra,NativeCameraMath::CameraPose& out,PartReader read);
bool RemapRigidPart(std::uintptr_t entry,std::uintptr_t extra,const NativeCameraMath::CameraPose& rendered,NativeCameraMath::CameraPose& output,bool captureContact=true,std::uintptr_t actualState=0);
}
