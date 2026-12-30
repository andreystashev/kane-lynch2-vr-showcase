#pragma once
#include <cstdint>
#include "native_camera_math.hpp"
#include "native_weapon_kl2_context.hpp"
#include "weapon_hands/held_pose.hpp"
namespace NativeHandsKL2 {struct VisualFrame;}

namespace NativeWeaponKL2 {
using LogCallback=void(*)(const char*);
struct Stats {
    bool installed=false;
    std::uint64_t calls=0,tracked=0,passthrough=0;
    std::uintptr_t weapon=0;
    int hand=-1;
    std::uint64_t worldCalls=0,meshCandidates=0,meshOwned=0,meshTracked=0;
    std::uint64_t rigidCalls=0,rigidTracked=0,freshRejected=0;
    std::uint64_t fireCalls=0,fireTracked=0,fireRejected=0,attachmentCalls=0,attachmentTracked=0;
    std::uint64_t localFireCalls=0,firePassthrough=0;
    std::uint64_t targetRestored=0,targetRestoreRejected=0,headAttachmentWorlds=0;
    std::uint64_t renderedMuzzleCaptured=0,renderedMuzzleRejected=0;
    std::uint64_t pendingMuzzleTracked=0,pendingMuzzleConsumed=0,pendingMuzzleRestored=0,pendingMuzzleChanged=0;
    bool muzzleFlashInstalled=false;std::uint64_t muzzleFlashAligned=0,muzzleFlashSocketAligned=0,muzzleFlashSocketRejected=0;
    std::uint64_t nativeOriginRestored=0;
    bool nativeNearbyOriginConfigured=false;
    unsigned nativeNearbyOriginMode=0;
    std::uint64_t nativeNearbyOriginApplied=0,nativeNearbyOriginRejected=0;
    std::uint64_t latePlayerTargetRestored=0,lateEntityTargetRestored=0;
    std::uint64_t settledSocketAcquisitions=0;
    std::uint64_t gripRecoilEvaluated=0,gripRecoilHeld=0,gripRecoilBypassed=0,gripRecoilResets=0;
    float gripRawDeltaMetres[2]{},gripRawDeltaDegrees[2]{},gripRenderedDeltaMetres[2]{},gripRenderedDeltaDegrees[2]{};
    std::uint32_t fireThread=0;
    unsigned lastFireReject=0;
    std::uint64_t fireRejectCounts[8]{};
    float shotOrigin[3]{},shotDirection[3]{};
    std::uint64_t nativeParamsTracked=0;
    bool barrelAimConfigured=false;
    bool reducedSpreadActive=false;
    std::uint64_t reducedSpreadApplied=0,reducedSpreadSmg=0,reducedSpreadSupported=0;
    std::uint64_t barrelAimDraws=0,barrelAimFallbackDraws=0;
    float nativeParamsTargetErrorMetres=0,nativeParamsRayErrorDegrees=0;
    float nativeParamsReferenceOrigin[3]{},nativeParamsTarget[3]{};
    // Read-only worker-side observation, retained in status files after exit.
    // Raw fields do not authorize rendering; heldValid uses the existing gate.
    std::uintptr_t heldPlayer=0,rawItem[2]{},handVtable[2]{},itemVtable[2]{},targetSetter[2]{};
    std::uint32_t handEnabled[2]{},handAttacher[2]{};
    bool heldValid[2]{};
    std::uintptr_t itemGeometry[2]{},geometryOwner[2]{};
    bool geometryBacklinkValid[2]{};
    std::uint64_t negativeMeshHits=0;
    bool meshFastPath=true;
    bool meshWindowFastPath=true;
    std::uint64_t stowedCaptures=0,stowedOwned=0,stowedHidden=0,stowedViewRejected=0;
    std::uint64_t stowedShadowHidden=0;
    std::uint64_t opticGunHidden=0;
    std::uint64_t shadowWeaponTracked=0,shadowWeaponRejected=0;
    std::uint64_t projectedShadowWorldPreserved=0;
    std::uintptr_t stowedWeapon=0;
    unsigned stowedRole=0;
    std::uint64_t rigidInnerWorldBypassed=0;
    bool identityWorldQualified=false;
    bool preparationQualified=false;
    unsigned preparationMode=0,preparationEffective=0;
    std::uint64_t preparedBasis=0,preparedAcrossEyes=0,preparedMiss=0,preparedUnrelated=0,preparedEntry=0;
    std::uint64_t verifiedBasis=0,verifiedUnrelated=0,preparationErrors=0;
    std::uint64_t identityWorldBypassed=0;
};
// Remap the game's held firearm draw to the solved native wrist and use its
// pointing ray for the native weapon target setter and actual Fire muzzle.
// Native Fire owns ballistics. Only its cone angle can be reduced on request.
bool Install(bool enabled,LogCallback log,bool barrelAim=true,unsigned diagnosticHooks=2047,bool reducedSpread=false);
Stats Snapshot();
struct WeaponContext : NativeWeaponKL2Context::Snapshot {
    std::uint32_t tick=0,scene=0;
    bool sceneActive=false,reloadKnown[2]{},reloading[2]{};
    unsigned physicalHand[2]{0,1};
};
// Bounded worker poll; callers publish a new empty value on failure/staleness.
// No native commands or heap writes. Native slot identity is distinct from
// the physical hand used by the single-item visual transfer.
WeaponContext SnapshotContext();
struct ScopeAim {
    std::uintptr_t player=0,weapon=0,root=0,model=0,marker=0,markerGeometry=0;
    std::uint32_t tick=0,sourceTick=0,scene=0,recenterAck=UINT32_MAX;
    std::uint64_t pairId=0;
    unsigned nativeSide=2,physicalHand=2;
    NativeCameraMath::CameraPose physicalCentre{};
    NativeCameraMath::Vec3 muzzle{},target{};
};
// Current owned HMD solve, before a separate optic view is applied. Prior
// draw data may supply only the same canonical socket, not old world aim.
bool CaptureScopeAim(const NativeHandsKL2::VisualFrame&,ScopeAim&);
// Simulation-thread read-only preview of the existing per-item Fire proof.
// It authorizes no shot by itself and never changes target/muzzle/item state.
bool RenderedShotReady(std::uintptr_t player,std::uintptr_t item,unsigned side,
                       std::uint32_t recenterAck,std::uint32_t scene);
// Read-only native-hand transfer gate: do not rebase a new LEFT native slot
// from a transitional supporting wrist before a canonical socket exists.
bool CanonicalGripReady(std::uintptr_t player,std::uintptr_t item,unsigned side,
                        std::uint32_t recenterAck,std::uint32_t scene);
// Worker-controlled compatibility/A-B switch; rendering/ownership unchanged.
void PublishWorldCounters();
void SetWorldPreparation(unsigned mode);
void SetMeshFastPath(bool enabled);
void SetMeshWindowFastPath(bool enabled);
// Diagnostic hot A/B; defaults off and is captured once per owned Fire.
void SetNativeNearbyOrigin(bool enabled);
void SetNativeNearbyOriginMode(unsigned mode);
// Read-only visual trace. Axis dots are [marker forward, up, right] versus
// the actual controller target ray; they do not guess which axis is a barrel.
struct VisualSample {
    bool valid=false;
    std::uintptr_t player=0,weapon=0;
    std::uintptr_t rigModel=0,rigRest=0;
    bool canonical=false;
    int hand=-1;
    std::uint32_t tick=0,recenterAck=UINT32_MAX;
    std::uint64_t pairId=0;
    float muzzle[3]{},aim[3]{},markerForward[3]{},markerUp[3]{},markerRight[3]{},markerAimDot[3]{};
    float gripPositionMetres[3]{},gripBasisFUR[9]{};
    unsigned physicalHand=2;
    bool palmsKnown=false;
    float palmPositionMetres[2][3]{},palmMappingPositionMetres[3]{},palmMappingBasisFUR[9]{};
    float canonicalGripPositionMetres[3]{},sourcePalmPositionMetres[3]{};
    float sourcePalmBasisFUR[9]{},targetPalmBasisFUR[9]{};
};
struct VisualDiagnostics {
    VisualSample latest[2]{},atFire{},firstAfterFire{};
    std::uint64_t eventSerial=0;
    std::uint32_t eventTick=0;
    float postFireMaxGripMetres=0,postFireMaxGripDegrees=0;
    bool cpuBeforeValid=false,cpuAfterValid=false;
    float cpuLocalDeltaMetres=0,cpuLocalDeltaDegrees=0;
};
VisualDiagnostics SnapshotVisualDiagnostics();
// Read a recently rendered barrel's local ray in the current solved wrist.
bool CaptureLaserMuzzle(const NativeHandsKL2::VisualFrame& hands,unsigned side,VisualSample& output);
struct PartDiagnostic {
    std::uintptr_t entry=0,geometry=0,player=0,weapon=0;
    std::uint32_t tick=0,shotTick=0,scene=0;
    float rawMetres=0,rawDegrees=0,renderedMetres=0,renderedDegrees=0;
    float beforeRaw[12]{},peakRaw[12]{},beforeRendered[12]{},peakRendered[12]{};
};
struct PartDiagnostics {PartDiagnostic parts[32]{};};
PartDiagnostics SnapshotPartDiagnostics();
// One live ownership proof and retained contact for the complete hand solve.
// Primary alignment does not expire when the gun was culled/not drawn. Only
// the optional NEW supporting-hand candidate depends on a recent native draw.
bool CaptureHeldPose(const NativeHandsKL2::VisualFrame& visual,std::uintptr_t weapon,std::uint32_t scene,
                     HeldWeaponPose::Definition& output,unsigned nativeSide=1);
struct SupportAnchorSource {
    std::uintptr_t root=0,model=0,marker=0,markerGeometry=0;
    bool anchorValid=false,closeGrip=false;
    // Diagnostic stage only; zero means a proved source. Age/separation do
    // not authorize a new grip and are never a replacement for ownership.
    unsigned reject=0;
    std::uint32_t ageMs=0;
    float nativeSeparationMetres=-1;
};
// True means fresh same-item ownership/source proof, independently of whether
// the native animation currently offers an authored foregrip candidate. The
// caller can keep its already held socket through a transient invalid candidate
// but must retire the latch when this proof fails or the source token changes.
// New acquisition must request source and require anchorValid; wristToSupport
// is written only when that candidate flag is true.
bool SupportAnchor(std::uintptr_t player,std::uintptr_t rigModel,std::uintptr_t weapon,
                   std::uint32_t reference,std::uint32_t scene,float units,
                   NativeCameraMath::CameraPose& wristToSupport,SupportAnchorSource* source=nullptr,
                   unsigned nativeSide=1,unsigned physicalHand=1);
// Most recent exact local FF-origin correction, actor/reference bounded.
// Timestamp is not a claim that a projectile hit or damage was applied.
bool RecentTrackedFire(std::uintptr_t player,std::uint32_t recenterAck,std::uint32_t& tick,int* side=nullptr);
bool RecoilSceneActive();
std::uint32_t RecoilSceneGeneration();
// Called with actual gameplay/menu availability, not every GPU subpass.
// A transition retires draw-only recoil history and immutable gun snapshots.
void SetRecoilSceneActive(bool active);
}
