#pragma once
#include <cstdint>
#include "native_camera_math.hpp"
struct IDirect3DDevice9;
struct IDirect3DSurface9;

namespace NativeHudKL2 {
struct Frame {
    float fov[2][4]{};
    float eyeOffset[3]{};
    float aspect=16.f/9.f,distanceMetres=2.f,coverage=.8f;
    unsigned eye=0;
    unsigned width=0,height=0;
    std::uint64_t pairId=0;
    NativeCameraMath::CameraPose actualEye{};
    float projection[16]{};
    bool worldProjectionValid=false;
    float worldUnitsPerMetre=0;
};
using ProvideFrame=bool(*)(Frame&);
using ProvidePairedFrame=bool(*)(unsigned,Frame&);
using LogCallback=void(*)(const char*);
// Called by the CPU HUD producer, before render-eye metadata exists. The host
// gates the user preference to active VR; true suppresses only hit markers.
using HideHitMarkers=bool(*)();
using WorldMarkerScene=bool(*)();
// A fresh, same-stereo-pair world-space visual frame. Poses are game units,
// never raw tracking metres or monitor pixels. No centre-screen fallback.
struct HandFrame {
    std::uintptr_t player=0;
    std::uint64_t pairId=0;
    std::uint32_t tick=0,recenterAck=UINT32_MAX;
    float unitsPerMetre=100.f;
    NativeCameraMath::CameraPose centre{},wrist[2]{};
    bool tracked[2]{};
    unsigned weaponHand=1;
    unsigned pickupMask=0;
    // Optic target is the accepted same-pair ScopeAim world point, not its
    // unit direction. The provider rechecks the optical callback/pair/ack.
    bool optic=false,opticTargetValid=false;
    NativeCameraMath::Vec3 opticTarget{};
    bool coverKnown=false,covered=false;
    bool directVault=false;
    bool vaultAction=false;
    bool dualHeld=false;
    bool nativeLeftOnly=false;
    bool suppressReloadHint=false;
};
using ProvideHandFrame=bool(*)(HandFrame&);
// Optional projection is a fresh symmetric centre frustum for CPU HUD
// visibility only. GPU glyph placement still uses each actual eye.
using ProvideNavigationHead=bool(*)(std::uintptr_t,NativeCameraMath::CameraPose&,float*);
struct Stats {
    std::uint64_t billboardLevelled=0,billboardRejected=0,worldSpritePreserved=0;
    std::uint64_t emptyFontPackets=0;std::uint32_t emptyFontEntry=0,emptyFontSlot=2;
    bool originalMarkers=false,originalTutorials=false,originalWeaponIcon=false,weaponFontsInstalled=false;
    std::uint64_t originalWeaponCaptured=0,originalWeaponDrawn=0,originalWeaponRejected=0;
    bool markerAdaptersInstalled=false;
    std::uint64_t nativeAmmoDrawn=0,nativeMarkerCaptured=0,nativeMarkerDrawn=0,navigationProjected=0;
    std::uint64_t coverRowsSuppressed=0,coverMessagesSuppressed=0;
    std::uint64_t ammoPackets=0,markerPackets=0,compactPackets=0,pickupDrawn=0;
    bool installed=false;
    bool hitMarkerInstalled=false;
    std::uint64_t hitMarkerCalls=0,hitMarkerSuppressed=0,hitMarkerRejected=0,hitMarkerItems=0;
    unsigned lastHitMarkerCount=0;
    float lastHitMarkerWorld[3]{};
    bool worldMarkerInstalled=false,worldMarkerRendererReady=false;
    std::uint64_t worldMarkerCaptured=0,worldMarkerDrawn=0,worldMarkerRejected=0,worldMarkerFailures=0;
    std::uint64_t directionCalls=0,directionSuppressed=0,directionCaptured=0;
    unsigned lastWorldMarkerCount=0,lastDirectionCount=0;
    bool gameplayHudInstalled=false,gameplayHudVisible=false,gameplayHudHumanShield=false;
    bool legacyHudInstalled=false;std::uint64_t legacyHudSuppressed=0;
    bool captionPositionInstalled=false;
    std::uint64_t captionPositionCandidates=0,captionPositionShifted=0,captionPositionRejected=0;
    std::uint64_t captionCinematicRaised=0;
    float captionLastDelta=0.f,captionLastInputX=0.f,captionLastOutputX=0.f;
    std::uint64_t gameplayHudSuppressed=0,keyboardGlyphSuppressed=0,actionDirectionSuppressed=0,vrLegendDrawn=0,vrLegendFailures=0;
    bool handControlsEnabled=false,handInterfaceEnabled=false;
    bool handHudEnabled=false,handHudReady=false,nativeReticleEnabled=false;
    std::uint64_t ammoCaptured=0,ammoRejected=0,actionCaptured=0,handHudDrawn=0,handHudRejected=0;
    std::uint64_t palmPromptDrawn=0,weaponAmmoDrawn=0,actionHintDrawn=0,coverHintDrawn=0,emptyReloadDrawn=0;
    std::uint64_t reloadPromptSuppressed=0;
    std::uint64_t weaponSearchSuppressed=0;
    std::uint64_t reticleSuppressed=0,reticleDrawn=0,reticleRejected=0;
    std::uint64_t reticleBatches=0,reticleSecondaryDraws=0,reticleSecondaryFallbacks=0;
    std::uint64_t reticleNativeCaptured=0,reticleNativeRouted=0,reticleTargetRejected=0;
    std::uint64_t reticleUpdateCalls=0,reticleLocalUpdates=0,reticleDrawCalls=0,reticleLocalDraws=0;
    std::uint64_t reticleEligibilityCalls=0,reticleEligibilityOverrides=0,reticleEligibilityRejected=0;
    std::uintptr_t reticleEligibilityItem=0,reticleEligibilityModel=0;
    std::uint32_t reticleEligibilityMask=0,reticleEligibilityShape=0,reticleEligibilityTick=0;
    const char* reticleEligibilityReason="inactive";
    std::uint32_t reticleResourcesBefore[4]{},reticleResourcesAfter[4]{};
    std::uint64_t stateBlocksCreated=0,stateBlocksReused=0,stateBlockFallbacks=0,stateBlockCaptureFailed=0;
    std::uint64_t calls=0,scopes=0,uploads=0,rejected=0,fullScreenPreserved=0;
    std::uint32_t threadId=0;
    float lastProjection[16]{};
    std::uint64_t indexedCalls=0,genericCandidates=0,genericUploads=0;
    std::uint64_t callerRejected=0,cameraRejected=0,constantsRejected=0,viewportRejected=0;
    std::uint64_t bufferRejected=0,provenanceRejected=0,depthRejected=0,geometryRejected=0;
    std::uint64_t nativeLocks=0,nativeUnlocks=0,shadowCaptured=0,shadowRejected=0,shadowMisses=0;
    std::uint64_t shadowIgnoredFastWrites=0,shadowIgnoredQualifiedWrites=0,shadowControlWindows=0,shadowControlFallbacks=0;
    std::uint64_t shadowDeviceQueries=0,shadowDescriptorQueries=0,backendModuleReads=0;
    std::uint64_t scissorAdjusted=0,restoreFailures=0;
    std::uint32_t lastCaller=0,lastWriter=0,lastStride=0,lastReadStage=0;
    float lastConstants[16]{},lastQuadMinZ=0.f,lastQuadMaxZ=0.f;
    unsigned lastViewportWidth=0,lastViewportHeight=0,lastTargetWidth=0,lastTargetHeight=0;
    std::uint64_t scaledTargets=0;
};
bool Install(ProvideFrame provider,LogCallback log,HideHitMarkers hideHitMarkers=nullptr,WorldMarkerScene markerScene=nullptr,unsigned diagnosticGroups=31);
// Published by Main from the current controller context. False outside a
// qualified Y hold, including release/menu/loading/disconnect boundaries.
void SetGameplayHudVisible(bool visible);
// Main supplies a qualified human-shield context, never the generic DRAG bit.
void SetGameplayHudHumanShield(bool active);
void SetHandHudProvider(ProvideHandFrame provider);
void SetNavigationProvider(ProvideNavigationHead provider);
void SetHandHudEnabled(bool enabled);
void SetHandHudOptions(bool controls,bool gameInterface);
bool PointOfInterestYaw(float& yaw);
void SetOriginalInterface(bool markers,bool tutorials,bool weaponIcon);
void SetCaptionScene(WorldMarkerScene scene,WorldMarkerScene cutscene=nullptr);
void SetPairedFrameProvider(ProvidePairedFrame provider);
void SetNativeReticleEnabled(bool enabled);
bool WeaponPickupAvailable(std::uintptr_t player);
bool ActionAvailable(std::uintptr_t player);
// Native contextual GetUp/GetUpInCover only; no generic cover availability.
unsigned RecoveryKey(std::uintptr_t player);
unsigned EscapePrompts();
// Overlay on the actual rendered eye, before readback. World hit points,
// hand cards and the optional barrel-ray reticle bypass the flat UI plane.
bool DrawWorldMarkers(IDirect3DDevice9*,IDirect3DSurface9*,const NativeCameraMath::CameraPose& eye,const float* projection);
// On the render thread before a device Reset, retire CPU shadows/pending writes.
void ForgetDevice();
Stats Snapshot();
}
