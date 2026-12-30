#include "gpu_buffer_profile.hpp"
#include "render_counters_kl2.hpp"
#include "profile_timing.hpp"
// KaneLynch2VR.dll: in-game capture side of the Kane & Lynch 2: Dog Days VR
// output. Native KL2 camera/visibility and a guarded D3D9 fallback render
// alternating eyes for the x64 LibOVR host; tracked gloves draw before capture.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <psapi.h>
#include <wct.h>
#include "mission_transition_kl2.hpp"
#include "native_exception_log.hpp"
#include "native_script_phase.hpp"
#include "native_cinematic_kl2.hpp"
#include "cinematic_selection_kl2.hpp"
#include "native_tutorial_kl2.hpp"
#include "tracking_height_kl2.hpp"
#include "steam_integrity_compat.hpp"
#include "native_heap_reserve.hpp"
#include "MinHook.h"
#include "native_vr_options_kl2.hpp"
#include "d3d9_capture.hpp"
#include "d3d9_resource_error_log.hpp"
#include "native_renderer_failure_kl2.hpp"
#include "vr_bridge.hpp"
#include "vr_ipc.hpp"
#include "native_camera_math.hpp"
#include "stereo_render_math.hpp"
#include "hands_renderer.hpp"
#include "native_camera_kl2.hpp"
#include "native_stereo_views_kl2.hpp"
#include "native_stereo_outputs_kl2.hpp"
#include "native_hands_kl2.hpp"
#include "native_weapon_kl2.hpp"
#include "native_world_preparation_kl2.hpp"
#include "native_throwable_kl2.hpp"
#include "native_scope_kl2_render.hpp"
#include "native_character_lod_kl2.hpp"
#include "hands_math.hpp"
#include "native_projectile_kl2_trace.hpp"
#include "native_body_kl2.hpp"
#include "native_human_shield_kl2.hpp"
#include "native_hud_kl2.hpp"
#include "native_hud_trace_kl2.hpp"
#include "native_interface_kl2_math.hpp"
#include "native_postprocess_kl2.hpp"
#include "native_render_probe_kl2.hpp"
#include "native_resolution_probe_kl2.hpp"
#include "native_market_probe_kl2.hpp"
#include "native_menu_kl2.hpp"
#include "native_loading_kl2.hpp"
#include "native_video_kl2.hpp"
#include "native_reload_kl2.hpp"
#include "native_locomotion_kl2.hpp"
#include "native_dual_kl2.hpp"
#include "vr_inventory_kl2.hpp"
#include "native_aim_kl2.hpp"
#include "native_menu_controls_kl2.hpp"
#include "frame_presentation_policy.hpp"
#include "performance_log.hpp"
#include "bullpup_bolt_kl2.hpp"
#include "type88_bolt_kl2.hpp"
#include "diagnostic_session.hpp"
#include "release_policy.hpp"
#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>

namespace {
wchar_t folder[MAX_PATH]{};
FILE* logFile=nullptr;
Kl2Diagnostics::Session diagnosticSession;
std::atomic<std::uint64_t> textLogBytes{0};
Kl2ReleasePolicy::Policy releasePolicy;
PerformanceLog::Recorder performanceRecorder;
D3D9ResourceErrorLog::Recorder resourceErrorLog;
bool resourceErrorLogFailureReported=false; // worker-only
std::uintptr_t rendererFailureImage=0; // worker-only, supported main image
bool rendererFailureProfile=false;
NativeRendererFailureKL2::Snapshot rendererFailureState{};
NativeRendererFailureKL2::Monitor rendererFailureMonitor;
std::uint64_t performanceShotSerial=0,performanceLostShots=0;
std::atomic<bool> workerRunning{false};
std::atomic<bool> startupFailed{false};
std::atomic<DWORD> gamePid{0};
std::atomic<bool> humanShieldActive{false};
NativeHumanShieldKL2::Snapshot humanShieldContext{}; // worker-only, includes current proof
SRWLOCK weaponContextLock=SRWLOCK_INIT;
NativeWeaponKL2::WeaponContext gameplayWeaponContext{};
std::atomic<bool> autoSniperScope{false},sniperAimIntent{false};
std::atomic<bool> aimLaserEnabled{false};
std::atomic<bool> physicalReloadEnabled{false};
std::atomic<bool> cutsceneVREnabled{false},cutsceneEyes{false};
std::atomic<std::uint64_t> cutsceneVRFrames{0};
std::atomic<DWORD> cutsceneSceneTick{0};
bool CutsceneActive(){const auto tick=cutsceneSceneTick.load();return cutsceneVREnabled&&tick&&GetTickCount()-tick<=250&&NativeCinematicKL2::Active();}
bool GameControlsAllowed(){return NativeScriptPhase::Gameplay()&&!CutsceneActive();}

std::atomic<bool> aimReticleEnabled{false};
std::atomic<bool> gameForegroundActive{false};
std::atomic<DWORD> sniperIntentTick{0},lastOpticTick{0};
std::atomic<std::uintptr_t> sniperIntentItem{0},sniperIntentPlayer{0};
std::atomic<DWORD> sniperIntentReference{UINT32_MAX},sniperIntentScene{0};
std::atomic<float> sniperDistance{0},sniperAngle{0},sniperMagnification{0};
std::atomic<std::uint64_t> scopeFrames{0},scopeAimRejected{0};
NativeScopeKL2Render::RenderHistory scopeRenderHistory; // render-thread source frame only
std::atomic<std::uint64_t> scopeMixedCaptureRejected{0};
// Every optical callback records its gate, including ordinary/unknown items.
// Previously early returns left tick/distance at zero and hid the reason why
// a user-tested sniper never reached native precision/projection observation.
enum class SniperGate:unsigned {Ready,Context,Item,VisualAim,Tracking,Gesture,Precision,Projection,Count};
std::atomic<unsigned> sniperGate{static_cast<unsigned>(SniperGate::Context)};
std::atomic<unsigned> sniperContextRejectMask{0};
std::atomic<DWORD> sniperEvaluationTick{0};
std::atomic<std::uint64_t> sniperGateCounts[static_cast<unsigned>(SniperGate::Count)]{};
thread_local NativeWeaponKL2Optic::Gesture sniperGesture;
thread_local NativeScopeKL2Render::State nativeOpticProjection;
thread_local HandsIPC::Consumer opticHands;
thread_local DWORD lastOpticEvaluation=0;
SRWLOCK opticDiagnosticLock=SRWLOCK_INIT;
struct OpticDiagnostic {
    DWORD tick=0;std::uintptr_t player=0,item=0,camera=0;
    bool requested=false,precisionKnown=false,precisionActive=false,baselineValid=false,projectionReady=false;
    float precision=0,magnification=0,nativeP[16]{},baselineP[16]{};
} opticDiagnostic;
SRWLOCK nativeMenuLock=SRWLOCK_INIT;
NativeMenuKL2::State nativeMenuState{};
NativeLoadingKL2::State nativeLoadingState{};
std::atomic<std::uint32_t> missionLoadEpoch{0};
bool missionLoading=false;
DWORD nativeMenuTick=0;
void RefreshNativeMenu(const Kl2NativeStartLayout::Layout& layout) {
    const auto read=[](std::uintptr_t at,void* output,std::size_t bytes) {
        SIZE_T got=0;
        return at>=0x10000&&bytes<=64&&at<=UINT32_MAX-bytes&&
            ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(at),output,bytes,&got)&&got==bytes;
    };
    const auto image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const auto state=NativeMenuKL2::Observe(image,read,layout);
    const auto ownedBegin=(NativeScriptPhase::installed&&(&layout==&Kl2NativeStartLayout::Standard))?
        reinterpret_cast<std::uintptr_t>(&KL2PhaseLoading):0;
    const auto loading=NativeLoadingKL2::Observe(image,read,ownedBegin,layout.loading);
    AcquireSRWLockExclusive(&nativeMenuLock);
    if(loading.valid){
        if(loading.active&&!missionLoading)++missionLoadEpoch;
        missionLoading=loading.active;
    }
    nativeMenuState=state;nativeLoadingState=loading;nativeMenuTick=GetTickCount();ReleaseSRWLockExclusive(&nativeMenuLock);
}
NativeMenuKL2::State MenuSnapshot() {
    AcquireSRWLockShared(&nativeMenuLock);auto state=nativeMenuState;const auto tick=nativeMenuTick;ReleaseSRWLockShared(&nativeMenuLock);
    return NativeMenuKL2::Fresh(state,tick,GetTickCount());
}
NativeLoadingKL2::State LoadingSnapshot(){
    AcquireSRWLockShared(&nativeMenuLock);auto state=nativeLoadingState;const auto tick=nativeMenuTick;ReleaseSRWLockShared(&nativeMenuLock);
    if(!tick||GetTickCount()-tick>250)state={};return state;
}
// Render-thread cache lives for one source frame only. Recheck at capture so a
// movie that starts after the last native scene camera still takes ownership.
// Only the immutable EXE signatures are cached across frames, never active.
NativeVideoKL2::State nativeVideoFrameState{};
bool nativeVideoFrameSampled=false;
NativeVideoKL2::State NativeVideoSnapshot(bool refresh=false) {
    if(refresh||!nativeVideoFrameSampled) {
        const auto read=[](std::uintptr_t at,void* output,std::size_t bytes) {
            SIZE_T got=0;
            return at>=0x10000&&bytes<=64&&at<=UINT32_MAX-bytes&&
                ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(at),output,bytes,&got)&&got==bytes;
        };
        static const auto image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
        static const bool qualified=NativeVideoKL2::Profile(image,read);
        nativeVideoFrameState=qualified?NativeVideoKL2::ObserveQualified(image,read):NativeVideoKL2::State{};
        nativeVideoFrameSampled=true;
    }
    return nativeVideoFrameState;
}
constexpr bool directVaultEnabled=true;
std::atomic<bool> nativeMarkersEnabled{true},nativeTutorialsEnabled{true},nativeWeaponIconEnabled{true};
struct Settings {
    bool autoStart=true,stereoMode=true,captureWithoutHost=false;
    bool nativeCamera=true,firstPerson=true,nativeArms=true,weaponAim=true,barrelAim=true,debugAimRay=false,debugAimCompare=false;
    bool reducedSpread=true;
    bool stereoHud=true;
    std::atomic<bool> hitMarkers{true};
    bool stereoHistoryFix=true;
    bool stableFirstPerson=true,bodyFaceView=true;
    bool directVRTurn=true;
    unsigned hudDistanceMm=2000,hudCoveragePercent=80;
    unsigned cameraForwardMm=1500,nearPlaneMm=50,maxLeanMm=0;bool roomScale=true;
    unsigned panelWidthMm=3600,panelDistanceMm=2400,renderFovPercent=118;
    float worldUnitsPerMetre=100.f;
    unsigned playerEyeHeightMm=1700;
} settings;
bool TutorialContext(NativeTutorialKL2::Options& options){
    if(!settings.stereoMode||!VRBridge::Requested())return false;
    options.directVault=directVaultEnabled;options.weaponHand=NativeHandsKL2::WeaponHand();options.manualReload=physicalReloadEnabled;return true;
}
std::atomic<bool> forcePanel{false};
std::atomic<bool> steamIntegrityRequired{false};
// Startup-only diagnostic isolation: 1 HUD, 2 LOD, 4 post-processing.
// Ordinary packages keep all adapters; no setting is exposed in the launcher.
unsigned nativeAuxRenderAdapters=7;
unsigned nativeHudGroups=31,nativeArmsModules=127,nativeWeaponHooks=2047;
std::atomic<bool> nativeAvatarRender{true};
std::atomic<bool> worldMarkerMovieActive{true};
FramePresentation::Policy presentationPolicy; // presentation thread only

void Log(const char* text) {
    diagnosticSession.Observe(text);
    if(!logFile)return;
    char line[4096]{};const auto result=std::snprintf(line,sizeof(line),"[%lu] %s\n",GetTickCount(),text);
    if(result<=0)return;
    const auto bytes=std::min<std::uint64_t>(static_cast<unsigned>(result),sizeof(line)-1);
    constexpr std::uint64_t limit=32ull*1024*1024;
    auto prior=textLogBytes.load(std::memory_order_relaxed);
    do{if(prior>limit-bytes)return;}while(!textLogBytes.compare_exchange_weak(prior,prior+bytes,std::memory_order_relaxed));
    const bool written=std::fwrite(line,1,static_cast<std::size_t>(bytes),logFile)==bytes;
    if(std::fflush(logFile)!=0||!written)diagnosticSession.Error("Game text log write failed");
}

bool sceneOptions[CinematicSelectionKL2::Unknown+1]{};
bool CharacterScene(const NativeCinematicKL2Math::Owner& owner,unsigned eye){
    namespace C=CinematicSelectionKL2;
    static thread_local C::Selection scene;
    if(!eye){
        DWORD pid=0;
        GetWindowThreadProcessId(GetForegroundWindow(),&pid);
        const bool key=pid==GetCurrentProcessId()&&(GetAsyncKeyState(VK_F8)&0x8000);
        const auto now=GetTickCount();
        const bool changed=scene.last.camera!=owner.camera||scene.last.script!=owner.script||
                           scene.last.geometry!=owner.geometry||now-scene.tick>250||(key&&!scene.pressed);
        scene.Update(owner,now,key,sceneOptions,NativeCinematicKL2::Read);
        if(changed){
            char text[128];
            std::snprintf(text,sizeof text,"KL2 cutscene %s camera=%08x eyes=%u",
                scene.index<C::Unknown?C::Names[scene.index]:"Unknown",unsigned(owner.camera),unsigned(scene.enabled));
            Log(text);
        }
    }
    return scene.last.script==owner.script&&scene.last.camera==owner.camera&&scene.enabled;
}

void LoadSettings() {
    const auto choices=std::wstring(folder)+L"KL2-Cutscenes.ini";
    for(unsigned i=0;i<=CinematicSelectionKL2::Unknown;++i){
        const std::string id=i==CinematicSelectionKL2::Unknown?"Unknown":CinematicSelectionKL2::Names[i];
        sceneOptions[i]=GetPrivateProfileIntW(L"Eyes",std::wstring(id.begin(),id.end()).c_str(),1,choices.c_str())!=0;
    }
    const std::wstring path=std::wstring(folder)+L"vr.ini";
    VRBridge::SetGPUTransport(true); // Capability-tested GPU path, automatic CPU fallback.
    VRBridge::SetSharedD3D9Transport(GetPrivateProfileIntW(L"VR",L"GPUSharedD3D9",0,path.c_str())!=0);
    VRBridge::SetSharedD3D9EarlyPoll(GetPrivateProfileIntW(L"VR",L"GPUSharedD3D9EarlyPoll",0,path.c_str())!=0,
                GetPrivateProfileIntW(L"VR",L"GPUSharedD3D9PollUs",1000,path.c_str()));
    ProfileTiming::enabled=!releasePolicy.quiet&&GetPrivateProfileIntW(L"VR",L"ProfileTiming",0,path.c_str())!=0;
    settings.autoStart=GetPrivateProfileIntW(L"VR",L"AutoStart",1,path.c_str())!=0;
    D3D9Capture::SetForceImmediate(true);
    settings.stereoMode=GetPrivateProfileIntW(L"VR",L"StereoMode",1,path.c_str())!=0;
    forcePanel=false; // Manual flat override retired; native menus/movies keep their own panels.
    // Diagnostic only: capture frames without a headset host.
    settings.captureWithoutHost=!releasePolicy.quiet&&GetPrivateProfileIntW(L"VR",L"CaptureWithoutHost",0,path.c_str())!=0;
    settings.nativeCamera=GetPrivateProfileIntW(L"VR",L"NativeCamera",1,path.c_str())!=0;
    settings.firstPerson=GetPrivateProfileIntW(L"VR",L"FirstPerson",1,path.c_str())!=0;
    settings.nativeArms=GetPrivateProfileIntW(L"Hands",L"NativeArms",1,path.c_str())!=0;
    settings.weaponAim=GetPrivateProfileIntW(L"Hands",L"WeaponAim",1,path.c_str())!=0;
    nativeAvatarRender=GetPrivateProfileIntW(L"Diagnostics",L"AvatarRender",1,path.c_str())!=0;
    settings.barrelAim=GetPrivateProfileIntW(L"Hands",L"BarrelAim",1,path.c_str())!=0;
    settings.reducedSpread=GetPrivateProfileIntW(L"Hands",L"ReducedSpread",1,path.c_str())==1;
    settings.debugAimRay=GetPrivateProfileIntW(L"Hands",L"DebugAimRay",1,path.c_str())!=0;
    aimLaserEnabled=settings.debugAimRay;
    physicalReloadEnabled=GetPrivateProfileIntW(L"Hands",L"PhysicalReload",1,path.c_str())!=0;
    cutsceneEyes=GetPrivateProfileIntW(L"VR",L"CutsceneEyes",0,path.c_str())!=0;
    cutsceneVREnabled=cutsceneEyes||GetPrivateProfileIntW(L"VR",L"CutsceneVR",0,path.c_str())!=0;
    NativeReloadKL2::SetRecoverEjectedAmmo(GetPrivateProfileIntW(L"Hands",L"RecoverEjectedAmmo",1,path.c_str())!=0);
    NativeLocomotionKL2::SetVaultMode(directVaultEnabled);
    settings.debugAimCompare=!releasePolicy.quiet&&GetPrivateProfileIntW(L"Hands",L"DebugAimCompare",0,path.c_str())!=0;
    settings.stereoHud=GetPrivateProfileIntW(L"VR",L"StereoHUD",1,path.c_str())!=0;
    settings.hitMarkers=GetPrivateProfileIntW(L"VR",L"HitMarkers",1,path.c_str())!=0;
    NativeHudKL2::SetHandHudOptions(GetPrivateProfileIntW(L"VR",L"HandControls",0,path.c_str())!=0,GetPrivateProfileIntW(L"VR",L"HandInterface",GetPrivateProfileIntW(L"VR",L"HandHud",1,path.c_str()),path.c_str())!=0);
    nativeMarkersEnabled=GetPrivateProfileIntW(L"VR",L"OriginalMarkers",1,path.c_str())!=0;
    nativeTutorialsEnabled=GetPrivateProfileIntW(L"VR",L"OriginalTutorials",1,path.c_str())!=0;
    nativeWeaponIconEnabled=GetPrivateProfileIntW(L"VR",L"OriginalWeaponIcon",1,path.c_str())!=0;
    NativeHudKL2::SetOriginalInterface(nativeMarkersEnabled,nativeTutorialsEnabled,nativeWeaponIconEnabled);
    aimReticleEnabled=GetPrivateProfileIntW(L"VR",L"NativeReticle",0,path.c_str())!=0;
    NativeHudKL2::SetNativeReticleEnabled(aimReticleEnabled);
    NativeCharacterLodKL2::SetEnvironmentEnabled(GetPrivateProfileIntW(L"VR",L"CharacterEnvironmentLodFix",1,path.c_str())!=0);
    NativeHandsKL2::SetStableIdlePose(true);
    NativeHandsKL2::SetEyeLevelOffset(int(GetPrivateProfileIntW(L"VR",L"EyeLevelOffsetMm",-30,path.c_str()))*.001f);
    NativeHandsKL2::SetShadowTrackedArms(GetPrivateProfileIntW(L"Hands",L"ShadowTrackedArms",1,path.c_str())!=0);
    autoSniperScope=GetPrivateProfileIntW(L"VR",L"AutoSniperScope",0,path.c_str())!=0;
    NativeCharacterLodKL2::SetEnabled(GetPrivateProfileIntW(L"VR",L"CharacterLodFovFix",1,path.c_str())!=0);
    settings.stereoHistoryFix=GetPrivateProfileIntW(L"VR",L"StereoHistoryFix",1,path.c_str())!=0;
    NativePostprocessKL2::SetLevelLightStreaks(GetPrivateProfileIntW(L"VR",L"LevelLightStreaks",0,path.c_str())!=0);
    settings.stableFirstPerson=GetPrivateProfileIntW(L"VR",L"StableFirstPerson",1,path.c_str())!=0;
    settings.bodyFaceView=GetPrivateProfileIntW(L"Hands",L"BodyFaceView",1,path.c_str())!=0;
    settings.directVRTurn=GetPrivateProfileIntW(L"Controls",L"TurnMode",2,path.c_str())!=0;
    settings.hudDistanceMm=GetPrivateProfileIntW(L"VR",L"HUDDistanceMm",2000,path.c_str());
    settings.hudCoveragePercent=GetPrivateProfileIntW(L"VR",L"HUDCoveragePercent",80,path.c_str());
    if(settings.hudDistanceMm<750||settings.hudDistanceMm>6000)settings.hudDistanceMm=2000;
    if(settings.hudCoveragePercent<30||settings.hudCoveragePercent>95)settings.hudCoveragePercent=80;
    settings.playerEyeHeightMm=GetPrivateProfileIntW(L"VR",L"PlayerEyeHeightMm",1700,path.c_str());
    if(settings.playerEyeHeightMm<500||settings.playerEyeHeightMm>2300)settings.playerEyeHeightMm=1700;
    settings.cameraForwardMm=GetPrivateProfileIntW(L"VR",L"CameraForwardMm",1500,path.c_str());
    settings.nearPlaneMm=GetPrivateProfileIntW(L"VR",L"NearPlaneMm",50,path.c_str());
    settings.roomScale=GetPrivateProfileIntW(L"VR",L"RoomScale",1,path.c_str())!=0;
    settings.maxLeanMm=GetPrivateProfileIntW(L"VR",L"HeadPositionMm",0,path.c_str());
    settings.panelWidthMm=GetPrivateProfileIntW(L"VR",L"PanelWidthMm",3600,path.c_str());
    settings.panelDistanceMm=GetPrivateProfileIntW(L"VR",L"PanelDistanceMm",2400,path.c_str());
    settings.renderFovPercent=GetPrivateProfileIntW(L"VR",L"RenderFovPercent",118,path.c_str());
    if(settings.cameraForwardMm>4000)settings.cameraForwardMm=1500;
    if(settings.nearPlaneMm<10||settings.nearPlaneMm>1000)settings.nearPlaneMm=50;
    if(settings.maxLeanMm>1500||(settings.maxLeanMm>0&&settings.maxLeanMm<100))settings.maxLeanMm=0;
    if(settings.panelWidthMm<1500||settings.panelWidthMm>6000)settings.panelWidthMm=3600;
    if(settings.panelDistanceMm<750||settings.panelDistanceMm>4000)settings.panelDistanceMm=2400;
    if(settings.renderFovPercent<100||settings.renderFovPercent>200)settings.renderFovPercent=118;
    // Glacier world geometry is expected in centimetres like the Hitman
    // titles; the stereo delta is authored in metres. Confirm from the WORLD
    // matrix dump in the log once a mission loads.
    settings.worldUnitsPerMetre=static_cast<float>(GetPrivateProfileIntW(L"VR",L"WorldUnitsPerMetre",100,path.c_str()));
    if(settings.worldUnitsPerMetre<1||settings.worldUnitsPerMetre>1000)settings.worldUnitsPerMetre=100;
}

using Mat4=StereoRenderMath::Mat4;
using StereoRenderMath::Multiply;

// ---- Stereo steering state (game render thread) ----
struct EyeSnapshot {
    bool cinematic=false;
    bool tracked=false;
    bool nativeGpuApplied=false;float roomFade=0;
    bool optic=false;
    unsigned eye=0;
    std::uint64_t frameId=0;
    std::uint64_t nativeViewGeneration=0;
    LONG recenterAck=0;
    float orientation[4]{},position[3]{},fov[4]{};
    // The scene projection belongs to the native image. A final native blit
    // may place that image inside the backbuffer; only publication FOV changes.
    bool outputFovValid=false;
    DWORD ownerThread=0,outputOwnerThread=0;
    unsigned outputWidth=0,outputHeight=0;
    NativeOutputMappingKL2Math::Rect outputRect{};
    float outputFov[4]{};
    std::uint32_t tick=0;
    double sensorTime=0;
    NativeCameraMath::CameraPose worldEye{};
    NativeCameraMath::Vec3 opticTarget{};
};
VRBridge::Tracking activeSample{};   // sampled at the frame boundary
EyeSnapshot frameSnapshot{};         // filled while transforms are modified
std::atomic<std::uint64_t> outputFovApplied{0},outputFovRejected{0};
bool projectionAppliedThisFrame=false; // PROJECTION replaced after the gates
float eyeOffsetCache[2][3]{},eyeFovCache[2][4]{}; // host-published, per frame
bool eyeConfigValid=false;
bool lastProjectionPerspective=false;
bool identityView=true;
bool projectionInfiniteFar=false;    // engine frustum is infinite-far
float currentProjectionFar=0.f;      // game units; 0 = unparsed
Mat4 rawProjection{};                // engine's own frustum before replacement
Mat4 vrProjection{};                 // frustum the PROJECTION hook installed
bool rawProjectionValid=false;
// Yaw recenter reference (F7 / host ShouldRecenter): zeros physical heading
// while keeping absolute head pitch and roll, as in the Contracts camera.
NativeCameraMath::Quat referenceOrientation;
NativeCameraMath::Vec3 referencePosition;
std::atomic<float> calibratedTrackingPosition[3]{};
std::atomic<long> calibratedReferenceAck{0};
bool referenceValid=false;
std::uint32_t referenceMission=0;
long referenceAck=0;
long activeRecenterAck=0;
NativeCameraMath::Vec3 physicalDisplacement{};
std::atomic<unsigned> currentEye{0};
StereoPair::Sequence pairSequence;   // render thread only; one ID per eye pair
struct NativePairFrame {
    NativeStereoOutputsKL2::Key key{};
    EyeSnapshot eyes[2]{};
    Mat4 projections[2]{};
    NativeAimKL2::RenderRays laser{};
    bool writing=false;
};
thread_local NativePairFrame nativePair{};
NativeStereoOutputsKL2::Pair nativePairOutputs;
thread_local std::uint64_t nativePresentSerial=1,nativeLocalEpoch=0;
thread_local unsigned nativeOutputFailures=0;
thread_local DWORD nativeRetryTick=0;
std::atomic<std::uint64_t> nativeResetEpoch{1};
std::atomic<bool> nativeStereoInstalled{false},nativeStereoRequested{false};
std::atomic<std::uint64_t> nativeStereoPairs{0},nativeStereoMisses{0};
// One reason per rejected pair. Keep the existing total for older readers.
std::atomic<std::uint64_t> stereoMissSession{0},stereoMissSurface{0},stereoMissPose{0},stereoMissCapture[2]{};

std::uint64_t RenderFrameId(){
    return (pairSequence.FrameId()&~std::uint64_t{1})+currentEye.load(std::memory_order_relaxed);
}
std::atomic<bool> trackingValid{false};
std::atomic<bool> publishedThisFrame{false};
std::atomic<std::uint64_t> viewModified{0},projectionModified{0},worldModified{0},
                           sceneFrames{0},panelFrames{0},loadingPanelFrames{0},incompleteFrames{0},
                           vsMatrixPatched{0},movementYawPublished{0};
std::atomic<float> lastMovementYaw{0.f};
std::atomic<DWORD> lastSceneTick{0};
std::atomic<unsigned> totalViews{0},identityViews{0},totalWorlds{0},rotatedWorlds{0},
                      totalProjections{0},identityProjections{0};

bool IsIdentityView(const float* m) {
    for(int r=0;r<4;++r)for(int c=0;c<4;++c) {
        const float expect=(r==c)?1.f:0.f;
        if(std::fabs(m[r*4+c]-expect)>1e-4f)return false;
    }
    return true;
}

bool UsableTangents(const float* fov) {
    for(int i=0;i<4;++i)if(!std::isfinite(fov[i])||fov[i]<=0.05f||fov[i]>10.0f)return false;
    return true;
}

// The camera-space delta applied between the engine's camera and the rendered
// eye, in the Contracts-camera model: relative (yaw-referenced) head rotation,
// reference-frame lean clamped to MaxLean, SDK per-eye offset rotated by the
// relative head, plus the forward dolly toward the player's head. Returns
// false when tracking is unsafe.
NativeCinematicKL2Math::Tracking cinematicTracking; // render thread only
bool BuildCameraDelta(unsigned eye,Mat4 out,const NativeCinematicKL2Math::Owner* cinematic=nullptr,bool character=false) {
    using namespace NativeCameraMath;
    if(NativeMenuKL2::OwnsScreen(MenuSnapshot())||!activeSample.valid||GetTickCount()-activeSample.tick>250||
       VRBridge::RecenterAck()!=activeRecenterAck||
       !UsableTangents(eyeFovCache[eye]))return false;
    Quat head{activeSample.orientation[0],activeSample.orientation[1],
              activeSample.orientation[2],activeSample.orientation[3]};
    Vec3 position{activeSample.position[0],activeSample.position[1],activeSample.position[2]};
    if(cinematic){
        const Vec3 offset{eyeOffsetCache[eye][0],eyeOffsetCache[eye][1],eyeOffsetCache[eye][2]};
        return cinematicTracking.Delta(*cinematic,static_cast<std::uint32_t>(activeRecenterAck),GetTickCount(),head,position,offset,settings.worldUnitsPerMetre,out,character);
    }
    const long ack=activeRecenterAck;
    const auto mission=missionLoadEpoch.load();
    const bool newTrackingOrigin=!referenceValid||referenceAck!=ack;
    const bool missionReady=referenceMission!=mission&&!LoadingSnapshot().active;
    if(newTrackingOrigin||missionReady) {
        if(!MakeYawReference(head,referenceOrientation))return false;
        referencePosition.x=position.x;referencePosition.z=position.z;
        // A scene change can occur while the headset is below standing height.
        if(newTrackingOrigin)referencePosition.y=position.y;
        referenceAck=ack;
        if(missionReady)referenceMission=mission;
        referenceValid=true;
        calibratedTrackingPosition[0]=position.x;calibratedTrackingPosition[1]=referencePosition.y;calibratedTrackingPosition[2]=position.z;
        calibratedReferenceAck=ack;
    }
    if(TrackingHeightKL2::RaiseReference(position.y,referencePosition.y,settings.firstPerson&&settings.roomScale))
        calibratedTrackingPosition[1]=referencePosition.y;
    Quat relative;Vec3 displacement;
    if(!RelativeTrackingPose(head,position,referenceOrientation,referencePosition,
                             relative,displacement))return false;
    if(!StereoRenderMath::ApplyVirtualYaw(relative,displacement,activeSample.turnYaw,relative,displacement))return false;
    physicalDisplacement=displacement;
    const float lean=settings.roomScale&&settings.firstPerson?0.f:settings.maxLeanMm/1000.f;
    const float length=std::sqrt(Dot(displacement,displacement));
    if(length>lean)displacement=Scale(displacement,lean/length);
    const Vec3 eyeOffset{eyeOffsetCache[eye][0],eyeOffsetCache[eye][1],eyeOffsetCache[eye][2]};
    const float dolly=settings.cameraForwardMm/1000.f;
    if(!StereoRenderMath::CameraViewDelta(relative,displacement,eyeOffset,dolly,
                                          settings.worldUnitsPerMetre,out))return false;
    // Where the user looks relative to the game camera: host rotates the
    // Touch walking stick into this heading.
    const Vec3 look=Rotate(relative,{0.f,0.f,-1.f});
    const float yaw=std::atan2(look.x,-look.z);
    if(std::isfinite(yaw))lastMovementYaw.store(yaw);
    return true;
}

// Post-multiplies the camera delta onto a world/view matrix the engine feeds
// the device. Returns false when the result would be unsafe or the matrix
// must pass through untouched.
void SnapshotEye(unsigned eye) {
    // One snapshot per rendered eye frame: what the host must pair. The FOV
    // stored here is the one actually rendered (RenderFovPercent included).
    if(!frameSnapshot.tracked) {
        frameSnapshot.tracked=true;
        std::memcpy(frameSnapshot.orientation,activeSample.orientation,sizeof(frameSnapshot.orientation));
        std::memcpy(frameSnapshot.position,activeSample.position,sizeof(frameSnapshot.position));
        const float fovScale=settings.renderFovPercent/100.f;
        for(int side=0;side<4;++side)frameSnapshot.fov[side]=eyeFovCache[eye][side]*fovScale;
        frameSnapshot.tick=GetTickCount();
        frameSnapshot.sensorTime=activeSample.sensorTime;
        frameSnapshot.eye=eye;frameSnapshot.frameId=pairSequence.FrameId();
        frameSnapshot.recenterAck=activeRecenterAck;
    }
}

bool ApplyCameraDelta(float matrix[16],unsigned eye) {
    Mat4 delta;
    if(!BuildCameraDelta(eye,delta))return false;
    Mat4 view;std::memcpy(view,matrix,sizeof(Mat4));
    Mat4 stepped;
    Multiply(view,delta,stepped);
    for(int r=0;r<4;++r)for(int c=0;c<4;++c)if(!std::isfinite(stepped[r][c]))return false;
    std::memcpy(matrix,stepped,sizeof(Mat4));
    SnapshotEye(eye);return true;
}

bool AuthoredCutscene(NativeCinematicKL2Math::Owner& authored,std::uintptr_t sourceCamera=0) {
    if(!cutsceneVREnabled||!NativeCinematicKL2::Snapshot(authored)||(sourceCamera&&authored.camera!=sourceCamera))return false;
    const auto image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    NativeWeaponKL2Context::Camera playerCamera;std::uintptr_t player=0;
    const bool interactive=NativeWeaponKL2Ownership::CurrentPlayer(image,NativeCinematicKL2::Read,player)&&
        NativeWeaponKL2Context::CaptureCamera(image,player,NativeCinematicKL2::Read,playerCamera)&&
        playerCamera.renderCamera==authored.camera&&(playerCamera.inputMode&2);
    return !interactive;
}

bool ProvideNativeFrame(NativeCameraKL2::Frame& frame,void*) {
    const auto resetEpoch=nativeResetEpoch.load(std::memory_order_acquire);
    if(nativeLocalEpoch!=resetEpoch){nativePair={};nativeLocalEpoch=resetEpoch;nativeOutputFailures=0;nativeRetryTick=0;}
    NativeCinematicKL2Math::Owner authored;
    const bool cinematic=frame.sourceCamera&&AuthoredCutscene(authored,frame.sourceCamera);
    if(forcePanel||(!NativeScriptPhase::Gameplay()&&!cinematic)||!settings.stereoMode||!VRBridge::Ready()||!eyeConfigValid||NativeVideoSnapshot().active)return false;
    if(frame.nativeViewGeneration){
        if(cinematic||!GameControlsAllowed()||!activeSample.valid||activeSample.recenterAck!=VRBridge::RecenterAck())return false;
        const NativeStereoOutputsKL2::Key key{frame.nativeViewTick,nativePresentSerial,frame.nativeViewGeneration};
        if(!frame.eye){
            if(nativePair.key.session&&!(nativePair.key==key))return false;
            if(!nativePair.key.session){
                if(pairSequence.Eye())pairSequence.Restart();
                currentEye=0;nativePair.key=key;
            }
        }else{
            if(!(nativePair.key==key)||!nativePair.eyes[0].nativeGpuApplied)return false;
            if(!pairSequence.Eye())pairSequence.CompleteEye();
            currentEye=1;
        }
        if(frameSnapshot.tracked&&frameSnapshot.eye!=frame.eye){frameSnapshot={};projectionAppliedThisFrame=false;}
    }else{
        if(nativePair.key.session)return false;
        frame.eye=currentEye.load();
    }
    frame.pairId=pairSequence.FrameId()/2;
    Mat4 delta;
    frame.characterScene=cinematic&&cutsceneEyes&&settings.nativeArms&&nativeAvatarRender&&CharacterScene(authored,frame.eye);
    if(!BuildCameraDelta(frame.eye,delta,cinematic?&authored:nullptr,frame.characterScene))return false;
    std::memcpy(frame.delta,delta,sizeof(delta));
    const float scale=settings.renderFovPercent/100.f;
    for(int side=0;side<4;++side) {
        frame.fov[side]=eyeFovCache[frame.eye][side]*scale;
        frame.cullingFov[side]=std::max(eyeFovCache[0][side],eyeFovCache[1][side])*scale;
    }
    frame.nearUnits=settings.nearPlaneMm/1000.f*settings.worldUnitsPerMetre;
    frame.firstPerson=settings.firstPerson&&!cinematic;frame.roomScale=settings.roomScale&&!cinematic;frame.trackingDisplacement=physicalDisplacement;
    if(frame.firstPerson||frame.characterScene)
        frame.binocularVisibility=NativeCameraKL2Math::VisibilityFromEyes(eyeOffsetCache,frame.cullingFov,frame.eye,settings.worldUnitsPerMetre);
    frame.stableFirstPerson=settings.stableFirstPerson;
    frame.stableHeading=settings.directVRTurn;
    frame.worldUnitsPerMetre=settings.worldUnitsPerMetre;
    frame.playerEyeHeightMm=settings.playerEyeHeightMm;
    frame.forwardDollyUnits=cinematic?0.f:settings.cameraForwardMm/1000.f*settings.worldUnitsPerMetre;
    frame.sourceCamera=cinematic?authored.camera:0;
    frameSnapshot.cinematic=cinematic;
    std::memcpy(frame.rawHeadOrientation,activeSample.orientation,sizeof(frame.rawHeadOrientation));
    std::memcpy(frame.rawHeadPosition,activeSample.position,sizeof(frame.rawHeadPosition));
    std::memcpy(frame.eyeOffset,eyeOffsetCache[frame.eye],sizeof(frame.eyeOffset));
    frame.trackingTick=activeSample.tick;frame.sensorTime=activeSample.sensorTime;
    frame.recenterAck=activeRecenterAck;
    frame.valid=true;return true;
}

void ClearNativeDraw(void*) {
    NativeHandsKL2::ClearFrame();NativeBodyKL2::ClearFrame();
}

bool GpuHeadAnchor(std::uintptr_t player,NativeCameraMath::Vec3& position,NativeCameraMath::Vec3* facing,void*) {
    return settings.nativeArms&&NativeHandsKL2::GpuHeadAnchor(player,position,
        static_cast<std::uint32_t>(VRBridge::RecenterAck()),settings.worldUnitsPerMetre,facing);
}

void TryStereoOverlap(unsigned phase){
    const auto ticket=nativePair.key.session;
    if(!NativeStereoFenceKL2::CanOpen(ticket,phase))return;
    const auto& left=nativePair.eyes[0];
    const auto& right=frameSnapshot;
    if(!left.nativeGpuApplied||!right.nativeGpuApplied||left.eye!=0||right.eye!=1||
       left.nativeViewGeneration!=ticket||right.nativeViewGeneration!=ticket||
       left.ownerThread!=GetCurrentThreadId()||right.ownerThread!=left.ownerThread||
       left.frameId+1!=right.frameId||left.frameId%2||left.sensorTime!=right.sensorTime||left.tick!=right.tick||
       std::memcmp(left.orientation,right.orientation,sizeof(left.orientation))||
       std::memcmp(left.position,right.position,sizeof(left.position))||
       left.recenterAck!=right.recenterAck||right.recenterAck!=VRBridge::RecenterAck()||
       nativeLocalEpoch!=nativeResetEpoch.load()||!nativeStereoRequested.load()||
       left.cinematic||right.cinematic||left.optic||right.optic||forcePanel||
       !GameControlsAllowed()||!VRBridge::Ready())return;
    if(NativeCameraKL2::FreezeVisibility(ticket,nativePresentSerial))NativeStereoFenceKL2::Open(ticket,phase);
}
void NativeRightReady(const NativeStereoViewsKL2::EyeView& view){
    if(view.generation==nativePair.key.session)TryStereoOverlap(2);
}
void NativeFrameApplied(const NativeCameraKL2::Frame& frame,
                        const NativeCameraMath::CameraPose& eye,const float* projection,void*) {
    if(!frame.valid||frame.eye>1||frame.pairId*2+frame.eye!=pairSequence.FrameId()||
       !projection||!NativeCameraMath::ValidatePose(eye))return;
    for(int element=0;element<16;++element)if(!std::isfinite(projection[element]))return;
    if(settings.nativeArms&&frame.firstPerson&&nativeAvatarRender.load(std::memory_order_relaxed)) {
        if(frame.characterScene)NativeBodyKL2::ClearFrame();
        else NativeBodyKL2::SetFrame(eye,frame.pairId,frame.worldUnitsPerMetre,settings.bodyFaceView,
                               static_cast<std::uint32_t>(frame.recenterAck),frame.bodyLean);
        NativeHandsKL2::SetFrame(eye,frame.rawHeadOrientation,frame.rawHeadPosition,
            frame.eyeOffset,frame.worldUnitsPerMetre,frame.pairId,frame.sensorTime,frame.recenterAck,
            frame.nativeViewGeneration,frame.eye,frame.characterScene);
    } else ClearNativeDraw(nullptr);
    frameSnapshot.tracked=true;frameSnapshot.nativeGpuApplied=true;frameSnapshot.optic=false;
    cutsceneSceneTick=frameSnapshot.cinematic?GetTickCount():0;
    if(!frameSnapshot.cinematic)cinematicTracking={};
    if(frameSnapshot.frameId!=frame.pairId*2+frame.eye||frameSnapshot.ownerThread!=GetCurrentThreadId()||
       std::memcmp(frameSnapshot.fov,frame.fov,sizeof(frameSnapshot.fov)))frameSnapshot.outputFovValid=false;
    frameSnapshot.ownerThread=GetCurrentThreadId();
    frameSnapshot.worldEye=eye;frameSnapshot.roomFade=frame.roomFade;
    frameSnapshot.eye=frame.eye;frameSnapshot.frameId=frame.pairId*2+frame.eye;
    frameSnapshot.nativeViewGeneration=frame.nativeViewGeneration;
    frameSnapshot.recenterAck=frame.recenterAck;
    if(frame.movementYawValid&&std::isfinite(frame.movementYaw))lastMovementYaw.store(frame.movementYaw);
    std::memcpy(frameSnapshot.orientation,frame.rawHeadOrientation,sizeof(frameSnapshot.orientation));
    std::memcpy(frameSnapshot.position,frame.rawHeadPosition,sizeof(frameSnapshot.position));
    std::memcpy(frameSnapshot.fov,frame.fov,sizeof(frameSnapshot.fov));
    frameSnapshot.tick=frame.trackingTick;frameSnapshot.sensorTime=frame.sensorTime;
    std::memcpy(vrProjection,projection,sizeof(vrProjection));
    projectionAppliedThisFrame=true;
}

NativeWeaponKL2::WeaponContext WeaponContextSnapshot(){
    AcquireSRWLockShared(&weaponContextLock);const auto result=gameplayWeaponContext;ReleaseSRWLockShared(&weaponContextLock);
    return result;
}

bool ProvideNativeOpticFrame(const NativeCameraKL2::Frame& frame,std::uintptr_t player,
                            const NativeCameraMath::CameraPose&,const float* nativeProjection,
                            NativeCameraMath::CameraPose& output,void*) {
    using namespace NativeCameraMath;
    const auto context=WeaponContextSnapshot();
    const auto now=GetTickCount();
    if(lastOpticEvaluation&&now-lastOpticEvaluation>250){sniperGesture.Reset();nativeOpticProjection={};}
    lastOpticEvaluation=now;
    const auto& gun=context.hands[1];
    SniperGate gate=SniperGate::Context;
    struct GateResult {
        SniperGate& value;DWORD tick;
        ~GateResult(){const auto at=static_cast<unsigned>(value);sniperGate=at;sniperEvaluationTick=tick;++sniperGateCounts[at];
            scopeRenderHistory.Observe(value==SniperGate::Ready);}
    } gateResult{gate,now};
    NativeWeaponKL2Optic::Input input;input.now=now;
    const unsigned contextReject=(!autoSniperScope?1u:0u)|(!gameForegroundActive?2u:0u)|(forcePanel?4u:0u)|
        (humanShieldActive?8u:0u)|(VRBridge::GameplayHudVisible()?16u:0u)|(!context.qualified?32u:0u)|
        (!context.sceneActive?64u:0u)|(context.scene!=NativeWeaponKL2::RecoilSceneGeneration()?128u:0u)|
        (context.player!=player?256u:0u)|(!NativeWeaponKL2::RecoilSceneActive()?512u:0u)|
        (now-context.tick>100?1024u:0u)|(MenuSnapshot().open?2048u:0u)|(LoadingSnapshot().active?4096u:0u)|
        (!context.camera.qualified||context.camera.renderCamera!=frame.sourceCamera?8192u:0u);
    sniperContextRejectMask=contextReject;input.gameplay=contextReject==0;
    input.sniper=gun.qualified&&gun.categoryKnown&&gun.scopeCapable&&!context.duplicateItem;
    input.reloadKnown=context.reloadKnown[1];input.reloading=context.reloading[1];
    input.reloadPressed=(GetAsyncKeyState('R')&0x8000)!=0;
    input.key={context.player,gun.item,gun.root,gun.model,gun.marker,gun.markerGeometry,
               context.scene,static_cast<std::uint32_t>(frame.recenterAck),context.physicalHand[1]};
    NativeHandsKL2::VisualFrame visual;NativeWeaponKL2::ScopeAim aim;HandsIPC::Frame physical;
    if(input.gameplay)gate=input.sniper?SniperGate::VisualAim:SniperGate::Item;
    if(input.gameplay&&input.sniper&&NativeHandsKL2::SnapshotDrawVisual(visual)&&
       visual.player==player&&visual.pairId==frame.pairId&&visual.recenterAck==input.key.recenter&&
       NativeWeaponKL2::CaptureScopeAim(visual,aim)&&aim.player==player&&aim.weapon==gun.item&&
       aim.root==gun.root&&aim.model==gun.model&&aim.marker==gun.marker&&aim.markerGeometry==gun.markerGeometry&&
       aim.pairId==frame.pairId&&aim.scene==context.scene&&aim.recenterAck==input.key.recenter&&
       aim.physicalHand<2&&aim.physicalHand==input.key.physicalHand){
      gate=SniperGate::Tracking;
      if(opticHands.Open(GetCurrentProcessId())&&opticHands.Read(physical,GetTickCount())&&physical.present&&physical.mounted&&
       physical.recenterAck==input.key.recenter&&HandsMath::ValidPose(physical.head)&&
       HandsMath::ValidPose(physical.hands[aim.physicalHand])){
        const auto& hand=physical.hands[aim.physicalHand];Quat head;
        if(NormalizeQuaternion({physical.head.orientation[0],physical.head.orientation[1],physical.head.orientation[2],physical.head.orientation[3]},head)){
            input.proximity=NativeWeaponKL2Optic::EvaluateDirections(
                {physical.head.position[0],physical.head.position[1],physical.head.position[2]},
                Rotate(head,{0,0,-1}),Rotate(head,{0,1,0}),{hand.position[0],hand.position[1],hand.position[2]},
                aim.physicalCentre.basis.forward,Subtract(aim.target,aim.muzzle));
            input.fresh=input.proximity.valid;
        }
      }
    }
    const bool requested=sniperGesture.Tick(input);
    sniperDistance=input.proximity.valid?input.proximity.distance:0;sniperAngle=input.proximity.valid?input.proximity.angle:0;
    sniperIntentPlayer=requested?player:0;sniperIntentItem=requested?gun.item:0;
    sniperIntentReference=input.key.recenter;sniperIntentScene=context.scene;
    sniperAimIntent=requested;sniperIntentTick=now;
    if(!input.gameplay||!input.sniper){nativeOpticProjection={};sniperMagnification=0;return false;}
    if(input.fresh)gate=SniperGate::Gesture;
    const bool nativeAim=context.camera.nativeAimInputKnown&&context.camera.nativeAimInputActive;
    const bool quiet=!requested&&context.precisionKnown&&context.precision<=.05f&&context.camera.nativeAimInputKnown&&!nativeAim;
    const bool zoomed=nativeOpticProjection.Observe(input.key,nativeProjection,quiet,context.precisionActive&&nativeAim,now);
    sniperMagnification=nativeOpticProjection.magnification;
    OpticDiagnostic diagnostic;diagnostic.tick=now;diagnostic.player=player;diagnostic.item=gun.item;diagnostic.camera=frame.sourceCamera;
    diagnostic.requested=requested;diagnostic.precisionKnown=context.precisionKnown;diagnostic.precisionActive=context.precisionActive;
    diagnostic.precision=context.precision;diagnostic.magnification=nativeOpticProjection.magnification;
    diagnostic.baselineValid=nativeOpticProjection.baselineValid;diagnostic.projectionReady=zoomed;
    if(NativeScopeKL2Render::Projection(nativeProjection))std::memcpy(diagnostic.nativeP,nativeProjection,sizeof(diagnostic.nativeP));
    std::memcpy(diagnostic.baselineP,nativeOpticProjection.baseline,sizeof(diagnostic.baselineP));
    AcquireSRWLockExclusive(&opticDiagnosticLock);opticDiagnostic=diagnostic;ReleaseSRWLockExclusive(&opticDiagnosticLock);
    if(!requested||!input.fresh)return false;
    gate=SniperGate::Precision;
    if(!context.precisionKnown||!context.precisionActive||!nativeAim)return false;
    gate=SniperGate::Projection;
    if(!zoomed)return false;
    CameraPose optical;
    if(!NativeWeaponKL2Optic::View(aim.physicalCentre,aim.target,optical)||!ValidatePose(optical)||
       !NativeScopeKL2Render::Projection(nativeProjection)){++scopeAimRejected;return false;}
    output=optical;frameSnapshot.optic=true;frameSnapshot.worldEye=optical;frameSnapshot.opticTarget=aim.target;
    std::memcpy(vrProjection,nativeProjection,sizeof(vrProjection));lastOpticTick=now;
    gate=SniperGate::Ready;
    return true;
}

bool OnTransform(int kind,float matrix[16],void*) {
    // One-shot diagnostic of what K&L's Glacier actually feeds the pipeline:
    // whether the camera lives in D3DTS_VIEW or in per-object WORLD matrices.
    static std::atomic<unsigned> loggedViews{0},loggedProjections{0},loggedWorlds{0};
    if(kind==0) {
        ++totalViews;
        const bool identity=IsIdentityView(matrix);
        identityView=identity;
        if(identity)++identityViews;
        if(loggedViews.load()<4) {
            char message[420];std::snprintf(message,sizeof(message),
                "VIEW#%u %s: %.3f %.3f %.3f %.3f / %.3f %.3f %.3f %.3f / %.3f %.3f %.3f %.3f / %.3f %.3f %.3f %.3f",
                totalViews.load(),identity?"(identity)":"",matrix[0],matrix[1],matrix[2],matrix[3],
                matrix[4],matrix[5],matrix[6],matrix[7],matrix[8],matrix[9],matrix[10],matrix[11],
                matrix[12],matrix[13],matrix[14],matrix[15]);
            Log(message);++loggedViews;
        }
    } else if(kind==2) {
        ++totalWorlds;
        // Log only rotated matrices: menu/UI quads are axis-aligned and would
        // consume the whole budget before gameplay reveals the real camera.
        bool rotated=false;
        for(int r=0;r<3&&!rotated;++r)for(int c=0;c<3;++c)
            if(r!=c&&std::fabs(matrix[r*4+c])>=0.01f){rotated=true;break;}
        if(rotated)++rotatedWorlds;
        if(rotated&&loggedWorlds.load()<16) {
            char message[420];std::snprintf(message,sizeof(message),
                "WORLD#%u: %.3f %.3f %.3f %.3f / %.3f %.3f %.3f %.3f / %.3f %.3f %.3f %.3f / %.3f %.3f %.3f %.3f",
                totalWorlds.load(),matrix[0],matrix[1],matrix[2],matrix[3],
                matrix[4],matrix[5],matrix[6],matrix[7],matrix[8],matrix[9],matrix[10],matrix[11],
                matrix[12],matrix[13],matrix[14],matrix[15]);
            Log(message);++loggedWorlds;
        }
    } else if(kind==1) {
        // Menu/UI passes feed identity projections; only non-identity
        // frusta reveal the 3D render path, so do not spend the budget there.
        ++totalProjections;
        const bool identity=IsIdentityView(matrix);
        if(identity)++identityProjections;
        if(!identity&&loggedProjections.load()<24) {
            char message[420];std::snprintf(message,sizeof(message),
                "PROJ: %.3f %.3f %.3f %.3f / %.3f %.3f %.3f %.3f / %.3f %.3f %.3f %.3f / %.3f %.3f %.3f %.3f",
                matrix[0],matrix[1],matrix[2],matrix[3],matrix[4],matrix[5],matrix[6],matrix[7],
                matrix[8],matrix[9],matrix[10],matrix[11],matrix[12],matrix[13],matrix[14],matrix[15]);
            Log(message);++loggedProjections;
        }
    }
    if(forcePanel||NativeCameraKL2::Installed()||!settings.stereoMode||!VRBridge::Ready()||!eyeConfigValid||NativeMenuKL2::OwnsScreen(MenuSnapshot()))return false;
    const unsigned eye=currentEye.load();
    if(kind==1) { // projection
        const float* m=matrix;
        lastProjectionPerspective=std::fabs(m[11]-1.f)<1e-3f; // _34 == 1
        // Parse the engine's own depth range (game units). Gameplay frusta
        // reach thousands of units or use an infinite far plane (_33 == 1);
        // menus sit near ten.
        float parsedNear=0.f,parsedFar=0.f;
        if(lastProjectionPerspective) {
            if(std::fabs(m[10]-1.f)<=1e-3f&&m[14]<-0.001f) {
                parsedNear=-m[14];parsedFar=1e9f; // infinite far
            } else if(m[10]>1.0001f&&m[10]<1000.f&&m[14]!=0.f) {
                parsedNear=-m[14]/m[10];
                parsedFar=parsedNear*m[10]/(m[10]-1.f);
                if(!(parsedNear>0.005f&&parsedNear<50.f))parsedNear=0.f;
                if(!(parsedFar>parsedNear+1.f&&parsedFar<2000000.f))parsedFar=0.f;
            }
        }
        currentProjectionFar=parsedFar;
        projectionInfiniteFar=lastProjectionPerspective&&
            std::fabs(m[10]-1.f)<=1e-3f&&m[14]<-0.001f;
        // Remember the engine frustum: shader WVP constants are composed with
        // it and get the same delta via P^-1 * delta * PVR later in the frame.
        if(lastProjectionPerspective&&parsedFar>=10000.f) {
            std::memcpy(rawProjection,matrix,sizeof(Mat4));
            rawProjectionValid=true;
        } else rawProjectionValid=false;
        if(!lastProjectionPerspective||!UsableTangents(eyeFovCache[eye]))return false;
        // Only steer gameplay-scale frames; menus keep their own projection.
        if(parsedFar<10000.f)return false;
        const float scale=settings.worldUnitsPerMetre;
        const float nearUnits=std::max(1.f,settings.nearPlaneMm/1000.f*scale);
        float farUnits=600.f*scale;
        if(parsedFar>0.f)farUnits=std::max(parsedFar,farUnits);
        // The compositor rotates the submitted layer with live head pose;
        // render slightly wider than the headset frustum so edges survive.
        const float fovScale=settings.renderFovPercent/100.f;
        float fov[4];
        for(int side=0;side<4;++side)fov[side]=eyeFovCache[eye][side]*fovScale;
        if(!NativeCameraMath::ApplyEyeProjection(matrix,fov,nearUnits,farUnits,
                                                 projectionInfiniteFar))return false;
        std::memcpy(vrProjection,matrix,sizeof(Mat4));
        projectionAppliedThisFrame=true;
        ++projectionModified;
        return true;
    }
    // view/world: Glacier may leave D3DTS_VIEW identity and concatenate the
    // camera into per-object WORLD matrices (Contracts behaviour) or drive a
    // real VIEW (classic behaviour); both get the same camera-space delta.
    // Identity matrices and menu-scale passes (far<=100) pass through.
    if(kind!=0&&kind!=2)return false;
    if(kind==2&&!identityView)return false; // a real VIEW already carries the delta
    if(IsIdentityView(matrix))return false;
    if(!lastProjectionPerspective||currentProjectionFar<10000.f)return false;
    if(!ApplyCameraDelta(matrix,eye))return false;
    if(kind==0)++viewModified;else ++worldModified;
    return true;
}

bool MainSceneViewport(IDirect3DDevice9* device) {
    D3DVIEWPORT9 viewport{};IDirect3DSurface9* surface=nullptr;
    if(FAILED(device->GetViewport(&viewport))||
       FAILED(device->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,&surface))||!surface)return false;
    D3DSURFACE_DESC description{};
    const HRESULT result=surface->GetDesc(&description);surface->Release();
    return SUCCEEDED(result)&&viewport.X==0&&viewport.Y==0&&
        viewport.Width==description.Width&&viewport.Height==description.Height;
}

// Shader fallback: factor out a known or geometrically recovered projection,
// validate affine model/view, and support both shader matrix conventions.
// Keep the 4 KiB fallback buffer off the ordinary shader-upload stack.
__declspec(noinline) HRESULT SubmitFallbackConstants(IDirect3DDevice9* device,unsigned startRegister,
        const float* source,unsigned registerCount,D3D9Capture::SetConstants submit) {
    const unsigned eye=currentEye.load();
    Mat4 delta;
    if(!BuildCameraDelta(eye,delta))return submit(device,startRegister,source,registerCount);
    Mat4 inverseProjection{};
    const bool known=rawProjectionValid&&projectionAppliedThisFrame&&currentProjectionFar>=10000.f&&
        StereoRenderMath::Invert(rawProjection,inverseProjection);
    bool any=false;
    float rows[D3D9Capture::MaxShaderConstants*4];
    for(unsigned base=0;base+4<=registerCount;base+=1) {
        const float* m=source+base*4;
        float patched[16];
        bool matched=known&&StereoRenderMath::PatchProjectedAffine(m,inverseProjection,delta,vrProjection,patched);
        if(!matched) {
            StereoRenderMath::Perspective recovered;
            if(!StereoRenderMath::RecoverPerspective(m,recovered)||
               recovered.farUnits<10000.f||!recovered.hasWorldView||!MainSceneViewport(device))continue;
            float fov[4];
            for(int side=0;side<4;++side)fov[side]=eyeFovCache[eye][side]*settings.renderFovPercent/100.f;
            Mat4 projection;
            const float nearUnits=settings.nearPlaneMm/1000.f*settings.worldUnitsPerMetre;
            if(!NativeCameraMath::ApplyEyeProjection(&projection[0][0],fov,nearUnits,recovered.farUnits,recovered.infiniteFar)||
               !StereoRenderMath::PatchProjectedAffine(m,recovered.inverse,delta,projection,patched))continue;
            std::memcpy(vrProjection,projection,sizeof(projection));
            projectionAppliedThisFrame=true;++projectionModified;
        }
        if(!any)std::memcpy(rows,source,registerCount*4*sizeof(float));
        std::memcpy(rows+base*4,patched,sizeof(patched));base+=3;
        ++vsMatrixPatched;any=true;
    }
    if(any)SnapshotEye(eye);
    return submit(device,startRegister,any?rows:source,registerCount);
}

HRESULT OnShaderConstants(IDirect3DDevice9* device,unsigned startRegister,const float* rows,
        unsigned registerCount,D3D9Capture::SetConstants submit,void*) {
    ProfileTiming::Scope constantTiming(ProfileTiming::Constants);
    RenderCountersKL2::Increment(RenderCountersKL2::Constants);
    NativePostprocessKL2::ObserveDevice(device);
    NativeHandsKL2::ObserveShaderConstants(rows,registerCount);
    NativeCameraKL2::ObserveShaderConstants(startRegister,rows,registerCount);
    if(NativeCameraKL2::Installed()||forcePanel||!settings.stereoMode||!VRBridge::Ready()||!eyeConfigValid)
        return submit(device,startRegister,rows,registerCount);
    return SubmitFallbackConstants(device,startRegister,rows,registerCount,submit);
}

bool StereoSceneCandidate() {
    return !(forcePanel||!settings.stereoMode||!frameSnapshot.tracked||!projectionAppliedThisFrame||
       !activeSample.valid||frameSnapshot.eye>1||frameSnapshot.frameId!=RenderFrameId()||
       (NativeCameraKL2::Installed()&&!frameSnapshot.nativeGpuApplied)||
       (!NativeScriptPhase::Gameplay()&&!frameSnapshot.cinematic));
}

bool StereoSceneActive() {
    if(!StereoSceneCandidate())return false;

    // Menu and loading are published together. Inspect the current snapshot
    // under one lock so a mid-frame transition is visible to the next draw.
    AcquireSRWLockShared(&nativeMenuLock);
    const bool nativeOverlay=NativeMenuKL2::OwnsScreen(nativeMenuState)||nativeLoadingState.active;
    const auto overlayTick=nativeMenuTick;
    ReleaseSRWLockShared(&nativeMenuLock);
    const auto now=GetTickCount();
    if((nativeOverlay&&overlayTick&&now-overlayTick<=250)||now-activeSample.tick>250)return false;
    return VRBridge::Ready()&&!NativeVideoSnapshot().active&&VRBridge::RecenterAck()==frameSnapshot.recenterAck;
}


bool SceneMetadata(VRIPC::EyeMetadata& metadata) {
    if(!StereoSceneActive())return false;
    metadata.frameId=frameSnapshot.frameId;
    metadata.sensorTime=frameSnapshot.sensorTime;
    std::memcpy(metadata.headOrientation,frameSnapshot.orientation,sizeof(metadata.headOrientation));
    std::memcpy(metadata.headPosition,frameSnapshot.position,sizeof(metadata.headPosition));
    const bool mapped=frameSnapshot.outputFovValid&&frameSnapshot.outputOwnerThread==frameSnapshot.ownerThread;
    // Capture can downscale the entire backbuffer. Normalized image rays and
    // this output FOV remain the same at any whole-frame transport resolution.
    std::memcpy(metadata.fov,mapped?frameSnapshot.outputFov:frameSnapshot.fov,sizeof(metadata.fov));
    metadata.poseValid=VRIPC::kSceneFrame;
    return true;
}

void NativeOutputApplied(const NativePostprocessKL2::Output& output) {
    if(!frameSnapshot.nativeGpuApplied||frameSnapshot.ownerThread!=GetCurrentThreadId()||!StereoSceneActive()){
        ++outputFovRejected;return;
    }
    float fov[4]{};
    // Always derive from the rendered frustum, so repeated final copies cannot
    // apply letterboxing twice. FrameBoundary/Reset clear this proof with the eye.
    if(!NativeOutputMappingKL2Math::PlanOutputFov(frameSnapshot.fov,output.width,output.height,output.destination,fov)){
        frameSnapshot.outputFovValid=false;++outputFovRejected;return;
    }
    std::memcpy(frameSnapshot.outputFov,fov,sizeof(fov));
    frameSnapshot.outputWidth=output.width;frameSnapshot.outputHeight=output.height;
    frameSnapshot.outputRect=output.destination;
    frameSnapshot.outputOwnerThread=frameSnapshot.ownerThread;frameSnapshot.outputFovValid=true;++outputFovApplied;
}

bool HideHitMarkers() {
    return !settings.hitMarkers&&settings.stereoMode&&VRBridge::Ready()&&!forcePanel.load();
}
// CPU HUD producers run before this eye's render metadata exists. Use only
// published, thread-safe scene state here, never the render-thread snapshots.
bool WorldMarkerScene() {
    const auto menu=MenuSnapshot();const auto loading=LoadingSnapshot();
    return settings.stereoMode&&VRBridge::Ready()&&!forcePanel.load()&&!CutsceneActive()&&
        !worldMarkerMovieActive.load()&&menu.valid&&!menu.open&&loading.valid&&!loading.active&&
        NativeWeaponKL2::RecoilSceneActive()&&
        GetTickCount()-lastSceneTick.load()<500;
}
bool CaptionCutscene(){
    NativeCinematicKL2Math::Owner authored;
    return CutsceneActive()||AuthoredCutscene(authored);
}
bool CaptionScene(){
    const auto menu=MenuSnapshot();const auto loading=LoadingSnapshot();
    return settings.stereoMode&&VRBridge::Ready()&&!forcePanel.load()&&!worldMarkerMovieActive&&
        !menu.open&&!loading.active;
}
bool ProvideEffectEye(NativeCameraMath::CameraPose& eye){
    if(frameSnapshot.cinematic||!frameSnapshot.nativeGpuApplied||!NativeCameraMath::ValidatePose(frameSnapshot.worldEye))return false;
    eye=frameSnapshot.worldEye;return true;
}
bool ProvideEffectProjection(float* projection){NativeCameraMath::CameraPose eye;if(!projection||!ProvideEffectEye(eye))return false;std::memcpy(projection,vrProjection,16*sizeof(float));return true;}
bool FillHudFrame(const EyeSnapshot& snapshot,const Mat4& projection,NativeHudKL2::Frame& frame) {
    if(snapshot.eye>1||snapshot.cinematic)return false;
    const auto extent=D3D9Capture::BackbufferDimensions();
    if(!extent.width||!extent.height)return false;
    frame.eye=snapshot.eye;frame.pairId=snapshot.frameId/2;
    frame.width=extent.width;frame.height=extent.height;
    frame.aspect=float(frame.width)/float(frame.height);
    frame.actualEye=snapshot.worldEye;
    frame.worldUnitsPerMetre=settings.worldUnitsPerMetre;
    std::memcpy(frame.projection,projection,sizeof(frame.projection));
    frame.worldProjectionValid=snapshot.nativeGpuApplied&&NativeCameraMath::ValidatePose(frame.actualEye);
    for(float value:frame.projection)if(!std::isfinite(value))frame.worldProjectionValid=false;
    frame.distanceMetres=settings.hudDistanceMm/1000.f;
    frame.coverage=settings.hudCoveragePercent/100.f;
    const float scale=settings.renderFovPercent/100.f;
    for(unsigned eye=0;eye<2;++eye)for(unsigned side=0;side<4;++side)
        frame.fov[eye][side]=eyeFovCache[eye][side]*scale;
    std::memcpy(frame.eyeOffset,eyeOffsetCache[frame.eye],sizeof(frame.eyeOffset));
    return true;
}
bool ProvideHudFrame(NativeHudKL2::Frame& frame) {
    return settings.stereoHud&&eyeConfigValid&&StereoSceneActive()&&FillHudFrame(frameSnapshot,vrProjection,frame);
}
bool ProvidePairedHudFrame(unsigned eye,NativeHudKL2::Frame& frame) {
    if(eye>1||!settings.stereoHud||!eyeConfigValid||!nativePair.key.session||
       !nativeStereoRequested.load(std::memory_order_relaxed)||nativeLocalEpoch!=nativeResetEpoch.load()||
       !StereoSceneActive()||!NativeStereoViewsKL2::CanPublish(nativePair.key.session))return false;
    const auto& snapshot=nativePair.eyes[eye];
    if(!snapshot.nativeGpuApplied||snapshot.eye!=eye||snapshot.ownerThread!=GetCurrentThreadId()||
       snapshot.nativeViewGeneration!=nativePair.key.session||snapshot.frameId/2!=frameSnapshot.frameId/2||
       snapshot.recenterAck!=frameSnapshot.recenterAck)return false;
    return FillHudFrame(snapshot,nativePair.projections[eye],frame);
}

bool ProvideHandHudFrame(NativeHudKL2::HandFrame& output) {
    NativeHandsKL2::VisualFrame visual;
    if(!frameSnapshot.nativeGpuApplied||!StereoSceneActive()||!NativeHandsKL2::SnapshotVisual(visual)||
       !visual.player||visual.pairId!=frameSnapshot.frameId/2||visual.recenterAck==UINT32_MAX||
       visual.recenterAck!=static_cast<std::uint32_t>(frameSnapshot.recenterAck)||
       GetTickCount()-visual.tick>100||!NativeCameraMath::ValidatePose(visual.centre)||
       !std::isfinite(visual.unitsPerMetre)||visual.unitsPerMetre<1||visual.unitsPerMetre>1000||visual.weaponHand>1)return false;
    NativeHudKL2::HandFrame next;
    next.player=visual.player;next.pairId=visual.pairId;next.tick=visual.tick;next.recenterAck=visual.recenterAck;
    next.unitsPerMetre=visual.unitsPerMetre;next.centre=visual.centre;next.weaponHand=visual.weaponHand;
    next.pickupMask=NativeHandsKL2::PickupMask();
    next.suppressReloadHint=NativeReloadKL2::SuppressReloadHint(visual.player,visual.recenterAck);
    const auto motion=NativeLocomotionKL2::Snapshot();
    next.coverKnown=motion.motionKnown;next.covered=motion.covered;
    next.directVault=directVaultEnabled;
    next.vaultAction=directVaultEnabled&&NativeLocomotionKL2::VaultActionAvailable(visual.player);
    const auto dual=NativeDualKL2::Snapshot();
    const bool dualVisualProof=dual.pinned&&dual.player==visual.player&&dual.recenterAck==visual.recenterAck&&
        dual.scene==NativeWeaponKL2::RecoilSceneGeneration()&&GetTickCount()-dual.tick<=100;
    next.dualHeld=dualVisualProof&&dual.dualEquipped;
    next.nativeLeftOnly=dualVisualProof&&dual.left&&!dual.right;
    if(VrInventoryKL2::Enabled()){
        const auto inventory=VrInventoryKL2::Snapshot();
        next.nativeLeftOnly=false;
        next.dualHeld=inventory.player==visual.player&&inventory.primary==visual.weaponHand&&
            inventory.held==3&&GetTickCount()-inventory.tick<=150;
    }
    if(next.nativeLeftOnly)next.weaponHand=0;
    next.optic=frameSnapshot.optic;next.opticTarget=frameSnapshot.opticTarget;
    next.opticTargetValid=next.optic&&NativeCameraMath::Finite(next.opticTarget);
    for(unsigned side=0;side<2;++side){
        next.wrist[side]=visual.controllerValid[side]?visual.controllerWrist[side]:visual.finalWrist[side];
        next.tracked[side]=visual.tracked[side]&&visual.availableForMesh[side]&&visual.active[side]&&
            NativeCameraMath::ValidatePose(visual.finalWrist[side]);
    }
    if(!next.tracked[0]&&!next.tracked[1])return false;
    output=next;return true;
}
bool ProvideNavigationHead(std::uintptr_t player,NativeCameraMath::CameraPose& head,float* projection){
    NativeHandsKL2::VisualFrame visual;
    if(!player||!NativeHandsKL2::SnapshotVisual(visual)||visual.player!=player||GetTickCount()-visual.tick>100||
       visual.recenterAck==UINT32_MAX||!NativeCameraMath::ValidatePose(visual.centre))return false;
    if(projection){float eyeOffset[3],left[4],right[4],centre[4];
        if(!VRBridge::EyeConfig(0,eyeOffset,left)||!VRBridge::EyeConfig(1,eyeOffset,right))return false;
        const float scale=settings.renderFovPercent/100.f;
        centre[0]=centre[1]=std::min({left[0],left[1],right[0],right[1]})*scale;
        centre[2]=centre[3]=std::min({left[2],left[3],right[2],right[3]})*scale;
        if(!NativeCameraMath::ApplyEyeProjection(projection,centre,.01f,100000.f,false))return false;
    }
    static SRWLOCK centreLock=SRWLOCK_INIT;static NativeInterfaceKL2Math::NavigationCentre sample;
    AcquireSRWLockExclusive(&centreLock);
    const bool valid=NativeInterfaceKL2Math::Centre(sample,player,visual.pairId,visual.recenterAck,
        NativeWeaponKL2::RecoilSceneGeneration(),GetTickCount(),visual.centre,head);
    ReleaseSRWLockExclusive(&centreLock);return valid;
}

void OnOverlay(IDirect3DDevice9* device,IDirect3DSurface9* backbuffer,void*) {
    D3DSURFACE_DESC desc{};
    if(!backbuffer||FAILED(backbuffer->GetDesc(&desc)))return;
    VRIPC::EyeMetadata metadata{};
    metadata.width=desc.Width;metadata.height=desc.Height;metadata.stride=desc.Width*4;
    if(!SceneMetadata(metadata))return;
    Mat4 overlayProjection;std::memcpy(overlayProjection,vrProjection,sizeof(overlayProjection));
    if(frameSnapshot.outputFovValid){
        if(desc.Width!=frameSnapshot.outputWidth||desc.Height!=frameSnapshot.outputHeight||
           !NativeOutputMappingKL2Math::PlanOutputProjection(&vrProjection[0][0],desc.Width,desc.Height,
                frameSnapshot.outputRect,&overlayProjection[0][0]))return;
    }
    NativeHudKL2::DrawWorldMarkers(device,backbuffer,frameSnapshot.worldEye,&overlayProjection[0][0]);
    // The native mesh pass already renders magazines for both eyes.
    if(aimLaserEnabled&&frameSnapshot.nativeGpuApplied) {
        const auto rays=nativePair.writing?nativePair.laser:NativeAimKL2::SnapshotRenderRays(
            frameSnapshot.frameId/2,static_cast<std::uint32_t>(frameSnapshot.recenterAck),settings.debugAimCompare);
        for(const auto& ray:rays)if(ray.units>0){
            HandsRenderer::DrawAimRays(device,backbuffer,frameSnapshot.worldEye,&overlayProjection[0][0],
                ray.muzzle,ray.direction,ray.comparison,ray.units,ray.hasContact?&ray.contact:nullptr,ray.muzzlePreviewMetres);
        }
    }
    if(!settings.nativeArms){
        metadata.width=desc.Width;metadata.height=desc.Height;metadata.stride=desc.Width*4;
        metadata.tick=GetTickCount();
        HandsRenderer::Draw(device,backbuffer,metadata,eyeOffsetCache[currentEye.load()]);
    }
    if(frameSnapshot.nativeGpuApplied)HandsRenderer::DrawHeadFade(device,backbuffer,frameSnapshot.roomFade);
}

template<class Publish>
bool PublishCapturedFrame(std::uint32_t width,std::uint32_t height,std::uint64_t frameId,std::uint32_t tick,Publish&& publish) {
    static std::atomic<bool> sizeWarned{false};
    // Native GUI ownership takes priority even over a tracked 3D background.
    // During loading/unavailable GUI state the host can still infer a panel
    // menu from kInputUnknown; scene metadata remains independent of input.
    const auto movie=NativeVideoSnapshot(true);
    worldMarkerMovieActive=movie.active;
    const bool steering=VRBridge::Ready()&&!movie.active&&GetTickCount()-lastSceneTick.load()<500;
    const auto menu=MenuSnapshot();
    const bool loading=LoadingSnapshot().active;
    NativeWeaponKL2::SetRecoilSceneActive(steering&&GameControlsAllowed()&&!menu.open&&!loading);
    VRBridge::SetInputContext(VRBridge::Ready()?((menu.open||loading||!GameControlsAllowed())?VRIPC::kInputMenu:steering?VRIPC::kInputGame:VRIPC::kInputUnknown)
                                                :VRIPC::kInputSuspended);
    if(!VRBridge::Ready())return false;
    if(width>VRIPC::kMaxGPUWidth||height>VRIPC::kMaxGPUHeight) {
        if(!sizeWarned.exchange(true)) {
            char message[160];std::snprintf(message,sizeof(message),
                "Frame %ux%u exceeds the VR transport limit %ux%u; lower the game resolution.",
                width,height,VRIPC::kMaxGPUWidth,VRIPC::kMaxGPUHeight);
            Log(message);
        }
        return false;
    }
    VRIPC::EyeMetadata metadata{};
    metadata.width=width;metadata.height=height;metadata.stride=width*4;
    metadata.tick=tick;
    // A sniper optic is still a gameplay render: retain the HMD hand solver,
    // tracked Fire/nearby state and scene epoch. Only presentation becomes mono.
    const auto opticCapture=scopeRenderHistory.Select(
        forcePanel||!GameControlsAllowed()||loading||movie.active||menu.open,
        frameSnapshot.tracked&&frameSnapshot.nativeGpuApplied&&projectionAppliedThisFrame&&
        sniperAimIntent&&GetTickCount()-sniperIntentTick.load()<=100&&GetTickCount()-lastOpticTick.load()<=100);
    if(opticCapture==NativeScopeKL2Render::Capture::PublishMono){
        metadata.frameId=frameSnapshot.frameId;metadata.poseValid=VRIPC::kScopeFrame;
        if(!metadata.frameId||!publish(3,metadata))return false;
        publishedThisFrame=true;lastSceneTick=GetTickCount();++scopeFrames;++sceneFrames;return true;
    }
    // This image was actually rendered with native optical P. Expired scope
    // intent must hold it rather than relabel it as an HMD stereo frustum.
    if(opticCapture==NativeScopeKL2Render::Capture::Hold){
        if(scopeRenderHistory.ordinary)++scopeMixedCaptureRejected;
        ++incompleteFrames;return false;
    }
    const auto presentation=presentationPolicy.Select(settings.stereoMode,forcePanel.load()||(!NativeScriptPhase::Gameplay()&&!frameSnapshot.cinematic),loading,
        !movie.active&&SceneMetadata(metadata),frameSnapshot.tracked,GetTickCount(),movie.active,NativeMenuKL2::OwnsScreen(menu));
    if(presentation==FramePresentation::Kind::Scene) {
        if(!publish(1u<<currentEye.load(),metadata))return false;
        if(frameSnapshot.cinematic)++cutsceneVRFrames;
        publishedThisFrame.store(true);
        lastSceneTick.store(GetTickCount());
        ++sceneFrames;
        return true;
    }
    // A tracked scene needs both the camera delta and the projection; while
    // steering is expected, hold broken frames instead of flashing a panel.
    if(presentation==FramePresentation::Kind::Hold) {
        ++incompleteFrames;
        return false;
    }
    // Flat panel fallback publishes the same frame to both eyes.
    metadata.frameId=frameId;metadata.poseValid=VRIPC::kUiFrame;
    if(!publish(3,metadata))return false;
    ++panelFrames;
    if(loading)++loadingPanelFrames;
    return true;
}
bool OnFrame(const std::uint8_t* bgra,bool forceOpaque,std::uint32_t width,std::uint32_t height,
             std::uint32_t stride,std::uint64_t frameId,std::uint32_t tick,void*) {
    return PublishCapturedFrame(width,height,frameId,tick,[&](unsigned mask,const VRIPC::EyeMetadata& metadata){
        if(nativePair.writing&&(metadata.poseValid!=VRIPC::kSceneFrame||mask!=(1u<<currentEye.load())))return false;
        for(unsigned eye=0;eye<2;++eye)if(mask&(1u<<eye))
            if(!VRBridge::Publish(eye,metadata,bgra,stride,forceOpaque))return false;
        return true;
    });
}
int OnGPUFrame(IDirect3DDevice9* device,IDirect3DSurface9* back,unsigned width,unsigned height,
               std::uint64_t frameId,std::uint32_t tick,void*) {
    int result=0;
    PublishCapturedFrame(width,height,frameId,tick,[&](unsigned mask,const VRIPC::EyeMetadata& metadata){
        if(nativePair.writing&&(metadata.poseValid!=VRIPC::kSceneFrame||mask!=(1u<<currentEye.load())))return false;
        result=VRBridge::PublishGPU(device,back,mask,metadata,nativePair.writing);return result==1;
    });
    return result;
}
void NativeViewCompleted(const NativeStereoViewsKL2::EyeView& view){
    const NativeStereoOutputsKL2::Key key{view.tick,nativePresentSerial,view.generation};
    if(nativeLocalEpoch!=nativeResetEpoch.load()||!(nativePair.key==key)||view.eye>1||frameSnapshot.eye!=view.eye||
       frameSnapshot.nativeViewGeneration!=view.generation||frameSnapshot.optic||
       frameSnapshot.ownerThread!=GetCurrentThreadId()||!StereoSceneActive())return;
    auto capture=[](IDirect3DDevice9* device,IDirect3DSurface9* back,void* context){
        const auto eye=*static_cast<const unsigned*>(context);
        return eye==0?nativePairOutputs.Capture(device,back,0,nativePair.key,true):
            nativePairOutputs.UsePresentedRight(device,back,nativePair.key);
    };
    unsigned eye=view.eye;
    if(!D3D9Capture::WithPresentedBackbuffer(capture,&eye)){
        if(++nativeOutputFailures>=3){nativeRetryTick=GetTickCount()+5000;nativeOutputFailures=0;}
        return;
    }
    if(eye==1)nativeOutputFailures=0;
    nativePair.eyes[eye]=frameSnapshot;
    std::memcpy(nativePair.projections[eye],vrProjection,sizeof(vrProjection));
    if(eye==1&&nativePairOutputs.Matches(key)){
        TryStereoOverlap(1);
        if(NativeStereoFenceKL2::IsOpen(view.generation)){
            const auto& left=nativePair.eyes[0];
            const auto& right=nativePair.eyes[1];
            NativeStereoFenceKL2::CheckPair(view.generation,
                left.frameId+1==right.frameId&&left.tick==right.tick&&left.sensorTime==right.sensorTime&&
                left.recenterAck==right.recenterAck&&left.nativeViewGeneration==view.generation&&
                right.nativeViewGeneration==view.generation&&NativeCameraKL2::MatchesFrozenVisibility(view.generation));
        }
    }
}

HRESULT CaptureNativePair(IDirect3DDevice9* device,IDirect3DSurface9* presented,D3D9Capture::CaptureSurface capture){
    nativePairOutputs.EndNativeHud();
    struct RetireTargets{~RetireTargets(){nativePairOutputs.Invalidate();}} retireTargets;
    if(nativeLocalEpoch!=nativeResetEpoch.load()||!nativeStereoRequested.load()){
        nativePairOutputs.Reset();return nativePair.key.session?S_FALSE:E_NOTIMPL;
    }
    if(!nativePair.key.session)return E_NOTIMPL;
    if(!VRBridge::Ready()||!GameControlsAllowed()||forcePanel||LoadingSnapshot().active||
       NativeMenuKL2::OwnsScreen(MenuSnapshot())||NativeVideoSnapshot(true).active||scopeRenderHistory.optic)
        return E_NOTIMPL;
    const auto& left=nativePair.eyes[0];
    const auto& right=nativePair.eyes[1];
    if(!NativeStereoViewsKL2::CanPublish(nativePair.key.session)){
        ++stereoMissSession;++nativeStereoMisses;return S_FALSE;
    }
    if(!nativePairOutputs.Matches(nativePair.key)||nativePairOutputs.Get(1)!=presented){
        ++stereoMissSurface;++nativeStereoMisses;return S_FALSE;
    }
    if(!left.nativeGpuApplied||!right.nativeGpuApplied||
       left.frameId+1!=right.frameId||left.eye!=0||right.eye!=1||left.sensorTime!=right.sensorTime||
       left.recenterAck!=right.recenterAck||right.recenterAck!=VRBridge::RecenterAck()){
        ++stereoMissPose;++nativeStereoMisses;return S_FALSE;
    }
    // Draw the mod's overlays against the projection that produced each image.
    if(aimLaserEnabled)nativePair.laser=NativeAimKL2::SnapshotRenderRays(
        right.frameId/2,static_cast<std::uint32_t>(right.recenterAck),settings.debugAimCompare);
    nativePair.writing=true;
    HRESULT status=S_OK;
    for(unsigned eye=0;eye<2;++eye){
        if(!NativeStereoViewsKL2::CanPublish(nativePair.key.session)){++stereoMissSession;status=S_FALSE;break;}
        currentEye=eye;frameSnapshot=nativePair.eyes[eye];
        std::memcpy(vrProjection,nativePair.projections[eye],sizeof(vrProjection));
        publishedThisFrame=false;
        status=capture(device,nativePairOutputs.Get(eye));
        if(status!=S_OK||!publishedThisFrame.load()){++stereoMissCapture[eye];if(SUCCEEDED(status))status=S_FALSE;break;}
    }
    nativePair.writing=false;currentEye=1;frameSnapshot=right;
    std::memcpy(vrProjection,nativePair.projections[1],sizeof(vrProjection));
    if(status==S_OK){
        NativeCameraKL2::PublishedVisibility(nativePair.key.session,nativePresentSerial);
        ++nativeStereoPairs;
    }else ++nativeStereoMisses;
    return status;
}

void UpdateNativeStereoSetting(const wchar_t* settingsPath){
    static bool installAttempted=false; // Both callers run on the settings worker.
    const bool requested=GetPrivateProfileIntW(L"VR",L"NativeStereoViews",0,settingsPath)!=0;
    if(!requested)installAttempted=false;
    if(requested&&!installAttempted&&!nativeStereoInstalled.load()&&NativeCameraKL2::Installed()){
        installAttempted=true;
        if(NativeStereoViewsKL2::Install(NativeViewCompleted,NativeRightReady,VRBridge::RenderIdle)){
            D3D9Capture::SetPairCallback(CaptureNativePair,[]{nativePairOutputs.Reset();});nativeStereoInstalled=true;
            Log("Native stereo camera views installed.");
        }else Log("Native stereo views unavailable for this executable.");
    }
    nativeStereoRequested=requested;
}

void BeforeCaptureReset(IDirect3DDevice9* device) {
    nativePairOutputs.Reset();nativeResetEpoch.fetch_add(1,std::memory_order_release);
    NativeStereoViewsKL2::SetEnabled(false);NativeStereoViewsKL2::OnPresent();
    worldMarkerMovieActive=true;
    VRBridge::InvalidateGPU();NativePostprocessKL2::ForgetDevice(device);
    NativeHudKL2::ForgetDevice();
    // Reset can occur between the two eyes, including chapter transitions.
    // Retire every camera/pair reference before the engine releases resources.
    pairSequence.Restart();currentEye=0;frameSnapshot={};activeSample={};
    eyeConfigValid=false;trackingValid=false;publishedThisFrame=false;
    projectionAppliedThisFrame=false;rawProjectionValid=false;lastSceneTick=0;
    presentationPolicy.Reset();ClearNativeDraw(nullptr);
    NativeCameraKL2::ResetProjectionQueue();
    sniperGesture.Reset();nativeOpticProjection={};scopeRenderHistory.Reset();sniperAimIntent=false;sniperIntentTick=0;lastOpticTick=0;
    nativeVideoFrameSampled=false;nativeVideoFrameState={};
    NativeWeaponKL2::SetRecoilSceneActive(false);
}

std::atomic<DWORD> lastBoundaryTick{0},lastBoundaryThread{0},longBoundaryGap{0};
void LogTransitionWait(DWORD tid,const char* role){
    if(!tid||tid==GetCurrentThreadId())return;
    // Worker only. Query local waits without suspending a game thread,
    // reading stacks or recording object names.
    HWCT session=OpenThreadWaitChainSession(0,nullptr);
    if(!session)return;
    WAITCHAIN_NODE_INFO chain[16]{};DWORD count=16;BOOL cycle=FALSE;
    const bool ok=GetThreadWaitChain(session,0,0,tid,&count,chain,&cycle)!=FALSE;
    const auto error=ok?0UL:GetLastError();
    CloseThreadWaitChainSession(session);
    char line[512]{};
    int offset=std::snprintf(line,sizeof line,"Load wait %s tid=%lu cycle=%d error=%lu",role,tid,int(cycle),error);
    if(ok)for(DWORD i=0;i<count&&i<16&&offset>0&&offset<440;++i){
        const auto& n=chain[i];
        const bool thread=n.ObjectType==WctThreadType&&n.ThreadObject.ProcessId==GetCurrentProcessId();
        offset+=std::snprintf(line+offset,sizeof(line)-offset," [%u/%u tid=%lu ms=%lu]",
            unsigned(n.ObjectType),unsigned(n.ObjectStatus),thread?n.ThreadObject.ThreadId:0UL,thread?n.ThreadObject.WaitTime:0UL);
    }
    Log(line);
}
void OnFrameBoundary(void*) {
    NativeWeaponKL2::PublishWorldCounters();
    const DWORD tick=GetTickCount();
    const auto prior=lastBoundaryTick.exchange(tick,std::memory_order_relaxed);
    lastBoundaryThread.store(GetCurrentThreadId(),std::memory_order_relaxed);
    if(prior&&tick-prior>=1800)longBoundaryGap.store(tick-prior,std::memory_order_relaxed);
    static thread_local MissionTransitionKL2::RenderState transition;
    const bool loading=LoadingSnapshot().active;
    const bool newMission=transition.Enter(missionLoadEpoch.load());
    if(newMission){
        // A mission can replace the entire scene without D3D9 Reset.
        // Retire the previous targets after Present on their owning thread.
        NativeStereoViewsKL2::SetEnabled(false);
        nativePairOutputs.Reset();
        nativeResetEpoch.fetch_add(1,std::memory_order_release);
        nativePair={};nativeRetryTick=0;nativeOutputFailures=0;
        NativeCameraKL2::ResetProjectionQueue();
        ClearNativeDraw(nullptr);
        scopeRenderHistory.Reset();nativeOpticProjection={};
        lastSceneTick=0;publishedThisFrame=false;
    }
    const bool attemptedPair=nativePair.key.session!=0;
    VRBridge::PaceShared9(attemptedPair&&VRBridge::Ready()&&!forcePanel,loading||newMission);
    if(nativeStereoInstalled.load(std::memory_order_acquire)){
        if(nativeRetryTick&&static_cast<LONG>(GetTickCount()-nativeRetryTick)>=0)nativeRetryTick=0;
        NativeCinematicKL2Math::Owner authored;
        // The authored path renders on successive Presents. Stop scheduling
        // same-update gameplay eyes before the first cinematic eye publishes.
        const bool allowPair=nativeStereoRequested.load()&&VRBridge::Ready()&&GameControlsAllowed()&&!forcePanel&&!frameSnapshot.optic&&!frameSnapshot.cinematic&&
            !nativeRetryTick&&!scopeRenderHistory.optic&&!NativeMenuKL2::OwnsScreen(MenuSnapshot())&&
            !newMission&&!loading&&!NativeVideoSnapshot().active&&GetTickCount()-lastSceneTick.load()<500&&!AuthoredCutscene(authored);
        NativeStereoViewsKL2::SetEnabled(allowPair);
        NativeStereoViewsKL2::OnPresent();
        nativePair={};++nativePresentSerial;
    }
    scopeRenderHistory.Reset();
    nativeVideoFrameSampled=false;
    NativeCameraKL2::FrameBoundary();
    // Advance to the other eye only when the finished frame was a complete,
    // published stereo view; otherwise retry the same eye.
    const bool menuOwned=NativeMenuKL2::OwnsScreen(MenuSnapshot());
    const bool complete=publishedThisFrame.exchange(false)&&frameSnapshot.tracked&&
                        projectionAppliedThisFrame;
    frameSnapshot=EyeSnapshot{};
    projectionAppliedThisFrame=false;
    rawProjectionValid=false;
    lastProjectionPerspective=false;
    currentProjectionFar=0.f;
    if(!VRBridge::Ready()) {
        pairSequence.Restart();
        currentEye.store(0);
        referenceValid=false;
        activeSample={};eyeConfigValid=false;trackingValid=false;
        return;
    } else if(newMission||loading||menuOwned||attemptedPair) {
        // A pause/options screen is published once to both eyes. Retire any
        // old partial scene pair rather than reusing it after closing GUI.
        pairSequence.Restart();currentEye.store(0);
    } else if(complete) {
        pairSequence.CompleteEye();
        currentEye.store(pairSequence.Eye());
    } else if(currentEye.load()==1&&
              (!activeSample.valid||GetTickCount()-activeSample.tick>250||
               VRBridge::RecenterAck()!=activeRecenterAck)) {
        // An expired partial pair must never match an old published left eye.
        pairSequence.Restart();currentEye.store(0);
    }
    // The render thread owns the sample and immutable eye configuration.
    // Freeze both across a pair; worker writes here used to race matrix hooks.
    if(currentEye.load()==0) {
        activeSample=VRBridge::HeadPose();
        activeRecenterAck=activeSample.recenterAck;
        eyeConfigValid=true;
        for(int eye=0;eye<2;++eye)
            eyeConfigValid=VRBridge::EyeConfig(eye,eyeOffsetCache[eye],eyeFovCache[eye])&&eyeConfigValid;
    }
    trackingValid=activeSample.valid&&eyeConfigValid;
    if(activeSample.valid) {
        const float yaw=lastMovementYaw.load();
        if(std::isfinite(yaw)) {
            float goalYaw=0;const bool goalValid=NativeHudKL2::PointOfInterestYaw(goalYaw);
            VRBridge::SetMovementYaw(yaw,goalValid,goalYaw);
            ++movementYawPublished;
        }
    }
}

const char* PhaseName(bool installed,bool ready,bool running) {
    if(!installed)return startupFailed.load()?"capture_failed":"capture_starting";
    if(ready)return "submitting";
    if(running)return "host_starting";
    return "waiting_for_f9";
}

void WriteResourceErrorRecord(FILE* f,const D3D9Capture::ResourceErrorRecord& record,
                              const D3D9Capture::ResourceErrorSnapshot& snapshot) {
    char json[D3D9ResourceErrorLog::Recorder::LineCapacity];
    const auto bytes=D3D9ResourceErrorLog::FormatRecordJSON(json,sizeof(json),record,snapshot);
    if(bytes)std::fwrite(json,1,bytes,f);else std::fputs("null",f);
}
bool ReadRendererFailureMemory(std::uintptr_t at,void* output,std::size_t bytes){
    SIZE_T copied=0;
    return bytes&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(at),output,bytes,&copied)&&copied==bytes;
}
void ObserveRendererFailure(const D3D9Capture::ResourceErrorSnapshot& resourceErrors){
    D3D9ResourceErrorLog::PreserveErrors saved;
    if(!rendererFailureProfile)return;
    rendererFailureState=NativeRendererFailureKL2::ReadState(ReadRendererFailureMemory,rendererFailureImage);
    const auto episode=rendererFailureMonitor.Observe(rendererFailureState,GetTickCount64());
    if(!episode.started)return;
    const auto space=GameProcessLog::SampleAddressSpace(GetCurrentProcess());
    const auto& latest=resourceErrors.latest;
    const DWORD age=latest.serial?DWORD(GetTickCount()-latest.tick):0;
    char message[1536];
    std::snprintf(message,sizeof(message),
        "Native renderer resource-failure recovery detected: episode=%llu renderer=0x%lX state=%u previous=%u observedTick=%llu; "
        "workerVAknown=%u freeBytes=%llu largestFreeBytes=%llu; directD3D9nativeFailures=%llu foreignFailures=%llu; "
        "latestDirectKnown=%u serial=%llu nativeSerial=%llu operation=%s HRESULT=0x%08lX caller=0x%lX ageMs=%lu. "
        "Latest direct API is a candidate, not proof of the recovery cause; FX/D3DX may fail before CreateResource.",
        static_cast<unsigned long long>(episode.serial),static_cast<unsigned long>(episode.renderer),episode.state,episode.previous,
        static_cast<unsigned long long>(episode.tick),unsigned(space.valid),static_cast<unsigned long long>(space.free),
        static_cast<unsigned long long>(space.largestFree),static_cast<unsigned long long>(resourceErrors.nativeFailures),
        static_cast<unsigned long long>(resourceErrors.foreignFailures),unsigned(latest.serial!=0),static_cast<unsigned long long>(latest.serial),
        static_cast<unsigned long long>(latest.nativeSerial),latest.serial?D3D9Capture::ResourceErrorKindName(latest.kind):"none",
        static_cast<unsigned long>(static_cast<std::uint32_t>(latest.result)),static_cast<unsigned long>(latest.caller),static_cast<unsigned long>(age));
    diagnosticSession.Error(message);
}
void WriteStatus(bool installed) {
    if(!releasePolicy.status&&!releasePolicy.logging)return;
    const auto resourceErrors=D3D9Capture::SnapshotResourceErrors();
    // Persist the first failures before opening/allocating the large status
    // snapshot. Resource creation can fail while the normal logger still runs.
    if(releasePolicy.logging)resourceErrorLog.Poll(resourceErrors);
    if(releasePolicy.logging)ObserveRendererFailure(resourceErrors);
    if(resourceErrorLog.Failed()&&!resourceErrorLogFailureReported){
        char message[128];std::snprintf(message,sizeof(message),"D3D9 resource error log failed (Win32 %lu).",static_cast<unsigned long>(resourceErrorLog.LastError()));
        diagnosticSession.Error(message);resourceErrorLogFailureReported=true;
    }
    if(!releasePolicy.status)return;
    const auto path=std::wstring(folder)+L"KaneLynch2VR-status.json";
    const auto liveTemporary=std::wstring(folder)+L"KaneLynch2VR-status-"+std::to_wstring(gamePid.load())+L".tmp";
    const auto archived=diagnosticSession.Path(L"KaneLynch2VR-status.json");
    const auto temporary=diagnosticSession.Ready()?diagnosticSession.Path(L"KaneLynch2VR-status.tmp"):liveTemporary;
    FILE* f=_wfopen(temporary.c_str(),L"w");if(!f){diagnosticSession.Error("Cannot open game status output");return;}
    std::fputs("{",f);
    const auto vr=VRBridge::Snapshot();
    const auto capture=D3D9Capture::Snapshot(true);
    const auto recovery=rendererFailureMonitor.Last();
    std::fprintf(f,"\"nativeRendererFailureProfile\":%s,\"nativeRendererFailureStateValid\":%s,\"nativeRendererAddress\":%lu,"
        "\"nativeRendererResourceState\":",
        rendererFailureProfile?"true":"false",rendererFailureState.valid?"true":"false",static_cast<unsigned long>(rendererFailureState.renderer));
    if(rendererFailureState.valid)std::fprintf(f,"%u",rendererFailureState.state);else std::fputs("null",f);
    std::fputs(",\"nativeRendererPreviousResourceState\":",f);
    if(rendererFailureState.valid)std::fprintf(f,"%u",rendererFailureState.previous);else std::fputs("null",f);
    std::fprintf(f,",\"nativeRendererFailureEpisodes\":%llu,\"nativeRendererLastFailureTick\":%llu,\"nativeRendererLastFailureAddress\":%lu,",
        static_cast<unsigned long long>(rendererFailureMonitor.Count()),
        static_cast<unsigned long long>(recovery.tick),static_cast<unsigned long>(recovery.renderer));
    std::fprintf(f,"\"resourceErrorDiagnosticsEnabled\":%s,\"resourceErrorDiagnosticsInstalled\":%s,\"resourceErrorWaitingDevice\":%s,"
        "\"resourceErrorTargetMismatch\":%s,\"resourceErrorRollbackFailed\":%s,\"resourceErrorNativeRangeConfigured\":%s,"
        "\"resourceErrorInstallStatus\":%ld,\"resourceErrorRetainedHookCount\":%u,\"resourceErrorTotalFailures\":%llu,"
        "\"resourceErrorNativeFailures\":%llu,\"resourceErrorForeignFailures\":%llu,\"resourceErrorNativeOverflow\":%llu,\"resourceErrorDropped\":%llu,"
        "\"resourceErrorLogReady\":%s,\"resourceErrorLogFailed\":%s,\"resourceErrorLogWin32Error\":%lu,\"resourceErrorLogEvents\":%u,",
        resourceErrors.enabled?"true":"false",resourceErrors.installed?"true":"false",resourceErrors.waitingDevice?"true":"false",
        resourceErrors.targetMismatch?"true":"false",resourceErrors.rollbackFailed?"true":"false",resourceErrors.nativeRangeConfigured?"true":"false",
        static_cast<long>(resourceErrors.installStatus),resourceErrors.retainedHookCount,static_cast<unsigned long long>(resourceErrors.totalFailures),
        static_cast<unsigned long long>(resourceErrors.nativeFailures),static_cast<unsigned long long>(resourceErrors.foreignFailures),
        static_cast<unsigned long long>(resourceErrors.nativeOverflow),static_cast<unsigned long long>(resourceErrors.dropped),
        resourceErrorLog.Ready()?"true":"false",resourceErrorLog.Failed()?"true":"false",static_cast<unsigned long>(resourceErrorLog.LastError()),resourceErrorLog.WrittenEvents());
    std::fputs("\"resourceErrorFirstNative\":",f);
    const auto firstNative=std::find_if(resourceErrors.records.begin(),resourceErrors.records.end(),[](const auto& r){return r.nativeSerial==1;});
    WriteResourceErrorRecord(f,firstNative!=resourceErrors.records.end()?*firstNative:D3D9Capture::ResourceErrorRecord{},resourceErrors);
    std::fputs(",\"resourceErrorLatestNative\":",f);WriteResourceErrorRecord(f,resourceErrors.latestNative,resourceErrors);
    std::fputs(",\"resourceErrorLatest\":",f);WriteResourceErrorRecord(f,resourceErrors.latest,resourceErrors);std::fputs(",",f);
    std::fprintf(f,"\"performanceLogActive\":%s,\"performanceLogFailed\":%s,\"performanceLogPath\":%s,",
        performanceRecorder.Active()?"true":"false",performanceRecorder.Failed()?"true":"false",
        PerformanceLog::Quote(PerformanceLog::Utf8(performanceRecorder.Path())).c_str());
    PROCESS_MEMORY_COUNTERS_EX memory{};memory.cb=sizeof(memory);DWORD handles=0;
    const bool memoryKnown=K32GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory),sizeof(memory))!=FALSE;
    GetProcessHandleCount(GetCurrentProcess(),&handles);
    const auto& timing=capture.pacing;
    std::fprintf(f,"\"presentPacingSamples\":%u,\"presentIntervalMedianMs\":%.3f,\"presentIntervalP95Ms\":%.3f,\"presentIntervalP99Ms\":%.3f,"
        "\"captureMedianMs\":%.3f,\"captureP95Ms\":%.3f,\"nativePresentMedianMs\":%.3f,\"nativePresentP95Ms\":%.3f,",
        timing.count,timing.interval.medianUs/1000.,timing.interval.p95Us/1000.,timing.interval.p99Us/1000.,
        timing.capture.medianUs/1000.,timing.capture.p95Us/1000.,timing.nativeWait.medianUs/1000.,timing.nativeWait.p95Us/1000.);
    std::fprintf(f,"\"presentIntervalMaxMs\":%.3f,\"captureMaxMs\":%.3f,\"nativePresentMaxMs\":%.3f,"
        "\"pacingObservations\":%llu,\"presentStalls50ms\":%llu,\"presentStalls100ms\":%llu,\"presentStalls250ms\":%llu,"
        "\"captureStalls50ms\":%llu,\"nativePresentStalls50ms\":%llu,",
        timing.interval.maxUs/1000.,timing.capture.maxUs/1000.,timing.nativeWait.maxUs/1000.,
        static_cast<unsigned long long>(timing.observations),static_cast<unsigned long long>(timing.stalls50),
        static_cast<unsigned long long>(timing.stalls100),static_cast<unsigned long long>(timing.stalls250),
        static_cast<unsigned long long>(timing.captureStalls50),static_cast<unsigned long long>(timing.nativeWaitStalls50));
    const auto writeStall=[&](const char* name,const FramePacing::Stall& s){
        std::fprintf(f,"\"%s\":{\"observation\":%llu,\"intervalMs\":%.3f,\"cpuKnown\":%s,\"cpuMs\":%.3f,\"previousCaptureMs\":%.3f,\"previousNativePresentMs\":%.3f},",
            name,static_cast<unsigned long long>(s.observation),s.intervalUs/1000.,s.cpuKnown?"true":"false",s.cpuUs/1000.,s.captureUs/1000.,s.nativeWaitUs/1000.);
    };
    writeStall("lastPresentStall",timing.lastStall);writeStall("worstPresentStall",timing.worstStall);
    std::fprintf(f,"\"renderThreadCpuIntervals\":%u,\"renderThreadCpuPercent\":%.2f,\"renderThreadCpuMeanMs\":%.3f,",
        timing.cpuIntervals,timing.threadCpuPercent,timing.threadCpuMeanUs/1000.);
    std::fprintf(f,"\"renderThreadCpuTotalUs\":%llu,\"renderThreadCpuTotalIntervals\":%llu,",
        static_cast<unsigned long long>(timing.cpuTotalUs),static_cast<unsigned long long>(timing.cpuTotalIntervals));
    NativeResolutionProbeKL2::WriteJSON(f);
    std::fprintf(f,"\"nativeStereoViewsInstalled\":%s,\"nativeStereoPairs\":%llu,\"nativeStereoMisses\":%llu,"
        "\"projectedHudDraws\":%llu,\"projectedHudFailures\":%llu,",
        nativeStereoInstalled.load()?"true":"false",static_cast<unsigned long long>(nativeStereoPairs.load()),
        static_cast<unsigned long long>(nativeStereoMisses.load()),
        static_cast<unsigned long long>(NativeStereoOutputsKL2::projectedHudDraws.load()),
        static_cast<unsigned long long>(NativeStereoOutputsKL2::projectedHudFailures.load()));
    const auto stereoFence=NativeStereoViewsKL2::FenceSnapshot();
    std::fprintf(f,"\"nativeStereoWaits\":%llu,\"nativeStereoTimeouts\":%llu,\"nativeStereoWaitMedianMs\":%.3f,\"nativeStereoWaitWorstMs\":%.3f,",
        static_cast<unsigned long long>(stereoFence.waits),static_cast<unsigned long long>(stereoFence.timeouts),
        stereoFence.medianMs,stereoFence.worstMs);
    NativeMarketProbeKL2::WriteJSON(f);
    DWORD activePid=0;GetWindowThreadProcessId(GetForegroundWindow(),&activePid);
    std::fprintf(f,"\"presentationKnown\":%s,\"presentationInterval\":%u,\"presentationBackbuffers\":%u,\"presentationWindowed\":%s,",
        capture.presentationKnown?"true":"false",capture.presentationInterval,capture.backbufferCount,capture.windowed?"true":"false");
    std::fprintf(f,"\"forcePanel\":%s,\"forceImmediate\":%s,\"createDeviceHook\":%s,\"immediateApplied\":%llu,\"immediateFallbacks\":%llu,",
        forcePanel?"true":"false",capture.forceImmediate?"true":"false",capture.createDeviceHook?"true":"false",
        static_cast<unsigned long long>(capture.immediateApplied),static_cast<unsigned long long>(capture.immediateFallbacks));
    std::fprintf(f,"\"captureResets\":%llu,",static_cast<unsigned long long>(capture.resets));
    std::fprintf(f,"\"captureResetCalls\":%llu,\"captureResetFailures\":%llu,\"captureLastResetResult\":%ld,\"captureResetWidth\":%u,\"captureResetHeight\":%u,\"captureResetPending\":%s,",
        static_cast<unsigned long long>(capture.resetCalls),static_cast<unsigned long long>(capture.resetFailures),static_cast<long>(capture.lastResetResult),
        capture.resetWidth,capture.resetHeight,capture.resetPending?"true":"false");
    std::fprintf(f,"\"gpuRetiredGenerations\":%u,\"gpuPhysicalTextures\":%u,\"gpuSharedTextureBytes\":%llu,",vr.gpuRetiredGenerations,
        vr.gpuPhysicalTextures,static_cast<unsigned long long>(vr.gpuSharedTextureBytes));
    std::fprintf(f,"\"processMemoryKnown\":%s,\"processPrivateBytes\":%llu,\"processWorkingSetBytes\":%llu,\"processHandleCount\":%lu,",
        memoryKnown?"true":"false",static_cast<unsigned long long>(memory.PrivateUsage),static_cast<unsigned long long>(memory.WorkingSetSize),handles);
    const auto heapReserve=NativeHeapReserve::Snapshot();
    std::fprintf(f,"\"nativeHeapReserveInstalled\":%s,\"nativeHeapReserveBytes\":%llu,\"nativeHeapFailures\":%u,\"nativeHeapRetries\":%u,\"nativeHeapRecovered\":%u,\"nativeHeapLastRequestBytes\":%llu,\"nativeHeapReserveArms\":%u,\"nativeHeapReserveArmFailures\":%u,\"nativeHeapReserveReleaseFailures\":%u,\"gameAddressSpaceKnown\":%s,\"gameFreeAddressBytes\":%llu,\"gameLargestFreeAddressBytes\":%llu,",
        heapReserve.installed?"true":"false",static_cast<unsigned long long>(heapReserve.reserveBytes),heapReserve.failures,heapReserve.retries,heapReserve.recovered,
        static_cast<unsigned long long>(heapReserve.lastRequestBytes),heapReserve.arms,heapReserve.armFailures,heapReserve.releaseFailures,
        heapReserve.addressSpaceKnown?"true":"false",static_cast<unsigned long long>(heapReserve.freeBytes),static_cast<unsigned long long>(heapReserve.largestFreeBytes));
    std::fprintf(f,"\"nativeHeapMode\":\"reusable_pool\",\"nativeHeapPoolCommittedBytes\":%llu,\"nativeHeapPoolPeakBytes\":%llu,\"nativeHeapPoolLargestFreeBytes\":%llu,\"nativeHeapPoolBlocks\":%u,\"nativeHeapPoolFrees\":%u,\"nativeHeapPoolRejected\":%u,",
        static_cast<unsigned long long>(heapReserve.poolCommittedBytes),static_cast<unsigned long long>(heapReserve.poolPeakBytes),
        static_cast<unsigned long long>(heapReserve.poolLargestFreeBytes),heapReserve.poolBlocks,heapReserve.poolFrees,heapReserve.poolRejected);
    std::fprintf(f,"\"nativeHeapPoolAllocations\":%llu,\"nativeHeapPoolAllocatedBytes\":%llu,\"nativeHeapPoolFreedBytes\":%llu,\"nativeHeapPoolEmptyCycles\":%llu,\"nativeHeapPoolOldestAgeMs\":%llu,\"nativeHeapLifetimeLogDropped\":%u,",
        static_cast<unsigned long long>(heapReserve.poolAllocations),static_cast<unsigned long long>(heapReserve.poolAllocatedBytes),
        static_cast<unsigned long long>(heapReserve.poolFreedBytes),static_cast<unsigned long long>(heapReserve.poolEmptyCycles),
        static_cast<unsigned long long>(heapReserve.poolOldestAgeMs),heapReserve.lifetimeLogDropped);
    std::fprintf(f,"\"nativeAudioAllocationFailures\":%u,\"nativeAudioRecovered\":%u,\"nativeAudioNullLocks\":%u,\"nativeAudioLastRequestBytes\":%llu,\"nativeAudioLastCallerRva\":%llu,",
        heapReserve.audioFailures,heapReserve.audioRecovered,heapReserve.audioNullLocks,static_cast<unsigned long long>(heapReserve.audioLastRequestBytes),
        static_cast<unsigned long long>(heapReserve.audioLastCallerRva));
    std::fprintf(f,"\"controlKeys\":{\"walk\":%s,\"crouch\":%s,\"cover\":%s,\"sprint\":%s},",
        (GetAsyncKeyState(VK_CAPITAL)&0x8000)?"true":"false",(GetAsyncKeyState(VK_CONTROL)&0x8000)?"true":"false",
        (GetAsyncKeyState('C')&0x8000)?"true":"false",(GetAsyncKeyState(VK_SHIFT)&0x8000)?"true":"false");
    std::fprintf(f,"\"cpuPixelMappingBytes\":%llu,",static_cast<unsigned long long>(vr.cpuPixelMappingBytes));
    std::fprintf(f,"\"gpuRequested\":%s,\"gpuActive\":%s,\"gpuReason\":\"%s\",\"gpuCopies\":%llu,\"gpuBusy\":%llu,\"gpuFailures\":%llu,",
        vr.gpuRequested?"true":"false",vr.gpuActive?"true":"false",vr.gpuReason,
        static_cast<unsigned long long>(vr.gpuCopies),static_cast<unsigned long long>(vr.gpuBusy),static_cast<unsigned long long>(vr.gpuFailures));
    std::fprintf(f,"\"shared9PollUs\":%u,\"shared9PairLimit\":%u,\"shared9Paced\":%llu,\"shared9WaitUs\":%llu,",
        vr.shared9PollUs,vr.shared9PairLimit,static_cast<unsigned long long>(vr.shared9Paced),static_cast<unsigned long long>(vr.shared9WaitUs));
    std::fprintf(f,"\"experimentalCutsceneVR\":%s,\"cutsceneObserverInstalled\":%s,\"cutsceneObserverUpdates\":%llu,\"cutsceneCameraSource\":%u,\"cutsceneStereoFrames\":%llu,",
        cutsceneVREnabled?"true":"false",NativeCinematicKL2::installed?"true":"false",static_cast<unsigned long long>(NativeCinematicKL2::updates.load()),unsigned(NativeCinematicKL2::source.load()),static_cast<unsigned long long>(cutsceneVRFrames.load()));
    std::fprintf(f,"\"nativeTutorialInstalled\":%s,\"nativeTutorialCandidates\":%llu,\"nativeTutorialAdapted\":%llu,\"nativeTutorialRejected\":%llu,\"nativeTutorialCached\":%u,",
        NativeTutorialKL2::installed?"true":"false",static_cast<unsigned long long>(NativeTutorialKL2::candidates.load()),static_cast<unsigned long long>(NativeTutorialKL2::adapted.load()),
        static_cast<unsigned long long>(NativeTutorialKL2::rejected.load()),NativeTutorialKL2::cached.load());
    std::fprintf(f,"\"nativeTutorialLookupCalls\":%llu,\"nativeTutorialEnabledCalls\":%llu,\"nativeTutorialPrefixes\":%llu,\"nativeTutorialOwnerRejected\":%llu,",
        static_cast<unsigned long long>(NativeTutorialKL2::calls.load()),static_cast<unsigned long long>(NativeTutorialKL2::enabledCalls.load()),static_cast<unsigned long long>(NativeTutorialKL2::prefixes.load()),static_cast<unsigned long long>(NativeTutorialKL2::ownerRejected.load()));
    NativeCinematicKL2Math::Owner cinematicOwner,cinematicAfter;std::uint32_t cinematicFlags=0;float cinematicFar=0;
    const bool cinematicFresh=NativeCinematicKL2::Snapshot(cinematicOwner);
    const bool cinematicProperties=cinematicFresh&&NativeCinematicKL2::Read(cinematicOwner.camera+0x64,&cinematicFlags,4)&&
        NativeCinematicKL2::Read(cinematicOwner.camera+0x80,&cinematicFar,4)&&std::isfinite(cinematicFar)&&
        NativeCinematicKL2::Snapshot(cinematicAfter)&&cinematicAfter.camera==cinematicOwner.camera&&cinematicAfter.script==cinematicOwner.script;
    std::fprintf(f,"\"cutsceneCameraFresh\":%s,\"cutsceneVRPresenting\":%s,\"cutsceneCameraPropertiesKnown\":%s,\"cutsceneCameraFlags\":%u,\"cutsceneCameraFarUnits\":%.3f,",
        cinematicFresh?"true":"false",CutsceneActive()?"true":"false",cinematicProperties?"true":"false",cinematicProperties?cinematicFlags:0,cinematicProperties?cinematicFar:0.f);
    std::fprintf(f,"\"nativeScriptPhaseInstalled\":%s,\"nativeScriptPhaseAllowed\":%s,\"nativeScriptPhaseErrors\":%u,\"nativeScriptPhaseSuspends\":%u,\"nativeScriptPhaseResumes\":%u,",
        NativeScriptPhase::installed?"true":"false",NativeScriptPhase::Gameplay()?"true":"false",NativeScriptPhase::errors.load(),NativeScriptPhase::suspends.load(),NativeScriptPhase::resumes.load());
    std::fprintf(f,"\"nativeScriptPhaseKnown\":%s,\"nativeScriptPhaseFault\":%d,\"nativeScriptPhaseInFlight\":%u,\"nativeScriptList\":%u,\"nativeScriptListActive\":%s,\"nativeScriptCamera\":%u,\"nativeScriptCameraActive\":%s,\"nativeScriptMessage\":%lu,\"nativeScriptCameraMessage\":%lu,\"nativeScriptCameraTick\":%lu,",
        KL2NativePhaseKnown()?"true":"false",int(KL2NativePhaseFault()),NativeScriptPhase::inFlight.load(),unsigned(NativeScriptPhase::list.load()),
        NativeScriptPhase::ActiveList(NativeScriptPhase::list)?"true":"false",unsigned(NativeScriptPhase::camera.load()),
        NativeScriptPhase::ActiveCamera(NativeScriptPhase::camera)?"true":"false",NativeScriptPhase::messageId.load(),NativeScriptPhase::cameraMessageId.load(),NativeScriptPhase::cameraDispatchTick.load());
    std::fprintf(f,"\"nativeScriptListRoutFlags\":%lu,\"nativeScriptCameraRoutFlags\":%lu,",
        NativeScriptPhase::RoutFlags(NativeScriptPhase::list),NativeScriptPhase::RoutFlags(NativeScriptPhase::camera));
    const auto integrity=NativeSteamIntegrityCompat::Snapshot();
    std::fprintf(f,"\"steamIntegrityRequired\":%s,\"steamIntegrityInstalled\":%s,\"steamIntegrityCalls\":%u,\"steamIntegrityPassthrough\":%u,\"steamIntegrityNormalizedCalls\":%u,\"steamIntegrityNormalizedBytes\":%u,\"steamIntegrityNormalizedChunks\":%u,\"steamIntegrityRejected\":%u,\"steamIntegrityMaxDepth\":%u,\"steamIntegrityInstallFailure\":%u,",
        steamIntegrityRequired?"true":"false",integrity.installed?"true":"false",integrity.calls,integrity.passthrough,
        integrity.normalizedCalls,integrity.normalizedBytes,integrity.normalizedChunks,integrity.rejected,integrity.maxDepth,integrity.installFailure);
    std::fprintf(f,"\"weaponHandsMode\":\"stable_0_5_29\",\"version\":\"0.7.3-kane-lynch2-vr\",\"phase\":\"%s\",\"pid\":%lu,\"updatedTick\":%lu,\"gameFocused\":%s,"
      "\"hookInstalled\":%s,\"captureEnabled\":%s,\"vrRequested\":%s,\"hostRunning\":%s,\"vrReady\":%s,\"vrError\":%ld,"
      "\"framesSubmitted\":%ld,\"hmdVisible\":%ld,\"hmdPresent\":%ld,"
      "\"stereoMode\":%s,\"currentEye\":%u,\"trackingValid\":%s,"
      "\"sceneFrames\":%llu,\"panelFrames\":%llu,\"incompleteFrames\":%llu,"
      "\"viewModified\":%llu,\"worldModified\":%llu,\"projectionModified\":%llu,\"vsMatrixPatched\":%llu,"
      "\"movementYawPublished\":%llu,\"lastMovementYawDeg\":%.2f,"
      "\"totalViews\":%u,\"identityViews\":%u,\"totalWorlds\":%u,\"rotatedWorlds\":%u,"
      "\"totalProjections\":%u,\"identityProjections\":%u,\"totalConstants\":%u,"
      "\"presents\":%llu,\"swapPresents\":%llu,\"devicePresents\":%llu,\"captured\":%llu,\"callbackDrops\":%llu,\"captureFailures\":%llu,"
      "\"sourceWidth\":%u,\"sourceHeight\":%u,\"sourceFormat\":%d,"
      "\"lastCaptureResult\":%d,\"lastPresentResult\":%d,\"installResult\":%d,"
      "\"cameraForwardMm\":%u,\"renderFovPercent\":%u,\"panelWidthMm\":%u,\"panelDistanceMm\":%u,\"autoStart\":%u,\"captureWithoutHost\":%u,",
      PhaseName(installed,vr.ready,vr.running),GetCurrentProcessId(),GetTickCount(),
      activePid==GetCurrentProcessId()?"true":"false",
      installed?"true":"false",capture.enabled?"true":"false",
      vr.requested?"true":"false",vr.running?"true":"false",vr.ready?"true":"false",vr.error,
      vr.submitted,vr.visible,vr.hmdPresent,
      settings.stereoMode?"true":"false",currentEye.load(),trackingValid.load()?"true":"false",
      static_cast<unsigned long long>(sceneFrames.load()),
      static_cast<unsigned long long>(panelFrames.load()),
      static_cast<unsigned long long>(incompleteFrames.load()),
      static_cast<unsigned long long>(viewModified.load()),
      static_cast<unsigned long long>(worldModified.load()),
      static_cast<unsigned long long>(projectionModified.load()),
      static_cast<unsigned long long>(vsMatrixPatched.load()),
      static_cast<unsigned long long>(movementYawPublished.load()),
      lastMovementYaw.load()*57.2957795f,
      totalViews.load(),identityViews.load(),totalWorlds.load(),rotatedWorlds.load(),
      totalProjections.load(),identityProjections.load(),static_cast<unsigned>(RenderCountersKL2::Total(RenderCountersKL2::Constants)),
      static_cast<unsigned long long>(capture.presents),
      static_cast<unsigned long long>(capture.swapPresents),
      static_cast<unsigned long long>(capture.devicePresents),
      static_cast<unsigned long long>(capture.captured),
      static_cast<unsigned long long>(capture.callbackDrops),
      static_cast<unsigned long long>(capture.failures),
      capture.width,capture.height,capture.formatCode,
      capture.lastCaptureResult,capture.lastPresentResult,capture.installResult,
      settings.cameraForwardMm,settings.renderFovPercent,settings.panelWidthMm,settings.panelDistanceMm,
      settings.autoStart,settings.captureWithoutHost);
    const auto native=NativeCameraKL2::Snapshot();
    std::fprintf(f,"\"nativeCameraSource\":%u,\"nativeCameraFarUnits\":%.3f,\"nativeDirectedPairFollows\":%llu,\"nativeDirectedVisibilityFollows\":%llu,",
        unsigned(native.lastSource),native.lastFarUnits,static_cast<unsigned long long>(native.directedPairFollows),static_cast<unsigned long long>(native.directedVisibilityFollows));
    std::fprintf(f,"\"shadowScopeInstalled\":%s,\"qualifyingCasterScopes\":%llu,\"ownEyeCasterRejected\":%llu,\"shadowScopeRejects\":%llu,",
        native.shadowScopeInstalled?"true":"false",static_cast<unsigned long long>(native.qualifyingCasterScopes),
        static_cast<unsigned long long>(native.ownEyeCasterRejected),static_cast<unsigned long long>(native.shadowScopeRejects));
    const auto writeVisibility=[&](const char* name,const NativeCameraKL2::VisibilityProbe& sample) {
        auto probe=sample;
        // Keep JSON readable even when the purpose of this sample is an
        // invalid native plane/pose. Validity flags retain that distinction.
        if(!probe.nativePoseValid)probe.nativePose={};
        if(!NativeCameraMath::ValidatePose(probe.eyePose))probe.eyePose={};
        for(auto& plane:probe.nativePlanes)for(float& value:plane)if(!std::isfinite(value))value=0;
        for(float& value:probe.cullingFov)if(!std::isfinite(value))value=0;
        if(!std::isfinite(probe.originDistanceUnits))probe.originDistanceUnits=0;
        if(!std::isfinite(probe.forwardAngleDegrees))probe.forwardAngleDegrees=0;
        if(!std::isfinite(probe.unitsPerMetre))probe.unitsPerMetre=0;
        std::fprintf(f,"\"%s\":{\"samples\":%llu,\"extraPlaneSamples\":%llu,\"changedOriginSamples\":%llu,"
            "\"olderThan50Ms\":%llu,\"expiredSamples\":%llu,\"sourceMismatchSamples\":%llu,\"unconfirmedSamples\":%llu,"
            "\"planeLayoutMismatchSamples\":%llu,\"nonfinitePlaneSamples\":%llu,"
            "\"tick\":%u,\"cameraAgeMs\":%u,\"resource\":%u,\"sourceFlags\":%u,\"planeCount\":%u,\"maxPlaneCount\":%u,"
            "\"eye\":%u,\"pairId\":%llu,\"source\":%u,\"eyeSource\":%u,"
            "\"confirmedEye\":%s,\"sourceMatches\":%s,\"applied\":%s,\"nativePoseValid\":%s,"
            "\"finitePlanes\":%s,\"canonicalPlaneOrder\":%s,\"originDistanceUnits\":%.4f,\"forwardAngleDegrees\":%.4f,"
            "\"unitsPerMetre\":%.4f,\"nativePosition\":[%.4f,%.4f,%.4f],\"eyePosition\":[%.4f,%.4f,%.4f],\"planes\":[",
            name,static_cast<unsigned long long>(probe.samples),static_cast<unsigned long long>(probe.extraPlaneSamples),
            static_cast<unsigned long long>(probe.changedOriginSamples),static_cast<unsigned long long>(probe.olderThan50Ms),
            static_cast<unsigned long long>(probe.expiredSamples),static_cast<unsigned long long>(probe.sourceMismatchSamples),
            static_cast<unsigned long long>(probe.unconfirmedSamples),static_cast<unsigned long long>(probe.planeLayoutMismatchSamples),
            static_cast<unsigned long long>(probe.nonfinitePlaneSamples),probe.tick,probe.cameraAgeMs,probe.resource,probe.sourceFlags,
            probe.planeCount,probe.maxPlaneCount,probe.eye,static_cast<unsigned long long>(probe.pairId),
            static_cast<unsigned>(probe.source),static_cast<unsigned>(probe.eyeSource),probe.confirmedEye?"true":"false",
            probe.sourceMatches?"true":"false",probe.applied?"true":"false",probe.nativePoseValid?"true":"false",
            probe.finitePlanes?"true":"false",probe.canonicalPlaneOrder?"true":"false",probe.originDistanceUnits,
            probe.forwardAngleDegrees,probe.unitsPerMetre,probe.nativePose.position.x,probe.nativePose.position.y,
            probe.nativePose.position.z,probe.eyePose.position.x,probe.eyePose.position.y,probe.eyePose.position.z);
        for(unsigned i=0;i<12;++i)std::fprintf(f,"%s[%.5f,%.5f,%.5f,%.5f]",i?",":"",
            probe.nativePlanes[i][0],probe.nativePlanes[i][1],probe.nativePlanes[i][2],probe.nativePlanes[i][3]);
        std::fprintf(f,"],\"cullingFov\":[%.5f,%.5f,%.5f,%.5f]},",
            probe.cullingFov[0],probe.cullingFov[1],probe.cullingFov[2],probe.cullingFov[3]);
    };
    writeVisibility("visibilityProbe",native.visibility);
    writeVisibility("visibilityAppliedProbe",native.visibilityApplied);
    PROCESS_MEMORY_COUNTERS_EX processMemory{};
    processMemory.cb=sizeof(processMemory);
    const bool memoryValid=GetProcessMemoryInfo(GetCurrentProcess(),
        reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&processMemory),sizeof(processMemory))!=0;
    std::fprintf(f,"\"processMemory\":{\"valid\":%s,\"privateBytes\":%llu,\"workingSetBytes\":%llu,\"peakWorkingSetBytes\":%llu},",
        memoryValid?"true":"false",static_cast<unsigned long long>(processMemory.PrivateUsage),
        static_cast<unsigned long long>(processMemory.WorkingSetSize),
        static_cast<unsigned long long>(processMemory.PeakWorkingSetSize));
    const auto hands=HandsRenderer::Snapshot();
    const auto arms=NativeHandsKL2::Snapshot();
    std::fprintf(f,"\"nativeHandSourceReject\":%u,\"nativeHandSourceTick\":%u,\"gpuCreateResult\":%ld,",arms.handSourceReject,arms.handSourceTick,vr.gpuCreateResult);
    const auto writeSupport=[&](const char* name,const NativeHandsKL2::SupportGripDiagnostic& d) {
        const auto truth=[](bool value){return value?"true":"false";};
        const auto finite=[](float value){return std::isfinite(value)?value:0.f;};
        std::fprintf(f,"\"%s\":{\"samples\":%llu,\"eligibleSamples\":%llu,\"sourceSamples\":%llu,"
            "\"candidateSamples\":%llu,\"pressedSamples\":%llu,\"heldSamples\":%llu,\"appliedSamples\":%llu,"
            "\"retainedSamples\":%llu,\"sourceLosses\":%llu,\"tick\":%u,\"sourceAgeMs\":%u,\"sourceReject\":%u,"
            "\"reason\":\"%s\",\"player\":%u,\"model\":%u,\"weapon\":%u,\"leftItem\":%u,\"pairId\":%llu,",
            name,static_cast<unsigned long long>(d.samples),static_cast<unsigned long long>(d.eligibleSamples),
            static_cast<unsigned long long>(d.sourceSamples),static_cast<unsigned long long>(d.candidateSamples),
            static_cast<unsigned long long>(d.pressedSamples),static_cast<unsigned long long>(d.heldSamples),
            static_cast<unsigned long long>(d.appliedSamples),static_cast<unsigned long long>(d.retainedSamples),
            static_cast<unsigned long long>(d.sourceLosses),d.tick,d.sourceAgeMs,d.sourceReject,
            NativeHandsKL2::SupportGripReasonName(d.reason),static_cast<unsigned>(d.player),static_cast<unsigned>(d.model),
            static_cast<unsigned>(d.weapon),static_cast<unsigned>(d.leftItem),static_cast<unsigned long long>(d.pairId));
        std::fprintf(f,"\"enabled\":%s,\"tracking\":%s,\"owned\":%s,\"eligible\":%s,\"sourceProved\":%s,"
            "\"candidateValid\":%s,\"gunTracked\":%s,\"supportAvailable\":%s,\"handPoseValid\":%s,"
            "\"pressed\":%s,\"edge\":%s,\"held\":%s,\"retained\":%s,\"frozen\":%s,\"applied\":%s,\"requestValid\":%s,\"ikClamped\":%s,"
            "\"grip\":%.4f,\"weight\":%.4f,\"captureDistanceMetres\":%.4f,\"handSeparationMetres\":%.4f,"
            "\"nativeSeparationMetres\":%.4f,\"targetErrorMetres\":%.4f,",
            truth(d.enabled),truth(d.tracking),truth(d.owned),truth(d.eligible),truth(d.sourceProved),truth(d.candidateValid),
            truth(d.gunTracked),truth(d.supportAvailable),truth(d.handPoseValid),truth(d.pressed),truth(d.edge),truth(d.held),
            truth(d.retained),truth(d.frozen),truth(d.applied),truth(d.requestValid),truth(d.ikClamped),finite(d.grip),finite(d.weight),
            finite(d.captureDistanceMetres),finite(d.handSeparationMetres),finite(d.nativeSeparationMetres),finite(d.targetErrorMetres));
        std::fprintf(f,"\"reachAdjusted\":%s,\"reachBoundsRejected\":%s,\"reachScale\":%.4f,\"extensionMetres\":%.4f,\"unanchoredErrorMetres\":%.4f,",
            truth(d.reachAdjusted),truth(d.reachBoundsRejected),finite(d.reachScale),finite(d.extensionMetres),finite(d.unanchoredErrorMetres));
        std::fprintf(f,"\"jointFitCorrectionMetres\":%.4f,",finite(d.jointFitCorrectionMetres));
        std::fprintf(f,"\"primaryAligned\":%s,\"primaryCategory\":%u,\"primaryBeforeDegrees\":%.5f,\"primaryAfterDegrees\":%.5f,",
            truth(d.primaryAligned),d.primaryCategory,finite(d.primaryBeforeDegrees),finite(d.primaryAfterDegrees));
        std::fprintf(f,"\"primaryCanonical\":%s,\"primaryPalmKnown\":%s,",truth(d.primaryCanonical),truth(d.primaryPalmKnown));
        const auto pose=[&](const char* name,const NativeCameraMath::CameraPose& value,bool last) {
            std::fprintf(f,"\"%s\":{\"valid\":%s,\"position\":[%.4f,%.4f,%.4f],\"basisFUR\":[%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f]}%s",
                name,truth(NativeCameraMath::ValidatePose(value,.05f)),finite(value.position.x),finite(value.position.y),finite(value.position.z),
                finite(value.basis.forward.x),finite(value.basis.forward.y),finite(value.basis.forward.z),finite(value.basis.up.x),
                finite(value.basis.up.y),finite(value.basis.up.z),finite(value.basis.right.x),finite(value.basis.right.y),finite(value.basis.right.z),last?"":",");
        };
        pose("gunWrist",d.gunWrist,false);pose("controller",d.controller,false);
        pose("socket",d.socket,false);pose("requestedSupport",d.requestedSupport,false);
        pose("primaryPointer",d.primaryPointer,false);
        pose("finalSupport",d.finalSupport,true);std::fputs("},",f);
    };
    std::fprintf(f,"\"supportHandSelection\":{\"native\":%u,\"primary\":%u,\"support\":%u},",
        arms.supportGripDiagnostic.nativeHand,arms.supportGripDiagnostic.weaponHand,arms.supportGripDiagnostic.supportHand);
    writeSupport("supportGripDiagnostic",arms.supportGripDiagnostic);
    writeSupport("lastHeldSupportDiagnostic",arms.lastHeldSupportDiagnostic);
    std::fprintf(f,"\"nonEyePalettePreserved\":%llu,\"authoredInteractionDraws\":%llu,\"authoredInteractionKind\":%u,\"authoredInteractionAction\":%u,",
        static_cast<unsigned long long>(arms.nonEyePalettePreserved),static_cast<unsigned long long>(arms.authoredInteractionDraws),
        arms.authoredInteractionKind,static_cast<unsigned>(arms.authoredInteractionAction));
    std::fprintf(f,"\"authoredHeadPreserved\":%llu,\"authoredHeadAttachmentPreserved\":%llu,",
        static_cast<unsigned long long>(arms.authoredHeadPreserved),static_cast<unsigned long long>(arms.authoredHeadAttachmentPreserved));
    std::fprintf(f,"\"stableIdlePose\":%s,\"idlePoseActive\":%s,\"idlePoseHeld\":%llu,\"idleEyeHeld\":%llu,\"idleEyeShiftMetres\":%.6f,"
        "\"shadowTrackedArms\":%s,\"shadowPalettes\":%llu,\"shadowRejected\":%llu,\"shadowNativeHeadBones\":%u,",
        arms.stableIdlePose?"true":"false",arms.idlePoseActive?"true":"false",
        static_cast<unsigned long long>(arms.idlePoseHeld),static_cast<unsigned long long>(arms.idleEyeHeld),arms.idleEyeShiftMetres,
        arms.shadowTrackedArms?"true":"false",static_cast<unsigned long long>(arms.shadowPalettes),
        static_cast<unsigned long long>(arms.shadowRejected),arms.shadowNativeHeadBones);
    std::fprintf(f,"\"preparedCacheHits\":%llu,\"preparedCacheMisses\":%llu,\"shadowVisualPrepared\":%llu,\"shadowVisualRejected\":%llu,"
        "\"shadowVisualEntry\":%u,\"shadowVisualCache\":%u,\"shadowVisualPair\":%llu,\"shadowVisualGeneration\":%llu,",
        static_cast<unsigned long long>(arms.preparedCacheHits),static_cast<unsigned long long>(arms.preparedCacheMisses),
        static_cast<unsigned long long>(arms.shadowVisualPrepared),static_cast<unsigned long long>(arms.shadowVisualRejected),
        static_cast<unsigned>(arms.shadowVisualEntry),static_cast<unsigned>(arms.shadowVisualCache),
        static_cast<unsigned long long>(arms.shadowVisualPair),static_cast<unsigned long long>(arms.shadowVisualGeneration));
    std::fprintf(f,"\"leftGripFingersApplied\":%llu,",static_cast<unsigned long long>(arms.leftGripFingersApplied));
    const auto throwable=NativeThrowableKL2::Snapshot();
    std::fprintf(f,R"("propDirect":%s,"propAttempts":%u,"propReject":%u,)",
        throwable.directProfile?"true":"false",throwable.takeAttempts,throwable.takeReject);
    std::fprintf(f,"\"throwable\":{\"installed\":%s,\"heldFrames\":%llu,\"rendered\":%llu,\"renderRejected\":%llu,\"throwsTracked\":%llu,\"throwsRejected\":%llu,\"gestureThrows\":%llu,\"directTakes\":%llu,\"item\":%u,\"component\":%u,\"hand\":%u,\"origin\":[%.6f,%.6f,%.6f],\"direction\":[%.6f,%.6f,%.6f],\"releaseCaptured\":%s,\"launchSpeed\":%.6f,\"travelMetres\":%.6f,\"horizontalMetres\":%.6f,\"heldMask\":%u,\"items\":[%u,%u],\"releases\":[%u,%u],\"renders\":[%u,%u]},",
        throwable.installed?"true":"false",static_cast<unsigned long long>(throwable.heldFrames),
        static_cast<unsigned long long>(throwable.rendered),static_cast<unsigned long long>(throwable.renderRejected),
        static_cast<unsigned long long>(throwable.throwsTracked),static_cast<unsigned long long>(throwable.throwsRejected),
        static_cast<unsigned long long>(throwable.gestureThrows),static_cast<unsigned long long>(throwable.directTakes),static_cast<unsigned>(throwable.item),
        static_cast<unsigned>(throwable.component),throwable.hand,throwable.origin[0],throwable.origin[1],throwable.origin[2],
        throwable.direction[0],throwable.direction[1],throwable.direction[2],
        throwable.releaseCaptured?"true":"false",throwable.launchSpeed,throwable.travelMetres,throwable.horizontalMetres,throwable.heldMask,
        throwable.carried[0],throwable.carried[1],throwable.releaseCount[0],throwable.releaseCount[1],
        throwable.renderCount[0],throwable.renderCount[1]);
    std::fprintf(f,"\"throwableLastRenderReject\":%u,\"throwableRenderReasons\":[",throwable.lastRenderReject);
    for(unsigned i=0;i<9;++i)std::fprintf(f,"%s%llu",i?",":"",static_cast<unsigned long long>(throwable.renderReasons[i]));
    std::fprintf(f,"],");
    std::fprintf(f,"\"throwableCarryTracked\":%llu,\"throwableCarryRejected\":%llu,",
        static_cast<unsigned long long>(throwable.carryTracked),static_cast<unsigned long long>(throwable.carryRejected));
    const auto inventory=VrInventoryKL2::Snapshot();
    std::fprintf(f,R"("vrCabinReturns":%u,)",inventory.cabinReturns);
    std::fprintf(f,R"("vrResetFlags":%u,"vrGapMs":%u,"vrAction":%u,"vrDelayed":%u,)",
        inventory.resetFlags,inventory.gapMs,inventory.action,inventory.delayed);
    std::fprintf(f,R"("physicalInventory":%s,"vrHeld":%u,"vrPrimary":%u,"vrWeapons":[%u,%u,%u,%u],"vrDraws":%u,"vrStows":%u,"vrDrops":%u,"vrPickups":%u,"vrFailures":%u,"vrReason":%u,"vrTransitions":%u,)",
        VrInventoryKL2::Enabled()?"true":"false",inventory.held,inventory.primary,
        inventory.slots.hand[0].reference,inventory.slots.hand[1].reference,inventory.slots.pocket[0].reference,inventory.slots.pocket[1].reference,
        inventory.draws,inventory.stows,inventory.drops,inventory.pickups,inventory.failed,inventory.reason,inventory.transitions);
    std::fprintf(f,R"("vrAlignedDrops":%u,"vrLandings":%u,"vrTarget":[%u,%u],)",
        inventory.alignedDrops,inventory.landings,inventory.target[0].item.reference,inventory.target[1].item.reference);
    std::fprintf(f,R"("vrPropChecks":%u,"vrPropHits":%u,"vrSwingChecks":%u,"vrFlightChecks":%u,"vrFistHits":%u,"vrGunHits":%u,"vrThrownHits":%u,)",
        inventory.propChecks,inventory.propHits,inventory.swingChecks,inventory.flightChecks,inventory.fistHits,inventory.gunHits,inventory.thrownHits);
    std::fprintf(f,R"("vrAmmoStacks":%u,"vrRoundsStacked":%u,"vrAmmo":[[%u,%u,%u],[%u,%u,%u]],)",
        inventory.ammoStacks,inventory.roundsStacked,
        inventory.ammo[0].item.reference,inventory.ammo[0].magazine,inventory.ammo[0].reserve,
        inventory.ammo[1].item.reference,inventory.ammo[1].magazine,inventory.ammo[1].reserve);
    std::fprintf(f,R"("vrStoredAmmo":[[%u,%u,%u],[%u,%u,%u]],"vrSelections":[%u,%u,%u,%u],)",
        inventory.stored[0].item.reference,inventory.stored[0].magazine,inventory.stored[0].reserve,
        inventory.stored[1].item.reference,inventory.stored[1].magazine,inventory.stored[1].reserve,
        inventory.ammo[0].selection,inventory.ammo[1].selection,inventory.stored[0].selection,inventory.stored[1].selection);
    const auto weapon=NativeWeaponKL2::Snapshot();
    std::fprintf(f,"\"stowedShadowHidden\":%llu,",static_cast<unsigned long long>(weapon.stowedShadowHidden));
    std::fprintf(f,"\"opticGunHidden\":%llu,",static_cast<unsigned long long>(weapon.opticGunHidden));
    std::fprintf(f,"\"shadowWeaponTracked\":%llu,\"shadowWeaponRejected\":%llu,",
        static_cast<unsigned long long>(weapon.shadowWeaponTracked),static_cast<unsigned long long>(weapon.shadowWeaponRejected));
    std::fprintf(f,"\"projectedShadowWorldPreserved\":%llu,",static_cast<unsigned long long>(weapon.projectedShadowWorldPreserved));
    const auto sniperContext=WeaponContextSnapshot();
    std::fprintf(f,"\"sniperWeaponContext\":{\"tick\":%u,\"player\":%u,\"qualified\":%s,\"scene\":%u,"
        "\"sceneActive\":%s,\"duplicateItem\":%s,\"precisionKnown\":%s,\"precisionActive\":%s,\"precision\":%.6f,\"hands\":[",
        sniperContext.tick,static_cast<unsigned>(sniperContext.player),sniperContext.qualified?"true":"false",sniperContext.scene,
        sniperContext.sceneActive?"true":"false",sniperContext.duplicateItem?"true":"false",
        sniperContext.precisionKnown?"true":"false",sniperContext.precisionActive?"true":"false",sniperContext.precision);
    for(unsigned side=0;side<2;++side){const auto& gun=sniperContext.hands[side];
        std::fprintf(f,"%s{\"qualified\":%s,\"categoryKnown\":%s,\"category\":%u,\"sniper\":%s,"
            "\"scopeFovKnown\":%s,\"scopeCapable\":%s,\"authoredFovDegrees\":%.6f,\"scopeMagnification\":%.6f,\"item\":%u,\"root\":%u,"
            "\"model\":%u,\"marker\":%u,\"markerGeometry\":%u,\"physicalHand\":%u,\"reloadKnown\":%s,\"reloading\":%s}",
            side?",":"",gun.qualified?"true":"false",gun.categoryKnown?"true":"false",gun.category,gun.sniper?"true":"false",
            gun.scopeFovKnown?"true":"false",gun.scopeCapable?"true":"false",gun.authoredFovDegrees,gun.scopeMagnification,
            static_cast<unsigned>(gun.item),static_cast<unsigned>(gun.root),static_cast<unsigned>(gun.model),
            static_cast<unsigned>(gun.marker),static_cast<unsigned>(gun.markerGeometry),sniperContext.physicalHand[side],
            sniperContext.reloadKnown[side]?"true":"false",sniperContext.reloading[side]?"true":"false");
    }
    const auto& opticOwner=sniperContext.camera;
    std::fprintf(f,"],\"camera\":{\"qualified\":%s,\"controller\":%u,\"renderCamera\":%u,\"inputMode\":%u,"
        "\"baseFovRadians\":%.7f,\"nativeAimInputKnown\":%s,\"nativeAimInputActive\":%s,"
        "\"rejectReason\":\"%s\",\"controllerVtable\":%u,\"owner\":%u,\"renderVtable\":%u,\"playerRenderCamera\":%u,\"baseFovBits\":%u}},",
        opticOwner.qualified?"true":"false",static_cast<unsigned>(opticOwner.controller),static_cast<unsigned>(opticOwner.renderCamera),
        unsigned(opticOwner.inputMode),opticOwner.baseFovRadians,opticOwner.nativeAimInputKnown?"true":"false",opticOwner.nativeAimInputActive?"true":"false",
        NativeWeaponKL2Context::CameraRejectName(opticOwner.rejectReason),static_cast<unsigned>(opticOwner.controllerVtable),
        static_cast<unsigned>(opticOwner.owner),static_cast<unsigned>(opticOwner.renderVtable),static_cast<unsigned>(opticOwner.playerRenderCamera),opticOwner.baseFovBits);
    static constexpr const char* gateNames[]={"ready","context","item","visual_aim","tracking","gesture","precision","projection"};
    const auto gate=sniperGate.load();
    const auto mask=sniperContextRejectMask.load();
    std::fprintf(f,"\"sniperEvaluation\":{\"tick\":%lu,\"gate\":\"%s\",\"contextRejectMask\":%u,\"gateCounts\":{",
        sniperEvaluationTick.load(),gate<std::size(gateNames)?gateNames[gate]:"unknown",mask);
    for(unsigned i=0;i<static_cast<unsigned>(SniperGate::Count);++i)
        std::fprintf(f,"%s\"%s\":%llu",i?",":"",gateNames[i],static_cast<unsigned long long>(sniperGateCounts[i].load()));
    static constexpr const char* contextReasons[]={"disabled","unfocused","forced_panel","human_shield","hold_y","context_unknown",
        "scene_inactive","scene_changed","player_changed","recoil_scene_inactive","context_stale","menu","loading","camera_unknown_or_changed"};
    std::fputs("},\"contextReasons\":[",f);bool comma=false;
    for(unsigned i=0;i<std::size(contextReasons);++i)if(mask&(1u<<i)){
        std::fprintf(f,"%s\"%s\"",comma?",":"",contextReasons[i]);comma=true;
    }
    std::fputs("]},",f);
    const auto opticCamera=NativeCameraKL2::Snapshot();
    std::fprintf(f,"\"scopeMixedCaptureRejected\":%llu,",static_cast<unsigned long long>(scopeMixedCaptureRejected.load()));
    std::fprintf(f,"\"originalProjectionBridge\":{\"installed\":%s,\"built\":%llu,\"queued\":%llu,\"consumed\":%llu,"
        "\"rejected\":%llu,\"misses\":%llu,\"retired\":%llu,\"primaryQueued\":%llu,\"secondaryQueued\":%llu,\"cacheHits\":%llu,\"unknownQueued\":%llu},",
        opticCamera.originalProjectionInstalled?"true":"false",static_cast<unsigned long long>(opticCamera.originalProjectionBuilt),
        static_cast<unsigned long long>(opticCamera.originalProjectionQueued),static_cast<unsigned long long>(opticCamera.originalProjectionConsumed),
        static_cast<unsigned long long>(opticCamera.originalProjectionRejected),static_cast<unsigned long long>(opticCamera.originalProjectionMisses),
        static_cast<unsigned long long>(opticCamera.originalProjectionRetired),static_cast<unsigned long long>(opticCamera.originalProjectionPrimaryQueued),
        static_cast<unsigned long long>(opticCamera.originalProjectionSecondaryQueued),static_cast<unsigned long long>(opticCamera.originalProjectionCacheHits),
        static_cast<unsigned long long>(opticCamera.originalProjectionUnknownQueued));
    std::fprintf(f,"\"autoSniperScope\":%s,\"sniperAimIntent\":%s,\"sniperDistanceMetres\":%.6f,\"sniperAngleDegrees\":%.3f,"
        "\"sniperNativeMagnification\":%.6f,\"opticViews\":%llu,\"opticRejected\":%llu,\"scopeFrames\":%llu,\"scopeAimRejected\":%llu,",
        autoSniperScope?"true":"false",sniperAimIntent&&GetTickCount()-sniperIntentTick.load()<=100?"true":"false",
        sniperDistance.load(),sniperAngle.load(),sniperMagnification.load(),
        static_cast<unsigned long long>(opticCamera.opticViews),static_cast<unsigned long long>(opticCamera.opticRejected),
        static_cast<unsigned long long>(scopeFrames.load()),static_cast<unsigned long long>(scopeAimRejected.load()));
    AcquireSRWLockShared(&opticDiagnosticLock);const auto optic=opticDiagnostic;ReleaseSRWLockShared(&opticDiagnosticLock);
    std::fprintf(f,"\"nativeOpticProjection\":{\"tick\":%lu,\"player\":%u,\"item\":%u,\"camera\":%u,"
        "\"requested\":%s,\"precisionKnown\":%s,\"precisionActive\":%s,\"precision\":%.6f,\"baselineValid\":%s,"
        "\"projectionReady\":%s,\"magnification\":%.6f,\"nativeP\":[",
        optic.tick,static_cast<unsigned>(optic.player),static_cast<unsigned>(optic.item),static_cast<unsigned>(optic.camera),
        optic.requested?"true":"false",optic.precisionKnown?"true":"false",optic.precisionActive?"true":"false",optic.precision,
        optic.baselineValid?"true":"false",optic.projectionReady?"true":"false",optic.magnification);
    for(unsigned i=0;i<16;++i)std::fprintf(f,"%s%.7f",i?",":"",optic.nativeP[i]);
    std::fputs("],\"baselineP\":[",f);
    for(unsigned i=0;i<16;++i)std::fprintf(f,"%s%.7f",i?",":"",optic.baselineP[i]);
    std::fputs("]},",f);
    const auto projectile=NativeProjectileKL2Trace::ReadSnapshot();
    const NativeProjectileKL2Trace::Shot* latestShot=nullptr;
    for(const auto& shot:projectile.store.shots)if(shot.complete&&shot.serial&&(!latestShot||shot.serial>latestShot->serial))latestShot=&shot;
    std::fprintf(f,"\"projectileTrace\":{\"installed\":%s,\"contactQualified\":%s,\"physicsPositionQualified\":%s,"
        "\"serial\":%llu,\"totalEvents\":%llu,\"droppedEvents\":%llu,\"entityRejected\":%llu,\"componentRejected\":%llu,\"logLostShots\":%llu,\"latest\":",
        projectile.installed?"true":"false",projectile.contactQualified?"true":"false",projectile.physicsPositionQualified?"true":"false",
        static_cast<unsigned long long>(projectile.store.serial),static_cast<unsigned long long>(projectile.store.totalEvents),
        static_cast<unsigned long long>(projectile.store.droppedEvents),static_cast<unsigned long long>(projectile.entityRejected),
        static_cast<unsigned long long>(projectile.componentRejected),static_cast<unsigned long long>(performanceLostShots));
    if(latestShot)NativeProjectileKL2Trace::WriteShotJSON(f,*latestShot);else std::fputs("null",f);
    std::fputs("},",f);
    std::fprintf(f,"\"genericCollisionQualified\":%s,\"genericQueries\":%llu,\"genericHits\":%llu,\"genericImpacts\":%llu,",
        projectile.genericCollisionQualified?"true":"false",static_cast<unsigned long long>(projectile.genericQueries),
        static_cast<unsigned long long>(projectile.genericHits),static_cast<unsigned long long>(projectile.genericImpacts));
    std::fprintf(f,"\"stowedWeapon\":{\"captures\":%llu,\"owned\":%llu,\"hidden\":%llu,\"viewRejected\":%llu,\"weapon\":%u,\"role\":%u},",
        static_cast<unsigned long long>(weapon.stowedCaptures),static_cast<unsigned long long>(weapon.stowedOwned),
        static_cast<unsigned long long>(weapon.stowedHidden),static_cast<unsigned long long>(weapon.stowedViewRejected),static_cast<unsigned>(weapon.stowedWeapon),weapon.stowedRole);
    const auto body=NativeBodyKL2::Snapshot();
    const auto lod=NativeCharacterLodKL2::Snapshot();
    std::fprintf(f,"\"characterLodFix\":{\"installed\":%s,\"enabled\":%s,\"armed\":%llu,\"armRejected\":%llu,"
        "\"batches\":%llu,\"batchRejected\":%llu,\"typedEntries\":%llu,\"ownershipRejected\":%llu,\"adjustedEntries\":%llu,\"primitiveCount\":%llu,"
        "\"latest\":{\"tick\":%u,\"actor\":%u,\"entry\":%u,\"source\":%u,\"nativeFov\":%.7f,\"trackedFov\":%.7f,"
        "\"originalScale\":%.8f,\"correctedScale\":%.8f,\"distance\":%.3f,\"selectedMask\":%u,\"availableMask\":%u,\"primitives\":%u}},",
        lod.installed?"true":"false",lod.enabled?"true":"false",static_cast<unsigned long long>(lod.armed),static_cast<unsigned long long>(lod.armRejected),
        static_cast<unsigned long long>(lod.batches),static_cast<unsigned long long>(lod.batchRejected),static_cast<unsigned long long>(lod.typedEntries),
        static_cast<unsigned long long>(lod.ownershipRejected),static_cast<unsigned long long>(lod.adjustedEntries),static_cast<unsigned long long>(lod.primitiveCount),
        lod.latest.tick,static_cast<unsigned>(lod.latest.actor),static_cast<unsigned>(lod.latest.entry),static_cast<unsigned>(lod.latest.source),
        lod.latest.nativeFov,lod.latest.trackedFov,lod.latest.originalScale,lod.latest.correctedScale,lod.latest.distance,
        lod.latest.selectedMask,lod.latest.availableMask,lod.latest.primitives);
    std::fprintf(f,"\"environmentMissingLodFallbacks\":%llu,",static_cast<unsigned long long>(lod.environmentMissingLodFallbacks));
    std::fprintf(f,"\"environmentEmptyPrepared\":%llu,\"environmentResidentScans\":%llu,",static_cast<unsigned long long>(lod.environmentEmptyPrepared),static_cast<unsigned long long>(lod.environmentResidentScans));
    const auto& detail=lod.cameraDetailLatest;
    std::fprintf(f,"\"cameraDetailFovFix\":{\"adjusted\":%llu,\"rejected\":%llu,\"tick\":%u,\"entry\":%u,\"source\":%u,\"originalScale\":%.8f,\"correctedScale\":%.8f},",
        static_cast<unsigned long long>(lod.cameraDetailAdjusted),static_cast<unsigned long long>(lod.cameraDetailRejected),
        detail.tick,static_cast<unsigned>(detail.entry),static_cast<unsigned>(detail.source),detail.originalScale,detail.correctedScale);
    const auto& environment=lod.environmentLatest;
    std::fprintf(f,"\"environmentLodFix\":{\"enabled\":%s,\"typedEntries\":%llu,\"rejected\":%llu,\"adjustedEntries\":%llu,\"primitiveCount\":%llu,\"samples\":%llu,"
        "\"latest\":{\"tick\":%u,\"entry\":%u,\"entryVtable\":%u,\"source\":%u,\"nativeFov\":%.7f,\"trackedFov\":%.7f,"
        "\"originalScale\":%.8f,\"correctedScale\":%.8f,\"distance\":%.3f,\"selectedMask\":%u,\"availableMask\":%u,\"primitives\":%u,"
        "\"trackedIndex\":%u,\"correctedIndex\":%u,\"trackedMask\":%u,\"referenceValid\":%s}},",
        lod.environmentEnabled?"true":"false",static_cast<unsigned long long>(lod.environmentTypedEntries),static_cast<unsigned long long>(lod.environmentRejected),
        static_cast<unsigned long long>(lod.environmentAdjustedEntries),static_cast<unsigned long long>(lod.environmentPrimitiveCount),static_cast<unsigned long long>(lod.environmentSamples),
        environment.tick,static_cast<unsigned>(environment.entry),static_cast<unsigned>(environment.entryVtable),static_cast<unsigned>(environment.source),
        environment.nativeFov,environment.trackedFov,environment.originalScale,environment.correctedScale,environment.distance,
        environment.selectedMask,environment.availableMask,environment.primitives,environment.trackedIndex,environment.correctedIndex,environment.trackedMask,
        environment.referenceValid?"true":"false");
    std::fprintf(f,"\"humanShieldActive\":%s,\"humanShieldVictim\":%u,\"humanShieldState\":%u,\"shieldFramePreserved\":%llu,",
        humanShieldActive.load()?"true":"false",static_cast<unsigned>(humanShieldContext.victim),humanShieldContext.state,
        static_cast<unsigned long long>(body.shieldFramePreserved));
    const auto hud=NativeHudKL2::Snapshot();
    std::fprintf(f,"\"nativeAmmoPackets\":%llu,\"nativeMarkerPackets\":%llu,\"nativeCompactPackets\":%llu,\"nativePickupDrawn\":%llu,",
        static_cast<unsigned long long>(hud.ammoPackets),static_cast<unsigned long long>(hud.markerPackets),static_cast<unsigned long long>(hud.compactPackets),static_cast<unsigned long long>(hud.pickupDrawn));
    std::fprintf(f,"\"nativeCoverRowsSuppressed\":%llu,\"nativeCoverMessagesSuppressed\":%llu,",
        static_cast<unsigned long long>(hud.coverRowsSuppressed),static_cast<unsigned long long>(hud.coverMessagesSuppressed));
    std::fprintf(f,"\"nativeInterfaceAdapters\":%s,\"nativeAmmoDrawn\":%llu,\"nativeObjectMarkerCaptured\":%llu,\"nativeObjectMarkerDrawn\":%llu,\"nativeNavigationProjected\":%llu,",
        hud.markerAdaptersInstalled?"true":"false",static_cast<unsigned long long>(hud.nativeAmmoDrawn),
        static_cast<unsigned long long>(hud.nativeMarkerCaptured),static_cast<unsigned long long>(hud.nativeMarkerDrawn),static_cast<unsigned long long>(hud.navigationProjected));
    std::fprintf(f,"\"originalMarkers\":%s,\"originalTutorials\":%s,\"originalWeaponIcon\":%s,\"originalWeaponIconInstalled\":%s,\"originalWeaponIconCaptured\":%llu,\"originalWeaponIconDrawn\":%llu,\"originalWeaponIconRejected\":%llu,",
        hud.originalMarkers?"true":"false",hud.originalTutorials?"true":"false",hud.originalWeaponIcon?"true":"false",hud.weaponFontsInstalled?"true":"false",
        static_cast<unsigned long long>(hud.originalWeaponCaptured),static_cast<unsigned long long>(hud.originalWeaponDrawn),static_cast<unsigned long long>(hud.originalWeaponRejected));
    std::fprintf(f,"\"hudStateBlocksCreated\":%llu,\"hudStateBlocksReused\":%llu,\"hudStateBlockFallbacks\":%llu,\"hudStateBlockCaptureFailed\":%llu,",
        static_cast<unsigned long long>(hud.stateBlocksCreated),static_cast<unsigned long long>(hud.stateBlocksReused),
        static_cast<unsigned long long>(hud.stateBlockFallbacks),static_cast<unsigned long long>(hud.stateBlockCaptureFailed));
    std::fprintf(f,"\"handControlsEnabled\":%s,\"handInterfaceEnabled\":%s,",hud.handControlsEnabled?"true":"false",hud.handInterfaceEnabled?"true":"false");
    std::fprintf(f,"\"handHudEnabled\":%s,\"handHudReady\":%s,\"nativeReticleEnabled\":%s,"
        "\"ammoCaptured\":%llu,\"ammoRejected\":%llu,\"actionCaptured\":%llu,\"handHudDrawn\":%llu,\"handHudRejected\":%llu,"
        "\"palmPromptDrawn\":%llu,\"weaponAmmoDrawn\":%llu,\"actionHintDrawn\":%llu,\"coverHintDrawn\":%llu,\"emptyReloadDrawn\":%llu,"
        "\"reticleSuppressed\":%llu,\"reticleDrawn\":%llu,\"reticleRejected\":%llu,",
        hud.handHudEnabled?"true":"false",hud.handHudReady?"true":"false",hud.nativeReticleEnabled?"true":"false",
        static_cast<unsigned long long>(hud.ammoCaptured),static_cast<unsigned long long>(hud.ammoRejected),
        static_cast<unsigned long long>(hud.actionCaptured),static_cast<unsigned long long>(hud.handHudDrawn),static_cast<unsigned long long>(hud.handHudRejected),
        static_cast<unsigned long long>(hud.palmPromptDrawn),static_cast<unsigned long long>(hud.weaponAmmoDrawn),
        static_cast<unsigned long long>(hud.actionHintDrawn),static_cast<unsigned long long>(hud.coverHintDrawn),static_cast<unsigned long long>(hud.emptyReloadDrawn),
        static_cast<unsigned long long>(hud.reticleSuppressed),static_cast<unsigned long long>(hud.reticleDrawn),static_cast<unsigned long long>(hud.reticleRejected));
    std::fprintf(f,"\"reloadPromptSuppressed\":%llu,\"weaponSearchSuppressed\":%llu,",
        static_cast<unsigned long long>(hud.reloadPromptSuppressed),static_cast<unsigned long long>(hud.weaponSearchSuppressed));
    std::fprintf(f,"\"reticleNativeCaptured\":%llu,\"reticleNativeRouted\":%llu,\"reticleTargetRejected\":%llu,",
        static_cast<unsigned long long>(hud.reticleNativeCaptured),static_cast<unsigned long long>(hud.reticleNativeRouted),
        static_cast<unsigned long long>(hud.reticleTargetRejected));
    std::fprintf(f,"\"reticleBatches\":%llu,\"reticleSecondaryDraws\":%llu,\"reticleSecondaryFallbacks\":%llu,",
        static_cast<unsigned long long>(hud.reticleBatches),static_cast<unsigned long long>(hud.reticleSecondaryDraws),
        static_cast<unsigned long long>(hud.reticleSecondaryFallbacks));
    std::fprintf(f,"\"reticleUpdateCalls\":%llu,\"reticleLocalUpdates\":%llu,\"reticleDrawCalls\":%llu,\"reticleLocalDraws\":%llu,"
        "\"reticleEligibilityCalls\":%llu,\"reticleEligibilityOverrides\":%llu,\"reticleEligibilityRejected\":%llu,",
        static_cast<unsigned long long>(hud.reticleUpdateCalls),static_cast<unsigned long long>(hud.reticleLocalUpdates),
        static_cast<unsigned long long>(hud.reticleDrawCalls),static_cast<unsigned long long>(hud.reticleLocalDraws),
        static_cast<unsigned long long>(hud.reticleEligibilityCalls),static_cast<unsigned long long>(hud.reticleEligibilityOverrides),
        static_cast<unsigned long long>(hud.reticleEligibilityRejected));
    std::fprintf(f,"\"reticleEligibilityItem\":%u,\"reticleEligibilityModel\":%u,\"reticleEligibilityMask\":%u,\"reticleEligibilityShape\":%u,"
        "\"reticleEligibilityTick\":%u,\"reticleEligibilityReason\":\"%s\",\"reticleResourcesBefore\":[%u,%u,%u,%u],\"reticleResourcesAfter\":[%u,%u,%u,%u],",
        static_cast<unsigned>(hud.reticleEligibilityItem),static_cast<unsigned>(hud.reticleEligibilityModel),hud.reticleEligibilityMask,hud.reticleEligibilityShape,
        hud.reticleEligibilityTick,hud.reticleEligibilityReason,hud.reticleResourcesBefore[0],hud.reticleResourcesBefore[1],hud.reticleResourcesBefore[2],hud.reticleResourcesBefore[3],
        hud.reticleResourcesAfter[0],hud.reticleResourcesAfter[1],hud.reticleResourcesAfter[2],hud.reticleResourcesAfter[3]);
    const auto postprocess=NativePostprocessKL2::Snapshot();
    std::fprintf(f,"\"nativeFlareMatched\":%llu,\"nativeFlareLevelled\":%llu,\"nativeFlareRejected\":%llu,",
        static_cast<unsigned long long>(postprocess.flareMatched),static_cast<unsigned long long>(postprocess.flareLevelled),static_cast<unsigned long long>(postprocess.flareRejected));
    std::fprintf(f,"\"nativeSmearGatherLevelled\":%llu,\"nativeSmearFinalLevelled\":%llu,\"nativeSmearLevelRejected\":%llu,",
        static_cast<unsigned long long>(postprocess.smearGatherLevelled),static_cast<unsigned long long>(postprocess.smearFinalLevelled),
        static_cast<unsigned long long>(postprocess.smearLevelRejected));
    std::fprintf(f,"\"nativeFlareFamilies\":[%llu,%llu,%llu],\"nativeFlareGeometryLevelled\":%llu,",
        static_cast<unsigned long long>(postprocess.flareFamilies[0]),static_cast<unsigned long long>(postprocess.flareFamilies[1]),static_cast<unsigned long long>(postprocess.flareFamilies[2]),static_cast<unsigned long long>(postprocess.flareGeometryLevelled));
    const auto menu=MenuSnapshot();
    std::fprintf(f,"\"nativeMenuValid\":%s,\"nativeMenuOpen\":%s,\"nativeMenuDepth\":%u,",
        menu.valid?"true":"false",menu.open?"true":"false",menu.depth);
    const auto movieRead=[](std::uintptr_t at,void* output,std::size_t bytes) {
        SIZE_T got=0;
        return at>=0x10000&&bytes<=64&&at<=UINT32_MAX-bytes&&
            ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(at),output,bytes,&got)&&got==bytes;
    };
    const auto movie=NativeVideoKL2::Observe(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),movieRead);
    std::fprintf(f,"\"nativeMovieValid\":%s,\"nativeMovieActive\":%s,\"nativeMoviePlayer\":%u,\"nativeMovieBink\":%u,"
        "\"nativeMovieWidth\":%u,\"nativeMovieHeight\":%u,\"nativeMovieFrame\":%u,\"nativeMovieFrames\":%u,",
        movie.valid?"true":"false",movie.active?"true":"false",static_cast<unsigned>(movie.player),
        static_cast<unsigned>(movie.bink),movie.width,movie.height,movie.frame,movie.frames);
    std::fprintf(f,"\"hitMarkersEnabled\":%s,\"hitMarkerInstalled\":%s,\"hitMarkerCalls\":%llu,"
        "\"hitMarkerSuppressed\":%llu,\"hitMarkerRejected\":%llu,\"hitMarkerItems\":%llu,\"lastHitMarkerCount\":%u,"
        "\"lastHitMarkerWorld\":[%.4f,%.4f,%.4f],",
        settings.hitMarkers?"true":"false",hud.hitMarkerInstalled?"true":"false",
        static_cast<unsigned long long>(hud.hitMarkerCalls),static_cast<unsigned long long>(hud.hitMarkerSuppressed),
        static_cast<unsigned long long>(hud.hitMarkerRejected),static_cast<unsigned long long>(hud.hitMarkerItems),
        hud.lastHitMarkerCount,hud.lastHitMarkerWorld[0],hud.lastHitMarkerWorld[1],hud.lastHitMarkerWorld[2]);
    std::fprintf(f,"\"worldMarkerSceneActive\":%s,\"worldMarkerInstalled\":%s,\"worldMarkerRendererReady\":%s,"
        "\"worldMarkerCaptured\":%llu,\"worldMarkerDrawn\":%llu,\"worldMarkerRejected\":%llu,\"worldMarkerFailures\":%llu,"
        "\"directionCalls\":%llu,\"directionSuppressed\":%llu,\"directionCaptured\":%llu,"
        "\"lastWorldMarkerCount\":%u,\"lastDirectionCount\":%u,",
        WorldMarkerScene()?"true":"false",hud.worldMarkerInstalled?"true":"false",hud.worldMarkerRendererReady?"true":"false",
        static_cast<unsigned long long>(hud.worldMarkerCaptured),static_cast<unsigned long long>(hud.worldMarkerDrawn),
        static_cast<unsigned long long>(hud.worldMarkerRejected),static_cast<unsigned long long>(hud.worldMarkerFailures),
        static_cast<unsigned long long>(hud.directionCalls),static_cast<unsigned long long>(hud.directionSuppressed),
        static_cast<unsigned long long>(hud.directionCaptured),hud.lastWorldMarkerCount,hud.lastDirectionCount);
    std::fprintf(f,"\"legacyHudInstalled\":%s,\"legacyHudSuppressed\":%llu,",hud.legacyHudInstalled?"true":"false",static_cast<unsigned long long>(hud.legacyHudSuppressed));
    std::fprintf(f,"\"nativeCaptionPositionInstalled\":%s,\"nativeCaptionPositionCandidates\":%llu,"
        "\"nativeCaptionPositionShifted\":%llu,\"nativeCaptionPositionRejected\":%llu,\"nativeCaptionCinematicRaised\":%llu,"
        "\"nativeCaptionLastDelta\":%.5f,\"nativeCaptionLastInputX\":%.5f,\"nativeCaptionLastOutputX\":%.5f,",
        hud.captionPositionInstalled?"true":"false",static_cast<unsigned long long>(hud.captionPositionCandidates),
        static_cast<unsigned long long>(hud.captionPositionShifted),static_cast<unsigned long long>(hud.captionPositionRejected),
        static_cast<unsigned long long>(hud.captionCinematicRaised),
        hud.captionLastDelta,hud.captionLastInputX,hud.captionLastOutputX);
    std::fprintf(f,"\"nativeHudShadowIgnoredFastWrites\":%llu,\"nativeHudShadowIgnoredQualifiedWrites\":%llu,"
        "\"nativeHudShadowControlWindows\":%llu,\"nativeHudShadowControlFallbacks\":%llu,"
        "\"nativeHudShadowDeviceQueries\":%llu,\"nativeHudShadowDescriptorQueries\":%llu,\"nativeHudBackendModuleReads\":%llu,",
        static_cast<unsigned long long>(hud.shadowIgnoredFastWrites),static_cast<unsigned long long>(hud.shadowIgnoredQualifiedWrites),
        static_cast<unsigned long long>(hud.shadowControlWindows),static_cast<unsigned long long>(hud.shadowControlFallbacks),
        static_cast<unsigned long long>(hud.shadowDeviceQueries),static_cast<unsigned long long>(hud.shadowDescriptorQueries),
        static_cast<unsigned long long>(hud.backendModuleReads));
    std::fprintf(f,"\"gameplayHudInstalled\":%s,\"gameplayHudVisible\":%s,\"gameplayHudHumanShield\":%s,"
        "\"gameplayHudSuppressed\":%llu,\"keyboardGlyphSuppressed\":%llu,\"actionDirectionSuppressed\":%llu,\"vrLegendDrawn\":%llu,\"vrLegendFailures\":%llu,",
        hud.gameplayHudInstalled?"true":"false",hud.gameplayHudVisible?"true":"false",hud.gameplayHudHumanShield?"true":"false",
        static_cast<unsigned long long>(hud.gameplayHudSuppressed),static_cast<unsigned long long>(hud.keyboardGlyphSuppressed),
        static_cast<unsigned long long>(hud.actionDirectionSuppressed),static_cast<unsigned long long>(hud.vrLegendDrawn),static_cast<unsigned long long>(hud.vrLegendFailures));
    std::fprintf(f,"\"nativeMuzzleFlashSocketAligned\":%llu,\"nativeMuzzleFlashSocketRejected\":%llu,",
        static_cast<unsigned long long>(weapon.muzzleFlashSocketAligned),static_cast<unsigned long long>(weapon.muzzleFlashSocketRejected));
    std::fprintf(f,"\"nativeWindowRefractionMatched\":%llu,\"nativeWindowRefractionFixed\":%llu,\"nativeWindowRefractionRejected\":%llu,",
        static_cast<unsigned long long>(postprocess.refractionMatched),static_cast<unsigned long long>(postprocess.refractionFixed),static_cast<unsigned long long>(postprocess.refractionRejected));
    NativeHudTraceKL2::Write(f);
    std::fprintf(f,"\"nativeBillboardLevelled\":%llu,\"nativeBillboardRejected\":%llu,\"nativeWorldSpritePreserved\":%llu,",
        static_cast<unsigned long long>(hud.billboardLevelled),static_cast<unsigned long long>(hud.billboardRejected),static_cast<unsigned long long>(hud.worldSpritePreserved));
    std::fprintf(f,"\"nativeEmptyFontPackets\":%llu,\"nativeEmptyFontEntry\":%u,\"nativeEmptyFontSlot\":%u,",
        static_cast<unsigned long long>(hud.emptyFontPackets),hud.emptyFontEntry,hud.emptyFontSlot);
    {
        static DWORD previousTick=0;static std::uint64_t previousScenes=0,previousCaptures=0,previousPresents=0,previousPairs=0;
        static double previousMs[ProfileTiming::Count]{};
        const DWORD tick=GetTickCount(),elapsed=previousTick?tick-previousTick:0;
        const auto scenes=sceneFrames.load(),delta=scenes-previousScenes;
        const auto pairs=nativeStereoPairs.load();
        std::fprintf(f,"\"gamePresentHz\":%.2f,\"nativeStereoPairHz\":%.2f,",
            elapsed?double(capture.presents-previousPresents)*1000/elapsed:0,
            elapsed?double(pairs-previousPairs)*1000/elapsed:0);
        previousPresents=capture.presents;previousPairs=pairs;
        std::fprintf(f,"\"captureSourceHz\":%.2f,\"completeSceneSourceHz\":%.2f,\"profileTiming\":%s,\"profileRegions\":[",
            elapsed?double(capture.captured-previousCaptures)*1000/elapsed:0,elapsed?double(delta)*1000/elapsed:0,
            ProfileTiming::enabled?"true":"false");
        for(unsigned i=0;i<ProfileTiming::Count;++i){const auto region=static_cast<ProfileTiming::Region>(i);const double ms=ProfileTiming::EstimatedMs(region);
            std::fprintf(f,"%s{\"name\":\"%s\",\"stride\":%u,\"samples\":%llu,\"totalMs\":%.5f,\"estimatedWindowMs\":%.3f,\"estimatedMsPerSceneSourceFrame\":%.4f}",
                i?",":"",ProfileTiming::Names[i],ProfileTiming::Stride(region),
                static_cast<unsigned long long>(ProfileTiming::counters[i].samples.load()),ms,ms-previousMs[i],delta?(ms-previousMs[i])/double(delta):0);
            previousMs[i]=ms;
        }
        std::fputs("],",f);previousTick=tick;previousScenes=scenes;previousCaptures=capture.captured;
    }
    const auto loading=LoadingSnapshot();
    std::fprintf(f,"\"loadingPanelFrames\":%llu,",static_cast<unsigned long long>(loadingPanelFrames.load()));
    std::fprintf(f,"\"nativeLoadingValid\":%s,\"nativeLoadingActive\":%s,\"nativeLoadingResourcesComplete\":%s,",
        loading.valid?"true":"false",loading.active?"true":"false",loading.resourcesComplete?"true":"false");
    const auto reload=NativeReloadKL2::Snapshot();
    std::fprintf(f,"\"physicalReloadNativeSuppressed\":%llu,\"physicalReloadRacks\":%llu,\"physicalReloadClipHidden\":%llu,\"physicalReloadSlideMoved\":%llu,\"physicalReloadGroundContacts\":%llu,\"physicalReloadSounds\":%llu,",
        static_cast<unsigned long long>(reload.nativeSuppressed),static_cast<unsigned long long>(reload.manualRacks),static_cast<unsigned long long>(reload.magazinePartsHidden),static_cast<unsigned long long>(reload.slidePartsMoved),static_cast<unsigned long long>(reload.groundContacts),static_cast<unsigned long long>(reload.soundsPlayed));
    std::fprintf(f,"\"physicalReloadReject\":\"%s\",\"physicalReloadRejected\":%llu,\"physicalReloadCategory\":%u,\"physicalReloadPoseBound\":%s,",
        NativeReloadKL2::PhysicalRejectName(reload.physicalReject),static_cast<unsigned long long>(reload.physicalRejected),reload.physicalCategory,reload.physicalPoseBound?"true":"false");
    std::fprintf(f,"\"physicalReloadConfigured\":%s,\"physicalReloadProfile\":%s,\"physicalReloadSimulation\":%s,\"physicalReloadGameplayAvailable\":%s,",
        reload.physicalConfigured?"true":"false",reload.physicalProfile?"true":"false",reload.physicalSimulation?"true":"false",reload.physicalAvailable?"true":"false");
    std::fprintf(f,"\"physicalReloadEnabled\":%s,\"physicalReloadActive\":%s,\"physicalReloadPhase\":%u,\"physicalReloadStarted\":%llu,\"physicalReloadWaiting\":%llu,\"physicalReloadInserted\":%llu,",
        reload.physicalEnabled?"true":"false",reload.physicalActive?"true":"false",reload.physicalPhase,
        static_cast<unsigned long long>(reload.physicalStarted),static_cast<unsigned long long>(reload.physicalWaiting),static_cast<unsigned long long>(reload.physicalInserted));
    std::fprintf(f,"\"reloadCameraHeld\":%llu,\"reloadCameraShiftMetres\":%.5f,\"supportGripApplied\":%llu,",
        static_cast<unsigned long long>(arms.reloadCameraHeld),arms.reloadCameraShiftMetres,
        static_cast<unsigned long long>(arms.supportGripApplied));
    std::fprintf(f,"\"nativeReloadInstalled\":%s,\"nativeReloadActive\":%s,\"nativeReloadStarted\":%llu,\"nativeReloadUpdated\":%llu,\"nativeReloadFinished\":%llu,\"nativeReloadArmApplied\":%llu,",
        reload.installed?"true":"false",reload.active?"true":"false",static_cast<unsigned long long>(reload.started),
        static_cast<unsigned long long>(reload.updated),static_cast<unsigned long long>(reload.finished),static_cast<unsigned long long>(reload.armApplied));
    const auto locomotion=NativeLocomotionKL2::Snapshot();
    std::fprintf(f,"\"nativeMovementPlayer\":%u,\"nativeMovement\":%u,\"nativeMovementVtable\":%u,\"nativeMovementId\":%u,",
        static_cast<unsigned>(locomotion.player),static_cast<unsigned>(locomotion.movement),locomotion.movementVtable,locomotion.movementId);
    std::fprintf(f,"\"shadowHeadAttachments\":%llu,\"shadowHeadRejected\":%llu,",
        static_cast<unsigned long long>(arms.shadowHeadAttachments),static_cast<unsigned long long>(arms.shadowHeadRejected));
    const auto dual=NativeDualKL2::Snapshot();
    std::fprintf(f,"\"nativePickupQueued\":%llu,\"nativePickupPending\":%s,\"nativePickupRequestedHand\":%u,\"nativePickupRequestTick\":%u,",
        static_cast<unsigned long long>(dual.pickupQueued),dual.pickupPending?"true":"false",dual.pickupRequestedHand,dual.pickupRequestTick);
    std::fprintf(f,"\"nativePickupRestoredRight\":%llu,",static_cast<unsigned long long>(dual.pickupRestored));
    std::fprintf(f,"\"nativeHandGuardKeptLeft\":%llu,\"nativeHandGuardRejectedRight\":%llu,\"nativeHandGuardCallerRva\":%u,\"nativeHandGuardSide\":%u,\"nativeHandGuardReference\":%u,\"nativeHandGuardDecision\":%u,",
        static_cast<unsigned long long>(dual.handGuardKeptLeft),static_cast<unsigned long long>(dual.handGuardRejectedRight),
        dual.handGuardCaller,dual.handGuardSide,dual.handGuardReference,dual.handGuardDecision);
    std::fprintf(f,"\"nativeDualReturns\":%llu,\"nativePickupApplied\":%llu,\"nativePickupRejected\":%llu,\"nativePickupHand\":%u,",
        static_cast<unsigned long long>(dual.returnTransfers),static_cast<unsigned long long>(dual.pickupApplied),
        static_cast<unsigned long long>(dual.pickupRejected),dual.pickupHand);

    const auto aim=NativeAimKL2::Snapshot();
    std::fprintf(f,"\"aimLaserInstalled\":%s,\"aimLaserEnabled\":%s,\"aimLaserQueries\":%llu,\"aimLaserHits\":%llu,\"aimLaserMisses\":%llu,"
        "\"aimLaserRejected\":%llu,\"aimLaserSelfRejected\":%llu,\"aimLaserThreadRejected\":%llu,\"aimLaserRateLimited\":%llu,\"aimLaserTick\":%u,\"aimLaserThread\":%u,",
        aim.installed?"true":"false",aimLaserEnabled?"true":"false",static_cast<unsigned long long>(aim.queries),static_cast<unsigned long long>(aim.hits),
        static_cast<unsigned long long>(aim.misses),static_cast<unsigned long long>(aim.rejected),static_cast<unsigned long long>(aim.selfRejected),
        static_cast<unsigned long long>(aim.threadRejected),static_cast<unsigned long long>(aim.rateLimited),aim.tick,aim.thread);
    std::fprintf(f,"\"aimTargetServiceEnabled\":%s,\"aimReticleTargetEnabled\":%s,",
        aim.enabled?"true":"false",aimReticleEnabled?"true":"false");
    std::fprintf(f,"\"nativeStanceKnown\":%s,\"nativeCrouched\":%s,\"nativeDualInstalled\":%s,\"nativeDualEnabled\":%s,\"nativeDualPinned\":%s,\"nativeDualEquipped\":%s,"
        "\"nativeDualPlayer\":%llu,\"nativeDualLeft\":%llu,\"nativeDualRight\":%llu,\"nativeDualTransfers\":%llu,\"nativeDualTransferRejected\":%llu,"
        "\"nativeDualRightSwitches\":%llu,\"nativeDualSwitchRejected\":%llu,\"nativeDualReason\":\"%s\","
        "\"nativeDualLeftFireAttempts\":%llu,\"nativeDualLeftFireRequests\":%llu,\"nativeDualLeftFireRejected\":%llu,\"nativeDualLeftTriggerReleases\":%llu,"
        "\"nativeDualLeftAmmoBefore\":%d,\"nativeDualLeftAmmoAfter\":%d,\"nativeDualLeftFireTick\":%u,\"nativeDualLeftFireMode\":%u,"
        "\"nativeDualLeftFireRateSeconds\":%.6f,\"nativeDualLeftFireReason\":\"%s\",",
        locomotion.stanceKnown?"true":"false",locomotion.crouched?"true":"false",dual.installed?"true":"false",dual.enabled?"true":"false",
        dual.pinned?"true":"false",dual.dualEquipped?"true":"false",static_cast<unsigned long long>(dual.player),
        static_cast<unsigned long long>(dual.left),static_cast<unsigned long long>(dual.right),static_cast<unsigned long long>(dual.transfers),
        static_cast<unsigned long long>(dual.transferRejected),static_cast<unsigned long long>(dual.rightSwitches),static_cast<unsigned long long>(dual.switchRejected),
        NativeDualKL2::ReasonName(dual.reason),static_cast<unsigned long long>(dual.leftFireAttempts),static_cast<unsigned long long>(dual.leftFireRequests),
        static_cast<unsigned long long>(dual.leftFireRejected),static_cast<unsigned long long>(dual.leftTriggerReleases),dual.leftAmmoBefore,dual.leftAmmoAfter,
        dual.leftFireTick,dual.leftFireMode,dual.leftFireRateSeconds,NativeDualKL2::ReasonName(dual.leftFireReason));
    std::fprintf(f,"\"nativeDualLeftTriggerHeld\":%s,\"nativeDualLeftTriggerBlocked\":%s,\"nativeDualLeftFireEligible\":%s,\"nativeDualLeftItemState\":%u,",
        dual.leftTriggerHeld?"true":"false",dual.leftTriggerBlocked?"true":"false",dual.leftFireEligible?"true":"false",dual.leftItemState);
    std::fprintf(f,"\"nativeDualControllerQualified\":%s,\"nativeDualController\":%llu,\"nativeDualControllerItem\":%llu,\"nativeDualControllerModel\":%llu,"
        "\"nativeDualControllerVtable\":%u,\"nativeDualControllerOwner\":%u,\"nativeDualControllerAlternateOwner\":%u,\"nativeDualControllerReject\":\"%s\",",
        dual.controllerQualified?"true":"false",static_cast<unsigned long long>(dual.controller),static_cast<unsigned long long>(dual.controllerItem),
        static_cast<unsigned long long>(dual.controllerModel),dual.controllerVtable,dual.controllerOwner,dual.controllerAlternateOwner,
        NativeDualKL2::ControllerRejectName(dual.controllerReject));
    std::fprintf(f,"\"nativeDualGameplayEpoch\":%u,\"nativeDualGameplayObservedEpoch\":%u,\"nativeDualGameplayActivationTick\":%u,"
        "\"nativeDualLeftInputTick\":%u,\"nativeDualGameplayReleaseRequired\":%s,",
        dual.gameplayEpoch,dual.gameplayObservedEpoch,dual.gameplayActivationTick,dual.leftInputTick,dual.gameplayReleaseRequired?"true":"false");
    std::fprintf(f,"\"nativeDualFilteredLeftFire\":%s,\"nativeDualFilteredInputFresh\":%s,\"nativeDualFilteredInputTick\":%u,",
        dual.filteredLeftFire?"true":"false",dual.filteredInputFresh?"true":"false",dual.filteredInputTick);
    std::fprintf(f,"\"nativeCoverKnown\":%s,\"nativeCovered\":%s,\"weaponControllerHand\":%u,\"handTransfers\":%llu,",
        locomotion.motionKnown?"true":"false",locomotion.covered?"true":"false",dual.pinned&&dual.left&&!dual.right?0u:arms.weaponHand,
        static_cast<unsigned long long>(arms.handTransfers));
    std::fprintf(f,"\"nativeCoverYawApplied\":%llu,\"nativeCoverDirectionApplied\":%llu,\"nativeCoverFacingApplied\":%llu,\"nativeCoverDirectionRejected\":%llu,",
        static_cast<unsigned long long>(locomotion.coverYawApplied),static_cast<unsigned long long>(locomotion.coverDirectionApplied),
        static_cast<unsigned long long>(locomotion.coverFacingApplied),static_cast<unsigned long long>(locomotion.coverDirectionRejected));
    std::fprintf(f,"\"nativeVaultAvailable\":%s,\"nativeVaultAttempts\":%llu,\"nativeVaultAccepted\":%llu,\"nativeVaultRejected\":%llu,",
        locomotion.vaultAvailable?"true":"false",static_cast<unsigned long long>(locomotion.vaultAttempts),
        static_cast<unsigned long long>(locomotion.vaultAccepted),static_cast<unsigned long long>(locomotion.vaultRejected));
    std::fprintf(f,"\"helicopterWalkActive\":%s,\"helicopterWalkSteps\":%llu,\"helicopterWalkRejected\":%llu,\"helicopterParent\":%u,\"helicopterCarrier\":%u,\"helicopterLocalPosition\":[%.3f,%.3f,%.3f],",
        locomotion.cabinActive?"true":"false",static_cast<unsigned long long>(locomotion.cabinSteps),static_cast<unsigned long long>(locomotion.cabinRejected),
        static_cast<unsigned>(locomotion.cabinParent),static_cast<unsigned>(locomotion.cabinCarrier),locomotion.cabinPosition[0],locomotion.cabinPosition[1],locomotion.cabinPosition[2]);
    std::fprintf(f,"\"helicopterCameraViews\":%llu,\"helicopterPairFollows\":%llu,\"helicopterPairRejected\":%llu,",
        static_cast<unsigned long long>(native.cabinViews),static_cast<unsigned long long>(native.cabinPairFollows),static_cast<unsigned long long>(native.cabinPairRejected));
    std::fprintf(f,"\"eyeLevelOffsetMm\":%d,",int(GetPrivateProfileIntW(L"VR",L"EyeLevelOffsetMm",-30,(std::wstring(folder)+L"vr.ini").c_str())));
    const auto room=NativeLocomotionKL2::RoomscaleStats();
    std::fprintf(f,"\"roomscaleRequests\":%llu,\"roomscaleCertificates\":%llu,\"roomscaleBlocked\":%llu,\"roomscaleQueries\":%llu,\"roomscaleMotion\":%llu,\"roomscaleRejected\":%llu,\"roomscaleLeanMetres\":%.4f,\"roomscaleStepMetres\":%.4f,",
        (unsigned long long)room.requests,(unsigned long long)room.certificates,(unsigned long long)room.blocked,(unsigned long long)room.queries,
        (unsigned long long)room.motion,(unsigned long long)room.rejected,room.leanMetres,room.stepMetres);
    std::fprintf(f,"\"roomscaleFade\":%.4f,",room.fade);
    std::fprintf(f,"\"roomscaleMode\":\"direct-tracking-surface-crossing\",");
    std::fprintf(f,"\"roomscalePenetratedQueries\":%llu,",(unsigned long long)room.penetrated);
    const auto fadeDiagnostic=NativeLocomotionKL2::RoomFade();
    std::fprintf(f,"\"roomscaleFadeReason\":%u,\"roomscaleFadePlaneSideMetres\":%.4f,\"roomscaleFadeCertificateErrorMetres\":%.4f,\"roomscaleFadeTarget\":%.4f,",
        fadeDiagnostic.reason,fadeDiagnostic.planeSideMetres,fadeDiagnostic.certificateErrorMetres,fadeDiagnostic.target);
    const auto obstacles=NativeAimKL2::WeaponCollisions();
    std::fprintf(f,"\"weaponObstacleRequests\":%llu,\"weaponObstacleQueries\":%llu,\"weaponObstacleContacts\":%llu,\"weaponObstacleApplied\":%llu,\"weaponObstacleRejected\":%llu,",
        (unsigned long long)obstacles.requests,(unsigned long long)obstacles.queries,(unsigned long long)obstacles.contacts,
        (unsigned long long)obstacles.applied,(unsigned long long)obstacles.rejected);
    std::fprintf(f,"\"weaponObstacleItem\":%u,\"weaponObstacleModel\":%u,\"weaponObstacleHand\":%u,\"weaponObstacleLastReject\":%u,\"weaponObstacleCorrectionMetres\":%.4f,",
        unsigned(obstacles.item),unsigned(obstacles.model),obstacles.hand,obstacles.lastReject,obstacles.correctionMetres);
    std::fprintf(f,"\"weaponObstacleMode\":\"soft-high-ready\",\"weaponObstacleLiftDegrees\":%.3f,",obstacles.liftDegrees);
    std::fprintf(f,"\"weaponObstacleDeepContactSamples\":%llu,",(unsigned long long)obstacles.occludedSamples);
    const auto eyeAnchor=NativeHandsKL2::EyeAnchor();
    std::fprintf(f,"\"eyeNeutralKnown\":%s,\"eyeLiveHeightMetres\":%.4f,\"eyeNeutralHeightMetres\":%.4f,\"eyeFilteredHeightMetres\":%.4f,\"eyeAnchorAgeMs\":%u,",
        eyeAnchor.neutralKnown?"true":"false",eyeAnchor.liveHeight,eyeAnchor.neutralHeight,eyeAnchor.filteredHeight,unsigned(GetTickCount()-eyeAnchor.tick));
    std::fprintf(f,"\"eyeRootMode\":\"%s\",\"eyeDrawRootDeltaMetres\":[%.4f,%.4f,%.4f],\"eyeLiveOffsetMetres\":[%.4f,%.4f,%.4f],\"eyeFilteredOffsetMetres\":[%.4f,%.4f,%.4f],",
        eyeAnchor.actorRoot?"actor":"draw",eyeAnchor.drawRootDelta[0],eyeAnchor.drawRootDelta[1],eyeAnchor.drawRootDelta[2],
        eyeAnchor.liveOffset[0],eyeAnchor.liveOffset[1],eyeAnchor.liveOffset[2],eyeAnchor.filteredOffset[0],eyeAnchor.filteredOffset[1],eyeAnchor.filteredOffset[2]);
    std::fprintf(f,"\"bodyIdleRootHeld\":%s,\"bodyIdleRootYCorrectionMetres\":%.4f,",eyeAnchor.idleRootHeld?"true":"false",eyeAnchor.idleRootYCorrection);
    const auto throwAnimation=NativeThrowableKL2::Animation();
    std::fprintf(f,"\"throwAnimationProfile\":%s,\"throwAnimationActive\":%s,\"throwAnimationAgeMs\":%u,",throwAnimation.profile?"true":"false",throwAnimation.active?"true":"false",unsigned(GetTickCount()-throwAnimation.tick));
    std::fprintf(f,"\"throwAnimationApplied\":%llu,\"throwAnimationReturn\":%llu,\"throwAnimationItem\":%u,\"throwAnimationAction\":%u,\"throwAnimationWeight\":%.4f,\"throwAnimationDeltaMetres\":%.4f,",
        (unsigned long long)throwAnimation.applied,(unsigned long long)throwAnimation.returned,unsigned(throwAnimation.item),unsigned(throwAnimation.action),throwAnimation.weight,throwAnimation.deltaMetres);
    const auto border=NativeCameraKL2::ShadowBorders();
    std::fprintf(f,"\"shadowBorderApplied\":%llu,\"shadowBorderRejected\":%llu,",static_cast<unsigned long long>(border.applied),static_cast<unsigned long long>(border.rejected));
    std::fprintf(f,"\"nativeLocomotionInstalled\":%s,\"nativeWalkScaled\":%llu,\"nativeCrouchScaled\":%llu,\"nativeRunScaled\":%llu,\"nativeRawHorizontalSpeed\":%.3f,\"nativeScaledHorizontalSpeed\":%.3f,",
        locomotion.installed?"true":"false",static_cast<unsigned long long>(locomotion.walkApplied),
        static_cast<unsigned long long>(locomotion.crouchApplied),static_cast<unsigned long long>(locomotion.runApplied),locomotion.rawSpeed,locomotion.scaledSpeed);
    const auto menuControls=NativeMenuControlsKL2::Snapshot();
    std::fprintf(f,"\"nativeMenuControlsInstalled\":%s,\"nativeMenuControlsReady\":%s,\"nativeMenuQueued\":%llu,"
        "\"nativeMenuReadyFrames\":%llu,\"nativeMenuQueueFull\":%llu,\"vrCalibrationAck\":%ld,"
        "\"vrCalibrationHeadTrackingXYZMetres\":[%.5f,%.5f,%.5f],",
        menuControls.installed?"true":"false",menuControls.ready?"true":"false",
        static_cast<unsigned long long>(menuControls.queued),static_cast<unsigned long long>(menuControls.readyFrames),
        static_cast<unsigned long long>(menuControls.full),calibratedReferenceAck.load(),
        calibratedTrackingPosition[0].load(),calibratedTrackingPosition[1].load(),calibratedTrackingPosition[2].load());
    std::fprintf(f,"\"nativeLensCalls\":%llu,\"nativeLensFinalNeutralized\":%llu,\"nativeLensSmearNeutralized\":%llu,"
        "\"nativeLensIdentity\":%llu,\"nativeLensInactive\":%llu,\"nativeLensRejected\":%llu,"
        "\"nativeLensBackendRejected\":%llu,\"nativeLensShaderRejected\":%llu,\"nativeLensConstantRejected\":%llu,"
        "\"nativeLensSetupRejected\":%llu,\"nativeLensRestoreFailures\":%llu,\"nativeLensLastShaderBytes\":%u,"
        "\"nativeLensFinalOriginalZW\":[%.6f,%.6f],\"nativeLensSmearOriginalZW\":[%.6f,%.6f],",
        static_cast<unsigned long long>(postprocess.lensCalls),static_cast<unsigned long long>(postprocess.finalLensNeutralized),
        static_cast<unsigned long long>(postprocess.smearLensNeutralized),static_cast<unsigned long long>(postprocess.lensIdentity),
        static_cast<unsigned long long>(postprocess.lensInactive),static_cast<unsigned long long>(postprocess.lensRejected),
        static_cast<unsigned long long>(postprocess.lensBackendRejected),static_cast<unsigned long long>(postprocess.lensShaderRejected),
        static_cast<unsigned long long>(postprocess.lensConstantRejected),static_cast<unsigned long long>(postprocess.lensSetupRejected),
        static_cast<unsigned long long>(postprocess.lensRestoreFailures),postprocess.lastLensShaderBytes,
        postprocess.finalLensOriginalZW[0],postprocess.finalLensOriginalZW[1],postprocess.smearLensOriginalZW[0],postprocess.smearLensOriginalZW[1]);
    std::fprintf(f,"\"nativeHudViewport\":[%u,%u],\"nativeHudTarget\":[%u,%u],\"nativeHudScaledTargets\":%llu,",
        hud.lastViewportWidth,hud.lastViewportHeight,hud.lastTargetWidth,hud.lastTargetHeight,
        static_cast<unsigned long long>(hud.scaledTargets));
    std::fprintf(f,"\"nativeCameraEyePosition\":[%.3f,%.3f,%.3f],"
        "\"nativeWeaponRenderedMuzzleCaptured\":%llu,\"nativeWeaponRenderedMuzzleRejected\":%llu,"
        "\"nativeWeaponPendingMuzzleTracked\":%llu,\"nativeWeaponPendingMuzzleConsumed\":%llu,"
        "\"nativeWeaponPendingMuzzleRestored\":%llu,\"nativeWeaponPendingMuzzleChanged\":%llu,",
        native.lastPosition[0],native.lastPosition[1],native.lastPosition[2],
        static_cast<unsigned long long>(weapon.renderedMuzzleCaptured),static_cast<unsigned long long>(weapon.renderedMuzzleRejected),
        static_cast<unsigned long long>(weapon.pendingMuzzleTracked),static_cast<unsigned long long>(weapon.pendingMuzzleConsumed),
        static_cast<unsigned long long>(weapon.pendingMuzzleRestored),static_cast<unsigned long long>(weapon.pendingMuzzleChanged));
    std::fprintf(f,"\"nativeMuzzleFlashInstalled\":%s,\"nativeMuzzleFlashAligned\":%llu,",weapon.muzzleFlashInstalled?"true":"false",static_cast<unsigned long long>(weapon.muzzleFlashAligned));
    std::fprintf(f,"\"nativeBodyHeadAligned\":%llu,\"nativeBodyHeadAlignRejected\":%llu,"
        "\"nativeBodyHeadShiftMetres\":[%.4f,%.4f],\"nativeBodyHeadErrorMetres\":[%.4f,%.4f,%.4f],",
        static_cast<unsigned long long>(body.headAligned),static_cast<unsigned long long>(body.headAlignRejected),
        body.headShiftMetres[0],body.headShiftMetres[1],
        body.headErrorMetres[0],body.headErrorMetres[1],body.headErrorMetres[2]);
    std::fprintf(f,"\"nativeWeaponLocalFireCalls\":%llu,\"nativeWeaponFirePassthrough\":%llu,\"nativeWeaponOriginRestored\":%llu,",
        static_cast<unsigned long long>(weapon.localFireCalls),static_cast<unsigned long long>(weapon.firePassthrough),
        static_cast<unsigned long long>(weapon.nativeOriginRestored));
    std::fprintf(f,"\"nativeRecoilBodyHeld\":%llu,\"nativeRecoilBodyActive\":%s,\"nativeHandRecoilApplied\":[%llu,%llu],",
        static_cast<unsigned long long>(arms.recoilBodyHeld),arms.recoilBodyActive?"true":"false",
        static_cast<unsigned long long>(arms.handRecoilApplied[0]),static_cast<unsigned long long>(arms.handRecoilApplied[1]));
    std::fprintf(f,"\"headPositionMm\":%u,\"nativeRecoilAnchorCalls\":%llu,\"nativeRecoilAnchorHeld\":%llu,"
        "\"nativeRecoilAnchorShiftMetres\":[%.4f,%.4f,%.4f],"
        "\"nativeShaderProjectionChecks\":%llu,\"nativeShaderProjectionMatches\":%llu,\"nativeShaderProjectionMismatches\":%llu,"
        "\"nativeShaderProjectionError\":%.7f,",
        settings.maxLeanMm,static_cast<unsigned long long>(arms.recoilAnchorCalls),static_cast<unsigned long long>(arms.recoilAnchorHeld),
        arms.recoilAnchorShiftMetres[0],arms.recoilAnchorShiftMetres[1],arms.recoilAnchorShiftMetres[2],
        static_cast<unsigned long long>(native.shaderProjectionChecks),static_cast<unsigned long long>(native.shaderProjectionMatches),
        static_cast<unsigned long long>(native.shaderProjectionMismatches),native.lastShaderProjectionError);
    std::fprintf(f,"\"nativeShaderProjectionQualified\":%s,\"nativeShaderProjectionSpecialSkipped\":%llu,",
        native.shaderProjectionQualified?"true":"false",static_cast<unsigned long long>(native.shaderProjectionSpecialSkipped));
    std::fprintf(f,"\"nativeOriginalProjectionEnabled\":%s,\"nativeShaderProjectionDiagnosticEnabled\":%s,",
        native.originalProjectionEnabled?"true":"false",native.shaderProjectionDiagnosticEnabled?"true":"false");
    const auto writeCounter=[&](const char* name,std::uint64_t value) {
        std::fprintf(f,"\"%s\":%llu,",name,static_cast<unsigned long long>(value));
    };
    const auto writeUnsignedArray=[&](const char* name,const auto& values) {
        std::fprintf(f,"\"%s\":[",name);bool comma=false;
        for(auto value:values){std::fprintf(f,"%s%llu",comma?",":"",static_cast<unsigned long long>(value));comma=true;}
        std::fprintf(f,"],");
    };
    std::fprintf(f,"\"nativePostDeviceHooksInstalled\":%s,",postprocess.deviceHooksInstalled?"true":"false");
    writeCounter("sharedCentres",native.sharedCentres);
    writeCounter("centreHeightFallbacks",native.centreHeightFallbacks);
    writeCounter("centreOffsetFallbacks",native.centreOffsetFallbacks);
    constexpr const char* anchorFields[]={"anchorProfileFail","anchorPlayerFail","anchorCameraFail",
        "anchorTypeFail","anchorLinkFail","anchorWorldFail","anchorPositionFail","anchorCabinFail",
        "anchorCentreFail","anchorYawFail","anchorStableFail"};
    static_assert(sizeof(anchorFields)/sizeof(*anchorFields)==sizeof(native.anchorReasons)/sizeof(*native.anchorReasons));
    for(unsigned i=0;i<sizeof(anchorFields)/sizeof(*anchorFields);++i)writeCounter(anchorFields[i],native.anchorReasons[i]);
    writeCounter("nativePostDeviceHookAttempts",postprocess.deviceHookAttempts);
    writeCounter("nativePostDeviceHookFailures",postprocess.deviceHookFailures);
    writeCounter("nativePostDeviceObserveRejected",postprocess.deviceObserveRejected);
    writeUnsignedArray("nativePostDeviceDraws",postprocess.deviceDraws);
    writeCounter("nativePostDeviceNestedDraws",postprocess.deviceNestedDraws);
    writeCounter("nativePostDeviceInactive",postprocess.deviceInactive);
    writeCounter("nativePostDeviceBackendRejected",postprocess.deviceBackendRejected);
    writeCounter("nativeHeadNegativeEntryHits",arms.headNegativeEntryHits);
    std::fprintf(f,"\"nativeMeshWindowFastPath\":%s,",weapon.meshWindowFastPath?"true":"false");
    std::fprintf(f,"\"nativeStereoPathReused\":%llu,",static_cast<unsigned long long>(arms.stereoPathReused));
    std::fprintf(f,"\"nativeArmsGpuPaletteReused\":%llu,",static_cast<unsigned long long>(arms.gpuPaletteReused));
    std::fprintf(f,"\"nativeHeadBinderFastPath\":%s,",arms.headBinderFastPath?"true":"false");
    writeCounter("nativeForeignPaletteRejected",arms.foreignPaletteRejected);
    writeCounter("nativePostDeviceNoShader",postprocess.deviceNoShader);
    writeCounter("nativePostDeviceShaderErrors",postprocess.deviceShaderErrors);
    writeCounter("nativePostDeviceUnknownShaderDraws",postprocess.deviceUnknownShaderDraws);
    std::fprintf(f,"\"nativePostFastPath\":%s,",postprocess.fastPath?"true":"false");
    writeCounter("nativePostBackendChecks",postprocess.backendChecks);
    writeCounter("nativePostBackendChecksAvoided",postprocess.backendChecksAvoided);
    writeCounter("nativePostDeviceFinalMatched",postprocess.deviceFinalMatched);
    writeCounter("nativePostDeviceSmearMatched",postprocess.deviceSmearMatched);
    writeCounter("nativePostDeviceHistoryMatched",postprocess.deviceHistoryMatched);
    writeCounter("nativePostDeviceCensorMatched",postprocess.deviceCensorMatched);
    writeCounter("nativePostDeviceCensorNeutralized",postprocess.deviceCensorNeutralized);
    std::fprintf(f,"\"nativeOutputHookInstalled\":%s,\"nativeOutputBuffer\":[%u,%u],\"nativeOutputRect\":[%d,%d,%d,%d],",
        postprocess.outputHookInstalled?"true":"false",postprocess.lastOutput.width,postprocess.lastOutput.height,
        postprocess.lastOutput.destination.left,postprocess.lastOutput.destination.top,
        postprocess.lastOutput.destination.right,postprocess.lastOutput.destination.bottom);
    writeCounter("nativeOutputHookFailures",postprocess.outputHookFailures);
    writeCounter("nativeOutputObserved",postprocess.outputObserved);
    writeCounter("nativeOutputAccepted",postprocess.outputAccepted);
    writeCounter("nativeOutputRejected",postprocess.outputRejected);
    writeCounter("nativeOutputFovApplied",outputFovApplied.load());
    writeCounter("nativeOutputFovRejected",outputFovRejected.load());
    std::fprintf(f,"\"nativePostCensorOriginalYZ\":[%.9g,%.9g],",postprocess.censorOriginalYZ[0],postprocess.censorOriginalYZ[1]);
    writeCounter("nativePostDeviceFinalNeutralized",postprocess.deviceFinalNeutralized);
    writeCounter("nativePostDeviceSmearNeutralized",postprocess.deviceSmearNeutralized);
    writeCounter("nativePostDeviceHistorySkipped",postprocess.deviceHistorySkipped);
    writeCounter("nativePostDeviceLensIdentity",postprocess.deviceLensIdentity);
    writeCounter("nativePostDeviceConstantRejected",postprocess.deviceConstantRejected);
    writeCounter("nativePostDeviceTextureRejected",postprocess.deviceTextureRejected);
    writeCounter("nativePostDeviceSetupRejected",postprocess.deviceSetupRejected);
    writeCounter("nativePostDeviceRestoreFailures",postprocess.deviceRestoreFailures);
    writeCounter("nativePostShaderCacheHits",postprocess.shaderCacheHits);
    writeCounter("nativePostShaderCacheMisses",postprocess.shaderCacheMisses);
    writeCounter("nativePostShaderCacheEvictions",postprocess.shaderCacheEvictions);
    writeCounter("nativePostShaderCacheClears",postprocess.shaderCacheClears);
    writeCounter("nativePostShaderCacheCount",postprocess.shaderCacheCount);
    writeCounter("nativePostLastShaderBytes",postprocess.lastDeviceShaderBytes);
    writeCounter("nativePostLastShaderFingerprint",postprocess.lastDeviceShaderFingerprint);
    writeUnsignedArray("nativePostUnknownShaderSizes",postprocess.unknownShaderSizes);
    writeUnsignedArray("nativePostUnknownShaderSizeCounts",postprocess.unknownShaderSizeCounts);
    writeCounter("nativePostUnknownShaderSizeOverflow",postprocess.unknownShaderSizeOverflow);
    const auto writeArray=[&](const char* name,const float* values,unsigned count) {
        std::fprintf(f,"\"%s\":[",name);for(unsigned n=0;n<count;++n)std::fprintf(f,"%s%.7g",n?",":"",values[n]);
        std::fprintf(f,"],");
    };
    writeArray("nativeShaderRows",native.lastShaderRows,16);
    writeCounter("settledSocketAcquisitions",weapon.settledSocketAcquisitions);
    writeCounter("nativeWeaponGripRecoilEvaluated",weapon.gripRecoilEvaluated);
    writeCounter("nativeWeaponNegativeMeshHits",weapon.negativeMeshHits);
    writeCounter("dispatchWaitUs",stereoFence.waitUs);
    writeCounter("visibilityOverlapMode",NativeStereoFenceKL2::ActiveOverlap());
    writeCounter("visibilitySplits",stereoFence.splits);
    writeCounter("visibilityVerified",NativeStereoFenceKL2::verified.load());
    writeCounter("visibilityMismatches",NativeStereoFenceKL2::mismatches.load());
    writeCounter("visibilityParallelUs",stereoFence.parallelUs);
    writeCounter("visibilityTailUs",stereoFence.tailUs);
    writeCounter("visibilityBeforeBuildUs",stereoFence.beforeBuildUs);
    writeCounter("visibilityFrozenCopies",NativeCameraKL2::FrozenCopies());
    writeCounter("dispatchGaps",stereoFence.gaps);
    writeCounter("dispatchGapUs",stereoFence.gapUs);
    writeCounter("dispatchProducerCpuUs",stereoFence.producerCpuUs);
    const auto renderReads=RenderReadKL2::Snapshot();
    writeCounter("drawReadMode",RenderReadKL2::active.load());
    const auto producer=NativeProducerKL2::Snapshot();
    writeCounter("pacingMode",NativeProducerKL2::activePacing.load());
    writeCounter("pacingRadix",producer.radix);
    writeCounter("pacingSortTicks",producer.sortTicks);
    writeCounter("producerMode",NativeProducerKL2::active.load());
    writeCounter("producerAvailable",NativeProducerKL2::available.load());
    writeCounter("shared9ReservationLeft",vr.reservationLeft);
    writeCounter("shared9ReservationRight",vr.reservationRight);
    writeCounter("shared9GuardedReady",vr.guardedReady);
    writeCounter("shared9SlotContention",vr.slotContention);
    writeCounter("shared9AllWriting",vr.allWriting);
    writeCounter("shared9AllReading",vr.allReading);
    writeCounter("shared9MixedOccupancy",vr.mixedOccupancy);
    writeCounter("shared9OtherOccupancy",vr.otherOccupancy);
    writeCounter("nativeStereoMissSession",stereoMissSession.load());
    writeCounter("nativeStereoMissSurface",stereoMissSurface.load());
    writeCounter("nativeStereoMissPose",stereoMissPose.load());
    writeCounter("nativeStereoMissLeftCapture",stereoMissCapture[0].load());
    writeCounter("nativeStereoMissRightCapture",stereoMissCapture[1].load());
    writeCounter("bullpupHandleDraws",BullpupBoltKL2::handle.draws.load());
    writeCounter("bullpupHandleFailures",BullpupBoltKL2::handle.failures.load());
    writeCounter("type88HandleDraws",Type88BoltKL2::handle.draws.load());
    writeCounter("type88HandleFailures",Type88BoltKL2::handle.failures.load());
    writeCounter("type88CloseDraws",Type88BoltKL2::handle.detailedDraws.load());
    writeCounter("type88OtherMeshes",Type88BoltKL2::handle.unmatched.load());
    writeCounter("type88LastVertices",Type88BoltKL2::handle.lastVertices.load());
    writeCounter("type88LastTriangles",Type88BoltKL2::handle.lastTriangles.load());
    writeCounter("producerPoses",producer.poses);
    writeCounter("producerPoseChecks",producer.poseChecks);
    writeCounter("producerRotate",producer.directions);
    writeCounter("producerTranslate",producer.points);
    writeCounter("producerSorts",producer.sorts);
    writeCounter("producerSorted",producer.sorted);
    writeCounter("producerChecked",producer.checked);
    writeCounter("producerWalkChecked",producer.walkChecked);
    writeCounter("producerTies",producer.ties);
    writeCounter("producerEntries",producer.entries);
    writeCounter("producerErrors",producer.errors);
    writeCounter("producerReads",producer.reads);
    writeCounter("producerPrimed",producer.primed);
    writeCounter("producerDirect",producer.direct);
    writeCounter("producerCompared",producer.compared);
    writeCounter("producerProbes",NativeStereoFenceKL2::Detail::idleProbes.load());
    writeCounter("producerPolled",NativeStereoFenceKL2::Detail::idlePublished.load());
    const auto materials=NativeMaterialKL2::Snapshot();
    writeCounter("materialAvailable",NativeMaterialKL2::available.load());
    writeCounter("materialMode",NativeMaterialKL2::active.load());
    writeCounter("materialArrays",materials.arrays);
    writeCounter("materialChecked",materials.checked);
    writeCounter("materialGroups",materials.groups);
    writeCounter("materialVerified",materials.verified);
    writeCounter("materialSaved",materials.saved);
    writeCounter("materialErrors",materials.errors);
    writeCounter("queueMode",RenderReadKL2::queueActive.load());
    const auto dispatchOpt=RenderDispatchKL2::Snapshot();
    writeCounter("dispatchOptMode",RenderDispatchKL2::active.load());
    writeCounter("dispatchOptJoint",dispatchOpt.joint);
    writeCounter("dispatchOptMatrix",dispatchOpt.matrix);
    writeCounter("dispatchOptMatrixChecked",dispatchOpt.matrixChecked);
    writeCounter("dispatchOptMatrixSaved",dispatchOpt.matrixSaved);
    writeCounter("dispatchOptJointChecked",dispatchOpt.jointChecked);
    writeCounter("dispatchOptJointSaved",dispatchOpt.jointSaved);
    writeCounter("dispatchOptSlotHits",dispatchOpt.slotHits);
    writeCounter("dispatchOptSlotChecks",dispatchOpt.slotChecks);
    writeCounter("dispatchOptPolls",dispatchOpt.polls);
    writeCounter("dispatchOptReady",dispatchOpt.ready);
    writeCounter("dispatchOptMapped",dispatchOpt.mapped);
    writeCounter("dispatchOptBytes",dispatchOpt.bytes);
    writeCounter("dispatchOptChecked",dispatchOpt.checked);
    writeCounter("dispatchOptHead",dispatchOpt.head);
    writeCounter("dispatchOptHeadChecked",dispatchOpt.headChecked);
    writeCounter("dispatchOptErrors",dispatchOpt.errors);
    writeCounter("queueCross",renderReads.cross);
    writeCounter("queueKeys",renderReads.frames);
    writeCounter("queueCompared",renderReads.compared);
    writeCounter("queueStale",renderReads.stale);
    writeCounter("queueLenses",renderReads.lenses);
    writeCounter("queueLensChecked",renderReads.lensChecked);
    writeCounter("queueLensMismatch",renderReads.lensMismatch);
    writeCounter("submissionMode",RenderReadKL2::submissionActive.load());
    writeCounter("submissionScene",renderReads.scene);
    writeCounter("submissionWide",renderReads.wide);
    writeCounter("submissionBatched",RenderCountersKL2::flushed.load());
    const auto vertexColours=NativeColourKL2::Snapshot();
    writeCounter("colourCalls",vertexColours.calls);
    writeCounter("colourChecked",vertexColours.checked);
    writeCounter("colourSkipped",vertexColours.skipped);
    writeCounter("colourMismatch",vertexColours.different);
    writeCounter("drawReadWindows",renderReads.windows);
    writeCounter("drawReadEligible",renderReads.reads);
    writeCounter("drawReadPrimed",renderReads.primed);
    writeCounter("drawReadRejected",renderReads.rejected);
    writeCounter("drawReadDirect",renderReads.direct);
    writeCounter("drawReadChecked",renderReads.checked);
    writeCounter("drawReadDifferent",renderReads.different);
    writeCounter("drawReadFaults",renderReads.faults);
    writeCounter("worldPreparationMode",weapon.preparationMode);
    writeCounter("worldPreparationEffective",weapon.preparationEffective);
    writeCounter("worldPreparationQualified",weapon.preparationQualified);
    writeCounter("preparedBasis",weapon.preparedBasis);
    writeCounter("preparedAcrossEyes",weapon.preparedAcrossEyes);
    writeCounter("preparedMiss",weapon.preparedMiss);
    writeCounter("preparedUnrelated",weapon.preparedUnrelated);
    writeCounter("preparedEntry",weapon.preparedEntry);
    writeCounter("verifiedBasis",weapon.verifiedBasis);
    writeCounter("verifiedUnrelated",weapon.verifiedUnrelated);
    writeCounter("preparationErrors",weapon.preparationErrors);
    writeCounter("rigidInnerWorldBypassed",weapon.rigidInnerWorldBypassed);
    std::fprintf(f,"\"nativeIdentityWorldQualified\":%s,",weapon.identityWorldQualified?"true":"false");
    writeCounter("nativeIdentityWorldBypassed",weapon.identityWorldBypassed);
    std::fprintf(f,"\"nativeWeaponMeshFastPath\":%s,",weapon.meshFastPath?"true":"false");
    std::fprintf(f,"\"nativeNearbyOriginConfigured\":%s,",weapon.nativeNearbyOriginConfigured?"true":"false");
    std::fprintf(f,"\"nativeNearbyOriginMode\":%u,",weapon.nativeNearbyOriginMode);
    writeCounter("nativeNearbyOriginApplied",weapon.nativeNearbyOriginApplied);
    writeCounter("nativeNearbyOriginRejected",weapon.nativeNearbyOriginRejected);
    writeCounter("nativeWeaponLatePlayerTargetRestored",weapon.latePlayerTargetRestored);
    writeCounter("nativeWeaponLateEntityTargetRestored",weapon.lateEntityTargetRestored);
    writeCounter("nativeWeaponGripRecoilHeld",weapon.gripRecoilHeld);
    writeCounter("nativeWeaponGripRecoilBypassed",weapon.gripRecoilBypassed);
    writeCounter("nativeWeaponGripRecoilResets",weapon.gripRecoilResets);
    writeArray("nativeWeaponGripRawDeltaMetres",weapon.gripRawDeltaMetres,2);
    writeArray("nativeWeaponGripRawDeltaDegrees",weapon.gripRawDeltaDegrees,2);
    writeArray("nativeWeaponGripRenderedDeltaMetres",weapon.gripRenderedDeltaMetres,2);
    writeArray("nativeWeaponGripRenderedDeltaDegrees",weapon.gripRenderedDeltaDegrees,2);
    writeArray("nativeExpectedShaderRows",native.lastExpectedShaderRows,16);
    std::fprintf(f,"\"nativeShaderSpecial\":%s,\"nativeShaderSpecialScale\":%.7g,\"nativeShaderDistanceBias\":%.7g,",
        native.lastShaderSpecial?"true":"false",native.lastShaderSpecialScale,native.lastShaderDistanceBias);
    const auto visual=NativeWeaponKL2::SnapshotVisualDiagnostics();
    std::fprintf(f,"\"nativeWeaponVisualEvent\":%llu,\"nativeWeaponVisualEventTick\":%u,"
        "\"nativeWeaponPostFireGripDelta\":[%.5f,%.3f],\"nativeWeaponCpuLocalDelta\":[%.5f,%.3f],"
        "\"nativeWeaponCpuPoseValid\":[%s,%s],",
        static_cast<unsigned long long>(visual.eventSerial),visual.eventTick,
        visual.postFireMaxGripMetres,visual.postFireMaxGripDegrees,visual.cpuLocalDeltaMetres,visual.cpuLocalDeltaDegrees,
        visual.cpuBeforeValid?"true":"false",visual.cpuAfterValid?"true":"false");
    const auto writeVisual=[&](const char* name,const NativeWeaponKL2::VisualSample& sample) {
        std::fprintf(f,"\"%s\":{\"valid\":%s,\"player\":%lu,\"weapon\":%lu,\"hand\":%d,\"tick\":%u,\"ack\":%u,\"pair\":%llu,",
            name,sample.valid?"true":"false",static_cast<unsigned long>(sample.player),static_cast<unsigned long>(sample.weapon),
            sample.hand,sample.tick,sample.recenterAck,static_cast<unsigned long long>(sample.pairId));
        writeArray("muzzle",sample.muzzle,3);writeArray("aim",sample.aim,3);
        writeArray("markerForward",sample.markerForward,3);writeArray("markerUp",sample.markerUp,3);writeArray("markerRight",sample.markerRight,3);
        writeArray("markerAimDot",sample.markerAimDot,3);writeArray("gripPositionMetres",sample.gripPositionMetres,3);
        std::fprintf(f,"\"physicalHand\":%u,\"palmsKnown\":%s,\"rigModel\":%lu,\"rigRest\":%lu,\"canonical\":%s,",
            sample.physicalHand,sample.palmsKnown?"true":"false",static_cast<unsigned long>(sample.rigModel),
            static_cast<unsigned long>(sample.rigRest),sample.canonical?"true":"false");
        writeArray("leftPalmPositionMetres",sample.palmPositionMetres[0],3);writeArray("rightPalmPositionMetres",sample.palmPositionMetres[1],3);
        writeArray("palmMappingPositionMetres",sample.palmMappingPositionMetres,3);writeArray("palmMappingBasisFUR",sample.palmMappingBasisFUR,9);
        writeArray("canonicalGripPositionMetres",sample.canonicalGripPositionMetres,3);writeArray("sourcePalmPositionMetres",sample.sourcePalmPositionMetres,3);
        writeArray("sourcePalmBasisFUR",sample.sourcePalmBasisFUR,9);writeArray("targetPalmBasisFUR",sample.targetPalmBasisFUR,9);
        std::fprintf(f,"\"gripBasisFUR\":[");for(unsigned n=0;n<9;++n)std::fprintf(f,"%s%.7g",n?",":"",sample.gripBasisFUR[n]);
        std::fprintf(f,"]},");
    };
    writeVisual("nativeWeaponVisualLeft",visual.latest[0]);writeVisual("nativeWeaponVisualRight",visual.latest[1]);
    writeVisual("nativeWeaponVisualAtFire",visual.atFire);writeVisual("nativeWeaponVisualAfterFire",visual.firstAfterFire);
    const auto parts=NativeWeaponKL2::SnapshotPartDiagnostics();
    std::fprintf(f,"\"nativeWeaponParts\":[");bool firstPart=true;
    for(const auto& part:parts.parts)if(part.entry&&part.shotTick) {
        std::fprintf(f,"%s{\"entry\":%lu,\"geometry\":%lu,\"weapon\":%lu,\"tick\":%u,\"shotTick\":%u,",
            firstPart?"":",",static_cast<unsigned long>(part.entry),static_cast<unsigned long>(part.geometry),
            static_cast<unsigned long>(part.weapon),part.tick,part.shotTick);firstPart=false;
        const float deltas[]={part.rawMetres,part.rawDegrees,part.renderedMetres,part.renderedDegrees};
        writeArray("maxDeltaRawMetresDegreesRenderedMetresDegrees",deltas,4);
        writeArray("beforeRaw",part.beforeRaw,12);writeArray("peakRaw",part.peakRaw,12);writeArray("beforeRendered",part.beforeRendered,12);
        std::fprintf(f,"\"peakRendered\":[");for(unsigned n=0;n<12;++n)std::fprintf(f,"%s%.7g",n?",":"",part.peakRendered[n]);
        std::fprintf(f,"]}");
    }
    std::fprintf(f,"],");
    std::fprintf(f,"\"stableFirstPersonRequested\":%s,\"bodyFaceViewRequested\":%s,\"directVRTurn\":%s,"
      "\"nativeBodyYawDegrees\":%.3f,\"nativeBodyCorrectionDegrees\":%.3f,\"nativeBodyRawTorsoYawDegrees\":%.3f,"
      "\"nativeBodyAnimationYawDegrees\":%.3f,",
      settings.stableFirstPerson?"true":"false",settings.bodyFaceView?"true":"false",settings.directVRTurn?"true":"false",
      body.yawDegrees,body.correctionDegrees,body.rawTorsoYawDegrees,body.animationYawDegrees);
    std::fprintf(f,"\"nativeStableViews\":%llu,\"nativeStableCrouched\":%s,\"nativeStableHeightMetres\":%.3f,"
      "\"nativeHudIndexedCalls\":%llu,\"nativeHudGenericCandidates\":%llu,\"nativeHudGenericUploads\":%llu,"
      "\"nativeHudCallerRejected\":%llu,\"nativeHudCameraRejected\":%llu,\"nativeHudConstantsRejected\":%llu,"
      "\"nativeHudViewportRejected\":%llu,\"nativeHudBufferRejected\":%llu,\"nativeHudProvenanceRejected\":%llu,"
      "\"nativeHudDepthRejected\":%llu,\"nativeHudGeometryRejected\":%llu,\"nativeHudShadowCaptured\":%llu,"
      "\"nativeHudShadowRejected\":%llu,\"nativeHudShadowMisses\":%llu,\"nativeHudScissorAdjusted\":%llu,"
      "\"nativeHudRestoreFailures\":%llu,\"nativeHudLastCaller\":%lu,\"nativeHudLastWriter\":%lu,\"nativeHudLastStride\":%u,"
      "\"nativeHistoryInactive\":%llu,\"nativeHistoryBackendRejected\":%llu,\"nativeHistoryShaderRejected\":%llu,"
      "\"nativeHistoryTextureRejected\":%llu,\"nativeHistoryConstantRejected\":%llu,\"nativeHistorySetupRejected\":%llu,",
      static_cast<unsigned long long>(native.stableViews),native.stableCrouched?"true":"false",native.stableHeightMetres,
      static_cast<unsigned long long>(hud.indexedCalls),static_cast<unsigned long long>(hud.genericCandidates),
      static_cast<unsigned long long>(hud.genericUploads),static_cast<unsigned long long>(hud.callerRejected),
      static_cast<unsigned long long>(hud.cameraRejected),static_cast<unsigned long long>(hud.constantsRejected),
      static_cast<unsigned long long>(hud.viewportRejected),static_cast<unsigned long long>(hud.bufferRejected),
      static_cast<unsigned long long>(hud.provenanceRejected),static_cast<unsigned long long>(hud.depthRejected),
      static_cast<unsigned long long>(hud.geometryRejected),static_cast<unsigned long long>(hud.shadowCaptured),
      static_cast<unsigned long long>(hud.shadowRejected),static_cast<unsigned long long>(hud.shadowMisses),
      static_cast<unsigned long long>(hud.scissorAdjusted),static_cast<unsigned long long>(hud.restoreFailures),
      static_cast<unsigned long>(hud.lastCaller),static_cast<unsigned long>(hud.lastWriter),hud.lastStride,
      static_cast<unsigned long long>(postprocess.inactive),static_cast<unsigned long long>(postprocess.backendRejected),
      static_cast<unsigned long long>(postprocess.shaderRejected),static_cast<unsigned long long>(postprocess.textureRejected),
      static_cast<unsigned long long>(postprocess.constantRejected),static_cast<unsigned long long>(postprocess.setupRejected));
    std::fprintf(f,"\"nativeWeaponFireCalls\":%llu,\"nativeWeaponFireTracked\":%llu,\"nativeWeaponFireRejected\":%llu,"
      "\"nativeWeaponAttachmentCalls\":%llu,\"nativeWeaponAttachmentTracked\":%llu,\"nativeWeaponTargetRestored\":%llu,"
      "\"nativeWeaponTargetRestoreRejected\":%llu,\"nativeWeaponLastFireReject\":%u,\"nativeWeaponShotOrigin\":[%.3f,%.3f,%.3f],"
      "\"nativeWeaponShotDirection\":[%.5f,%.5f,%.5f],\"nativeHeadAttachmentInstalled\":%s,"
      "\"nativeHeadAttachmentCalls\":%llu,\"nativeHeadAttachmentHidden\":%llu,\"nativeHeadAttachmentLastReject\":%u,"
      "\"nativeHeadAttachmentRole\":%u,\"nativeHeadAttachmentCount\":%u,\"nativeHeadAttachmentRoot\":%lu,",
      static_cast<unsigned long long>(weapon.fireCalls),static_cast<unsigned long long>(weapon.fireTracked),
      static_cast<unsigned long long>(weapon.fireRejected),static_cast<unsigned long long>(weapon.attachmentCalls),
      static_cast<unsigned long long>(weapon.attachmentTracked),static_cast<unsigned long long>(weapon.targetRestored),
      static_cast<unsigned long long>(weapon.targetRestoreRejected),weapon.lastFireReject,
      weapon.shotOrigin[0],weapon.shotOrigin[1],weapon.shotOrigin[2],
      weapon.shotDirection[0],weapon.shotDirection[1],weapon.shotDirection[2],arms.headAttachmentInstalled?"true":"false",
      static_cast<unsigned long long>(arms.headAttachmentCalls),static_cast<unsigned long long>(arms.headAttachmentHidden),
      arms.headAttachmentLastReject,arms.headAttachmentRole,arms.headAttachmentCount,static_cast<unsigned long>(arms.headAttachmentRoot));
    std::fprintf(f,"\"barrelAimConfigured\":%s,\"barrelAimDraws\":%llu,\"barrelAimFallbackDraws\":%llu,\"debugAimRay\":%s,",
        weapon.barrelAimConfigured?"true":"false",static_cast<unsigned long long>(weapon.barrelAimDraws),
        static_cast<unsigned long long>(weapon.barrelAimFallbackDraws),settings.debugAimRay?"true":"false");
    std::fprintf(f,"\"reducedSpreadConfigured\":%s,\"reducedSpreadActive\":%s,\"reducedSpreadApplied\":%llu,"
        "\"reducedSpreadSmg\":%llu,\"reducedSpreadSupported\":%llu,",
        settings.reducedSpread?"true":"false",weapon.reducedSpreadActive?"true":"false",
        static_cast<unsigned long long>(weapon.reducedSpreadApplied),static_cast<unsigned long long>(weapon.reducedSpreadSmg),
        static_cast<unsigned long long>(weapon.reducedSpreadSupported));
    std::fprintf(f,"\"nativeParamsTracked\":%llu,\"nativeParamsTargetErrorMetres\":%.6f,\"nativeParamsRayErrorDegrees\":%.5f,"
        "\"nativeParamsReferenceOrigin\":[%.4f,%.4f,%.4f],\"nativeParamsTarget\":[%.4f,%.4f,%.4f],",
        static_cast<unsigned long long>(weapon.nativeParamsTracked),weapon.nativeParamsTargetErrorMetres,weapon.nativeParamsRayErrorDegrees,
        weapon.nativeParamsReferenceOrigin[0],weapon.nativeParamsReferenceOrigin[1],weapon.nativeParamsReferenceOrigin[2],
        weapon.nativeParamsTarget[0],weapon.nativeParamsTarget[1],weapon.nativeParamsTarget[2]);
    std::fprintf(f,"\"backbufferWidth\":%u,\"backbufferHeight\":%u,"
      "\"nativeHistoryInstalled\":%s,\"nativeHistoryCalls\":%llu,\"nativeHistorySkipped\":%llu,"
      "\"nativeHistoryRejected\":%llu,\"nativeHistoryRestoreFailures\":%llu,",
      capture.backbufferWidth,capture.backbufferHeight,postprocess.installed?"true":"false",
      static_cast<unsigned long long>(postprocess.calls),static_cast<unsigned long long>(postprocess.historySkipped),
      static_cast<unsigned long long>(postprocess.rejected),static_cast<unsigned long long>(postprocess.restoreFailures));
    std::fprintf(f,"\"nativeHudInstalled\":%s,\"nativeHudCalls\":%llu,\"nativeHudScopes\":%llu,"
      "\"nativeHudUploads\":%llu,\"nativeHudRejected\":%llu,\"nativeHudFullScreenPreserved\":%llu,"
      "\"nativeHeadNeckHidden\":%llu,\"nativeHeadHelperHidden\":%llu,\"nativeHeadMaskBones\":%u,",
      hud.installed?"true":"false",static_cast<unsigned long long>(hud.calls),
      static_cast<unsigned long long>(hud.scopes),static_cast<unsigned long long>(hud.uploads),
      static_cast<unsigned long long>(hud.rejected),static_cast<unsigned long long>(hud.fullScreenPreserved),
      static_cast<unsigned long long>(arms.headNeckHidden),static_cast<unsigned long long>(arms.headHelperHidden),
      arms.headMaskBones);
    std::fprintf(f,"\"nativeAuxRenderAdapters\":%u,",nativeAuxRenderAdapters);
    std::fprintf(f,"\"nativeHudGroups\":%u,\"nativeArmsModules\":%u,\"nativeWeaponHooks\":%u,",nativeHudGroups,nativeArmsModules,nativeWeaponHooks);
    std::fprintf(f,"\"nativeAvatarRender\":%s,",nativeAvatarRender.load()?"true":"false");
    std::fprintf(f,"\"nativeArmsVirtualBinders\":%s,",arms.virtualBinders?"true":"false");
    std::fprintf(f,"\"captureTrigger\":\"%s\",\"halCreateResult\":%d,\"nullrefCreateResult\":%d,"
      "\"swapchainResult\":%d,\"promotionResult\":%d,\"endScenes\":%llu,"
      "\"nativeCameraRequested\":%s,\"nativeCameraInstalled\":%s,"
      "\"nativeGpuViews\":%llu,\"nativeVisibilityCopies\":%llu,\"nativeBinocularVisibilityCopies\":%llu,\"nativeRejected\":%llu,"
      "\"firstPersonRequested\":%s,\"firstPersonActive\":%s,\"playerEyeHeightMm\":%u,"
      "\"nativeAnchoredViews\":%llu,\"nativeAnchorRejected\":%llu,\"nativePlayer\":%lu,\"headBoneAnchor\":%s,"
      "\"nativeCachedViewFixes\":%llu,\"nativeCachedViewRejected\":%llu,\"nativeHeadAnchoredViews\":%llu,"
      "\"nativeCameraRawPosition\":[%.3f,%.3f,%.3f],\"nativeHeadAnchorPosition\":[%.3f,%.3f,%.3f],"
      "\"handsEnabled\":%s,\"handsConnected\":%s,\"validHands\":%u,\"handAgeMs\":%u,"
      "\"handFrames\":%llu,\"handDraws\":%llu,\"handFailures\":%llu,",
      capture.endSceneTrigger?"endscene_bootstrap":"present",capture.halCreateResult,capture.nullrefCreateResult,
      capture.swapchainResult,capture.promotionResult,static_cast<unsigned long long>(capture.endScenes),
      settings.nativeCamera?"true":"false",native.installed?"true":"false",
      static_cast<unsigned long long>(native.gpuViews),static_cast<unsigned long long>(native.visibilityCopies),
      static_cast<unsigned long long>(native.binocularCopies),
      static_cast<unsigned long long>(native.rejected),settings.firstPerson?"true":"false",
      native.lastFirstPerson&&vr.ready&&GetTickCount()-lastSceneTick.load()<500?"true":"false",
      settings.playerEyeHeightMm,static_cast<unsigned long long>(native.anchoredViews),
      static_cast<unsigned long long>(native.anchorRejected),static_cast<unsigned long>(native.lastPlayer),
      native.headBoneAnchor?"true":"false",static_cast<unsigned long long>(native.cachedViewFixes),
      static_cast<unsigned long long>(native.cachedViewRejected),static_cast<unsigned long long>(native.headAnchoredViews),
      native.lastRawPosition[0],native.lastRawPosition[1],native.lastRawPosition[2],
      native.lastAnchorPosition[0],native.lastAnchorPosition[1],native.lastAnchorPosition[2],
      hands.enabled?"true":"false",hands.connected?"true":"false",
      hands.validHands,hands.ageMs,static_cast<unsigned long long>(hands.frames),
      static_cast<unsigned long long>(hands.hands),static_cast<unsigned long long>(hands.failures));
    std::fprintf(f,"\"nativeArmsRequested\":%s,\"nativeArmsInstalled\":%s,\"nativeWeaponInstalled\":%s,"
      "\"nativeArmsBinderCalls\":%llu,\"nativeArmsPlayerBinds\":%llu,\"nativeArmsGpuPalettes\":%llu,"
      "\"nativeArmsNoContext\":%llu,\"nativeArmsModel\":%lu,"
      "\"nativeArmsApplied\":[%llu,%llu],\"nativeArmsGpuRejected\":%llu,\"nativeArmsHeadHidden\":%llu,"
      "\"nativeArmsActualUploads\":%llu,\"nativeArmsHeadUploads\":%llu,\"nativeArmsUploadInvalidated\":%llu,"
      "\"nativeArmsTargetErrorMetres\":[%.4f,%.4f],\"nativeArmsResidualTwistDegrees\":[%.2f,%.2f],"
      "\"nativeWeaponAimApplied\":%llu,\"nativeWeaponMeshTracked\":%llu,\"nativeWeaponRigidTracked\":%llu,"
      "\"nativeWeaponAimCalls\":%llu,\"nativeWeaponWorldCalls\":%llu,\"nativeWeaponRigidCalls\":%llu,"
      "\"nativeWeaponMeshCandidates\":%llu,\"nativeWeaponMeshOwned\":%llu,\"nativeWeapon\":%lu,\"nativeWeaponHand\":%d,"
      "\"nativeHeldPlayer\":%lu,\"nativeHeldRawItems\":[%lu,%lu],\"nativeHeldEnabled\":[%u,%u],"
      "\"nativeHeldAttachers\":[%u,%u],\"nativeHeldValid\":[%s,%s],\"nativeHeldItemVtables\":[%lu,%lu],"
      "\"nativeHeldTargetSetters\":[%lu,%lu],\"nativeHeldGeometryOwners\":[%lu,%lu],\"nativeHeldBacklinks\":[%s,%s],"
      "\"nativeWeaponFreshRejected\":%llu,\"nativeBodyAdjusted\":%llu,\"nativeBodyRotated\":%llu}\n",
      settings.nativeArms?"true":"false",arms.installed?"true":"false",weapon.installed?"true":"false",
      static_cast<unsigned long long>(arms.gpuBinderCalls),static_cast<unsigned long long>(arms.gpuPlayerBinds),
      static_cast<unsigned long long>(arms.gpuPalettes),static_cast<unsigned long long>(arms.gpuNoContext),
      static_cast<unsigned long>(arms.model),static_cast<unsigned long long>(arms.applied[0]),
      static_cast<unsigned long long>(arms.applied[1]),static_cast<unsigned long long>(arms.gpuRejected),
      static_cast<unsigned long long>(arms.headHidden),static_cast<unsigned long long>(arms.ownPaletteUploads),
      static_cast<unsigned long long>(arms.collapsedHeadUploads),static_cast<unsigned long long>(arms.gpuUploadInvalidated),
      arms.targetErrorMetres[0],arms.targetErrorMetres[1],arms.residualTwistDegrees[0],arms.residualTwistDegrees[1],
      static_cast<unsigned long long>(weapon.tracked),static_cast<unsigned long long>(weapon.meshTracked),
      static_cast<unsigned long long>(weapon.rigidTracked),static_cast<unsigned long long>(weapon.calls),
      static_cast<unsigned long long>(weapon.worldCalls),static_cast<unsigned long long>(weapon.rigidCalls),
      static_cast<unsigned long long>(weapon.meshCandidates),static_cast<unsigned long long>(weapon.meshOwned),
      static_cast<unsigned long>(weapon.weapon),weapon.hand,static_cast<unsigned long>(weapon.heldPlayer),
      static_cast<unsigned long>(weapon.rawItem[0]),static_cast<unsigned long>(weapon.rawItem[1]),
      weapon.handEnabled[0],weapon.handEnabled[1],weapon.handAttacher[0],weapon.handAttacher[1],
      weapon.heldValid[0]?"true":"false",weapon.heldValid[1]?"true":"false",
      static_cast<unsigned long>(weapon.itemVtable[0]),static_cast<unsigned long>(weapon.itemVtable[1]),
      static_cast<unsigned long>(weapon.targetSetter[0]),static_cast<unsigned long>(weapon.targetSetter[1]),
      static_cast<unsigned long>(weapon.geometryOwner[0]),static_cast<unsigned long>(weapon.geometryOwner[1]),
      weapon.geometryBacklinkValid[0]?"true":"false",weapon.geometryBacklinkValid[1]?"true":"false",
      static_cast<unsigned long long>(weapon.freshRejected),
      static_cast<unsigned long long>(body.adjusted),static_cast<unsigned long long>(body.rotated));
    const bool statusWritten=std::ferror(f)==0;
    const bool statusClosed=std::fclose(f)==0;
    if(!statusWritten||!statusClosed){diagnosticSession.Error("Game status write failed");return;}
    // The per-component file is authoritative. Copy our completed snapshot to
    // the legacy live path only after publication; never archive somebody
    // else's live status when two game processes share a package.
    if(MoveFileExW(temporary.c_str(),(diagnosticSession.Ready()?archived:path).c_str(),MOVEFILE_REPLACE_EXISTING)) {
        if(diagnosticSession.Ready()&&
           (!CopyFileW(archived.c_str(),liveTemporary.c_str(),FALSE)||
            !MoveFileExW(liveTemporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING)))
            diagnosticSession.Error("Cannot publish live game status");
        GPUBufferProfile::Tick();
        const bool wasRecording=performanceRecorder.Active();
        if(diagnosticSession.Ready())performanceRecorder.Tick(folder,gamePid,"0.7.3-kane-lynch2-vr",GetTickCount64(),diagnosticSession.Folder());
        if(!wasRecording||!performanceRecorder.Active())performanceShotSerial=projectile.store.serial;
        else {
            const auto oldest=projectile.store.serial>=NativeProjectileKL2Trace::MaximumShots?
                projectile.store.serial-NativeProjectileKL2Trace::MaximumShots+1:1;
            if(performanceShotSerial+1<oldest){performanceLostShots+=oldest-performanceShotSerial-1;performanceShotSerial=oldest-1;}
            const NativeProjectileKL2Trace::Shot* sorted[NativeProjectileKL2Trace::MaximumShots]{};unsigned count=0;
            for(const auto& shot:projectile.store.shots)if(shot.complete&&shot.serial>performanceShotSerial)sorted[count++]=&shot;
            std::sort(sorted,sorted+count,[](auto a,auto b){return a->serial<b->serial;});
            for(unsigned i=0;i<count;++i){SYSTEMTIME now{};GetSystemTime(&now);
                const auto json=NativeProjectileKL2Trace::ShotJSON(*sorted[i]);
                if(!performanceRecorder.Event("{\"event\":\"projectile\",\"utc\":"+PerformanceLog::Quote(PerformanceLog::Utc(now))+","+json.substr(1)))break;
                performanceShotSerial=sorted[i]->serial;
            }
        }
    } else diagnosticSession.Error("Cannot publish game session status");
}

void Worker() {
    gamePid=GetCurrentProcessId();
    const auto settingsPath=std::wstring(folder)+L"vr.ini";
    releasePolicy=Kl2ReleasePolicy::Read(settingsPath);
    if(releasePolicy.logging&&diagnosticSession.Open(folder,gamePid,L"game","0.7.3",GetCurrentProcess())){
        logFile=_wfopen(diagnosticSession.Path(L"KaneLynch2VR.log").c_str(),L"ab");
        if(!logFile)diagnosticSession.Error("Cannot open game text log");
    }
    ReadExecutableApproval((std::wstring(folder)+L"launcher.ini").c_str());
    wchar_t diagnosticExe[MAX_PATH]{};ExecutableIdentity executable;
    const auto exeSize=GetModuleFileNameW(nullptr,diagnosticExe,MAX_PATH);
    if(exeSize&&exeSize<MAX_PATH)InspectExecutable(diagnosticExe,executable);
    const bool regional=Kl2RegionalVR::Accepts(executable);
    if((Kl2RegionalVR::Enabled&&!regional)||(executable.IsLowViolence()&&!regional)||
       (executable.CanConfirm()&&!executable.Supported())){
        startupFailed=true;Log((Kl2RegionalVR::Enabled||executable.IsLowViolence())?
            "This Steam Low Violence executable does not match the enabled VR package.":
            "The exact unsigned Steam executable needs approval in the launcher settings.");
        WriteStatus(false);if(logFile)std::fclose(logFile);return;
    }
    const auto diagnosticEdition=executable.edition;
    const auto updatePairLimit=[&](){
        // Shared9 schedules on the presenting thread in both retail editions.
        // Neither a running Steam client nor a desktop GOG launch is guaranteed
        // to inherit DXVK_CONFIG from the optional launch script.
        const unsigned defaultHz=90;
        VRBridge::SetShared9PairLimit(GetPrivateProfileIntW(L"VR",L"Shared9PairLimit",defaultHz,settingsPath.c_str()));
    };
    updatePairLimit();
    const char* diagnosticHash=executable.sha256;
    const auto* nativeLayout=Kl2NativeStartLayout::Find(executable);
    if(executable.Supported()||regional){
        if(releasePolicy.logging&&diagnosticSession.Ready()&&
           !NativeExceptionLog::Start(diagnosticSession.Path(L"exceptions.jsonl").c_str())){
            diagnosticSession.Error("Native passive exception log open failed");
            Log("Native passive exception log could not be opened.");
        }
    }
    bool resourceDiagnostics=false;
    if(releasePolicy.logging&&(executable.Supported()||regional)){
        MODULEINFO mainImage{};
        if(K32GetModuleInformation(GetCurrentProcess(),GetModuleHandleW(nullptr),&mainImage,sizeof(mainImage))&&mainImage.SizeOfImage){
            D3D9Capture::SetResourceErrorNativeImage(reinterpret_cast<std::uintptr_t>(mainImage.lpBaseOfDll),mainImage.SizeOfImage);
            resourceDiagnostics=true;
        }else diagnosticSession.Error("D3D9 resource diagnostics could not qualify the game image range.");
        if(diagnosticSession.Ready()&&!resourceErrorLog.Open(diagnosticSession.Path(L"d3d9-resource-errors.jsonl").c_str(),gamePid,"0.7.3"))
            diagnosticSession.Error("D3D9 resource error log open failed.");
    }
    D3D9Capture::SetResourceErrorDiagnostics(resourceDiagnostics);
    GPUBufferProfile::Configure(folder,"Kane & Lynch 2",releasePolicy.logging&&GetPrivateProfileIntW(L"Diagnostics",L"BufferProfiling",0,settingsPath.c_str())!=0);
    DWORD lastShieldPoll=0;
    RenderReadKL2::Set(GetPrivateProfileIntW(L"VR",L"RenderObjectReads",RenderReadKL2::Both,settingsPath.c_str()));
    RenderReadKL2::SetSubmission(GetPrivateProfileIntW(L"VR",L"RenderSubmission",RenderReadKL2::DefaultSubmission,settingsPath.c_str()));
    RenderReadKL2::SetQueue(GetPrivateProfileIntW(L"VR",L"RenderQueue",RenderReadKL2::DefaultQueue,settingsPath.c_str()));
    RenderDispatchKL2::requested.store(RenderDispatchKL2::Select(GetPrivateProfileIntW(L"VR",L"RenderDispatch",RenderDispatchKL2::Default,settingsPath.c_str())));
    NativeMaterialKL2::requested.store(NativeMaterialKL2::Select(GetPrivateProfileIntW(
        L"VR",L"RenderMaterials",NativeMaterialKL2::Default,settingsPath.c_str())));
    NativeProducerKL2::pacing.store(NativeProducerKL2::Pacing(GetPrivateProfileIntW(L"VR",L"RenderPacing",NativeProducerKL2::DefaultPacing,settingsPath.c_str())));
    NativeProducerKL2::requested.store(NativeProducerKL2::Select(GetPrivateProfileIntW(L"VR",L"RenderProducer",NativeProducerKL2::Default,settingsPath.c_str())));
    NativeStereoFenceKL2::SetOverlap(GetPrivateProfileIntW(L"VR",L"VisibilityOverlap",NativeStereoFenceKL2::DefaultOverlap,settingsPath.c_str()));
    NativeWeaponKL2::SetWorldPreparation(GetPrivateProfileIntW(L"VR",L"WorldPreparation",NativeWorldPreparationKL2::Automatic,settingsPath.c_str()));
    NativeWeaponKL2::SetMeshFastPath(GetPrivateProfileIntW(L"VR",L"MeshFastPath",1,settingsPath.c_str())!=0);
    NativeWeaponKL2::SetNativeNearbyOriginMode(GetPrivateProfileIntW(L"Diagnostics",L"NativeNearbyOrigin",0,settingsPath.c_str()));
    NativeHandsKL2::SetGpuDrawReuse(GetPrivateProfileIntW(L"VR",L"GpuDrawReuse",1,settingsPath.c_str())!=0);
    NativeHandsKL2::SetHeadBinderFastPath(GetPrivateProfileIntW(L"VR",L"HeadBinderFastPath",1,settingsPath.c_str())!=0);
    NativeWeaponKL2::SetMeshWindowFastPath(GetPrivateProfileIntW(L"VR",L"MeshWindowFastPath",1,settingsPath.c_str())!=0);
    NativePostprocessKL2::SetFastPath(GetPrivateProfileIntW(L"VR",L"PostprocessFastPath",1,settingsPath.c_str())!=0);
    Log("KaneLynch2VR 0.7.3 (x86): physical weapon socket; native UI commands; held VR calibration; texCensor correction retained.");
    LoadSettings();
    Log(physicalReloadEnabled?"KL2 reload setting: physical mode enabled.":"KL2 reload setting: native mode enabled.");
    HandsRenderer::Initialize(folder);
    VRBridge::Initialize(folder,Log);
    if(MH_Initialize()!=MH_OK){startupFailed=true;Log("MinHook initialization failed; capture disabled.");WriteStatus(false);if(logFile)std::fclose(logFile);return;}
    steamIntegrityRequired=diagnosticEdition==GameEdition::Steam||regional;
    const bool nativeCompatibilityReady=!steamIntegrityRequired||NativeSteamIntegrityCompat::Install(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)));
    if(regional){
        Log(nativeCompatibilityReady?"Steam Low Violence first-person VR test profile qualified.":
            "Steam Low Violence startup stopped at the native integrity compatibility check.");
        if(!nativeCompatibilityReady){
            startupFailed=true;WriteStatus(false);
            MH_Uninitialize();
            if(logFile){std::fclose(logFile);logFile=nullptr;}
            return;
        }
    }
    if(!regional&&diagnosticEdition!=GameEdition::Unsupported&&nativeCompatibilityReady)
        Log(Kl2VrOptions::Install(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),settingsPath,Log)?
            "KL2 native VR settings installed.":"KL2 native VR settings unavailable for this layout.");
    if(releasePolicy.logging&&diagnosticEdition!=GameEdition::Unsupported&&nativeCompatibilityReady){
        rendererFailureImage=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
        rendererFailureProfile=NativeRendererFailureKL2::Profile(ReadRendererFailureMemory,rendererFailureImage);
        if(!rendererFailureProfile)diagnosticSession.Error("Native renderer resource-failure state profile differs; state observation unavailable.");
    }
    bool observeCinematic=cutsceneVREnabled;
    if(!regional&&observeCinematic&&nativeCompatibilityReady&&!NativeCinematicKL2::Install(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),Log))
        Log("Experimental VR cutscenes observer unavailable; authored cameras retain original presentation.");
    if(diagnosticEdition!=GameEdition::Unsupported&&nativeCompatibilityReady&&!NativeTutorialKL2::Install(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),TutorialContext,Log))
        Log("Native tutorial localization profile differs; original tutorial input labels retained.");
    if(steamIntegrityRequired)Log(nativeCompatibilityReady?
        "Steam integrity compatibility: original algorithms use original-byte copies for recorded VR modifications; native checks and unknown changes retained.":
        "Steam integrity compatibility unavailable; native game modifications are disabled for this session.");
    if(NativeHeapReserve::Eligible(diagnosticHash,nativeCompatibilityReady,diagnosticEdition)){
        const auto heapLog=diagnosticSession.Path(L"memory-reserve.jsonl");
        if(!NativeHeapReserve::Install(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),diagnosticHash,
            releasePolicy.logging&&!heapLog.empty()?heapLog.c_str():nullptr,diagnosticEdition))
            Log("Native heap reserve installation failed: original Windows heap behavior retained.");
    }
#ifdef KL2_SCRIPT_PHASE_RESEARCH
    if(diagnosticEdition==GameEdition::Steam&&GetPrivateProfileIntW(L"Diagnostics",L"ScriptPhaseExperiment",0,settingsPath.c_str())&&
       !NativeScriptPhase::Install(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr))))
        Log("Steam script phase adapter could not qualify native virtual slots; transition compatibility is unavailable.");
#endif
    // Retry device discovery without blocking status updates, hotkeys or IPC.
    // Exclusive fullscreen may reject a HAL probe until the live-device
    // EndScene bootstrap can discover the game's actual swapchain.
    bool installed=false;
    unsigned attempts=0;
    bool f9Down=false,f7Down=false;
    DWORD lastStatus=0,lastAttempt=0;
    WriteStatus(false);
    long recenterAckSeen=VRBridge::RecenterAck();
    while(workerRunning.load()) {
        if(!installed&&(!attempts||GetTickCount()-lastAttempt>=2000)) {
            lastAttempt=GetTickCount();++attempts;
            D3D9Capture::SetGPUCallback(OnGPUFrame);
            D3D9Capture::SetRenderProgressCallback(VRBridge::RenderProgress);
            installed=D3D9Capture::Install(OnFrame,nullptr,OnFrameBoundary,OnTransform,nullptr,
                                           OnShaderConstants,nullptr,OnOverlay,BeforeCaptureReset);
            if(installed&&nativeCompatibilityReady) {
                nativeAuxRenderAdapters=regional?0:GetPrivateProfileIntW(L"Diagnostics",L"AuxRenderAdapters",7,settingsPath.c_str())&7u;
                if(!regional&&nativeAuxRenderAdapters!=7){char line[128];std::snprintf(line,sizeof(line),"Diagnostic auxiliary render adapters mask=%u (HUD1 LOD2 post4).",nativeAuxRenderAdapters);Log(line);}
                Log(D3D9Capture::Snapshot().endSceneTrigger?
                    "D3D9 EndScene bootstrap installed; awaiting the game's live device.":
                    "D3D9 Present/Reset/transform hooks installed.");
                nativeHudGroups=GetPrivateProfileIntW(L"Diagnostics",L"HudGroups",31,settingsPath.c_str())&31u;
                nativeWeaponHooks=GetPrivateProfileIntW(L"Diagnostics",L"WeaponHooks",2047,settingsPath.c_str())&2047u;
                nativeArmsModules=GetPrivateProfileIntW(L"Diagnostics",L"ArmsModules",127,settingsPath.c_str())&127u;
                const unsigned armsModules=nativeArmsModules;
                if(settings.nativeArms&&(armsModules&1)&&!NativeHandsKL2::Install(true,Log))
                    Log("Native player arms unavailable: see the pinned bone/palette diagnostics.");
                // Camera validates the original shared world binder before
                // the weapon module detours it. Camera calls retain that
                // actual address, so cached draws later chain through weapon.
                if(settings.nativeCamera&&!NativeCameraKL2::Install(ProvideNativeFrame,NativeFrameApplied,nullptr,Log,
                    ClearNativeDraw,GpuHeadAnchor,ProvideNativeOpticFrame))
                    Log("Native camera unavailable; using the D3D9 camera fallback.");
                UpdateNativeStereoSetting(settingsPath.c_str());
                // Camera must inspect the original geometry/GPU-index prefix
                NativeCameraKL2::SetOriginalProjectionEnabled(autoSniperScope);
                NativeCameraKL2::SetShaderProjectionDiagnosticEnabled(!releasePolicy.quiet&&GetPrivateProfileIntW(L"Diagnostics",L"ShaderProjectionProbe",0,settingsPath.c_str())!=0);
                NativeCameraKL2::SetStereoSubmissionProbeEnabled(!releasePolicy.quiet&&GetPrivateProfileIntW(L"Diagnostics",L"StereoSubmissionProbe",0,settingsPath.c_str())!=0);
                // Camera must inspect the original geometry/GPU-index prefix
                // before the optional HEAD geometry binders are detoured.
                if(settings.nativeArms&&(armsModules&2)&&NativeCameraKL2::Installed()&&!NativeHandsKL2::InstallHeadAttachmentDrawHooks(Log))
                    Log("Native HEAD attachment draw hooks unavailable; see the ownership/profile diagnostics.");
                // Qualify the original ROOM query before projectile tracing
                // detours it; Install itself creates no hooks or queries.
                if(settings.nativeArms&&(armsModules&64)&&settings.weaponAim&&!NativeAimKL2::Install(Log))
                    Log("Red aiming laser collision preview unavailable: native query proof rejected.");
                if(settings.nativeArms&&(armsModules&8)&&!NativeThrowableKL2::Install(Log))Log("KL2 throwable hook unavailable; native behaviour retained.");
                if(settings.nativeArms&&(armsModules&4)&&settings.weaponAim&&!NativeWeaponKL2::Install(true,Log,settings.barrelAim,nativeWeaponHooks,settings.reducedSpread))
                    Log("Native held weapon integration unavailable: see the ownership/signature diagnostics.");
                const auto iniPath=std::wstring(folder)+L"vr.ini";
                // Stable first-person camera always needs the native reload observer.
                NativeReloadKL2::Install(settings.nativeArms&&(armsModules&16),Log);
                if(!regional&&GetPrivateProfileIntW(L"Controls",L"NativeLocomotion",1,iniPath.c_str()))
                    NativeLocomotionKL2::Install(GetPrivateProfileIntW(L"Controls",L"WalkSpeedPercent",170,iniPath.c_str()),
                        GetPrivateProfileIntW(L"Controls",L"CrouchSpeedPercent",60,iniPath.c_str()),
                        GetPrivateProfileIntW(L"Controls",L"RunSpeedPercent",100,iniPath.c_str()),Log);
                if(!regional&&!NativeMenuControlsKL2::Install(Log))
                    Log("Native menu queue unavailable: controller keyboard fallback remains active.");
                if(settings.nativeArms&&(armsModules&32)&&settings.weaponAim&&!NativeDualKL2::Install(false,Log))
                    Log("Native dual ownership unavailable; cosmetic hand transfer remains available.");
                if(settings.nativeArms&&(armsModules&64)&&settings.weaponAim&&NativeAimKL2::Install(Log)){
                    NativeDualKL2::SetSimulationCallback([](std::uintptr_t player){
                        NativeReloadKL2::SimulationTick(player);
                        NativeLocomotionKL2::SimulationTick(player);
                        NativeAimKL2::SimulationTick(player);
                    });
                    NativeAimKL2::SetEnabled(aimLaserEnabled||aimReticleEnabled);
                    NativeAimKL2::SetWeaponCollisionEnabled(GetPrivateProfileIntW(L"Hands",L"WeaponCollision",1,iniPath.c_str())!=0);
                }
                if((nativeAuxRenderAdapters&1)&&NativeCameraKL2::Installed()&&!NativeHudKL2::Install(ProvideHudFrame,Log,HideHitMarkers,WorldMarkerScene,nativeHudGroups))
                    Log("Native stereo HUD unavailable: see the pinned sprite-draw diagnostics.");
                NativeHudKL2::SetPairedFrameProvider(ProvidePairedHudFrame);
                NativeHudKL2::SetHandHudProvider(ProvideHandHudFrame);
                NativeHudKL2::SetNavigationProvider(ProvideNavigationHead);
                NativeHudKL2::SetCaptionScene(CaptionScene,CaptionCutscene);
                if((nativeAuxRenderAdapters&2)&&NativeCameraKL2::Installed()&&!NativeCharacterLodKL2::Install(Log))
                    Log("Native character LOD/FOV coherence unavailable: qualified native path preserved.");
                NativePostprocessKL2::SetOutputCallback(NativeOutputApplied);
                NativePostprocessKL2::SetEffectEyeProvider(ProvideEffectEye);
                NativePostprocessKL2::SetEffectProjectionProvider(ProvideEffectProjection);
                if((nativeAuxRenderAdapters&4)&&NativeCameraKL2::Installed()&&settings.stereoHistoryFix&&!NativePostprocessKL2::Install(StereoSceneActive,Log,StereoSceneCandidate))
                    Log("Stereo history correction unavailable: see the native post-filter diagnostics.");
                if(settings.autoStart){VRBridge::Request(true);Log("Automatic VR startup requested (AutoStart=1).");}
            } else if(attempts==1||attempts%10==0) {
                char message[160];std::snprintf(message,sizeof(message),
                    "D3D9 hook attempt %u failed (HRESULT 0x%08lx); retrying.",attempts,
                    static_cast<unsigned long>(D3D9Capture::Snapshot().installResult));Log(message);
            }
            WriteStatus(installed);
        }
        if(installed)D3D9Capture::Poll();
        D3D9Capture::SetEnabled(VRBridge::Requested()||VRBridge::Ready()||settings.captureWithoutHost);
        for(int i=0;i<5&&workerRunning.load();++i) {
            const bool f9=(GetAsyncKeyState(VK_F9)&0x8000)!=0;
            if(f9&&!f9Down) {
                const bool start=!VRBridge::Requested();
                VRBridge::Request(start);
                Log(start?"F9: starting headset output.":"F9: stopping headset output.");
            }
            f9Down=f9;
            const bool f7=(GetAsyncKeyState(VK_F7)&0x8000)!=0;
            if(f7&&!f7Down&&VRBridge::Ready()) {
                recenterAckSeen=VRBridge::RecenterAck();
                VRBridge::RequestRecenter();
                Log("F7: recenter requested.");
            }
            f7Down=f7;
            if(workerRunning.load())Sleep(10);
        }
        VRBridge::Tick();
        DWORD foregroundPid=0;
        const auto foregroundThread=GetWindowThreadProcessId(GetForegroundWindow(),&foregroundPid);
        gameForegroundActive=foregroundPid==GetCurrentProcessId();
        if(installed)RefreshNativeMenu(nativeLayout?*nativeLayout:Kl2NativeStartLayout::Standard);
        const auto menu=MenuSnapshot();
        const auto loadState=LoadingSnapshot();
        if(releasePolicy.logging){
            NativeHeapReserve::Tick(loadState.active);
            static MissionTransitionKL2::StallLog stall;
            static DWORD owner=0;
            if(gameForegroundActive)owner=foregroundThread;
            const auto epoch=missionLoadEpoch.load();
            const auto frame=lastBoundaryTick.load();
            const auto gap=longBoundaryGap.exchange(0);
            const auto now=GetTickCount();
            if(stall.Due(epoch,loadState.active,now,frame,gap)){
                char line[200];
                std::snprintf(line,sizeof line,"Load epoch=%u active=%u resources=%u menu=%u frameAgeMs=%lu gapMs=%lu",
                    unsigned(epoch),unsigned(loadState.active),unsigned(loadState.resourcesComplete),unsigned(menu.open),now-frame,gap);
                Log(line);
                const auto render=lastBoundaryThread.load();
                LogTransitionWait(render,"render");
                if(owner!=render)LogTransitionWait(owner,"window");
            }
        }
        NativeScriptPhase::Tick(menu,loadState);
        const bool loading=loadState.active;
        NativeHudKL2::SetGameplayHudVisible(WorldMarkerScene()&&VRBridge::GameplayHudVisible());
        NativeWeaponKL2::SetRecoilSceneActive(VRBridge::Ready()&&GameControlsAllowed()&&!menu.open&&!loading&&GetTickCount()-lastSceneTick.load()<500);
        const auto motion=NativeLocomotionKL2::Snapshot();
        if(GetTickCount()-lastShieldPoll>=20){
            NativeHumanShieldKL2::Snapshot captured;
            const auto read=[](std::uintptr_t at,void* value,std::size_t bytes){SIZE_T got=0;return
                NativeWeaponKL2Ownership::Address(at,bytes)&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(at),value,bytes,&got)&&got==bytes;};
            const bool held=WorldMarkerScene()&&NativeHumanShieldKL2::Capture(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),read,captured);
            humanShieldContext=held?captured:NativeHumanShieldKL2::Snapshot{};
            humanShieldActive=held;NativeHudKL2::SetGameplayHudHumanShield(held);
            const auto weapons=autoSniperScope?NativeWeaponKL2::SnapshotContext():NativeWeaponKL2::WeaponContext{};
            AcquireSRWLockExclusive(&weaponContextLock);gameplayWeaponContext=weapons;ReleaseSRWLockExclusive(&weaponContextLock);
            lastShieldPoll=GetTickCount();
        }
        const auto scopeContext=autoSniperScope?WeaponContextSnapshot():NativeWeaponKL2::WeaponContext{};
        const bool scopedAim=autoSniperScope&&gameForegroundActive&&sniperAimIntent&&!humanShieldActive&&WorldMarkerScene()&&
            GetTickCount()-sniperIntentTick.load()<=100&&scopeContext.qualified&&scopeContext.sceneActive&&
            scopeContext.player==sniperIntentPlayer&&!scopeContext.duplicateItem&&scopeContext.hands[1].qualified&&scopeContext.hands[1].scopeCapable&&
            scopeContext.hands[1].item==sniperIntentItem&&scopeContext.scene==sniperIntentScene&&
            sniperIntentReference==static_cast<DWORD>(VRBridge::RecenterAck())&&scopeContext.reloadKnown[1]&&!scopeContext.reloading[1];
        NativeDualKL2::SetGameplayActive(GameControlsAllowed()&&WorldMarkerScene()&&gameForegroundActive&&!humanShieldActive&&!menu.open&&!loading);
        NativeReloadKL2::SetPhysicalMode(physicalReloadEnabled,GameControlsAllowed()&&WorldMarkerScene()&&gameForegroundActive&&!humanShieldActive&&!menu.open&&!loading);
        const auto dual=NativeDualKL2::Snapshot();
        const bool leftOnly=dual.pinned&&dual.left&&!dual.right&&GetTickCount()-dual.tick<=150;
        const auto prop=NativeThrowableKL2::GripAction(GameControlsAllowed()&&WorldMarkerScene()&&
            gameForegroundActive&&!humanShieldActive&&!menu.open&&!loading?motion.player:0);
        VRBridge::SetGameplayState(motion.motionKnown,motion.covered,leftOnly||NativeHandsKL2::WeaponHand()==0,humanShieldActive.load(),scopedAim,
            motion.stanceKnown,motion.crouched,
            !humanShieldActive&&!menu.open&&!loading&&gameForegroundActive?NativeHandsKL2::PickupMask():0,
            !humanShieldActive&&!menu.open&&!loading&&gameForegroundActive?NativeHudKL2::RecoveryKey(motion.player):0,
            directVaultEnabled&&!humanShieldActive&&!menu.open&&!loading&&gameForegroundActive&&
                NativeLocomotionKL2::VaultActionAvailable(motion.player),NativeLocomotionKL2::VaultInProgress(motion.player),
            !menu.open&&!loading&&gameForegroundActive?NativeHudKL2::EscapePrompts():0,
            prop.reserved||NativeHudKL2::WeaponPickupAvailable(motion.player),prop.use);
        VRBridge::SetInputContext(VRBridge::Ready()?((menu.open||loading||!GameControlsAllowed())?VRIPC::kInputMenu:
            GetTickCount()-lastSceneTick.load()<500?VRIPC::kInputGame:VRIPC::kInputUnknown):VRIPC::kInputSuspended);
        VRBridge::SetPanelSize(settings.panelWidthMm,settings.panelDistanceMm);
        if(VRBridge::RecenterAck()!=recenterAckSeen){recenterAckSeen=VRBridge::RecenterAck();Log("Recenter completed by the host.");}
        if(GetTickCount()-lastStatus>1000){
            nativeAvatarRender=GetPrivateProfileIntW(L"Diagnostics",L"AvatarRender",1,settingsPath.c_str())!=0;
            ProfileTiming::enabled=!releasePolicy.quiet&&GetPrivateProfileIntW(L"VR",L"ProfileTiming",0,settingsPath.c_str())!=0;
            updatePairLimit();
            VRBridge::SetSharedD3D9Transport(GetPrivateProfileIntW(L"VR",L"GPUSharedD3D9",0,settingsPath.c_str())!=0);
            VRBridge::SetSharedD3D9EarlyPoll(GetPrivateProfileIntW(L"VR",L"GPUSharedD3D9EarlyPoll",0,settingsPath.c_str())!=0,
                GetPrivateProfileIntW(L"VR",L"GPUSharedD3D9PollUs",1000,settingsPath.c_str()));
            NativeHudKL2::SetHandHudOptions(GetPrivateProfileIntW(L"VR",L"HandControls",0,settingsPath.c_str())!=0,GetPrivateProfileIntW(L"VR",L"HandInterface",GetPrivateProfileIntW(L"VR",L"HandHud",1,settingsPath.c_str()),settingsPath.c_str())!=0);
            NativePostprocessKL2::SetLevelLightStreaks(GetPrivateProfileIntW(L"VR",L"LevelLightStreaks",0,settingsPath.c_str())!=0);
            nativeMarkersEnabled=GetPrivateProfileIntW(L"VR",L"OriginalMarkers",1,settingsPath.c_str())!=0;
            nativeTutorialsEnabled=GetPrivateProfileIntW(L"VR",L"OriginalTutorials",1,settingsPath.c_str())!=0;
            nativeWeaponIconEnabled=GetPrivateProfileIntW(L"VR",L"OriginalWeaponIcon",1,settingsPath.c_str())!=0;
            NativeHudKL2::SetOriginalInterface(nativeMarkersEnabled,nativeTutorialsEnabled,nativeWeaponIconEnabled);
            aimReticleEnabled=GetPrivateProfileIntW(L"VR",L"NativeReticle",0,settingsPath.c_str())!=0;
            NativeHudKL2::SetNativeReticleEnabled(aimReticleEnabled);
            NativeHandsKL2::SetStableIdlePose(true);
            NativeHandsKL2::SetShadowTrackedArms(GetPrivateProfileIntW(L"Hands",L"ShadowTrackedArms",1,settingsPath.c_str())!=0);
            autoSniperScope=GetPrivateProfileIntW(L"VR",L"AutoSniperScope",0,settingsPath.c_str())!=0;
            NativeCameraKL2::SetOriginalProjectionEnabled(autoSniperScope);
            NativeCameraKL2::SetShaderProjectionDiagnosticEnabled(!releasePolicy.quiet&&GetPrivateProfileIntW(L"Diagnostics",L"ShaderProjectionProbe",0,settingsPath.c_str())!=0);
            NativeCameraKL2::SetStereoSubmissionProbeEnabled(!releasePolicy.quiet&&GetPrivateProfileIntW(L"Diagnostics",L"StereoSubmissionProbe",0,settingsPath.c_str())!=0);
            if(!releasePolicy.quiet){NativeCameraKL2::ExportStereoSubmissionProbe(folder);NativeRenderProbeKL2::ExportPixels();}
            aimLaserEnabled=GetPrivateProfileIntW(L"Hands",L"DebugAimRay",1,settingsPath.c_str())!=0;
            settings.hitMarkers=GetPrivateProfileIntW(L"VR",L"HitMarkers",1,settingsPath.c_str())!=0;
            // Apply explicit changes only at an idle boundary. Never transfer
            // ownership to the native action in the middle of an eject/insert.
            const auto reloadState=NativeReloadKL2::Snapshot();
            if(!reloadState.active&&!reloadState.physicalActive)
                physicalReloadEnabled=GetPrivateProfileIntW(L"Hands",L"PhysicalReload",physicalReloadEnabled?1:0,settingsPath.c_str())!=0;
            NativeReloadKL2::SetRecoverEjectedAmmo(GetPrivateProfileIntW(L"Hands",L"RecoverEjectedAmmo",1,settingsPath.c_str())!=0);
            NativeAimKL2::SetEnabled(aimLaserEnabled||aimReticleEnabled);
            NativeCharacterLodKL2::SetEnabled(GetPrivateProfileIntW(L"VR",L"CharacterLodFovFix",1,settingsPath.c_str())!=0);
            NativeCharacterLodKL2::SetEnvironmentEnabled(GetPrivateProfileIntW(L"VR",L"CharacterEnvironmentLodFix",1,settingsPath.c_str())!=0);
            RenderReadKL2::Set(GetPrivateProfileIntW(L"VR",L"RenderObjectReads",RenderReadKL2::Both,settingsPath.c_str()));
            RenderReadKL2::SetSubmission(GetPrivateProfileIntW(L"VR",L"RenderSubmission",RenderReadKL2::DefaultSubmission,settingsPath.c_str()));
            RenderReadKL2::SetQueue(GetPrivateProfileIntW(L"VR",L"RenderQueue",RenderReadKL2::DefaultQueue,settingsPath.c_str()));
            RenderDispatchKL2::requested.store(RenderDispatchKL2::Select(GetPrivateProfileIntW(L"VR",L"RenderDispatch",RenderDispatchKL2::Default,settingsPath.c_str())));
            NativeMaterialKL2::requested.store(NativeMaterialKL2::Select(GetPrivateProfileIntW(
                L"VR",L"RenderMaterials",NativeMaterialKL2::Default,settingsPath.c_str())));
            NativeProducerKL2::pacing.store(NativeProducerKL2::Pacing(GetPrivateProfileIntW(L"VR",L"RenderPacing",NativeProducerKL2::DefaultPacing,settingsPath.c_str())));
            NativeProducerKL2::requested.store(NativeProducerKL2::Select(GetPrivateProfileIntW(L"VR",L"RenderProducer",NativeProducerKL2::Default,settingsPath.c_str())));
            NativeStereoFenceKL2::SetOverlap(GetPrivateProfileIntW(L"VR",L"VisibilityOverlap",NativeStereoFenceKL2::DefaultOverlap,settingsPath.c_str()));
            NativeWeaponKL2::SetWorldPreparation(GetPrivateProfileIntW(L"VR",L"WorldPreparation",NativeWorldPreparationKL2::Automatic,settingsPath.c_str()));
            NativeWeaponKL2::SetMeshFastPath(GetPrivateProfileIntW(L"VR",L"MeshFastPath",1,settingsPath.c_str())!=0);
            NativeWeaponKL2::SetNativeNearbyOriginMode(GetPrivateProfileIntW(L"Diagnostics",L"NativeNearbyOrigin",0,settingsPath.c_str()));
            NativeHandsKL2::SetGpuDrawReuse(GetPrivateProfileIntW(L"VR",L"GpuDrawReuse",1,settingsPath.c_str())!=0);
            NativeHandsKL2::SetHeadBinderFastPath(GetPrivateProfileIntW(L"VR",L"HeadBinderFastPath",1,settingsPath.c_str())!=0);
            NativeWeaponKL2::SetMeshWindowFastPath(GetPrivateProfileIntW(L"VR",L"MeshWindowFastPath",1,settingsPath.c_str())!=0);
            NativePostprocessKL2::SetFastPath(GetPrivateProfileIntW(L"VR",L"PostprocessFastPath",1,settingsPath.c_str())!=0);
            UpdateNativeStereoSetting(settingsPath.c_str());
            WriteStatus(installed);lastStatus=GetTickCount();
        }
    }
    VRBridge::Request(false);VRBridge::Tick();
    NativeWeaponKL2::SetRecoilSceneActive(false);
    NativeDualKL2::SetGameplayActive(false);
    NativeReloadKL2::SetPhysicalMode(false,false);
    NativeAimKL2::SetEnabled(false);
    NativeHudKL2::SetGameplayHudVisible(false);
    NativeHudKL2::SetGameplayHudHumanShield(false);humanShieldActive=false;humanShieldContext={};
    sniperAimIntent=false;sniperIntentTick=0;
    NativePostprocessKL2::ForgetDevice();
    WriteStatus(installed);
    if(logFile&&logFile!=stdout){std::fclose(logFile);logFile=nullptr;}
}
DWORD WINAPI WorkerThread(LPVOID) {Worker();return 0;}
}

BOOL APIENTRY DllMain(HMODULE module,DWORD reason,LPVOID) {
    if(reason==DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        wchar_t path[MAX_PATH]{};GetModuleFileNameW(module,path,MAX_PATH);
        wchar_t* tail=wcsrchr(path,L'\\');
        if(tail){*tail=0;wcscpy(folder,path);wcscat(folder,L"\\");}
        workerRunning=true;
        HANDLE thread=CreateThread(nullptr,0,WorkerThread,nullptr,0,nullptr);
        if(thread)CloseHandle(thread);
    } else if(reason==DLL_PROCESS_DETACH)workerRunning=false;
    return TRUE;
}
