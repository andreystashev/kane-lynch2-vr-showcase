#pragma once

#include <cstdint>
#include "native_camera_kl2_math.hpp"

// Pinned kl2.exe native camera backend. The provider supplies an ordinary
// row-vector LH view delta (+X right, +Y up, +Z forward), in game units.
namespace NativeCameraKL2 {
struct Frame {
    float delta[16]{};
    float fov[4]{};
    float cullingFov[4]{};
    float nearUnits=0.f;
    float worldUnitsPerMetre=100.f;
    float forwardDollyUnits=0.f;
    unsigned playerEyeHeightMm=1700;
    unsigned eye=0;
    std::uint64_t pairId=0;
    // Set by the qualified native queue decoder for two views of one update.
    std::uint64_t nativeViewGeneration=0;
    std::uint32_t nativeViewTick=0;
    std::uintptr_t sourceCamera=0;
    float rawHeadOrientation[4]{};
    float rawHeadPosition[3]{};
    float eyeOffset[3]{};
    std::uint32_t trackingTick=0;
    double sensorTime=0;
    std::int32_t recenterAck=0;
    bool valid=false;
    bool roomScale=false;float roomFade=0;NativeCameraMath::Vec3 trackingDisplacement{},bodyLean{};
    bool firstPerson=false,characterScene=false;
    bool stableFirstPerson=true;
    bool stableHeading=true;
    float movementYaw=0.f;
    bool movementYawValid=false;
    NativeCameraKL2Math::BinocularVisibility binocularVisibility{};
};
using ProvideFrame=bool(*)(Frame& frame,void* user);
using AppliedCallback=void(*)(const Frame& frame,const NativeCameraMath::CameraPose& actualEye,
                             const float* projection,void* user);
using LogCallback=void(*)(const char* message);
using RetiredCallback=void(*)(void* user);
using HeadAnchorCallback=bool(*)(std::uintptr_t expectedPlayer,NativeCameraMath::Vec3& head,NativeCameraMath::Vec3* facing,void* user);
// Called AFTER the ordinary HMD callback has established the physical hand
// frame. Optics may change the GPU view; the supplied native P is preserved
// verbatim. The provider must prove the owned sniper/precision/near-head state.
using OpticCallback=bool(*)(const Frame&,std::uintptr_t player,const NativeCameraMath::CameraPose& physicalEye,
                           const float* nativeProjection,NativeCameraMath::CameraPose& opticalEye,void* user);
// Bounded, read-only sample at the CPU visibility copy (not per-draw I/O).
// Raw planes retain native ordering; canonicalPlaneOrder is a diagnostic,
// never permission to change/remove a plane. Pose coordinates use game units.
struct VisibilityProbe {
    std::uint64_t samples=0,extraPlaneSamples=0,changedOriginSamples=0;
    std::uint64_t olderThan50Ms=0,expiredSamples=0,sourceMismatchSamples=0,unconfirmedSamples=0;
    std::uint64_t planeLayoutMismatchSamples=0,nonfinitePlaneSamples=0;
    std::uint32_t tick=0,cameraAgeMs=0,resource=0,sourceFlags=0;
    unsigned planeCount=0,maxPlaneCount=0,eye=0;
    std::uint64_t pairId=0;
    std::uintptr_t source=0,eyeSource=0;
    bool confirmedEye=false,sourceMatches=false,applied=false,nativePoseValid=false;
    bool finitePlanes=false,canonicalPlaneOrder=false;
    float originDistanceUnits=0.f,forwardAngleDegrees=0.f,unitsPerMetre=0.f;
    NativeCameraMath::CameraPose nativePose{},eyePose{};
    float nativePlanes[12][4]{},cullingFov[4]{};
};
struct Stats {
    bool installed=false;
    bool originalProjectionInstalled=false;
    bool originalProjectionEnabled=false;
    std::uint64_t originalProjectionBuilt=0,originalProjectionQueued=0,originalProjectionConsumed=0;
    std::uint64_t originalProjectionRejected=0,originalProjectionMisses=0,originalProjectionRetired=0;
    std::uint64_t originalProjectionPrimaryQueued=0,originalProjectionSecondaryQueued=0;
    std::uint64_t originalProjectionUnknownQueued=0,originalProjectionCacheHits=0;
    bool shadowScopeInstalled=false;
    bool opticActive=false;
    std::uint64_t opticViews=0,opticRejected=0;
    std::uint64_t qualifyingCasterScopes=0,ownEyeCasterRejected=0,shadowScopeRejects=0;
    std::uint64_t copies=0,visibilityCopies=0,binocularCopies=0,gpuCalls=0,gpuViews=0,rejected=0;
    std::uint64_t anchoredViews=0,anchorRejected=0,anchorReasons[11]{};
    std::uint64_t sharedCentres=0,centreHeightFallbacks=0,centreOffsetFallbacks=0;
    std::uint64_t cabinViews=0,cabinPairFollows=0,cabinPairRejected=0;
    std::uint64_t directedPairFollows=0,directedVisibilityFollows=0;
    std::uintptr_t lastPlayer=0;
    bool lastFirstPerson=false;
    bool headBoneAnchor=false;
    std::uint64_t cachedViewFixes=0,cachedViewRejected=0,headAnchoredViews=0;
    std::uint64_t stableViews=0;
    bool stableCrouched=false;
    float stableHeightMetres=0.f;
    std::uintptr_t renderState=0,renderViewId=0;
    float lastRawPosition[3]{},lastAnchorPosition[3]{};
    std::uintptr_t lastSource=0;
    std::uint32_t visibilityThreadId=0,gpuThreadId=0;
    unsigned lastEye=0;
    std::uint64_t lastPair=0;
    float lastFarUnits=0.f;
    float lastPosition[3]{};
    std::uint64_t shaderProjectionChecks=0,shaderProjectionMatches=0,shaderProjectionMismatches=0;
    bool shaderProjectionQualified=false;
    bool shaderProjectionDiagnosticEnabled=false;
    std::uint64_t shaderProjectionSpecialSkipped=0;
    float lastShaderProjectionError=0.f;
    float lastShaderRows[16]{},lastExpectedShaderRows[16]{};
    bool lastShaderSpecial=false;
    float lastShaderSpecialScale=0.f,lastShaderDistanceBias=0.f;
    VisibilityProbe visibility;
    // Last successfully applied visibility copy; a later rejected auxiliary
    // camera must not replace the scene sample useful for culling diagnosis.
    VisibilityProbe visibilityApplied;
};
bool Install(ProvideFrame provider,AppliedCallback applied,void* user,LogCallback log,
             RetiredCallback retired=nullptr,HeadAnchorCallback headAnchor=nullptr,OpticCallback optic=nullptr);
bool Installed();
// Optional optic bridge. Default OFF: ordinary HMD/visibility/character LOD
// remain active, while native-P rebuilds/queue probes/optic callbacks stop.
// Config-worker only; transitions retire previous optional projection records.
void SetOriginalProjectionEnabled(bool enabled);
// Read-only WV*P diagnostic, default OFF. Config-worker only: enables/disables
// its qualified MinHook detour, never changes the native parameter function.
void SetShaderProjectionDiagnosticEnabled(bool enabled);
// Development-only bounded read-only call-stack/queue trace. The config worker
// must gate this with !ReleaseMode. Repeated true polls retain the budget;
// explicit off->on rearms it. Export performs file I/O on the worker only.
void SetStereoSubmissionProbeEnabled(bool enabled);
void ExportStereoSubmissionProbe(const wchar_t* directory);
// Exact actual-state VIEW/P match to the currently qualified first-person eye.
// Non-eye/shadow/auxiliary draws must keep native head geometry/palettes.
// Render-thread scope for pure WORLD arithmetic. This is not proof of
// attachment ownership or projection identity.
std::uint64_t WorldTicket(std::uintptr_t state,unsigned& side);
bool OwnEyeDraw(std::uintptr_t actualState);
bool OwnOpticDraw(std::uintptr_t actualState);
// Exact native ShadowMap/ShadowDrop material scope, same actual state and
// current first-person generation. Does not authorize other non-eye draws.
bool OwnShadowCasterDraw(std::uintptr_t actualState);
// Lazy per-material offscreen-map border; restored after its native draw.
bool GuardTrackedShadow(std::uintptr_t actualState);
struct ShadowBorderStats {std::uint64_t applied=0,rejected=0;};
ShadowBorderStats ShadowBorders();
// Retire per-eye metadata at the actual GPU Present boundary, after capture.
void FrameBoundary();
void PublishedVisibility(std::uint64_t ticket,std::uint64_t present);
bool FreezeVisibility(std::uint64_t ticket,std::uint64_t present);
bool MatchesFrozenVisibility(std::uint64_t ticket);
std::uint64_t FrozenCopies();
// Actual device/reset boundary only. Ordinary Present must retain CPU packets
// already queued for the next GPU frame. Old scene records cannot survive it.
void ResetProjectionQueue();
// Read-only comparison only inside the pinned native semantic ID1 WV*P
// producer for the active owned draw. Other c0 uses and special WV skip.
void ObserveShaderConstants(unsigned start,const float* rows,unsigned count);
// Read-only, render-thread snapshot for an opt-in actual-draw probe. This
// qualifies native TLS ownership; a global last-state pointer is insufficient.
struct DrawProbe {
    Frame frame{};
    NativeCameraMath::CameraPose eye{},world{},view{},worldView{};
    float projection[16]{},expectedProjection[16]{};
    std::uintptr_t state=0;
    std::uint8_t special=0;
};
bool ReadDrawProbe(DrawProbe& result);
// Last physical HMD eye for a scoped native interaction consumer. The caller
// must still prove current local ownership and its exact native callsite.
// Auxiliary/flat views and expired rendering/tracking never supply a direction.
bool ReadInteractionEye(std::uintptr_t expectedPlayer,NativeCameraMath::CameraPose& eye);
bool ReadInteractionCentre(std::uintptr_t expectedPlayer,std::int32_t recenterAck,
    NativeCameraMath::CameraPose& centre,float& units);
bool ReadMovementReference(std::uintptr_t expectedPlayer,NativeCameraMath::CameraPose& camera);
Stats Snapshot();
}
