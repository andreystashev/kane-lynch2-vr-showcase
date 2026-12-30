#pragma once
#include "native_geometry_links_kl2.hpp"
#include <cstdint>
#include "native_camera_math.hpp"

// Native KL2 skeletal hands: native animation is read-only. A copy of the
// current GPU skin palette receives arm IK; gameplay bones are never written.
namespace NativeHandsKL2 {
using LogCallback=void(*)(const char*);
enum class SupportGripReason : unsigned {
    None,Disabled,Tracking,NoHeldGun,Transferred,HandUnavailable,SourceProof,
    Reload,CandidateUnavailable,NeedFreshPress,OutOfReach,Held,BlendRelease,
    Released,InvalidInput,ContextChanged,TrackingGap,IKRejected
};
struct SupportGripDiagnostic {
    std::uint64_t samples=0,eligibleSamples=0,sourceSamples=0,candidateSamples=0,pressedSamples=0;
    std::uint64_t heldSamples=0,appliedSamples=0,retainedSamples=0,sourceLosses=0;
    std::uint32_t tick=0,sourceAgeMs=0,sourceReject=0;
    SupportGripReason reason=SupportGripReason::None;
    std::uintptr_t player=0,model=0,weapon=0,leftItem=0;
    std::uint64_t pairId=0;
    bool enabled=false,tracking=false,owned=false,eligible=false,sourceProved=false,candidateValid=false;
    bool gunTracked=false,supportAvailable=false,handPoseValid=false;
    bool pressed=false,edge=false,held=false,retained=false,frozen=false,applied=false,requestValid=false,ikClamped=false;
    bool reachAdjusted=false,reachBoundsRejected=false;
    unsigned nativeHand=1,weaponHand=1,supportHand=0;
    bool primaryAligned=false,primaryCanonical=false,primaryPalmKnown=false;
    unsigned primaryCategory=UINT32_MAX;
    float primaryBeforeDegrees=0,primaryAfterDegrees=0;
    NativeCameraMath::CameraPose primaryPointer{};
    float grip=0,weight=0,captureDistanceMetres=-1,handSeparationMetres=-1,nativeSeparationMetres=-1,targetErrorMetres=-1;
    float reachScale=1,extensionMetres=0,unanchoredErrorMetres=0;
    float jointFitCorrectionMetres=0;
    NativeCameraMath::CameraPose gunWrist{},controller{},socket{},requestedSupport{},finalSupport{};
};
const char* SupportGripReasonName(SupportGripReason reason);
struct Stats {
    bool installed=false;
    unsigned handSourceReject=0,handSourceTick=0;
    bool virtualBinders=false;
    bool headAttachmentInstalled=false;
    std::uint64_t calls=0,playerCalls=0,applied[2]{},clamped[2]{},rejected=0;
    std::uint64_t insideRenderCalls=0,outsideRenderCalls=0;
    std::uint64_t gpuPalettes=0,gpuRejected=0,headHidden=0;
    std::uint64_t headNeckHidden=0,headHelperHidden=0;
    unsigned headMaskBones=0;
    std::uint64_t headAttachmentCalls=0,headAttachmentHidden=0;
    std::uint64_t headNegativeEntryHits=0,foreignPaletteRejected=0;
    bool headBinderFastPath=true;
    std::uint64_t headAttachmentRejects[12]{};
    unsigned headAttachmentLastReject=0,headAttachmentRole=0,headAttachmentCount=0;
    std::uintptr_t headAttachmentRoot=0,headAttachmentOwner=0,headAttachmentEntry=0;
    std::uint64_t gpuUploadInvalidated=0,gpuCacheRejected=0,gpuPaletteReused=0,stereoPathReused=0;
    std::uint64_t ownPaletteUploads=0,collapsedHeadUploads=0,shaderRowsInspected=0;
    std::uint64_t gpuBinderCalls=0,gpuPlayerBinds=0,gpuNoContext=0;
    std::uint64_t helperApplied[2]{},lazyVisualPrepared=0,lazyVisualCacheHits=0,lazyVisualRejected=0;
    std::uint64_t recoilAnchorCalls=0,recoilAnchorHeld=0;
    std::uint64_t reloadCameraHeld=0;
    float reloadCameraShiftMetres=0;
    bool stableIdlePose=true,idlePoseActive=false,shadowTrackedArms=true;
    std::uint64_t idlePoseHeld=0,idleEyeHeld=0,shadowPalettes=0,shadowRejected=0;
    std::uint64_t shadowVisualPrepared=0,shadowVisualRejected=0;
    std::uint64_t shadowHeadAttachments=0,shadowHeadRejected=0;
    std::uint64_t preparedCacheHits=0,preparedCacheMisses=0;
    std::uintptr_t shadowVisualEntry=0,shadowVisualCache=0;
    std::uint64_t shadowVisualPair=0,shadowVisualGeneration=0;
    float idleEyeShiftMetres=0;
    unsigned shadowNativeHeadBones=0;
    std::uint64_t supportGripApplied=0;
    SupportGripDiagnostic supportGripDiagnostic;
    SupportGripDiagnostic lastHeldSupportDiagnostic;
    std::uint64_t handTransfers=0;
    unsigned weaponHand=1;
    std::uint64_t leftGripFingersApplied=0;
    std::uint64_t recoilBodyHeld=0,handRecoilApplied[2]{};
    bool recoilBodyActive=false;
    float recoilAnchorShiftMetres[3]{};
    std::uint32_t frameThread=0,bindThread=0;
    float requestedDistanceMetres[2]{},armReachMetres[2]{},targetErrorMetres[2]{};
    float residualTwistDegrees[2]{};
    std::uintptr_t player=0,model=0;
    std::uint32_t ageMs=0;
    std::uint64_t nonEyePalettePreserved=0,authoredInteractionDraws=0;
    std::uint64_t authoredHeadPreserved=0,authoredHeadAttachmentPreserved=0;
    unsigned authoredInteractionKind=0;
    std::uintptr_t authoredInteractionAction=0;
};
bool Install(bool enabled,LogCallback log);
// Phase 2: call AFTER NativeCameraKL2::Install has validated original Geom
// binder bytes. This installs only 1500C0/4731F0/4B2BC0 post-binder scopes;
// the shared WORLD and rigid hooks remain owned by the weapon adapter.
bool InstallHeadAttachmentDrawHooks(LogCallback log);
void SetFrame(const NativeCameraMath::CameraPose& trackedEye,
              const float rawHeadOrientation[4],const float rawHeadPosition[3],
              const float eyeOffset[3],float worldUnitsPerMetre,std::uint64_t pairId,
              double sensorTime=0,std::uint32_t recenterAck=UINT32_MAX,
              std::uint64_t stereoTransaction=0,unsigned eye=2,bool characterScene=false);
void ClearFrame();
// Authored interaction scopes cancel hand gestures even when the native
// animation is shorter than the tracking-gap timeout. Call on render thread.
void CancelHandGestures();
// Native simulation-thread hand equip/unequip changed ownership. Retire the
// old visual transfer alias immediately, including cached same-pair solves.
void NativeOwnershipChanged();
// Only a fresh owned GPU camera draw can authorize visual weapon changes.
// ClearFrame immediately closes this gate for UI and other camera passes.
std::uint64_t NegativeGeometryTag(std::uint64_t generation);
std::uint64_t PreparedGeometryTag(std::uint64_t generation,std::uintptr_t actor,unsigned slot);
bool ForeignHeadGeometry(std::uint64_t generation,std::uintptr_t actor,std::uintptr_t geometry,std::uint64_t stamp);
void RecordForeignHead(std::uintptr_t entry,std::uint64_t generation);
std::uint64_t SharedGeometryCount();
bool DrawFrameActive(std::uint64_t& pairId,std::uint64_t* generation=nullptr);
unsigned WeaponHand();
unsigned PickupMask();
// Worker-safe permission transition; no native actor/item writes.
void GameplayTransition(bool active);
void PreferPickupHand(std::uintptr_t player,std::uintptr_t weapon,std::uintptr_t root,std::uintptr_t model,
                      unsigned hand,std::uint32_t scene,std::uint32_t reference);
// Shared WORLD/rigid hook owners call this before their item remap. Produces
// a draw-local collapsed WORLD only for an exact current-player HEAD/head
// attacher record and its bounded geometry children in the active eye pass.
// Native source geometry, animation, attachment records and state are untouched.
bool HideHeadAttachment(std::uintptr_t entry,const NativeCameraMath::CameraPose& raw,
                        NativeCameraMath::CameraPose& hidden,std::uintptr_t actualState=0,bool nativeRigidResult=false);
// Same hook invocation's SHA-qualified mesh vtable and +15C..+198 window have
// already been read by NativeWeaponKL2. Reuse that proof, and read WORLD only
// for an owned head. The current player/attachment/generation gates stay fresh.
bool HideQualifiedHeadAttachment(std::uintptr_t entry,std::uint32_t geometry,
                        const std::uint32_t instances[2],const NativeCameraMath::CameraPose* raw,
                        NativeCameraMath::CameraPose& hidden,std::uintptr_t actualState=0,bool nativeRigidResult=false,
                        NativeGeometryKL2::Prefix* prefix=nullptr);
// Native geometry binders have their WORLD in state+9C. Defer reading it
// until an owned HEAD is found; share frame-scoped head rejection with WORLD.
bool HideHeadAttachmentFromState(std::uintptr_t entry,std::uintptr_t state,
                        NativeCameraMath::CameraPose& hidden);
void SetMeshFastPath(bool enabled);
void SetHeadBinderFastPath(bool enabled);
void SetGpuDrawReuse(bool enabled);
void SetEyeLevelOffset(float metres);
struct EyeAnchorDiagnostic {std::uintptr_t player=0;std::uint32_t tick=0;bool neutralKnown=false,actorRoot=false,idleRootHeld=false;
    float liveHeight=0,neutralHeight=0,filteredHeight=0;
    float idleRootYCorrection=0;
    float drawRootDelta[3]{},liveOffset[3]{},filteredOffset[3]{};};
EyeAnchorDiagnostic EyeAnchor();
void SetStableIdlePose(bool enabled);
void SetShadowTrackedArms(bool enabled);
const char* HeadAttachmentRejectName(unsigned reason);
// Read-only observation of the float4 arguments about to reach D3D. Counts
// only uploads matching the native palette gather buffer while it uses TLS.
void ObserveShaderConstants(const float* rows,unsigned count);
// Read actual HEAD from the owned ORIGINAL GPU palette, composed with the
// head attacher's fixed bind eye offset. Its animated recoil is not an eye.
// An exact owned projectile-origin event can briefly hold its pre-shot eye
// offset; original roots/palettes remain untouched and posture changes win.
bool GpuHeadAnchor(std::uintptr_t expectedPlayer,NativeCameraMath::Vec3& output,
                   std::uint32_t recenterAck=UINT32_MAX,float units=100.f,NativeCameraMath::Vec3* facing=nullptr);
struct VisualFrame {
    std::uintptr_t player=0,model=0,rest=0;
    std::uintptr_t sourceEntry=0,sourceCache=0;
    std::uint64_t sourceGeneration=0;
    // Actual pair optical centre supplied by the qualified camera draw.
    NativeCameraMath::CameraPose centre{};
    // Native authored LEFT/RIGHT_HAND_ATTACHER roles32/31 from the same
    // recovered original palette as rawWrist. Used for non-firearm carry.
    NativeCameraMath::CameraPose rawAttachment[2]{};
    bool attachmentValid[2]{};
    // Current draw's body yaw, for exact player-owned stowed attachments.
    NativeCameraMath::CameraPose rawRoot{},renderRoot{};
    bool bodyAvailableForMesh=false;
    // Both come from the same owned GPU draw. rawWrist uses the untouched
    // native root/pose; finalWrist includes visual body yaw and solved IK.
    NativeCameraMath::CameraPose rawWrist[2]{},finalWrist[2]{};
    // Physical controllers before IK reach/support constraints. Gesture
    // priority must not interpret a snapped supporting hand as a free pickup.
    NativeCameraMath::CameraPose controllerWrist[2]{};
    // Raw head-relative metres at inputTick, paired with controllerWrist.
    NativeCameraMath::Vec3 trackingOffset[2]{};
    // Head tracking orientation paired with centre, before the game's yaw.
    NativeCameraMath::Quat trackingOrientation{};
    bool controllerValid[2]{};
    NativeCameraMath::CameraPose palmLocal[2]{};
    NativeCameraMath::Vec3 handleCentre[2]{};
    bool handleValid[2]{};
    bool palmValid[2]{};
    NativeCameraMath::CameraPose rawPalmLocal[2]{};
    bool rawPalmValid[2]{};
    bool availableForMesh[2]{},tracked[2]{};
    std::uint64_t pairId=0;
    std::uint32_t recenterAck=UINT32_MAX;
    // Compatibility aliases for native aiming: finalWrist and tracked.
    NativeCameraMath::CameraPose wrist[2]{};
    float trigger[2]{},grip[2]{};
    float unitsPerMetre=100.f;
    bool active[2]{};
    unsigned weaponHand=1;
    // Same inventory sample for arm IK, the weapon mesh, both eyes and shadows.
    std::uintptr_t inventoryWeapon[2]{};
    std::uint32_t inventoryReference[2]{},inventoryTick=0;
    std::uintptr_t leftWeapon=0;
    unsigned leftSelection=0,leftCategory=UINT32_MAX;
    std::uint32_t tick=0;
    // Original paired controller sample time, independent of GPU draw time.
    std::uint32_t inputTick=0;
    float stockStrength=0;
    NativeCameraMath::Vec3 linearVelocity[2]{}; // m/s in the same world basis as finalWrist
    bool velocityValid[2]{};
};
bool SnapshotVisual(VisualFrame& output);
bool SupportGripHeld(std::uintptr_t player,std::uintptr_t weapon,unsigned side);
// Includes a reachable authored foregrip before the first grip edge. World
// pickup must leave this hand free for an already held long gun.
bool ForegripInReach(std::uintptr_t player,unsigned side);
// Publish physical input before recoil, support constraints or IK. Gameplay
// gestures must not depend on the later arm solver succeeding.
inline void PublishController(VisualFrame& frame,unsigned side,bool valid,const NativeCameraMath::CameraPose& pose,float grip,float trigger){
    if(side>1)return;
    frame.controllerValid[side]=valid&&NativeCameraMath::ValidatePose(pose,.05f)&&std::isfinite(grip)&&grip>=0&&grip<=1&&std::isfinite(trigger)&&trigger>=0&&trigger<=1;
    if(frame.controllerValid[side]){frame.controllerWrist[side]=pose;frame.grip[side]=grip;frame.trigger[side]=trigger;}
}
// Current owned GPU camera generation only. Lazily prepares fresh wrists if
// the held weapon draws before the body; never publishes a GPU palette.
bool SnapshotDrawVisual(VisualFrame& output);
// Exact owned camera generation, independent of the body's visibility/IK.
// A confirmed stowed item must remain hidden when the body palette is culled.
bool SnapshotDrawCentre(std::uintptr_t player,std::uint64_t pair,std::uint64_t generation,
                        NativeCameraMath::CameraPose& centre,float& units);

// Typed caster only. Uses that owned body's freshly revalidated source entry
// and its prepared solve, never an eye/global visual from a different entry.
// Does not publish global eye wrists, palette bindings, or a Fire snapshot.
bool SnapshotShadowVisual(std::uintptr_t actualState,VisualFrame& output);
// Last successfully published tracked solve, retained when controllers go
// inactive for inspection. Bone roles: upper, lower, wrist, twist0, twist1,
// upper muscle. Bone poses are model-space; roots/target/centre are world.
struct ArmDiagnostic {
    bool valid=false;
    std::uintptr_t player=0,model=0;
    std::uint64_t pairId=0,generation=0;
    std::uint32_t tick=0,trackingAgeMs=0;
    unsigned bone[6]{UINT32_MAX,UINT32_MAX,UINT32_MAX,UINT32_MAX,UINT32_MAX,UINT32_MAX};
    NativeCameraMath::CameraPose original[6]{},solved[6]{};
    NativeCameraMath::CameraPose rawRoot{},renderRoot{},target{},centre{};
    float controllerPosition[3]{},controllerOrientation[4]{},headPosition[3]{},cameraRawHeadOrientation[4]{};
    float residualTwistRadians=0.f,unitsPerMetre=100.f;
};
bool SnapshotArmDiagnostic(unsigned side,ArmDiagnostic& output);
Stats Snapshot();
} // namespace NativeHandsKL2
