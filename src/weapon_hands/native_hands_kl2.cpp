#include "profile_timing.hpp"
#include "render_dispatch_kl2.hpp"
#include "render_counters_kl2.hpp"
#include "render_read_kl2.hpp"
#include "native_virtual_slots.hpp"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "MinHook.h"
#include "native_hands_kl2.hpp"
#include "arm_constraints.hpp"
#include "palm_frame.hpp"
#include "stable_029.hpp"
#include "native_human_shield_kl2.hpp"
#include "native_hands_kl2_profile.hpp"
#include "native_hands_math.hpp"
#include "native_rig_math.hpp"
#include "native_skin_math.hpp"
#include "native_head_math.hpp"
#include "native_head_kl2_ownership.hpp"
#include "native_body_kl2.hpp"
#include "native_body_math.hpp"
#include "native_aim_kl2.hpp"
#include "native_camera_kl2.hpp"
#include "native_authored_interaction_kl2.hpp"
#include "native_first_person_kl2_math.hpp"
#include "native_camera_eye_kl2_math.hpp"
#include "native_recoil_pose_kl2_math.hpp"
#include "native_idle_kl2_math.hpp"
#include "native_tracked_shadow_kl2_math.hpp"
#include "native_locomotion_kl2.hpp"
#include "native_locomotion_kl2_ownership.hpp"
#include "native_camera_kl2_anchor.hpp"
#include "native_weapon_kl2.hpp"
#include "vr_inventory_kl2.hpp"
#include "native_reload_kl2.hpp"
#include "native_reload_kl2_math.hpp"
#include "native_reload_camera_kl2_math.hpp"
#include "native_support_grip_kl2_math.hpp"
#include "native_weapon_kl2_ownership.hpp"
#include "hand_transfer.hpp"
#include "native_hud_kl2.hpp"
#include "native_throwable_kl2.hpp"
#include "native_throwable_kl2_math.hpp"
#include "grip_fingers_kl2.hpp"
#include "rig_metadata_cache.hpp"
#include <cstdio>
#include "hands_ipc.hpp"
#include "hands_math.hpp"
#include "vr_bridge.hpp"
#include "profile.hpp"
#include <array>
#include <atomic>
#include <cstring>


namespace NativeHandsKL2 {
namespace {
using namespace NativeCameraMath;
using Bone=NativeRigMath::Bone;
thread_local NativeSkinMath::BindPoseCache bindPoseCache;
static_assert(sizeof(void*)==4,"Native KL2 bones require x86");
static_assert(sizeof(CameraPose)==0x30,"Native KL2 GPU root stride");
const Kl2NativeStartLayout::Layout* nativeLayout=&Kl2NativeStartLayout::Standard;
using ModelSpace=void(__thiscall*)(void*);
using BindPalette=void(__thiscall*)(void*,void*,std::uintptr_t);
using SetWorld=void(__thiscall*)(void*,const CameraPose*);
ModelSpace original=nullptr;
BindPalette originalBind[3]{};
BindPalette originalGeom[3]{};
std::uintptr_t image=0;
std::atomic<bool> installed{false};
std::atomic<bool> headAttachmentDrawHooksInstalled{false};
bool virtualBindings=false;
std::atomic<std::uint64_t> calls{0},playerCalls{0},applied[2]{},clamped[2]{},rejected{0};
std::atomic<std::uint64_t> insideRenderCalls{0},outsideRenderCalls{0};
std::atomic<std::uint64_t> gpuPalettes{0},gpuRejected{0},headHidden{0};
std::atomic<std::uint64_t> headNeckHidden{0},headHelperHidden{0};
std::atomic<unsigned> headMaskBones{0};
std::atomic<float> eyeLevelOffsetMetres{-.03f};
SRWLOCK eyeDiagnosticLock=SRWLOCK_INIT;EyeAnchorDiagnostic eyeDiagnostic;
std::atomic<bool> bodyIdleRootHeld{false};std::atomic<float> bodyIdleRootYCorrection{0};
std::atomic<std::uint64_t> headAttachmentBypassed{0},headAttachmentHidden{0};
std::atomic<std::uint64_t> nonEyePalettePreserved{0},authoredInteractionDraws{0};
std::atomic<std::uint64_t> authoredHeadPreserved{0},authoredHeadAttachmentPreserved{0};
std::atomic<unsigned> authoredInteractionKind{0};
std::atomic<std::uintptr_t> authoredInteractionAction{0};
std::atomic<std::uint64_t> foreignPaletteRejected{0};
std::atomic<std::uint64_t> headAttachmentRejects[static_cast<unsigned>(NativeHeadKL2Ownership::Reject::Count)]{};
std::atomic<unsigned> headAttachmentLastReject{0},headAttachmentRole{0},headAttachmentCount{0};
std::atomic<std::uintptr_t> headAttachmentRoot{0},headAttachmentOwner{0},headAttachmentEntry{0};
std::atomic<std::uint64_t> gpuUploadInvalidated{0},gpuCacheRejected{0},gpuPaletteReused{0},stereoPathReused{0};
std::atomic<bool> gpuDrawReuse{true};
bool palettePageQualified=false;
std::atomic<std::uint64_t> ownPaletteUploads{0},collapsedHeadUploads{0},shaderRowsInspected{0};
std::atomic<std::uint64_t> gpuBinderCalls{0},gpuPlayerBinds{0},gpuNoContext{0};
std::atomic<std::uint64_t> helperApplied[2]{},lazyVisualPrepared{0},lazyVisualCacheHits{0},lazyVisualRejected{0};
std::atomic<DWORD> frameThread{0},bindThread{0};
std::atomic<float> requestedDistance[2]{},armReach[2]{},targetError[2]{};
std::atomic<float> residualTwistDegrees[2]{};
bool hideHead=true;
std::atomic<bool> meshFastPath{true};
std::atomic<bool> headBinderFastPath{true};
bool stableReloadCamera=true;
std::atomic<bool> stableIdlePose{true},shadowTrackedArms{true},idlePoseActive{false};
std::atomic<std::uint64_t> idlePoseHeld{0},idleEyeHeld{0},shadowPalettes{0},shadowRejected{0};
std::atomic<std::uint64_t> shadowVisualPrepared{0},shadowVisualRejected{0};
std::atomic<std::uint64_t> shadowHeadAttachments{0},shadowHeadRejected{0};
std::atomic<std::uint64_t> preparedCacheHits{0},preparedCacheMisses{0};
std::atomic<std::uintptr_t> shadowVisualEntry{0},shadowVisualCache{0};
std::atomic<std::uint64_t> shadowVisualPair{0},shadowVisualGeneration{0};
std::atomic<float> idleEyeShiftMetres{0};
std::atomic<unsigned> shadowNativeHeadBones{0};
thread_local NativeIdleKL2Math::State idleBody;
bool supportGrip=true,reloadAnimation=true,virtualStock=true;
int aimPitchTenths=0,aimYawTenths=0;
bool handTransfer=true;
std::atomic<unsigned> weaponHand{1};std::atomic<DWORD> weaponHandTick{0};
struct PickupPreference {std::uintptr_t player=0,weapon=0,root=0,model=0;unsigned hand=1;std::uint32_t scene=0,reference=UINT32_MAX,tick=0;std::uint64_t serial=0;};
SRWLOCK pickupLock=SRWLOCK_INIT;PickupPreference pickupPreference;std::uint64_t pickupSerial=0;
std::atomic<bool> handGameplayActive{false};
std::atomic<std::uint64_t> nativeOwnershipEpoch{1};
std::atomic<std::uint64_t> handTransfers{0};
std::atomic<std::uint64_t> leftGripFingersApplied{0};
std::atomic<std::uint64_t> supportGripApplied{0};
SRWLOCK supportDiagnosticLock=SRWLOCK_INIT;
SupportGripDiagnostic supportDiagnosticState;
SupportGripDiagnostic lastHeldSupportDiagnosticState;
std::atomic<std::uint64_t> handGestureEpoch{0};
void PublishSupportDiagnostic(SupportGripDiagnostic next) {
    AcquireSRWLockExclusive(&supportDiagnosticLock);
    const auto& prior=supportDiagnosticState;
    next.samples=prior.samples+1;next.eligibleSamples=prior.eligibleSamples+next.eligible;
    next.sourceSamples=prior.sourceSamples+next.sourceProved;next.candidateSamples=prior.candidateSamples+next.candidateValid;
    next.pressedSamples=prior.pressedSamples+next.pressed;next.heldSamples=prior.heldSamples+next.held;
    next.appliedSamples=prior.appliedSamples+next.applied;next.retainedSamples=prior.retainedSamples+next.retained;
    next.sourceLosses=prior.sourceLosses+(prior.held&&!next.sourceProved);
    supportDiagnosticState=next;
    if(next.held)lastHeldSupportDiagnosticState=next;
    ReleaseSRWLockExclusive(&supportDiagnosticLock);
}
std::atomic<std::uint64_t> reloadCameraHeld{0};
std::atomic<float> reloadCameraShiftMetres{0};
thread_local NativeReloadCameraKL2Math::State reloadCamera;
bool headAttachmentProfile=false;
std::atomic<std::uintptr_t> lastPlayer{0},lastModel{0};
std::atomic<std::uintptr_t> lastOwnedEntry{0},lastOwnedModel{0};
std::atomic<DWORD> lastOwnedEntryTick{0};
std::atomic<std::uint32_t> lastAge{0};
std::atomic<std::uint64_t> recoilAnchorCalls{0},recoilAnchorHeld{0};
std::atomic<float> recoilAnchorShift[3]{};
thread_local NativeFirstPersonKL2Math::RecoilAnchorState recoilAnchor;
thread_local NativeCameraEyeKL2Math::State opticalEye;
thread_local NativeRecoilPoseKL2Math::State recoilBody;
thread_local NativeThrowableKL2Math::Torso throwTorso;
std::atomic<std::uint64_t> recoilBodyHeld{0},handRecoilApplied[2]{};
std::atomic<bool> recoilBodyActive{false};
bool StationaryRecoilAllowed() {
    if(!NativeWeaponKL2::RecoilSceneActive())return false;
    // Read the game's actual input state; never synthesize input. Motion,
    // crouch, cover, reload/use/switch must retire the standing pose latch.
    // A held Ctrl may mean an already-settled crouch, not a new transition.
    // Release on its edge, then permit a stationary crouched firing pose.
    thread_local unsigned posture=0;
    thread_local DWORD postureTick=0;
    const unsigned current=((GetAsyncKeyState(VK_CONTROL)&0x8000)?1u:0u)|((GetAsyncKeyState('C')&0x8000)?2u:0u);
    const DWORD now=GetTickCount();
    if(current!=posture){posture=current;postureTick=now;}
    if(postureTick&&now-postureTick<300)return false;
    const int keys[]={'W','A','S','D','R','Q','E',VK_SPACE,VK_SHIFT};
    for(int key:keys)
        if(GetAsyncKeyState(key)&0x8000)return false;
    return true;
}
bool ReadBytes(std::uintptr_t address,void* output,std::size_t count);
bool GroundEyeRoot(std::uintptr_t player,CameraPose& root,NativeLocomotionKL2Ownership::State& motion);
bool StationaryIdleAllowed(std::uintptr_t player,std::uint32_t reference,std::uintptr_t model) {
    thread_local DWORD settledSince=0,settledTick=0;thread_local std::uintptr_t settledPlayer=0,settledModel=0;
    thread_local std::uint32_t settledReference=UINT32_MAX,settledScene=0;
    const auto now=GetTickCount();const auto scene=NativeWeaponKL2::RecoilSceneGeneration();
    if(settledTick&&now-settledTick>250)settledSince=0;settledTick=now;
    if(settledPlayer!=player||settledModel!=model||settledReference!=reference||settledScene!=scene){
        settledSince=0;settledPlayer=player;settledModel=model;settledReference=reference;settledScene=scene;
    }
    const auto reset=[&](){settledSince=0;return false;};
    if(!stableIdlePose.load(std::memory_order_relaxed)||!StationaryRecoilAllowed()||NativeReloadKL2::Active(player)||NativeThrowableKL2::Throwing(player))return reset();
    std::uint32_t shot=0;if(NativeWeaponKL2::RecentTrackedFire(player,reference,shot)&&now-shot<300)return reset();
    // Speed-hook feedback expires after150ms and can disappear while the
    // player is standing still. Reprove the live, owned ground mover instead.
    CameraPose ground;NativeLocomotionKL2Ownership::State motion;
    if(!GroundEyeRoot(player,ground,motion))return reset();
    thread_local unsigned stance=0;const unsigned nextStance=motion.flags&0x400;
    if(stance!=nextStance){stance=nextStance;return reset();}
    if(!settledSince)settledSince=now;
    return now-settledSince>=450;
}
bool ReadBytes(std::uintptr_t address,void* output,std::size_t count);
bool GroundEyeRoot(std::uintptr_t player,CameraPose& root,NativeLocomotionKL2Ownership::State& motion){
    return stableIdlePose.load(std::memory_order_relaxed)&&NativeLocomotionKL2Ownership::GroundRoot(image,player,ReadBytes,root,motion,nativeLayout->movement);
}

SRWLOCK visualLock=SRWLOCK_INIT;
VisualFrame visual;
std::uint64_t visualGeneration=0;
std::uint64_t visualOwnershipEpoch=0;
SRWLOCK diagnosticLock=SRWLOCK_INIT;
ArmDiagnostic lastDiagnostic[2];
struct CameraFrame {
    bool characterScene=false;
    CameraPose centre{};
    float rawHeadOrientation[4]{},rawHeadPosition[3]{};
    float units=100.f;
    std::uint64_t pairId=0;
    std::uint64_t generation=0;
    std::uint32_t recenterAck=UINT32_MAX;
    DWORD tick=0;
    bool valid=false;
    HandsIPC::Frame hands{};
    struct Rig {
        std::uintptr_t player=0,model=0,rest=0,parentsAddress=0;
        std::uint32_t count=0;
        std::array<std::uint32_t,NativeRigMath::MaximumBones> parents{};
        std::array<std::uint8_t,128> lookup{};
        GripFingersKL2::Chains fingers[2]{};
        bool fingersKnown=false;
        std::uint8_t head=255;
        DWORD tick=0;
        bool valid=false;
    } rig;
};
SRWLOCK frameLock=SRWLOCK_INIT;
CameraFrame publishedFrame;
// The draw thread already owns the small immutable key it published.
// Writers revoke it before changing the shared frame. Full poses and all
// positive ownership checks still use the locked frame.
struct DrawKey {
    std::uint64_t pair=0,generation=0;
    std::uintptr_t actor=0;
    DWORD tick=0;
    bool valid=false,rig=false;
    explicit DrawKey(const CameraFrame& frame):pair(frame.pairId),generation(frame.generation),
        actor(frame.rig.player),tick(frame.tick),valid(frame.valid),rig(frame.rig.valid&&frame.rig.head!=255){}
    DrawKey()=default;
    bool Same(const DrawKey& b)const{
        return generation==b.generation&&pair==b.pair&&tick==b.tick&&actor==b.actor&&valid==b.valid&&rig==b.rig;
    }
};
thread_local DrawKey localKey;
std::atomic<std::uint64_t> activeKey{0};
std::atomic<bool> keyFault{false};
inline DrawKey FrameKey(){
    auto& window=RenderReadKL2::window;
    const bool fast=RenderReadKL2::Consumer::depth==1&&(window.queue&RenderReadKL2::FrameKeys)&&
        localKey.valid&&localKey.generation&&activeKey.load(std::memory_order_acquire)==localKey.generation&&
        !keyFault.load(std::memory_order_relaxed);
    if(fast){
        ++window.counts.frames;
        if(!(window.queue&RenderReadKL2::QueueVerify))return localKey;
    }
    AcquireSRWLockShared(&frameLock);
    const DrawKey result(publishedFrame);
    ReleaseSRWLockShared(&frameLock);
    if(fast&&result.generation==localKey.generation){
        ++window.counts.compared;
        if(!localKey.Same(result)){++window.counts.stale;keyFault.store(true);}
    }
    return result;
}
SRWLOCK rawRigLock=SRWLOCK_INIT;
RigMetadataCache::Entry<CameraFrame::Rig> rigMetadataCache;
static_assert(RigMetadataCache::MaximumBones==NativeRigMath::MaximumBones,"rig metadata parent bound");
std::atomic<std::uint64_t> frameGeneration{0};
thread_local bool inHook=false;
thread_local unsigned headGeomDepth=0;
thread_local HandsIPC::Consumer consumer;
std::atomic<unsigned> handSourceReject{0},handSourceTick{0};
thread_local std::array<std::array<float,12>,NativeRigMath::MaximumBones> gpuPalette;
thread_local unsigned uploadedHead=NativeRigMath::MaximumBones;
struct TwistHistory {
    std::uintptr_t player=0,model=0,rest=0;
    std::uint32_t recenterAck=0;
    std::uint64_t ownership=0;
    struct Side {bool valid=false;std::uint64_t pair=0;DWORD tick=0;float angle=0.f;} side[2];
};
thread_local TwistHistory twistHistory;
thread_local NativeHeadMath::AuthoredHeadView authoredHeadView;
struct PreparedDraw {
    std::array<std::array<float,12>,NativeRigMath::MaximumBones> palette{};
    NativeTrackedShadowKL2Math::Palette shadowPalette{};
    NativeTrackedShadowKL2Math::Key shadowKey{};
    CameraPose rawRoot{},renderRoot{},shadowHeadFrom{},shadowHeadTo{};bool shadowHeadHeld=false;
    VisualFrame visual{};
    std::array<NativeRigMath::Result,2> armResult{};
    std::array<NativeRigMath::ArmHelpers,2> helpers{};
    ArmDiagnostic diagnostic[2]{};
    float requested[2]{},reach[2]{},error[2]{};
    std::uintptr_t entry=0,cache=0;
    std::uint64_t generation=0;
    std::uint64_t ownershipEpoch=0;
    unsigned count=0,head=NativeRigMath::MaximumBones;
    unsigned hiddenBones=0;
    unsigned nativeShadowHeadBones=0;
    bool modified=false,hidden=false,rootModified=false,neckHidden=false,neckHelperHidden=false;
    std::uintptr_t authoredAction=0;
};
SRWLOCK preparedLock=SRWLOCK_INIT;
PreparedDraw preparedCache;
bool preparedValid=false;
struct ShadowBodyHint {NativeTrackedShadowKL2Math::Key key{};DWORD tick=0;};
thread_local ShadowBodyHint shadowBodyHint;
struct HeadFrameCache {
    NativeHeadKL2Ownership::Snapshot attachments;
    std::uint64_t transactionTag=0,negativeTag=0;
    std::uint64_t generation=0;
    bool valid=false;
    struct Geometry {
        std::uintptr_t address=0;
        std::uint64_t generation=0;
        NativeHeadKL2Ownership::Match match;
        NativeHeadKL2Ownership::Reject reason=NativeHeadKL2Ownership::Reject::None;
        bool owned=false;
    };
    std::array<Geometry,512> geometry{};
};
thread_local HeadFrameCache headFrameCache;
thread_local NativeGeometryKL2::StereoDraw stereoPaths;
thread_local NativeHeadKL2Ownership::NegativeAncestors negativeHeadAncestors;
thread_local NativeHeadKL2Ownership::NegativeAncestors negativeHeadEntries;

template<class T> bool Read(std::uintptr_t address,T& value) {
    return RenderReadKL2::Read(RenderReadKL2::Hands,address,&value,sizeof(value));
}
bool ReadBytes(std::uintptr_t address,void* output,std::size_t count) {
    return RenderReadKL2::Read(RenderReadKL2::Hands,address,output,count);
}
bool Writable(std::uintptr_t address,std::size_t bytes) {
    MEMORY_BASIC_INFORMATION page{};
    if(!address||address+bytes<address||!VirtualQuery(reinterpret_cast<void*>(address),&page,sizeof(page))||
       page.State!=MEM_COMMIT||(page.Protect&(PAGE_GUARD|PAGE_NOACCESS)))return false;
    const auto protection=page.Protect&0xff;
    return (protection==PAGE_READWRITE||protection==PAGE_WRITECOPY||protection==PAGE_EXECUTE_READWRITE||protection==PAGE_EXECUTE_WRITECOPY)&&
        address+bytes<=reinterpret_cast<std::uintptr_t>(page.BaseAddress)+page.RegionSize;
}
bool LocalPlayer(std::uintptr_t& player) {
    return NativeWeaponKL2Ownership::CurrentPlayer(image,ReadBytes,player,nativeLayout->player,gpuDrawReuse.load(std::memory_order_relaxed));
}
bool Player(std::uintptr_t model,std::uintptr_t& player) {
    std::uintptr_t currentModel=0;
    return LocalPlayer(player)&&Read(player+0x70,currentModel)&&currentModel==model;
}
bool FrameSnapshot(CameraFrame& output) {
    AcquireSRWLockShared(&frameLock);output=publishedFrame;ReleaseSRWLockShared(&frameLock);
    const DWORD now=GetTickCount();
    return output.valid&&HandsIPC::Fresh(now,output.tick)&&VRBridge::Ready();
}
bool GpuRoot(std::uintptr_t entry,CameraPose& root) {
    std::uint32_t poseIndex=0;std::uintptr_t instances=0;
    return Read(image+nativeLayout->camera.gpuIndex,poseIndex)&&poseIndex<=1&&
        Read(entry+0x15C+poseIndex*sizeof(std::uintptr_t),instances)&&!instances&&
        Read(entry+0x20+poseIndex*sizeof(CameraPose),root)&&ValidatePose(root,.05f);
}
bool RigMetadataCurrent(const RigMetadataCache::Key& key) {
    return key.scene==NativeWeaponKL2::RecoilSceneGeneration()&&key.ownership==nativeOwnershipEpoch.load();
}
bool ReadRigMetadataKey(std::uintptr_t model,std::uintptr_t player,RigMetadataCache::Key& key,
                        std::array<std::uint8_t,NativeRigMath::MaximumBones>& parentBytes) {
    key.scene=NativeWeaponKL2::RecoilSceneGeneration();key.ownership=nativeOwnershipEpoch.load();
    std::uint32_t count=0;std::uintptr_t parentsAt=0,rest=0,verified=0;
    if(!Player(model,verified)||verified!=player||
       !Read(model+0x4A0,count)||count<2||count>NativeRigMath::MaximumBones||
       !Read(model+0x10,parentsAt)||!Read(model+4,rest)||!rest||
       !Read(player+4,key.actorRoot)||!key.actorRoot||!Read(key.actorRoot+0x68,key.roleResource))return false;
    if(!ReadBytes(parentsAt,parentBytes.data(),count))return false;
    for(unsigned i=1;i<count;++i)if(parentBytes[i]>=i)return false;
    key.player=player;key.model=model;key.rest=rest;key.parents=parentsAt;key.count=count;
    return key.Valid()&&RigMetadataCurrent(key);
}
bool CaptureRigMetadata(const RigMetadataCache::Key& key,const std::uint8_t* parentBytes,CameraFrame::Rig& captured) {
    const auto model=key.model,player=key.player;const auto count=key.count;
    for(unsigned i=1;i<count;++i)captured.parents[i]=parentBytes[i];
    // KL2 changed eBoneID: use its own resource-backed standard-bone getter,
    // whose non-mutating lookup is pinned below. Never reuse KL1 role IDs.
    using Lookup=int(__thiscall*)(void*,unsigned char);
    const auto lookup=reinterpret_cast<Lookup>(image+nativeLayout->skeleton.boneLookup);
    captured.lookup.fill(255);
    for(unsigned standard:{6u,7u,17u,18u,19u,20u,22u,23u,24u,25u,31u,32u,36u}) {
        const int index=lookup(reinterpret_cast<void*>(player),static_cast<unsigned char>(standard));
        if(index>0&&static_cast<unsigned>(index)<count)captured.lookup[standard]=static_cast<std::uint8_t>(index);
    }
    using ByName=int(__thiscall*)(void*,const char*);
    const auto byName=reinterpret_cast<ByName>(image+nativeLayout->skeleton.boneByName);
    const char* names[]={"LEFT_FORETWIST","RIGHT_FORETWIST","LEFT_FORETWIST1","RIGHT_FORETWIST1",
                         "XTRA_MUS_L_UPPERARM","XTRA_MUS_R_UPPERARM","XTRA_MUS_NECK","SPINE","LEFT_THIGH","RIGHT_THIGH"};
    for(unsigned i=0;i<10;++i) {
        const int index=byName(reinterpret_cast<void*>(player),names[i]);
        if(index>0&&static_cast<unsigned>(index)<count)captured.lookup[100+i]=static_cast<std::uint8_t>(index);
    }
    captured.fingersKnown=true;
    for(unsigned side=0;side<2;++side){auto& chains=captured.fingers[side];chains.wrist=captured.lookup[side?25:20];
        if(chains.wrist>=count)captured.fingersKnown=false;
        for(unsigned finger=0;finger<5;++finger)for(unsigned joint=0;joint<3;++joint){
            char name[32];std::snprintf(name,sizeof(name),"%s_FINGER_%u%s",side?"RIGHT":"LEFT",finger,joint==0?"":joint==1?"_1":"_2");
            const int at=byName(reinterpret_cast<void*>(player),name);
            if(at<=0||static_cast<unsigned>(at)>=count||captured.parents[at]!=(joint?chains.index[finger][joint-1]:chains.wrist)){
                captured.fingersKnown=false;chains.index[finger][joint]=255;
            }else chains.index[finger][joint]=static_cast<unsigned>(at);
        }
    }
    captured.player=player;captured.model=model;captured.rest=key.rest;captured.parentsAddress=key.parents;captured.count=count;
    captured.head=captured.lookup[7];captured.tick=GetTickCount();captured.valid=true;return true;
}
bool RigMetadata(std::uintptr_t model,std::uintptr_t player,CameraFrame::Rig& captured) {
    RigMetadataCache::Key key;
    std::array<std::uint8_t,NativeRigMath::MaximumBones> parents{};
    if(!ReadRigMetadataKey(model,player,key,parents))return false;
    AcquireSRWLockShared(&rawRigLock);
    const bool cached=rigMetadataCache.Find(key,parents.data(),captured);
    ReleaseSRWLockShared(&rawRigLock);
    if(cached)return RigMetadataCurrent(key);
    CameraFrame::Rig next;
    if(!CaptureRigMetadata(key,parents.data(),next))return false;
    // Resource replacement or an ownership/scene transition during native
    // role lookup must not publish a mixed topology. No failed read can hit.
    RigMetadataCache::Key checked;
    std::array<std::uint8_t,NativeRigMath::MaximumBones> checkedParents{};
    if(!ReadRigMetadataKey(model,player,checked,checkedParents)||!RigMetadataCache::Same(key,checked)||
       std::memcmp(parents.data(),checkedParents.data(),key.count))return false;
    AcquireSRWLockExclusive(&rawRigLock);
    const bool current=RigMetadataCurrent(key);
    if(current)rigMetadataCache.Publish(key,parents.data(),next);
    ReleaseSRWLockExclusive(&rawRigLock);
    if(!current)return false;
    captured=next;return true;
}
NativeRigMath::ArmHelpers Helpers(const CameraFrame& camera,unsigned side,unsigned upper,unsigned lower,unsigned count) {
    NativeRigMath::ArmHelpers result;
    const auto& lookup=camera.rig.lookup;const auto& parents=camera.rig.parents;
    const unsigned twist0=lookup[side?101:100],twist1=lookup[side?103:102],muscle=lookup[side?105:104];
    if(twist0<count&&twist0!=lower&&parents[twist0]==upper) {
        result.foreTwist=twist0;
        if(twist1<count&&parents[twist1]==twist0)result.foreTwist1=twist1;
    }
    if(muscle>0&&muscle<count&&muscle!=upper&&parents[muscle]==parents[upper])result.upperMuscle=muscle;
    return result;
}
bool SolveGpuRig(const CameraFrame& camera,const std::array<Bone,NativeRigMath::MaximumBones>& originalPose,
                 const CameraPose* bind,Bone* pose,const std::array<std::uint8_t,NativeRigMath::MaximumBones>& recovered,
                 std::array<std::uint8_t,NativeRigMath::MaximumBones>& changed,PreparedDraw& draw) {
    const auto& pairedHands=camera.hands;
    const auto& parents=camera.rig.parents;const auto& lookup=camera.rig.lookup;
    auto& output=draw.visual;
    output.player=camera.rig.player;output.model=camera.rig.model;output.rest=camera.rig.rest;
    if(camera.rig.fingersKnown)for(unsigned side=0;side<2;++side){
        bool complete=true;const auto& chain=camera.rig.fingers[side];
        for(unsigned finger=1;finger<5;++finger){const auto index=chain.index[finger][0];
            if(index>=draw.count||!recovered[index])complete=false;}
        if(chain.wrist>=draw.count||!recovered[chain.wrist])complete=false;
        if(complete){
            output.rawPalmValid[side]=WeaponHandsPalm::Capture(originalPose.data(),draw.count,chain,camera.units,output.rawPalmLocal[side]);
            output.palmValid[side]=WeaponHandsPalm::Capture(pose,draw.count,chain,camera.units,output.palmLocal[side]);
        }
    }
    output.sourceEntry=draw.entry;output.sourceCache=draw.cache;output.sourceGeneration=camera.generation;
    output.centre=camera.centre;
    output.trackingOrientation={camera.rawHeadOrientation[0],camera.rawHeadOrientation[1],
                                camera.rawHeadOrientation[2],camera.rawHeadOrientation[3]};
    output.tick=GetTickCount();output.unitsPerMetre=camera.units;output.pairId=camera.pairId;
    output.inputTick=pairedHands.tick;
    output.recenterAck=camera.recenterAck;
    output.rawRoot=draw.rawRoot;output.renderRoot=draw.renderRoot;
    output.bodyAvailableForMesh=ValidatePose(draw.rawRoot,.05f)&&ValidatePose(draw.renderRoot,.05f);
    const bool tracking=pairedHands.present&&pairedHands.mounted&&HandsIPC::Fresh(output.tick,pairedHands.tick)&&
        HandsMath::ValidHeadReference(pairedHands.head);
    const bool humanShield=NativeBodyKL2::HumanShieldFrame(camera.rig.player,camera.pairId);
    Vec3 elbowPole[2]={{1.f,-.5f,0},{-1.f,-.5f,0}};
    const unsigned leftShoulder=lookup[18],rightShoulder=lookup[23];
    if(leftShoulder<draw.count&&rightShoulder<draw.count&&recovered[leftShoulder]&&recovered[rightShoulder]) {
        const Vec3 down=NativeRigMath::Inverse(draw.renderRoot.basis,{0,-1,0});
        for(unsigned side=0;side<2;++side) {
            Vec3 anatomical;
            if(NativeArmMath::ElbowPole(pose[leftShoulder].position,pose[rightShoulder].position,down,side,anatomical))
                elbowPole[side]=anatomical;
        }
    }
    std::array<Bone,NativeRigMath::MaximumBones> next;
    bool any=false;
    thread_local NativeReloadKL2Math::Blend reloadBlend;
    thread_local Stable029Support::State supportState;
    const bool reloadActive=NativeReloadKL2::Active(camera.rig.player);
    std::uint32_t rightItem=0,leftItem=0;
    namespace Ownership=NativeWeaponKL2Ownership;
    const bool physicalInventory=VrInventoryKL2::Enabled();
    VrInventoryKL2::HeldAmmo leftGun;
    VrInventoryKL2::View inventorySolve;
    bool dual=false;
    unsigned primary=1;
    const bool held=tracking&&NativeWeaponKL2::RecoilSceneActive()&&
        Read(camera.rig.player+Ownership::kHandOffset[1]+0x60,rightItem)&&
        Read(camera.rig.player+Ownership::kHandOffset[0]+0x60,leftItem)&&
        (physicalInventory?VrInventoryKL2::HeldHands(camera.rig.player,rightItem,primary,dual,&leftGun,&inventorySolve)&&primary<2:
            !leftItem||leftItem==rightItem)&&
        Ownership::HeldBy(image,camera.rig.player,rightItem,1,ReadBytes,*nativeLayout);
    // Waiting for a replacement magazine is not a hand pose. Preserve
    // the foregrip until the support hand actually grips a reload part.
    const bool physicalManip=physicalInventory?
        held&&!dual&&NativeReloadKL2::HandGripActive(camera.rig.player,1-primary):
        NativeReloadKL2::PhysicalActive(camera.rig.player);
    thread_local Stable029Transfer::State transfer;
    thread_local std::uint64_t observedGestureEpoch=0;
    const auto gestureEpoch=handGestureEpoch.load();
    if(observedGestureEpoch!=gestureEpoch){supportState={};transfer={};observedGestureEpoch=gestureEpoch;}
    const Vec3 positions[2]={{pairedHands.hands[0].position[0],pairedHands.hands[0].position[1],pairedHands.hands[0].position[2]},
        {pairedHands.hands[1].position[0],pairedHands.hands[1].position[1],pairedHands.hands[1].position[2]}};
    std::uint32_t carriedObject=0;
    const bool carrying=(Read(camera.rig.player+0x2D48,carriedObject)&&carriedObject)||
        NativeThrowableKL2::Holding(camera.rig.player,camera.generation);
    // A hidden native slot may still own a reload animation. It must never
    // capture an empty hand or the independently aimed second weapon.
    if(physicalInventory&&(!held||dual||carrying||humanShield))reloadBlend={};
    const float reloadWeight=reloadBlend.Step(camera.rig.model,camera.recenterAck,output.tick,
        tracking&&reloadAnimation&&reloadActive&&!humanShield&&!physicalManip&&(!physicalInventory||(held&&!dual&&!carrying)));
    // Use one recovered native palette for the pre-IK contact and mesh.
    for(unsigned side=0;side<2;++side){
        const auto wrist=lookup[side?25:20];
        if(wrist<draw.count&&recovered[wrist]){
            output.rawWrist[side]=NativeRigMath::ToWorld(draw.rawRoot,originalPose[wrist]);
            const auto attacher=lookup[side?31:32];
            if(attacher<draw.count&&recovered[attacher]){
                output.rawAttachment[side]=NativeRigMath::ToWorld(draw.rawRoot,originalPose[attacher]);
                output.attachmentValid[side]=ValidatePose(output.rawAttachment[side],.05f);
            }
        }
    }
    HeldWeaponPose::Definition heldPose;
    const auto supportScene=NativeWeaponKL2::RecoilSceneGeneration();
    const bool independentGun=physicalInventory&&held&&!dual&&!humanShield;
    const bool haveOwnedPose=held&&!humanShield&&(!carrying||independentGun)&&
        NativeWeaponKL2::CaptureHeldPose(output,rightItem,supportScene,heldPose);
    if(physicalInventory){
        heldPose.alignSidearm=true;
        // Only the published inventory assigns a hand. No proximity timer,
        // idle animation or native equip may move a held gun between hands.
        output.weaponHand=held?primary:1;
        if(held){
            output.inventoryTick=inventorySolve.ownershipTick;
            for(unsigned hand=0;hand<2;++hand)if(inventorySolve.held&(1u<<hand)){
                output.inventoryWeapon[hand]=inventorySolve.slots.hand[hand].address;
                output.inventoryReference[hand]=inventorySolve.slots.hand[hand].reference;
            }
        }
        if(held&&leftGun.item&&leftGun.item.address==(primary?leftItem:rightItem)){
            output.leftWeapon=leftGun.item.address;
            output.leftSelection=leftGun.selection;
            output.leftCategory=leftGun.category;
            if(!primary)heldPose.selection=leftGun.selection;
        }
        if(held&&weaponHandTick.load()&&weaponHand.load()!=primary)++handTransfers;
    }else{
        const auto betweenHands=Subtract(positions[0],positions[1]);
        const bool transferOneHanded=handTransfer&&haveOwnedPose&&
            (transfer.hand==0||(Finite(betweenHands)&&Dot(betweenHands,betweenHands)<=.14f*.14f))&&
            HeldWeaponPose::TransferReady(heldPose,output.palmValid);
        const auto previousHand=transfer.hand;
        output.weaponHand=transfer.Step({camera.rig.player,rightItem,camera.recenterAck,supportScene},
            positions,pairedHands.grip,transferOneHanded&&HandsMath::ValidPose(pairedHands.hands[0])&&HandsMath::ValidPose(pairedHands.hands[1]),
            reloadActive||physicalManip,output.tick);
        if(previousHand!=output.weaponHand)++handTransfers;
    }
    weaponHand=output.weaponHand;weaponHandTick=output.tick;
    const unsigned primaryHand=output.weaponHand,otherHand=1u-primaryHand;
    heldPose.key.primaryHand=primaryHand;
    const float otherGrip=pairedHands.grip[otherHand];
    const bool supportEligible=supportGrip&&held&&!dual&&!humanShield&&!carrying&&!physicalManip&&
        (physicalInventory?PrimaryGripAlignment::Applicable(heldPose.category):primaryHand==1);
    SupportGripDiagnostic supportDiagnostic;
    supportDiagnostic.weaponHand=primaryHand;supportDiagnostic.supportHand=otherHand;
    supportDiagnostic.tick=output.tick;supportDiagnostic.player=camera.rig.player;supportDiagnostic.model=camera.rig.model;
    supportDiagnostic.weapon=rightItem;supportDiagnostic.leftItem=leftItem;supportDiagnostic.pairId=output.pairId;
    supportDiagnostic.enabled=supportGrip;supportDiagnostic.tracking=tracking;supportDiagnostic.owned=held;
    supportDiagnostic.eligible=supportEligible;supportDiagnostic.grip=otherGrip;
    supportDiagnostic.pressed=std::isfinite(otherGrip)&&otherGrip>.55f;
    const auto physicalSeparation=Subtract(positions[0],positions[1]);
    if(Finite(physicalSeparation))supportDiagnostic.handSeparationMetres=std::sqrt(Dot(physicalSeparation,physicalSeparation));
    supportDiagnostic.reason=!supportGrip?SupportGripReason::Disabled:!tracking?SupportGripReason::Tracking:
        !held?SupportGripReason::NoHeldGun:!physicalInventory&&primaryHand!=1?SupportGripReason::Transferred:SupportGripReason::HandUnavailable;
    // Source wrists are needed before solving either physical hand (the gun
    // may now be carried by the left controller while native ownership stays).
    CameraPose controllerTarget[2];bool armComplete[2]{},controllerValid[2]{};
    for(unsigned side=0;side<2;++side){
        const auto& hand=pairedHands.hands[side];
        const unsigned upper=lookup[side?23:18],lower=lookup[side?24:19],wrist=lookup[side?25:20];
        // Native left arm/fingers retain the real victim contact. The right
        // weapon arm can still aim from its VR controller; no item transfer or
        // cosmetic foregrip may steal the carrier's occupied supporting hand.
        if(humanShield&&side==0)continue;
        bool physicalValid=false;
        if(tracking&&HandsMath::ValidPose(hand)){
            physicalValid=NativeHandsMath::TrackedController(camera.centre,output.trackingOrientation,
                hand.orientation,hand.position,pairedHands.head.position,side,camera.units,controllerTarget[side]);
        }
        if(physicalValid){
            const auto& head=pairedHands.head.position;
            output.trackingOffset[side]=Subtract(positions[side],Vec3{head[0],head[1],head[2]});
        }
        PublishController(output,side,physicalValid,controllerTarget[side],pairedHands.grip[side],pairedHands.trigger[side]);
        if(!tracking||!HandsMath::ValidPose(hand)||upper>=draw.count||lower>=draw.count||wrist>=draw.count||
           parents[lower]!=upper||parents[wrist]!=lower)continue;
        draw.helpers[side]=Helpers(camera,side,upper,lower,draw.count);armComplete[side]=true;
        for(unsigned i=1;i<draw.count;++i)
            if(NativeRigMath::AffectedByArm(i,upper,parents.data(),draw.helpers[side])&&!recovered[i]){armComplete[side]=false;break;}
        if(!armComplete[side])continue;
        controllerValid[side]=physicalValid;
        if(physicalValid&&physicalInventory&&held&&(!carrying||independentGun)&&!humanShield&&(dual||side==primaryHand))
            controllerTarget[side]=PrimaryGripAlignment::Trim(controllerTarget[side],side,aimPitchTenths,aimYawTenths);
        std::uint32_t firingTick=0;int firingSide=-1;
        if(controllerValid[side]&&!humanShield&&(!physicalInventory||held)&&NativeWeaponKL2::RecoilSceneActive()&&
           NativeWeaponKL2::RecentTrackedFire(camera.rig.player,camera.recenterAck,firingTick,&firingSide)&&
           (firingSide==1?primaryHand:dual?otherHand:0u)==side){
            const float kick=NativeRecoilPoseKL2Math::HandKickMetres(output.tick,firingTick);
            controllerTarget[side].position=Subtract(controllerTarget[side].position,Scale(controllerTarget[side].basis.right,kick*camera.units));
            if(kick>0)++handRecoilApplied[side];
        }
    }
    // One immutable contact and one ordered pose solve. The primary contact
    // comes from the retained authored socket, independent of visibility or
    // the age/order of the last gun draw. Foregrip steering cannot replace it.
    const bool havePose=haveOwnedPose&&controllerValid[primaryHand];
    // Reserve a new squeeze beside the real bolt before the broad foregrip
    // sphere can claim it. An already held foregrip retains its ownership.
    bool mechanismPriority=false;
    if(!dual&&!supportState.held&&havePose&&controllerValid[otherHand]&&otherGrip>.4f){
        // Use the same authored barrel/wrist correction as the real solve.
        // Testing the unaligned controller could move a long gun's handle
        // outside this volume before either gesture owns the free hand.
        auto acquisitionState=supportState;
        const auto acquisition=HeldWeaponPose::Prepare(acquisitionState,heldPose,controllerTarget[primaryHand],controllerTarget[otherHand],camera.units,
            output.tick,camera.pairId,otherGrip,false,reloadActive||reloadWeight>0,
            output.palmValid[primaryHand]?&output.palmLocal[primaryHand]:nullptr,primaryHand);
        mechanismPriority=NativeReloadKL2::PreferSlideGrip(camera.rig.player,rightItem,otherHand,acquisition.primary,controllerTarget[otherHand]);
    }
    const bool beltPriority=physicalInventory&&supportEligible&&otherGrip>.4f&&
        inventorySolve.beltClaim[otherHand].address==rightItem&&rightItem;
    const bool supportContext=supportEligible&&controllerValid[0]&&controllerValid[1]&&!mechanismPriority&&!beltPriority;
    const bool wasHeld=supportState.held;
    const bool wasPressed=supportState.pressed;
    const bool gap=supportState.valid&&output.tick-supportState.tick>250;
    const bool reset=!supportState.valid||!Stable029Support::Same(supportState.key,heldPose.key)||supportState.units!=camera.units||gap;
    const bool pressed=std::isfinite(otherGrip)&&otherGrip>(!reset&&supportState.pressed?.4f:.55f);
    const auto physicalPrimary=controllerTarget[primaryHand];
    HeldWeaponPose::Targets targets;
    const auto constrain=[&](unsigned side,const HeldWeaponPose::Definition& def,const HeldWeaponPose::Targets& solved){
        controllerTarget[side]=solved.primary;
        if(!solved.gripKnown)return;
        NativeAimKL2::WeaponRequest request;const auto& key=def.key;
        request.key={key.player,key.weapon,key.root,key.weaponModel,key.marker,key.markerGeometry,key.model,key.scene,key.reference,side};
        request.wrist=solved.primary;request.grip=solved.grip;request.marker=def.marker;request.actorRoot=draw.rawRoot;
        request.units=camera.units;request.tick=output.tick;request.pair=camera.pairId;
        CameraPose contact;if(NativeAimKL2::ConstrainWeapon(request,contact))controllerTarget[side]=contact;
    };
    if(havePose){
        supportDiagnostic.primaryCanonical=heldPose.canonical;
        supportDiagnostic.primaryPalmKnown=heldPose.palmKnown&&output.palmValid[primaryHand];
        ShoulderStock::Frame stock;
        if(physicalInventory&&supportContext&&virtualStock&&pressed)
            stock=ShoulderStock::FromHead(camera.centre,
                {camera.rawHeadOrientation[0],camera.rawHeadOrientation[1],camera.rawHeadOrientation[2],camera.rawHeadOrientation[3]},
                primaryHand,heldPose.category);
        targets=HeldWeaponPose::Prepare(supportState,heldPose,physicalPrimary,controllerTarget[otherHand],camera.units,
            output.tick,camera.pairId,otherGrip,supportContext,reloadActive||reloadWeight>0,
            output.palmValid[primaryHand]?&output.palmLocal[primaryHand]:nullptr,primaryHand,stock.length>0?&stock:nullptr);
        constrain(primaryHand,heldPose,targets);
        supportDiagnostic.primaryPointer=physicalPrimary;
        if(targets.aligned){
            supportDiagnostic.primaryAligned=true;supportDiagnostic.primaryCategory=targets.alignment.category;
            supportDiagnostic.primaryBeforeDegrees=targets.alignment.beforeDegrees;
            supportDiagnostic.primaryAfterDegrees=targets.alignment.afterDegrees;
        }
    }else supportState={};
    if(dual&&held&&!humanShield&&!carrying&&controllerValid[otherHand]&&leftItem&&leftItem!=rightItem){
        HeldWeaponPose::Definition second;
        if(NativeWeaponKL2::CaptureHeldPose(output,leftItem,supportScene,second,0)){
            second.alignSidearm=physicalInventory;
            if(output.leftWeapon==leftItem)second.selection=output.leftSelection;
            Stable029Support::State independent;
            const auto solved=HeldWeaponPose::Prepare(independent,second,controllerTarget[otherHand],{},camera.units,
                output.tick,camera.pairId,0,false,false,output.palmValid[otherHand]?&output.palmLocal[otherHand]:nullptr,otherHand);
            constrain(otherHand,second,solved);
        }
    }
    bool supportPrepared=false;
    if(supportContext){
        supportDiagnostic.sourceProved=havePose;supportDiagnostic.candidateValid=targets.candidateValid;
        supportDiagnostic.sourceAgeMs=heldPose.drawAgeMs;supportDiagnostic.sourceReject=havePose?0:1;
        supportDiagnostic.nativeSeparationMetres=heldPose.nativeSeparationMetres;
        supportDiagnostic.pressed=pressed;supportDiagnostic.edge=!reset&&pressed&&!wasPressed;
        supportDiagnostic.controller=controllerTarget[otherHand];
        if(havePose&&targets.candidateValid){
            const auto base=targets.aligned?targets.alignment.wrist:physicalPrimary;
            const auto requested=NativeWeaponKL2Math::ToWorld(base,targets.candidate);
            const auto distance=Scale(Subtract(controllerTarget[otherHand].position,requested.position),1.f/camera.units);
            supportDiagnostic.captureDistanceMetres=std::sqrt(Dot(distance,distance));
        }
        supportPrepared=havePose&&targets.supportActive;
        if(supportPrepared&&supportState.held&&supportState.stock.valid&&virtualStock&&physicalInventory)
            output.stockStrength=supportState.stock.strength*supportState.weight;
        supportDiagnostic.held=supportState.held;supportDiagnostic.weight=supportState.weight;
        supportDiagnostic.retained=wasHeld&&!reset&&supportState.held;supportDiagnostic.frozen=supportState.held;
        supportDiagnostic.requestValid=havePose&&(supportState.weight>0||targets.candidateValid);
        if(supportDiagnostic.requestValid)supportDiagnostic.socket=supportState.weight>0?supportState.socket:targets.candidate;
        supportDiagnostic.reason=!havePose?SupportGripReason::SourceProof:
            reloadActive||reloadWeight>0?SupportGripReason::Reload:
            supportState.held?SupportGripReason::Held:supportState.weight>0?SupportGripReason::BlendRelease:
            !std::isfinite(otherGrip)||otherGrip<0||otherGrip>1?SupportGripReason::InvalidInput:
            gap?SupportGripReason::TrackingGap:!targets.candidateValid?SupportGripReason::CandidateUnavailable:
            !pressed?SupportGripReason::Released:reset?SupportGripReason::ContextChanged:
            supportDiagnostic.edge&&supportDiagnostic.captureDistanceMetres>.18f?SupportGripReason::OutOfReach:SupportGripReason::NeedFreshPress;
    }
    // Solve the gun hand first so reload's supporting wrist uses the actual
    // reachable tracked wrist, including the arm-length clamp.
    for(unsigned side:{primaryHand,otherHand}) {
        const auto& hand=pairedHands.hands[side];
        const unsigned upper=lookup[side?23:18],lower=lookup[side?24:19],wrist=lookup[side?25:20];
        if(wrist<draw.count&&recovered[wrist]) {
            output.finalWrist[side]=NativeRigMath::ToWorld(draw.renderRoot,pose[wrist]);
            output.wrist[side]=output.finalWrist[side];
            output.availableForMesh[side]=ValidatePose(output.rawWrist[side],.05f)&&ValidatePose(output.finalWrist[side],.05f);
        }
        if(side==otherHand){supportDiagnostic.gunTracked=output.tracked[primaryHand];supportDiagnostic.supportAvailable=output.availableForMesh[side];
            supportDiagnostic.handPoseValid=HandsMath::ValidPose(hand);}
        if(!controllerValid[side])continue;
        CameraPose target=controllerTarget[side];
        if(side==otherHand&&!dual&&reloadWeight>0&&output.tracked[primaryHand]) {
            CameraPose reloadTarget;
            const auto gun=Stable029Transfer::Wrist(output.finalWrist[primaryHand],primaryHand,1);
            const auto support=Stable029Transfer::Wrist(output.rawWrist[0],0,side);
            if(NativeReloadKL2Math::Target(output.rawWrist[1],gun,support,target,reloadWeight,reloadTarget)) {
                target=reloadTarget;NativeReloadKL2::ArmApplied();
            }
        }
        if(side==otherHand&&!dual&&(!physicalInventory||held)&&physicalManip&&output.tracked[primaryHand]&&
           NativeReloadKL2::ReloadHandTarget(camera.rig.player,side,output.finalWrist[primaryHand],target))
            NativeReloadKL2::ArmApplied();
        if(side==otherHand&&output.tracked[primaryHand]&&output.availableForMesh[side]) {
            const auto& gun=output.finalWrist[primaryHand];
            supportDiagnostic.gunWrist=gun;
            if(supportDiagnostic.requestValid)
                supportDiagnostic.requestedSupport=NativeWeaponKL2Math::ToWorld(gun,supportDiagnostic.socket);
            if(supportPrepared&&!physicalManip){
                // Primary IK may clamp its position to the reachable wrist.
                // Attach to THAT final gun frame, not the physical controller
                // or a previous eye's/native-animation wrist frame.
                const auto attached=NativeWeaponKL2Math::ToWorld(gun,supportState.socket);
                CameraPose supportTarget;
                if(NativeReloadKL2Math::Target(gun,gun,attached,
                    target,supportState.weight,supportTarget)){
                    target=supportTarget;++supportGripApplied;supportDiagnostic.applied=true;
                }
            }
        } else if(side==otherHand)supportState={};
        if(side==1&&!humanShield&&!haveOwnedPose){CameraPose throwingTarget;
            if(NativeThrowableKL2::ArmTarget(camera.rig.player,camera.recenterAck,camera.pairId,camera.units,
                camera.centre,target,throwingTarget))target=throwingTarget;}
        const CameraPose modelTarget=NativeRigMath::ToModel(draw.renderRoot,target);
        draw.requested[side]=NativeArmMath::Length(Subtract(modelTarget.position,pose[upper].position))/camera.units;
        draw.reach[side]=(NativeArmMath::Length(Subtract(pose[lower].position,pose[upper].position))+
                          NativeArmMath::Length(Subtract(pose[wrist].position,pose[lower].position)))/camera.units;
        NativeRigMath::ArmOptions options;options.helpers=draw.helpers[side];
        const auto& history=twistHistory.side[side];
        const auto twistNow=GetTickCount();
        options.twistReferenceValid=twistHistory.player==camera.rig.player&&twistHistory.model==camera.rig.model&&
            twistHistory.rest==camera.rig.rest&&twistHistory.ownership==draw.ownershipEpoch&&
            twistHistory.recenterAck==pairedHands.recenterAck&&history.valid&&twistNow-history.tick<=300&&camera.pairId>=history.pair;
        options.twistReferenceRadians=options.twistReferenceValid?history.angle:0.f;
        if(options.twistReferenceValid)options.twistStepRadians=camera.pairId==history.pair?0.f:
            std::clamp(float(twistNow-history.tick)*.01256637f,.18f,.65f);
        auto& result=draw.armResult[side];
        Stable029Support::ArmAnchor armAnchor;
        const bool anchoredSupport=side==otherHand&&supportState.held&&supportDiagnostic.applied&&!reloadActive&&!physicalManip&&reloadWeight==0;
        std::array<Bone,NativeRigMath::MaximumBones> authoredArm;
        const Bone* armInput=pose;Vec3 pole=elbowPole[side];
        if(anchoredSupport&&Stable029Support::SeedAuthoredArm(pose,originalPose.data(),parents.data(),draw.count,
            upper,options.helpers,authoredArm.data())){
            armInput=authoredArm.data();
            // The authored supporting arm is always left. The native right
            // elbow belongs to the trigger pose and would twist the right
            // forearm when its controller is actually holding the barrel.
            const auto a=lookup[18],b=lookup[19],c=lookup[20];
            Stable029Support::AuthoredWristPole({originalPose[a].position,originalPose[b].position,originalPose[c].position},
                originalPose[c].basis,modelTarget,armInput[upper].position,pole,side==1);
            options.twistReferenceValid=false;
        }
        const bool solved=anchoredSupport?
            Stable029Support::SolveAnchoredArm(armInput,parents.data(),draw.count,upper,lower,wrist,modelTarget,
                pole,next.data(),result,options,camera.units,armAnchor):
            NativeRigMath::SolveArm(pose,parents.data(),draw.count,upper,lower,wrist,modelTarget,
                elbowPole[side],next.data(),result,options);
        if(anchoredSupport){supportDiagnostic.reachAdjusted=armAnchor.adjusted;supportDiagnostic.reachBoundsRejected=armAnchor.boundsRejected;
            supportDiagnostic.reachScale=armAnchor.reachScale;supportDiagnostic.extensionMetres=armAnchor.extensionMetres;
            supportDiagnostic.unanchoredErrorMetres=armAnchor.unanchoredErrorMetres;}
        if(!solved){
            if(side==otherHand&&supportDiagnostic.applied){supportDiagnostic.reason=SupportGripReason::IKRejected;supportDiagnostic.applied=false;}
            continue;
        }
        std::memcpy(pose,next.data(),draw.count*sizeof(Bone));
        for(unsigned i=1;i<draw.count;++i)
            if(NativeRigMath::AffectedByArm(i,upper,parents.data(),draw.helpers[side]))changed[i]=1;
        draw.error[side]=NativeArmMath::Length(Subtract(pose[wrist].position,modelTarget.position))/camera.units;
        if(side==otherHand){supportDiagnostic.targetErrorMetres=draw.error[side];supportDiagnostic.ikClamped=result.clamped;}
        output.finalWrist[side]=NativeRigMath::ToWorld(draw.renderRoot,pose[wrist]);output.wrist[side]=output.finalWrist[side];
        output.availableForMesh[side]=ValidatePose(output.rawWrist[side],.05f)&&ValidatePose(output.finalWrist[side],.05f);
        output.tracked[side]=true;output.active[side]=true;
        output.trigger[side]=pairedHands.trigger[side];output.grip[side]=pairedHands.grip[side];
        Quat reference;
        const Vec3 velocity{pairedHands.linearVelocity[side][0],pairedHands.linearVelocity[side][1],pairedHands.linearVelocity[side][2]};
        if(pairedHands.velocityValid[side]&&Finite(velocity)&&Dot(velocity,velocity)<=900.f&&
           NormalizeQuaternion(output.trackingOrientation,reference)){
            output.linearVelocity[side]=MapTracking(camera.centre.basis,Rotate(Conjugate(reference),velocity));
            output.velocityValid[side]=Finite(output.linearVelocity[side]);
        }
        auto& diagnostic=draw.diagnostic[side];diagnostic.valid=true;
        diagnostic.player=camera.rig.player;diagnostic.model=camera.rig.model;
        diagnostic.pairId=camera.pairId;diagnostic.generation=camera.generation;
        diagnostic.tick=output.tick;diagnostic.trackingAgeMs=output.tick-pairedHands.tick;
        const unsigned roles[6]={upper,lower,wrist,options.helpers.foreTwist,options.helpers.foreTwist1,options.helpers.upperMuscle};
        for(unsigned role=0;role<6;++role) {
            diagnostic.bone[role]=roles[role];
            if(roles[role]<draw.count) {
                const auto& raw=originalPose[roles[role]];const auto& final=pose[roles[role]];
                diagnostic.original[role]={raw.basis,raw.position};diagnostic.solved[role]={final.basis,final.position};
            }
        }
        diagnostic.rawRoot=draw.rawRoot;diagnostic.renderRoot=draw.renderRoot;
        diagnostic.target=target;diagnostic.centre=camera.centre;
        std::memcpy(diagnostic.controllerPosition,hand.position,sizeof(diagnostic.controllerPosition));
        std::memcpy(diagnostic.controllerOrientation,hand.orientation,sizeof(diagnostic.controllerOrientation));
        std::memcpy(diagnostic.headPosition,pairedHands.head.position,sizeof(diagnostic.headPosition));
        std::memcpy(diagnostic.cameraRawHeadOrientation,camera.rawHeadOrientation,sizeof(diagnostic.cameraRawHeadOrientation));
        diagnostic.residualTwistRadians=result.residualTwistRadians;diagnostic.unitsPerMetre=camera.units;
        any=true;
    }
    const bool anatomicalReload=!dual&&NativeReloadKL2::FingerContactEnabled();
    struct MagazineFingers {
        std::uintptr_t player=0,model=0,rest=0,item=0;
        std::uint64_t gestures=0;
        std::uint32_t scene=0,reference=0;
        float units=0;
        GripFingersKL2::MagazineGrasp grasp[2]{};
    };
    thread_local MagazineFingers magazineFingers;
    if(!held||!anatomicalReload||humanShield||carrying||magazineFingers.player!=output.player||
       magazineFingers.model!=output.model||magazineFingers.rest!=output.rest||magazineFingers.item!=rightItem||
       magazineFingers.reference!=camera.recenterAck||magazineFingers.scene!=supportScene||
       magazineFingers.gestures!=gestureEpoch||magazineFingers.units!=camera.units)
        magazineFingers={output.player,output.model,output.rest,rightItem,gestureEpoch,supportScene,camera.recenterAck,camera.units,{}};
    const auto propHands=physicalInventory&&carrying?NativeThrowableKL2::DrawHands(camera.rig.player,camera.generation):0u;
    if(camera.rig.fingersKnown&&!humanShield&&(!carrying||independentGun||propHands)&&(physicalInventory||(held&&(primaryHand==0||anatomicalReload)))){
        bool complete=true;for(const auto& chains:camera.rig.fingers)for(const auto& finger:chains.index)
            for(auto at:finger)if(at>=draw.count||!recovered[at])complete=false;
        if(complete){
            // Measure a private closed donor before contact fitting. Publishing
            // an already fitted pose would feed the previous frame's part
            // placement back into its own anchor. Open free hands stay open.
            std::array<Bone,NativeRigMath::MaximumBones> gripPose;
            const bool needDonor=held&&(primaryHand==0||anatomicalReload);
            if(needDonor)std::memcpy(gripPose.data(),pose,draw.count*sizeof(Bone));
            const bool mirrored=needDonor&&GripFingersKL2::Mirror(originalPose.data(),gripPose.data(),draw.count,
                camera.rig.fingers[1],camera.rig.fingers[0],camera.units);
            for(unsigned side=0;side<2;++side){
                if(propHands&(1u<<side)){
                    const auto& chains=camera.rig.fingers[side];
                    if(output.active[side]&&GripFingersKL2::Handle(pose,draw.count,chains,camera.units)){
                        for(const auto& finger:chains.index)for(auto at:finger)changed[at]=1;
                        CameraPose contact;
                        if(GripFingersKL2::Cavity(pose,draw.count,chains,camera.units,contact)){
                            output.handleCentre[side]=contact.position;
                            output.handleValid[side]=true;
                        }
                    }
                    continue;
                }
                if(carrying&&(!independentGun||side!=primaryHand))continue;
                auto& grasp=magazineFingers.grasp[side];
                if(!output.active[side]||side==output.weaponHand||(grasp.tick&&output.tick-grasp.tick>120))grasp={};
                if(!output.active[side])continue;
                const auto& chains=camera.rig.fingers[side];
                CameraPose contact;
                if(held&&anatomicalReload&&(side||mirrored)&&GripFingersKL2::Cavity(gripPose.data(),draw.count,chains,camera.units,contact))
                    NativeReloadKL2::SetFingerContact(output.player,output.model,output.rest,side,contact,camera.units);
                const bool partGrip=held&&anatomicalReload&&side!=output.weaponHand&&NativeReloadKL2::HandGripActive(output.player,side);
                bool edited=false;
                CameraPose shape;Vec3 half;bool slide=false;
                const bool partKnown=partGrip&&output.active[output.weaponHand]&&
                    NativeReloadKL2::HandGripGeometry(output.player,side,output.finalWrist[output.weaponHand],
                        output.finalWrist[side],shape,half,slide);
                if(slide)grasp={};
                if(side==0&&mirrored&&(output.weaponHand==0||(partGrip&&(!partKnown||slide)&&!grasp.valid))){
                    for(const auto& finger:chains.index)for(auto at:finger)pose[at]=gripPose[at];
                    edited=true;++leftGripFingersApplied;
                }
                if(partKnown&&!slide&&!grasp.valid&&(side||mirrored)){
                    // Grip geometry uses the current solved wrist. Fit a
                    // private donor so the first rendered sample can fade in.
                    const auto modelShape=NativeRigMath::ToModel(draw.renderRoot,shape);
                    GripFingersKL2::Fit(gripPose.data(),draw.count,chains,modelShape,half,camera.units);
                    grasp.Capture(gripPose.data(),chains);
                }
                if(grasp.Apply(pose,chains,partGrip,output.tick))edited=true;
                if(physicalInventory&&!edited&&side==1&&primaryHand==0&&supportDiagnostic.applied){
                    // Exchange the two donor poses, including finger curl.
                    // Never read back the left trigger pose we just edited.
                    edited=GripFingersKL2::Mirror(originalPose.data(),pose,draw.count,
                        camera.rig.fingers[0],camera.rig.fingers[1],camera.units);
                }
                const bool occupied=held&&(dual||side==primaryHand||supportDiagnostic.applied||physicalManip||
                                           reloadActive||reloadWeight>0);
                if(physicalInventory&&!occupied&&!edited&&!NativeThrowableKL2::Throwing(output.player)){
                    // Locomotion supplies an open left hand. Generate a closed
                    // target from the bind hand before blending controller curl.
                    edited=GripFingersKL2::EmptyGrip(pose,bind,draw.count,chains,camera.units,
                        output.grip[side],output.trigger[side]);
                }else if(physicalInventory&&held&&!side&&!edited&&!partGrip&&
                         (dual||primaryHand==0)&&!mirrored){
                    edited=GripFingersKL2::Handle(pose,draw.count,chains,camera.units);
                }
                if(edited)for(const auto& finger:chains.index)for(auto at:finger)changed[at]=1;
            }
        }
    }
    if(output.availableForMesh[otherHand])supportDiagnostic.finalSupport=output.finalWrist[otherHand];
    PublishSupportDiagnostic(supportDiagnostic);
    return any;
}
bool OwnedEntry(const CameraFrame& camera,std::uintptr_t entry,std::uintptr_t& cache,unsigned& count) {
    NativeHandsKL2Profile::OwnedDraw owned;
    if(!NativeHandsKL2Profile::Resolve(image,entry,0,ReadBytes,owned,*nativeLayout,gpuDrawReuse.load(std::memory_order_relaxed))||
       owned.player!=camera.rig.player||owned.model!=camera.rig.model||
       owned.modelCount!=camera.rig.count||owned.rest!=camera.rig.rest)return false;
    cache=owned.cache;count=owned.paletteCount;return true;
}
bool CurrentGeneration(const CameraFrame& camera) {
    AcquireSRWLockShared(&frameLock);
    const bool valid=publishedFrame.valid&&publishedFrame.generation==camera.generation;
    ReleaseSRWLockShared(&frameLock);return valid;
}
bool OriginalAuthoredHead(const CameraFrame& camera,std::uintptr_t action,const Vec3& nativeEye){
    return authoredHeadView.Original(camera.rig.player,camera.rig.model,action,camera.recenterAck,
        camera.pairId,GetTickCount(),camera.centre.position,nativeEye,camera.units);
}
bool PrepareDraw(const CameraFrame& camera,std::uintptr_t entry,PreparedDraw& draw,std::uintptr_t expectedCache=0) {
    ProfileTiming::Scope profile(ProfileTiming::RigPrepare);
    std::uintptr_t cache=0;unsigned count=0;
    if(!camera.rig.valid||!OwnedEntry(camera,entry,cache,count)||(expectedCache&&cache+0x90!=expectedCache))return false;
    NativeAuthoredInteractionKL2::Snapshot interaction;
    const bool authored=camera.characterScene||NativeAuthoredInteractionKL2::Current(image,camera.rig.player,ReadBytes,interaction,*nativeLayout);
    const auto ownershipEpoch=nativeOwnershipEpoch.load();
    AcquireSRWLockShared(&preparedLock);
    const bool cached=preparedValid&&preparedCache.generation==camera.generation&&preparedCache.entry==entry&&
        preparedCache.cache==cache&&preparedCache.count==count&&preparedCache.ownershipEpoch==ownershipEpoch&&preparedCache.authoredAction==(authored?interaction.action:0);
    if(cached)draw=preparedCache;
    ReleaseSRWLockShared(&preparedLock);
    if(cached){++preparedCacheHits;return CurrentGeneration(camera)&&nativeOwnershipEpoch.load()==ownershipEpoch;}
    ++preparedCacheMisses;
    PreparedDraw next;next.entry=entry;next.cache=cache;next.count=count;next.generation=camera.generation;
    next.ownershipEpoch=ownershipEpoch;
    next.authoredAction=authored?interaction.action:0;
    authoredInteractionKind=static_cast<unsigned>(interaction.kind);authoredInteractionAction=next.authoredAction;
    if(authored){CancelHandGestures();recoilBody={};idleBody={};idlePoseActive=false;recoilAnchor={};reloadCamera={};++authoredInteractionDraws;}
    std::array<NativeSkinMath::BindLocal,NativeRigMath::MaximumBones> local;
    std::array<CameraPose,NativeRigMath::MaximumBones> bind;
    if(!GpuRoot(entry,next.rawRoot)||
       !ReadBytes(camera.rig.rest,local.data(),count*sizeof(local[0]))||
       !ReadBytes(cache+0x90,next.palette.data(),count*sizeof(next.palette[0]))||
       !bindPoseCache.Resolve(local.data(),camera.rig.parents.data(),count,bind.data()))return false;
    std::array<Bone,NativeRigMath::MaximumBones> pose{};
    std::array<std::uint8_t,NativeRigMath::MaximumBones> recovered{},changed{};
    for(unsigned i=0;i<count;++i)recovered[i]=NativeSkinMath::PoseFromValidatedBind(bind[i],next.palette[i].data(),pose[i]);
    const auto originalPose=pose;next.renderRoot=next.rawRoot;
    NativeHumanShieldKL2::Snapshot heldShield;
    const bool shielded=NativeHumanShieldKL2::CaptureOwned(image,camera.rig.player,ReadBytes,heldShield,*nativeLayout);
    if(shielded){recoilBody={};idleBody={};idlePoseActive=false;recoilAnchor={};reloadCamera={};}
    const unsigned attacher=camera.rig.lookup[36],head=camera.rig.head;
    Vec3 anatomicalEye;
    const bool eyeMarker=attacher<count&&head<count&&attacher>head&&
        NativeRigMath::Descendant(attacher,head,camera.rig.parents.data());
    if(head>=count||!recovered[head]||
       !NativeSkinMath::AnatomicalEye(bind[head],bind[eyeMarker?attacher:head],pose[head],camera.units,anatomicalEye))return false;
    std::uint32_t firingTick=0;
    NativeWeaponKL2::RecentTrackedFire(camera.rig.player,camera.recenterAck,firingTick);
    const auto originalEye=Add(next.rawRoot.position,NativeRigMath::Transform(next.rawRoot.basis,anatomicalEye));
    const NativeRecoilPoseKL2Math::Key recoilKey{camera.rig.player,camera.rig.model,camera.rig.rest,camera.recenterAck,count,NativeWeaponKL2::RecoilSceneGeneration()};
    const bool throwing=NativeThrowableKL2::Throwing(camera.rig.player);
    if(throwing){recoilBody={};idleBody={};idlePoseActive=false;}
    bool bodyHeld=false;
    if(!authored&&!shielded&&!throwing&&!NativeRecoilPoseKL2Math::Pose(recoilBody,recoilKey,next.rawRoot,originalEye,camera.units,GetTickCount(),firingTick,
        StationaryRecoilAllowed(),originalPose.data(),recovered.data(),pose.data(),changed.data(),bodyHeld))return false;
    recoilBodyActive=bodyHeld;if(bodyHeld)++recoilBodyHeld;
    Vec3 idleAnatomy;
    if(!NativeSkinMath::AnatomicalEye(bind[head],bind[eyeMarker?attacher:head],pose[head],camera.units,idleAnatomy))return false;
    const auto idleCaptureEye=Add(next.rawRoot.position,NativeRigMath::Transform(next.rawRoot.basis,idleAnatomy));
    CameraPose actorRoot;NativeLocomotionKL2Ownership::State idleMotion;
    const bool ground=!authored&&!shielded&&GroundEyeRoot(camera.rig.player,actorRoot,idleMotion);
    const bool idleGround=ground&&!throwing;
    const auto& idleReference=idleGround?actorRoot:next.rawRoot;
    bool idleHeld=false;
    if(!authored&&!shielded&&!throwing&&!NativeIdleKL2Math::Pose(idleBody,recoilKey,idleReference,idleCaptureEye,camera.units,GetTickCount(),
        StationaryIdleAllowed(camera.rig.player,camera.recenterAck,camera.rig.model),pose.data(),recovered.data(),pose.data(),changed.data(),idleHeld,idleGround,&next.rawRoot))return false;
    idlePoseActive=idleHeld;if(idleHeld)++idlePoseHeld;
    if(bodyHeld||idleHeld) {
        // Keep native finger motion relative to the wrist while torso/feet
        // retain the standing pose. Arm IK subsequently follows fresh Touch.
        for(unsigned side=0;side<2;++side) {
            const unsigned wrist=camera.rig.lookup[side?25:20];if(wrist>=count||!recovered[wrist])continue;
            const CameraPose raw{originalPose[wrist].basis,originalPose[wrist].position};
            const CameraPose held{pose[wrist].basis,pose[wrist].position};
            for(unsigned i=wrist+1;i<count;++i)if(recovered[i]&&NativeRigMath::Descendant(i,wrist,camera.rig.parents.data())) {
                const CameraPose child{originalPose[i].basis,originalPose[i].position};
                const auto local=NativeRigMath::ToModel(raw,child);
                const auto fresh=NativeRigMath::ToWorld(held,{local.basis,local.position});
                pose[i]={fresh.basis,fresh.position};changed[i]=1;
            }
        }
        if(!NativeSkinMath::AnatomicalEye(bind[head],bind[eyeMarker?attacher:head],pose[head],camera.units,anatomicalEye))return false;
    }
    const unsigned left=camera.rig.lookup[18],right=camera.rig.lookup[23];
    const auto drawTick=GetTickCount();const auto& tracking=camera.hands;
    const bool throwTracking=!authored&&!shielded&&tracking.present&&tracking.mounted&&HandsIPC::Fresh(drawTick,tracking.tick)&&
        HandsMath::ValidHeadReference(tracking.head)&&(tracking.hands[1].flags&(HandsIPC::kOrientation|HandsIPC::kPosition))==
        (HandsIPC::kOrientation|HandsIPC::kPosition);
    if(!throwTracking)throwTorso.retention={};
    const unsigned stance=(ground?2u:0u)|((idleMotion.flags&0x400)?1u:0u);
    const bool holdingThrowable=throwTracking&&!throwing&&NativeThrowableKL2::Holding(camera.rig.player,camera.generation);
    const bool throwHeld=throwTracking&&NativeThrowableKL2Math::HoldTorso(throwTorso,recoilKey,ownershipEpoch,stance,
        camera.units,drawTick,holdingThrowable,throwing,camera.rig.lookup[107],left,right,camera.rig.parents.data(),pose.data(),
        recovered.data(),changed.data(),camera.rig.lookup[104],camera.rig.lookup[105]);
    if(throwHeld&&!NativeSkinMath::AnatomicalEye(bind[head],bind[eyeMarker?attacher:head],pose[head],camera.units,anatomicalEye))return false;
    Vec3 rawLine{},bindLine{};
    if(left<count&&right<count&&recovered[left]&&recovered[right]) {
        rawLine=Subtract(pose[right].position,pose[left].position);
        bindLine=Subtract(bind[right].position,bind[left].position);
    }
    CameraPose bodyReference=next.rawRoot;
    const bool rootHeld=idleGround&&idleHeld&&NativeIdleKL2Math::DrawRoot(idleBody,recoilKey,actorRoot,camera.units,GetTickCount(),bodyReference);
    bodyIdleRootHeld=rootHeld;bodyIdleRootYCorrection=(bodyReference.position.y-next.rawRoot.position.y)/camera.units;
    if(!authored&&!NativeBodyKL2::Adjust(camera.rig.player,bodyReference,anatomicalEye,rawLine,bindLine,
                             next.renderRoot,&camera.centre.position))return false;
    const bool leanHeld=!authored&&!shielded&&NativeBodyMath::LeanTorso(pose.data(),camera.rig.parents.data(),count,
        recovered.data(),changed.data(),camera.rig.lookup[107],head,left,right,anatomicalEye,next.renderRoot,
        NativeBodyKL2::Lean(camera.rig.player),camera.units,camera.rig.lookup[108],camera.rig.lookup[109]);
    // Unknown/short torso geometry falls back to following the headset with
    // the whole visible root, rather than leaving a detached avatar behind.
    if(!authored&&!shielded&&!leanHeld)next.renderRoot.position=Add(next.renderRoot.position,NativeBodyKL2::Lean(camera.rig.player));
    next.rootModified=std::memcmp(&next.rawRoot,&next.renderRoot,sizeof(next.rawRoot))!=0;
    next.modified=(!authored&&SolveGpuRig(camera,originalPose,bind.data(),pose.data(),recovered,changed,next))||bodyHeld||idleHeld||throwHeld||leanHeld;
    NativeHeadMath::Mask headMask;
    const bool originalAuthoredHead=authored&&!camera.characterScene&&OriginalAuthoredHead(camera,interaction.action,originalEye);
    if(originalAuthoredHead)++authoredHeadPreserved;
    const bool headMaskKnown=head>0&&head<count&&recovered[head]&&
        NativeHeadMath::BuildMask(count,camera.rig.parents.data(),head,camera.rig.lookup[6],
            camera.rig.lookup[106],left,right,headMask)&&recovered[headMask.pivot];
    const bool collapseHead=(hideHead||camera.characterScene)&&!originalAuthoredHead&&headMaskKnown;
    std::array<float,12> collapsedHead{};
    if(collapseHead&&!NativeHeadMath::CollapseMatrix(pose[headMask.pivot].position,collapsedHead))return false;
    if(collapseHead) {
        next.hiddenBones=headMask.count;next.neckHidden=headMask.includesNeck;
        next.neckHelperHidden=headMask.includesHelper;
    }
    auto nativePalette=next.palette;
    if((idleHeld||throwHeld||leanHeld)&&headMaskKnown){
        for(unsigned i=0;i<count;++i)
            if(headMask.bones[i]&&recovered[i]&&!NativeSkinMath::PaletteFromValidatedBind(bind[i],pose[i],nativePalette[i].data()))return false;
        next.shadowHeadFrom=NativeRigMath::ToWorld(next.renderRoot,originalPose[head]);
        next.shadowHeadTo=NativeRigMath::ToWorld(next.renderRoot,pose[head]);next.shadowHeadHeld=true;
    }
    for(unsigned i=0;i<count;++i) {
        if(changed[i]&&!NativeSkinMath::PaletteFromValidatedBind(bind[i],pose[i],next.palette[i].data()))return false;
    }
    if(headMaskKnown&&NativeTrackedShadowKL2Math::Compose(nativePalette,next.palette,headMask.bones.data(),count,next.shadowPalette)){
        next.nativeShadowHeadBones=headMask.count;
        next.shadowKey={camera.rig.player,camera.rig.model,camera.rig.rest,entry,cache,camera.pairId,camera.generation,
            camera.recenterAck,NativeWeaponKL2::RecoilSceneGeneration(),count};
    }
    for(unsigned i=0;i<count;++i) {
        if(collapseHead&&headMask.bones[i]) {
            next.palette[i]=collapsedHead;next.hidden=true;
        }
    }
    next.head=next.hidden?head:NativeRigMath::MaximumBones;next.modified=next.modified||next.hidden;
    AcquireSRWLockShared(&frameLock);
    if(!publishedFrame.valid||publishedFrame.generation!=camera.generation||nativeOwnershipEpoch.load()!=ownershipEpoch) {ReleaseSRWLockShared(&frameLock);return false;}
    AcquireSRWLockExclusive(&preparedLock);preparedCache=next;preparedValid=true;ReleaseSRWLockExclusive(&preparedLock);
    ReleaseSRWLockShared(&frameLock);draw=next;return true;
}
void CommitDraw(const CameraFrame& camera,const PreparedDraw& draw) {
    const DWORD now=GetTickCount();lastAge=camera.hands.tick?now-camera.hands.tick:UINT32_MAX;
    if(twistHistory.player!=camera.rig.player||twistHistory.model!=camera.rig.model||twistHistory.rest!=camera.rig.rest||
       twistHistory.ownership!=draw.ownershipEpoch||
       twistHistory.recenterAck!=camera.hands.recenterAck) {
        twistHistory={};twistHistory.player=camera.rig.player;twistHistory.model=camera.rig.model;
        twistHistory.recenterAck=camera.hands.recenterAck;twistHistory.rest=camera.rig.rest;twistHistory.ownership=draw.ownershipEpoch;
    }
    for(unsigned side=0;side<2;++side)if(draw.visual.active[side]) {
        ++applied[side];if(draw.armResult[side].clamped)++clamped[side];
        requestedDistance[side]=draw.requested[side];armReach[side]=draw.reach[side];targetError[side]=draw.error[side];
        residualTwistDegrees[side]=draw.armResult[side].residualTwistRadians*57.2957795131f;
        const auto& helpers=draw.helpers[side];
        if(helpers.foreTwist<draw.count||helpers.upperMuscle<draw.count)++helperApplied[side];
        auto& history=twistHistory.side[side];
        if(!history.valid||now-history.tick>300||camera.pairId!=history.pair)
            history={true,camera.pairId,now,draw.armResult[side].residualTwistRadians};
        AcquireSRWLockExclusive(&diagnosticLock);
        auto& previous=lastDiagnostic[side];
        if(!previous.valid||previous.player!=draw.diagnostic[side].player||previous.model!=draw.diagnostic[side].model||
           previous.pairId!=draw.diagnostic[side].pairId)previous=draw.diagnostic[side];
        ReleaseSRWLockExclusive(&diagnosticLock);
    }
}
void __fastcall ModelSpaceHook(void* modelPointer,void*) {
    ++calls;
    original(modelPointer);
    if(inHook||!installed.load())return;
    ProfileTiming::Scope modelTiming(ProfileTiming::ModelSpace);
    const auto model=reinterpret_cast<std::uintptr_t>(modelPointer);
    std::uintptr_t player=0;
    if(!Player(model,player))return;
    ++playerCalls;lastPlayer.store(player);lastModel.store(model);
    CameraFrame camera;const bool active=FrameSnapshot(camera);
    if(active)++insideRenderCalls;else ++outsideRenderCalls;
    inHook=true;
    CameraFrame::Rig captured;
    // Observe immutable rig metadata only, after the native conversion. The
    // animated model+0x4D0 buffer is neither read nor written by this backend.
    if(!RigMetadata(model,player,captured))++rejected;
    inHook=false;
}
std::uint64_t GeometryTag(std::uint64_t generation,std::uint32_t index){
    if(!stereoPaths.stamp)return generation;
    return stereoPaths.Tag(generation,index,nativeOwnershipEpoch.load(std::memory_order_relaxed),
        NativeWeaponKL2::RecoilSceneGeneration());
}
void FinishPalette(void* entryPointer,void* statePointer) {
    ProfileTiming::Scope binderTiming(ProfileTiming::PaletteBind);
    ++gpuBinderCalls;bindThread.store(GetCurrentThreadId());
    const auto entry=reinterpret_cast<std::uintptr_t>(entryPointer);
    const auto state=reinterpret_cast<std::uintptr_t>(statePointer);
    std::uintptr_t player=0,vtable=0,geometry=0,owner=0,model=0,cache=0,bound=0;
    if(meshFastPath.load(std::memory_order_relaxed)&&headBinderFastPath.load(std::memory_order_relaxed)){
        // Negative prefilter only. Reject non-player skeletal draws before
        // repeating the local actor table proof. Every positive still takes
        // the original full LocalPlayer/model/cache/current-generation path.
        std::uintptr_t expected=0;bool active=false;std::uint64_t generation=0;
        AcquireSRWLockShared(&frameLock);expected=publishedFrame.rig.player;generation=publishedFrame.generation;
        active=publishedFrame.valid&&publishedFrame.rig.valid&&HandsIPC::Fresh(GetTickCount(),publishedFrame.tick);
        ReleaseSRWLockShared(&frameLock);
        if(!active||frameThread.load()!=GetCurrentThreadId()||!VRBridge::Ready()){++foreignPaletteRejected;return;}
        const auto index=*reinterpret_cast<const volatile std::uint32_t*>(image+nativeLayout->camera.gpuIndex);
        const auto tag=GeometryTag(generation,index);
        struct Foreign {std::uint64_t tag;std::uintptr_t geometry,player;};
        static thread_local Foreign foreign[512]{};
        if(palettePageQualified&&gpuDrawReuse.load(std::memory_order_relaxed)&&NativeHandsKL2Profile::PaletteEntryPage(entry))
            geometry=*reinterpret_cast<const volatile std::uint32_t*>(entry+0x198);
        else if(!Read(entry+0x198,geometry)){++foreignPaletteRejected;return;}
        auto& previous=foreign[((geometry>>5)^(geometry>>13))&511];
        if(stereoPaths.stamp&&previous.tag==tag&&previous.geometry==geometry&&previous.player==expected){
            ++foreignPaletteRejected;return;
        }
        if(!Read(geometry+0x60,owner)){++foreignPaletteRejected;return;}
        if(owner!=expected){
            if(stereoPaths.stamp)previous={tag,geometry,expected};
            ++foreignPaletteRejected;return;
        }
    }
    if(!LocalPlayer(player)||
       !Read(entry,vtable)||vtable!=image+nativeLayout->skeleton.bonesType||!Read(entry+0x198,geometry)||
       !Read(geometry+0x60,owner)||owner!=player||!Read(player+0x70,model)||!model||
       !Read(entry+0x258,cache)||!cache||!Read(state+0x3CC,bound)||bound!=cache+0x90)return;
    std::uintptr_t verifiedPlayer=0;
    if(!Player(model,verifiedPlayer)||verifiedPlayer!=player)return;
    // Original native binder already restored the native source palette.
    // The exact eye gets masked staging; only a typed caster gets the same
    // solved arms with original native head rows. Other passes stay native.
    const bool eyeDraw=NativeCameraKL2::OwnEyeDraw(state);
    const bool shadowDraw=!eyeDraw&&shadowTrackedArms.load(std::memory_order_relaxed)&&NativeCameraKL2::OwnShadowCasterDraw(state);
    if(!eyeDraw&&!shadowDraw){++nonEyePalettePreserved;return;}
    if(shadowDraw&&!NativeCameraKL2::GuardTrackedShadow(state)){++shadowRejected;return;}
    ++gpuPlayerBinds;
    CameraFrame camera;
    if(!FrameSnapshot(camera)||frameThread.load()!=GetCurrentThreadId()||!camera.rig.valid||
       camera.rig.player!=player||camera.rig.model!=model) {++gpuNoContext;return;}
    if(shadowDraw){
        // A separate skeletal HEAD attachment can share the actor owner and
        // model. It must retain its own native palette/root in the caster.
        // Only the actor's exact native root geometry receives body/arm IK.
        std::uint32_t actorRoot=0;
        if(!Read(player+4,actorRoot)||geometry!=actorRoot){++shadowRejected;return;}
    }
    CameraPose rawWorld,hiddenWorld;
    if(eyeDraw&&Read(state+0x9C,rawWorld)&&HideHeadAttachment(entry,rawWorld,hiddenWorld,state)) {
        reinterpret_cast<SetWorld>(image+nativeLayout->camera.bindWorld)(statePointer,&hiddenWorld);return;
    }
    // A separate HEAD attachment can share the actor owner. Its GPU root is
    // already attached at HEAD, so it cannot become the body's anchor cache.
    if(eyeDraw){lastOwnedEntry.store(entry);lastOwnedModel.store(model);lastOwnedEntryTick.store(GetTickCount());}
    PreparedDraw draw;
    const auto prepare=[&](){
        if(shadowDraw){ProfileTiming::Scope shadowProfile(ProfileTiming::ShadowPalette);return PrepareDraw(camera,entry,draw,bound);}
        return PrepareDraw(camera,entry,draw,bound);
    };
    bool guarded=false;
    const auto slot=state+0x3CC;
    if(!RenderDispatchKL2::PaletteSlot(slot,[&](){return Writable(slot,sizeof(std::uintptr_t));},guarded)||!prepare()){
        ++gpuRejected;return;
    }
    if(shadowDraw){
        const NativeTrackedShadowKL2Math::Key current{camera.rig.player,camera.rig.model,camera.rig.rest,entry,cache,
            camera.pairId,camera.generation,camera.recenterAck,NativeWeaponKL2::RecoilSceneGeneration(),camera.rig.count};
        std::uint32_t currentRoot=0,currentOwner=0,currentModel=0,currentRest=0;
        if(!NativeTrackedShadowKL2Math::Same(draw.shadowKey,current)||!NativeCameraKL2::OwnShadowCasterDraw(state)||
           !Read(player+4,currentRoot)||currentRoot!=geometry||!Read(geometry+0x60,currentOwner)||currentOwner!=player||
           !Read(player+0x70,currentModel)||currentModel!=model||!Read(model+4,currentRest)||currentRest!=camera.rig.rest){
            ++shadowRejected;return;
        }
    }
    // Preview and actual binding share immutable staging for this generation.
    // Only the body binder may replace the palette consumed by the renderer.
    AcquireSRWLockShared(&frameLock);
    if(!publishedFrame.valid||publishedFrame.generation!=camera.generation) {
        ReleaseSRWLockShared(&frameLock);++gpuNoContext;return;
    }
    std::uintptr_t currentCache=0,currentBound=0;
    if(!Read(entry+0x258,currentCache)||currentCache!=draw.cache||
       !Read(state+0x3CC,currentBound)||currentBound!=bound) {
        ReleaseSRWLockShared(&frameLock);++gpuRejected;return;
    }
    const std::uintptr_t paletteAddress=reinterpret_cast<std::uintptr_t>(gpuPalette.data());
    const auto* rows=shadowDraw?draw.shadowPalette.data():draw.palette.data();
    const auto bytes=draw.count*sizeof(gpuPalette[0]);
    static thread_local NativeHandsKL2Profile::PaletteBinding staged{};
    const NativeHandsKL2Profile::PaletteBinding binding{camera.generation,draw.ownershipEpoch,entry,draw.cache,draw.count,shadowDraw};
    std::uintptr_t lastUploaded=0;
    const auto marker=image+nativeLayout->skeleton.lastPalette;
    if(draw.modified&&!Read(marker,lastUploaded)) {
        ReleaseSRWLockShared(&frameLock);++gpuCacheRejected;return;
    }
    // Preserve the engine's GPU palette/part selection only when the same
    // verified draw would overwrite the same TLS allocation byte-for-byte.
    // The engine still chooses the bone subset and performs the actual bind.
    const bool reuse=draw.modified&&lastUploaded==paletteAddress&&gpuDrawReuse.load(std::memory_order_relaxed)&&
        staged.Identical(binding,gpuPalette.data(),rows);
    if(draw.modified&&!reuse&&lastUploaded==paletteAddress&&!Writable(marker,sizeof(std::uintptr_t))) {
        ReleaseSRWLockShared(&frameLock);++gpuCacheRejected;return;
    }
    if(eyeDraw&&NativeCameraKL2::OwnOpticDraw(state)){
        // Preserve the normal physical solve/cache for aim and native Fire,
        // but keep the owned avatar from occluding the narrow optical image.
        // Exact shadow casters never pass OwnOpticDraw and retain VR arms.
        CameraPose hidden;
        if(NativeHeadMath::CollapseWorld(camera.centre,camera.units,hidden))
            reinterpret_cast<SetWorld>(image+nativeLayout->camera.bindWorld)(statePointer,&hidden);
    }else if(draw.rootModified)reinterpret_cast<SetWorld>(image+nativeLayout->camera.bindWorld)(statePointer,&draw.renderRoot);
    if(draw.modified) {
        // 0x7D56C5 consumes state+0x3CC after this binder returns. The native
        // F1BE48 pointer cache would skip changed data at the same TLS address.
        // Retire only our address, leaving all native resource caches intact.
        if(reuse)++gpuPaletteReused;
        else {
            std::memcpy(gpuPalette.data(),rows,bytes);
            staged=binding;
            if(lastUploaded==paletteAddress) {
                *reinterpret_cast<std::uintptr_t*>(marker)=0;++gpuUploadInvalidated;
            }
        }
        if(!guarded)*reinterpret_cast<std::uintptr_t*>(slot)=paletteAddress;
        else if(!RenderDispatchKL2::Bind(slot,bound,paletteAddress)){
            if(auto* scope=RenderDispatchKL2::Scope::Get(RenderDispatchKL2::Palette))scope->Fail();
            ReleaseSRWLockShared(&frameLock);++gpuRejected;return;
        }
        uploadedHead=shadowDraw?NativeRigMath::MaximumBones:draw.head;
    }
    if(shadowDraw){
        shadowBodyHint={draw.shadowKey,GetTickCount()};
        ReleaseSRWLockShared(&frameLock);++shadowPalettes;shadowNativeHeadBones=draw.nativeShadowHeadBones;return;
    }
    AcquireSRWLockExclusive(&visualLock);visual=draw.visual;visualGeneration=camera.generation;visualOwnershipEpoch=draw.ownershipEpoch;ReleaseSRWLockExclusive(&visualLock);
    ReleaseSRWLockShared(&frameLock);
    CommitDraw(camera,draw);
    if(draw.modified)++gpuPalettes;if(draw.hidden)++headHidden;
    if(draw.neckHidden)++headNeckHidden;if(draw.neckHelperHidden)++headHelperHidden;
    headMaskBones.store(draw.hiddenBones);
}
void __fastcall BindPaletteHook0(void* entry,void*,void* state,std::uintptr_t extra) { originalBind[0](entry,state,extra);FinishPalette(entry,state); }
void __fastcall BindPaletteHook1(void* entry,void*,void* state,std::uintptr_t extra) { originalBind[1](entry,state,extra);FinishPalette(entry,state); }
void __fastcall BindPaletteHook2(void* entry,void*,void* state,std::uintptr_t extra) { originalBind[2](entry,state,extra);FinishPalette(entry,state); }
void FinishHeadGeometry(void* entry,void* state) {
    if(headGeomDepth||!state)return;
    ProfileTiming::Scope binderTiming(ProfileTiming::HeadBind);
    // The inner WORLD bind often finished the exact negative HEAD check
    // for this entry in this eye. Only skip a second negative lookup.
    auto* gate=RenderDispatchKL2::Scope::Get(RenderDispatchKL2::Head);
    bool verify=false;
    if(gate&&installed.load(std::memory_order_relaxed)&&headAttachmentProfile&&
       (hideHead||shadowTrackedArms.load(std::memory_order_relaxed))&&
       localKey.valid&&localKey.rig&&localKey.generation&&headFrameCache.valid&&
       headFrameCache.generation==localKey.generation&&headFrameCache.attachments.player==localKey.actor&&
       negativeHeadEntries.Contains(reinterpret_cast<std::uintptr_t>(entry),headFrameCache.attachments,localKey.generation)&&
       meshFastPath.load(std::memory_order_relaxed)&&headBinderFastPath.load(std::memory_order_relaxed)&&
       !keyFault.load(std::memory_order_relaxed)&&HandsIPC::Fresh(GetTickCount(),localKey.tick)&&
       frameThread.load()==GetCurrentThreadId()&&VRBridge::Ready()&&activeKey.load(std::memory_order_acquire)==localKey.generation){
        ++gate->s.head;
        static thread_local unsigned primed=0;
        verify=(gate->mode&RenderDispatchKL2::Check)||primed<128;
        if(!verify){
            RenderCountersKL2::Increment(RenderCountersKL2::NegativeHead);
            headAttachmentLastReject.store(static_cast<unsigned>(NativeHeadKL2Ownership::Reject::Geometry),std::memory_order_relaxed);
            return;
        }
        if(primed<128)++primed;
    }
    CameraPose raw,hidden;
    const bool hide=meshFastPath.load(std::memory_order_relaxed)&&headBinderFastPath.load(std::memory_order_relaxed)?
        HideHeadAttachmentFromState(reinterpret_cast<std::uintptr_t>(entry),reinterpret_cast<std::uintptr_t>(state),hidden):
        (Read(reinterpret_cast<std::uintptr_t>(state)+0x9C,raw)&&HideHeadAttachment(reinterpret_cast<std::uintptr_t>(entry),raw,hidden,reinterpret_cast<std::uintptr_t>(state)));
    if(verify){++gate->s.headChecked;if(hide)gate->Fail();}
    if(hide)
        reinterpret_cast<SetWorld>(image+nativeLayout->camera.bindWorld)(state,&hidden);
}
void __fastcall BindGeomHook0(void* entry,void*,void* state,std::uintptr_t extra) {
    ++headGeomDepth;originalGeom[0](entry,state,extra);--headGeomDepth;FinishHeadGeometry(entry,state);
}
void __fastcall BindGeomHook1(void* entry,void*,void* state,std::uintptr_t extra) {
    ++headGeomDepth;originalGeom[1](entry,state,extra);--headGeomDepth;FinishHeadGeometry(entry,state);
}
void __fastcall BindGeomHook2(void* entry,void*,void* state,std::uintptr_t extra) {
    ++headGeomDepth;originalGeom[2](entry,state,extra);--headGeomDepth;FinishHeadGeometry(entry,state);
}
} // namespace

const char* SupportGripReasonName(SupportGripReason reason) {
    constexpr const char* names[]={"none","disabled","tracking","no_held_gun","transferred","hand_unavailable",
        "source_proof","reload","candidate_unavailable","need_fresh_press","out_of_reach","held",
        "blend_release","released","invalid_input","context_changed","tracking_gap","ik_rejected"};
    const auto value=static_cast<unsigned>(reason);
    return value<sizeof(names)/sizeof(names[0])?names[value]:"unknown";
}

bool Install(bool enabled,LogCallback log) {
    if(installed.load())return true;
    if(!enabled)return false;
    wchar_t path[MAX_PATH]{};
    const DWORD length=GetModuleFileNameW(nullptr,path,MAX_PATH);
    ExecutableIdentity identity;
    if(!length||length>=MAX_PATH||!InspectExecutable(path,identity))return false;
    const auto* profile=Kl2NativeStartLayout::Find(identity);
    if(!profile){
        if(log)log("Native KL2 hands: executable profile is unsupported; native skeleton remains unchanged.");
        return false;
    }
    image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    virtualBindings=identity.IsSteam()||identity.IsLowViolence();
    const auto readRva=[](std::uint32_t rva,void* out,std::size_t bytes){return ReadBytes(image+rva,out,bytes);};
    if(!NativeHandsKL2Profile::SkeletonSites(readRva,static_cast<std::uint32_t>(image),*profile)){
        if(log)log("Native KL2 hands: skeleton/palette profile differs; native animation remains unchanged.");
        return false;
    }
    nativeLayout=profile;
    SYSTEM_INFO info{};GetSystemInfo(&info);
    palettePageQualified=info.dwPageSize==4096&&profile==&Kl2NativeStartLayout::Standard;
    HMODULE module=nullptr;wchar_t settingsPath[MAX_PATH]{};
    if(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         reinterpret_cast<LPCWSTR>(&Install),&module)&&GetModuleFileNameW(module,settingsPath,MAX_PATH)) {
        wchar_t* tail=wcsrchr(settingsPath,L'\\');
        if(tail){wcscpy(tail+1,L"vr.ini");hideHead=GetPrivateProfileIntW(L"Hands",L"HideHead",1,settingsPath)!=0;
            stableReloadCamera=GetPrivateProfileIntW(L"VR",L"StableReloadCamera",1,settingsPath)!=0;
            aimPitchTenths=int(GetPrivateProfileIntW(L"Hands",L"AimPitchTenths",0,settingsPath));
            aimYawTenths=int(GetPrivateProfileIntW(L"Hands",L"AimYawTenths",0,settingsPath));
            supportGrip=GetPrivateProfileIntW(L"Hands",L"SupportGrip",1,settingsPath)!=0;
            virtualStock=GetPrivateProfileIntW(L"Hands",L"VirtualStock",1,settingsPath)!=0;
            handTransfer=GetPrivateProfileIntW(L"Hands",L"HandTransfer",1,settingsPath)!=0;
            reloadAnimation=GetPrivateProfileIntW(L"Hands",L"ReloadAnimation",1,settingsPath)!=0;}
    }
    headAttachmentProfile=NativeHandsKL2Profile::AttachmentSites(readRva,static_cast<std::uint32_t>(image),*nativeLayout);
    constexpr unsigned hookCount=4;
    void* targets[4]={reinterpret_cast<void*>(image+nativeLayout->skeleton.modelSpace),reinterpret_cast<void*>(image+nativeLayout->skeleton.paletteBinder[0]),
        reinterpret_cast<void*>(image+nativeLayout->skeleton.paletteBinder[1]),reinterpret_cast<void*>(image+nativeLayout->skeleton.paletteBinder[2])};
    void* hooks[4]={reinterpret_cast<void*>(&ModelSpaceHook),reinterpret_cast<void*>(&BindPaletteHook0),
        reinterpret_cast<void*>(&BindPaletteHook1),reinterpret_cast<void*>(&BindPaletteHook2)};
    void** originals[4]={reinterpret_cast<void**>(&original),reinterpret_cast<void**>(&originalBind[0]),
        reinterpret_cast<void**>(&originalBind[1]),reinterpret_cast<void**>(&originalBind[2])};
    if(virtualBindings){
        std::array<NativeVirtualSlots::Slot,3> slots;
        for(unsigned i=0;i<3;++i){
            originalBind[i]=reinterpret_cast<BindPalette>(image+nativeLayout->skeleton.paletteBinder[i]);
            slots[i]={reinterpret_cast<void**>(image+nativeLayout->skeleton.bonesType+0x18+i*4),targets[i+1],hooks[i+1]};
        }
        if(!NativeVirtualSlots::Install(slots))return false;
        // Keep the CPU observer out of Steam: all topology consumers
        // already have the lazy owned-frame capture below.
        installed=true;
        if(log)log("Native KL2 hands: verified Bones virtual bind slots installed; native model-conversion and binder code unchanged.");
        return true;
    }
    unsigned created=0;for(;created<hookCount;++created)if(MH_CreateHook(targets[created],hooks[created],originals[created])!=MH_OK)break;
    bool ok=created==hookCount;
    if(ok)for(unsigned i=0;i<hookCount;++i)if(MH_QueueEnableHook(targets[i])!=MH_OK){ok=false;break;}
    if(ok)ok=MH_ApplyQueued()==MH_OK;
    if(!ok){for(unsigned i=0;i<created;++i){MH_DisableHook(targets[i]);MH_RemoveHook(targets[i]);}
        if(log)log("Native KL2 hands: native GPU palette hook installation failed.");return false;}
    if(log)log(headAttachmentProfile?
        "Native KL2 head: exact local HEAD attachment predicate verified; post-binder phase waits until camera validation.":
        "Native KL2 head: attachment profile differs; only verified skeletal head hiding is enabled.");
    installed=true;
    if(log)log("Native KL2 hands: player-only GPU palette arm IK enabled; native gameplay bones remain unchanged.");
    return true;
}
bool InstallHeadAttachmentDrawHooks(LogCallback log) {
    if(headAttachmentDrawHooksInstalled.load())return true;
    if(!installed.load()||!headAttachmentProfile||!hideHead)return false;
    if(!NativeCameraKL2::Installed()) {
        if(log)log("Native KL2 head: phase 2 requires the installed native camera; original binder bytes retained.");return false;
    }
    const auto readRva=[](std::uint32_t rva,void* out,std::size_t bytes){return ReadBytes(image+rva,out,bytes);};
    if(!NativeHandsKL2Profile::GeometrySites(readRva,static_cast<std::uint32_t>(image),*nativeLayout)){
        if(log)log("Native KL2 head: Geom binder changed before phase 2; attachment post-hooks disabled.");
        return false;
    }
    void* targets[]={reinterpret_cast<void*>(image+nativeLayout->skeleton.geometryBinder[0]),reinterpret_cast<void*>(image+nativeLayout->skeleton.geometryBinder[1]),
        reinterpret_cast<void*>(image+nativeLayout->skeleton.geometryBinder[2])};
    void* hooks[]={reinterpret_cast<void*>(&BindGeomHook0),reinterpret_cast<void*>(&BindGeomHook1),reinterpret_cast<void*>(&BindGeomHook2)};
    void** originals[]={reinterpret_cast<void**>(&originalGeom[0]),reinterpret_cast<void**>(&originalGeom[1]),reinterpret_cast<void**>(&originalGeom[2])};
    if(virtualBindings){
        std::array<NativeVirtualSlots::Slot,3> slots;
        for(unsigned i=0;i<3;++i){
            originalGeom[i]=reinterpret_cast<BindPalette>(image+nativeLayout->skeleton.geometryBinder[i]);
            slots[i]={reinterpret_cast<void**>(image+nativeLayout->skeleton.geometryType+0x18+i*4),targets[i],hooks[i]};
        }
        if(!NativeVirtualSlots::Install(slots))return false;
        headAttachmentDrawHooksInstalled=true;
        if(log)log("Native KL2 head: verified Geom virtual bind slots installed; native method code unchanged.");
        return true;
    }
    unsigned created=0;
    for(;created<3;++created)if(MH_CreateHook(targets[created],hooks[created],originals[created])!=MH_OK)break;
    bool okay=created==3;
    if(okay)for(unsigned i=0;i<3;++i)if(MH_QueueEnableHook(targets[i])!=MH_OK){okay=false;break;}
    if(okay)okay=MH_ApplyQueued()==MH_OK;
    if(!okay) {
        for(unsigned i=0;i<created;++i){MH_DisableHook(targets[i]);MH_RemoveHook(targets[i]);}
        if(log)log("Native KL2 head: attachment post-binder hook installation failed.");return false;
    }
    headAttachmentDrawHooksInstalled=true;
    if(log)log("Native KL2 head: post-camera Geom/deformer HEAD attachment scopes installed; native records remain unchanged.");
    return true;
}
void SetFrame(const CameraPose& trackedEye,const float rawHeadOrientation[4],const float rawHeadPosition[3],
              const float eyeOffset[3],float units,std::uint64_t pairId,double sensorTime,std::uint32_t recenterAck,
              std::uint64_t stereoTransaction,unsigned eye,bool characterScene) {
    if(!installed.load()||!ValidatePose(trackedEye)||!rawHeadOrientation||!rawHeadPosition||!eyeOffset||
       !std::isfinite(units)||units<=0||units>100000.f){ClearFrame();return;}
    Quat normalizedHead;
    if(!NormalizeQuaternion({rawHeadOrientation[0],rawHeadOrientation[1],rawHeadOrientation[2],rawHeadOrientation[3]},normalizedHead)||
       !Finite(Vec3{rawHeadPosition[0],rawHeadPosition[1],rawHeadPosition[2]})||
       !Finite(Vec3{eyeOffset[0],eyeOffset[1],eyeOffset[2]})){ClearFrame();return;}
    const DWORD now=GetTickCount();
    HandsIPC::Frame latest{};
    const bool opened=consumer.Open(GetCurrentProcessId());
    const bool read=opened&&consumer.Read(latest,now);
    const unsigned reject=(!opened?1u:0u)|(!read?2u:0u)|(!latest.present?4u:0u)|(!latest.mounted?8u:0u)|
        (!HandsMath::ValidHeadReference(latest.head)?16u:0u)|((sensorTime&&!(std::fabs(latest.sensorTime-sensorTime)<=.25))?32u:0u)|
        ((recenterAck!=UINT32_MAX&&latest.recenterAck!=recenterAck)?64u:0u);
    handSourceReject=reject;handSourceTick=latest.tick;
    const bool handsAvailable=!reject;
    CameraFrame previous,camera;
    AcquireSRWLockShared(&frameLock);previous=publishedFrame;ReleaseSRWLockShared(&frameLock);
    // ClearFrame closes draw authorization between eyes, while the paired
    // tracking sample must survive until the second eye consumes it.
    if(handsAvailable)camera.hands=previous.hands.tick&&previous.pairId==pairId&&
        previous.hands.recenterAck==latest.recenterAck&&HandsIPC::Fresh(now,previous.hands.tick)?previous.hands:latest;
    camera.characterScene=characterScene;
    camera.centre=trackedEye;
    camera.centre.position=Subtract(trackedEye.position,Scale(MapTracking(trackedEye.basis,{eyeOffset[0],eyeOffset[1],eyeOffset[2]}),units));
    camera.rawHeadOrientation[0]=normalizedHead.x;camera.rawHeadOrientation[1]=normalizedHead.y;
    camera.rawHeadOrientation[2]=normalizedHead.z;camera.rawHeadOrientation[3]=normalizedHead.w;
    std::memcpy(camera.rawHeadPosition,rawHeadPosition,sizeof(camera.rawHeadPosition));
    camera.units=units;camera.pairId=pairId;camera.tick=now;camera.valid=true;camera.recenterAck=recenterAck;
    // Only immutable topology is published here. The original animated pose
    // is recovered later from the palette of the actual owned GPU draw.
    std::uintptr_t player=0,model=0;
    // RigMetadata independently requalifies the current local actor/model.
    if(LocalPlayer(player)&&Read(player+0x70,model)) {
        if(!RigMetadata(model,player,camera.rig))camera.rig={};
    }
    camera.generation=frameGeneration.fetch_add(1)+1;
    auto& paths=stereoPaths;
    const bool share=stereoTransaction&&eye<2&&camera.rig.valid&&gpuDrawReuse.load(std::memory_order_relaxed);
    const NativeGeometryKL2::StereoScope scope{share?stereoTransaction:0,pairId,nativeOwnershipEpoch.load(),
        camera.rig.player,camera.rig.model,camera.rig.rest,NativeWeaponKL2::RecoilSceneGeneration(),recenterAck,
        share?*reinterpret_cast<const volatile std::uint32_t*>(image+nativeLayout->camera.gpuIndex):2u};
    paths.Begin(scope,camera.generation,eye);
    AcquireSRWLockExclusive(&frameLock);
    activeKey.store(0,std::memory_order_release);
    publishedFrame=camera;localKey=DrawKey(camera);
    activeKey.store(camera.generation,std::memory_order_release);
    ReleaseSRWLockExclusive(&frameLock);
    frameThread.store(GetCurrentThreadId());
}
void ClearFrame(){AcquireSRWLockExclusive(&frameLock);
    activeKey.store(0,std::memory_order_release);
    publishedFrame.valid=false;
    publishedFrame.generation=frameGeneration.fetch_add(1)+1;ReleaseSRWLockExclusive(&frameLock);}
void CancelHandGestures(){handGestureEpoch.fetch_add(1);weaponHandTick=0;}
void NativeOwnershipChanged(){
    nativeOwnershipEpoch.fetch_add(1);CancelHandGestures();weaponHand=1;
    AcquireSRWLockExclusive(&supportDiagnosticLock);supportDiagnosticState.held=false;supportDiagnosticState.sourceProved=false;supportDiagnosticState.applied=false;supportDiagnosticState.requestValid=false;supportDiagnosticState.weight=0;ReleaseSRWLockExclusive(&supportDiagnosticLock);
    AcquireSRWLockExclusive(&rawRigLock);rigMetadataCache.Clear();ReleaseSRWLockExclusive(&rawRigLock);
    AcquireSRWLockExclusive(&preparedLock);preparedValid=false;ReleaseSRWLockExclusive(&preparedLock);
    AcquireSRWLockExclusive(&visualLock);visual={};visualGeneration=0;visualOwnershipEpoch=0;ReleaseSRWLockExclusive(&visualLock);
}
// The inline WORLD source has already identified the live geometry. A
// shared negative must also be valid for THIS eye's attachment snapshot.
// A changed actor, recenter, pose slot or ownership invalidates the scope.
std::uint64_t PreparedGeometryTag(std::uint64_t generation,std::uintptr_t actor,unsigned slot){
    if(!stereoPaths.stamp||!generation||generation!=stereoPaths.draw||!actor||slot>1||
       stereoPaths.scope.actor!=actor||stereoPaths.scope.slot!=slot||
       !gpuDrawReuse.load(std::memory_order_relaxed)||!headBinderFastPath.load(std::memory_order_relaxed)||
       frameGeneration.load(std::memory_order_relaxed)!=generation||
       stereoPaths.scope.epoch!=nativeOwnershipEpoch.load(std::memory_order_relaxed)||
       stereoPaths.scope.scene!=NativeWeaponKL2::RecoilSceneGeneration())return 0;
    return stereoPaths.stamp;
}
bool ForeignHeadGeometry(std::uint64_t generation,std::uintptr_t actor,std::uintptr_t geometry,std::uint64_t stamp){
    const auto& cache=headFrameCache;
    if(!cache.valid||cache.generation!=generation||cache.attachments.player!=actor||
       cache.transactionTag!=stamp||cache.negativeTag!=stamp)return false;
    if(!negativeHeadAncestors.Contains(geometry,cache.attachments,stamp)){
        // Some arcade actors have no separate HEAD attachment. As in
        // Resolve(), a valid snapshot with no head roles needs no traversal.
        if(cache.attachments.count>cache.attachments.records.size())return false;
        for(unsigned i=0;i<cache.attachments.count;++i)
            if(NativeHeadKL2Ownership::HeadRole(cache.attachments.records[i].role))return false;
    }
    return true;
}
std::uint64_t SharedGeometryCount(){return stereoPathReused.load(std::memory_order_relaxed);}
void RecordForeignHead(std::uintptr_t entry,std::uint64_t generation){
    const auto& cache=headFrameCache;
    if(cache.valid&&cache.generation==generation)
        negativeHeadEntries.Reject(entry,cache.attachments,generation);
}
std::uint64_t NegativeGeometryTag(std::uint64_t generation) {
    if(!stereoPaths.stamp)return generation;
    return GeometryTag(generation,*reinterpret_cast<const volatile std::uint32_t*>(image+nativeLayout->camera.gpuIndex));
}
bool DrawFrameActive(std::uint64_t& pairId,std::uint64_t* generation) {
    const auto key=FrameKey();
    if(generation)*generation=key.generation;
    if(!key.valid||!HandsIPC::Fresh(GetTickCount(),key.tick)||!VRBridge::Ready())return false;
    pairId=key.pair;return true;
}
unsigned WeaponHand(){return weaponHandTick.load()&&GetTickCount()-weaponHandTick.load()<150&&NativeWeaponKL2::RecoilSceneActive()?weaponHand.load():1;}

void PreferPickupHand(std::uintptr_t player,std::uintptr_t weapon,std::uintptr_t root,std::uintptr_t model,
                      unsigned hand,std::uint32_t scene,std::uint32_t reference){
    if(!player||!weapon||!root||!model||hand>1||!scene||reference==UINT32_MAX)return;
    AcquireSRWLockExclusive(&pickupLock);
    if(handGameplayActive.load())pickupPreference={player,weapon,root,model,hand,scene,reference,GetTickCount(),++pickupSerial};
    ReleaseSRWLockExclusive(&pickupLock);
}
void GameplayTransition(bool active){
    handGameplayActive.store(active);CancelHandGestures();
    if(!active){AcquireSRWLockExclusive(&pickupLock);pickupPreference={};ReleaseSRWLockExclusive(&pickupLock);}
}
unsigned PickupMask(){
    if(VrInventoryKL2::Enabled()){
        VisualFrame frame;
        // The HUD and manual magazine supply consume this mask. A free hand
        // alone is not a world pickup. Shoulder draws use their own gesture.
        if(!SnapshotVisual(frame)||!NativeWeaponKL2::RecoilSceneActive()||
           !NativeHudKL2::WeaponPickupAvailable(frame.player)||NativeReloadKL2::Active(frame.player))return 0;
        auto free=VrInventoryKL2::PickupMask(frame.player);
        for(unsigned side=0;side<2;++side)
            if((free&(1u<<side))&&(!frame.controllerValid[side]||NativeReloadKL2::HandGripActive(frame.player,side)||ForegripInReach(frame.player,side)))free&=~(1u<<side);
        return free;
    }
    if(Stable029::Enabled)return 0; // Requested rollback: pickup remains on X.
    VisualFrame visual;const auto now=GetTickCount();
    if(!SnapshotVisual(visual)||now-visual.tick>100||!NativeWeaponKL2::RecoilSceneActive()||
       !NativeHudKL2::WeaponPickupAvailable(visual.player)||!visual.active[0]||!visual.active[1])return 0;
    std::uint32_t items[2]{};
    for(unsigned side=0;side<2;++side)if(!Read(visual.player+NativeWeaponKL2Ownership::kHandOffset[side]+0x60,items[side]))return 0;
    if(!items[0]&&!items[1])return 3;
    if(items[0]&&items[1]&&items[0]!=items[1])return 0;
    const unsigned native=items[1]?1u:0u,primary=native?visual.weaponHand:0u,other=1u-primary;
    if(primary>1||!visual.controllerValid[0]||!visual.controllerValid[1]||
       !std::isfinite(visual.unitsPerMetre)||visual.unitsPerMetre<1)return 0;
    const auto metres=1.f/visual.unitsPerMetre;
    const auto separation=Scale(Subtract(visual.controllerWrist[other].position,visual.controllerWrist[primary].position),metres);
    if(!Finite(separation)||Dot(separation,separation)<=.14f*.14f)return 0;
    CameraPose socket;NativeWeaponKL2::SupportAnchorSource source;
    if(!NativeWeaponKL2::SupportAnchor(visual.player,visual.model,items[native],visual.recenterAck,
        NativeWeaponKL2::RecoilSceneGeneration(),visual.unitsPerMetre,socket,&source,native,primary))return 0;
    if(source.anchorValid){
        const auto delta=Scale(Subtract(visual.controllerWrist[other].position,
            NativeWeaponKL2Math::ToWorld(visual.finalWrist[primary],socket).position),metres);
        if(Dot(delta,delta)<=.18f*.18f)return 0;
    }
    return 1u<<other;
}

static bool HideHeadAttachmentImpl(std::uintptr_t entry,const CameraPose* raw,CameraPose& hidden,
                                  const std::uint32_t* qualifiedInstances,std::uint32_t qualifiedGeometry,bool lazyWorld=false,std::uintptr_t actualState=0,bool nativeRigidResult=false,
                                  NativeGeometryKL2::Prefix* prefix=nullptr) {
    namespace Ownership=NativeHeadKL2Ownership;
    const auto reject=[](Ownership::Reject reason) {
        const auto index=static_cast<unsigned>(reason);
        headAttachmentLastReject.store(index,std::memory_order_relaxed);
        if(index<static_cast<unsigned>(Ownership::Reject::Count))++headAttachmentRejects[index];
        return false;
    };
    if(!installed.load()||(!hideHead&&!shadowTrackedArms.load(std::memory_order_relaxed))){++headAttachmentBypassed;return false;}
    if(!headAttachmentProfile)return reject(Ownership::Reject::EntryType);
    const bool binderFast=headBinderFastPath.load(std::memory_order_relaxed);
    const bool fast=meshFastPath.load(std::memory_order_relaxed)&&(qualifiedInstances||binderFast);
    // A scene mesh normally fails the entry or geometry test. Keep the
    // large hand/rig frame off that path, including its default initializers.
    std::uint64_t generation=0;
    std::uintptr_t actor=0;
    const auto readFrameKey=[&](){
        const auto key=FrameKey();
        generation=key.generation;
        actor=key.actor;
        if(!key.valid||!HandsIPC::Fresh(GetTickCount(),key.tick)||!VRBridge::Ready())return reject(Ownership::Reject::NoFrame);
        if(frameThread.load()!=GetCurrentThreadId())return reject(Ownership::Reject::WrongThread);
        if(!key.rig)return reject(Ownership::Reject::Rig);
        return true;
    };
    auto& cache=headFrameCache;
    if(fast){
        if(!readFrameKey())return false;
        if(binderFast&&cache.generation==generation&&cache.valid&&negativeHeadEntries.Contains(entry,cache.attachments,generation)){
            headAttachmentLastReject.store(static_cast<unsigned>(Ownership::Reject::Geometry),std::memory_order_relaxed);
            RenderCountersKL2::Increment(RenderCountersKL2::NegativeHead);return false;}
    }
    std::uint32_t geometry=0,index=2;
    if(qualifiedInstances){
        // This is a pinned main-EXE DWORD with process lifetime, not a raw
        // heap read. The caller's entry window was read in this invocation.
        index=*reinterpret_cast<const volatile std::uint32_t*>(image+nativeLayout->camera.gpuIndex);
        if(index>1||qualifiedInstances[index]||!qualifiedGeometry)return reject(Ownership::Reject::EntryType);
        geometry=qualifiedGeometry;
    }else{
        namespace Mesh=NativeWeaponKL2Ownership;
        // Binder callers have no WORLD entry proof. Read the vtable, both
        // instance counts and geometry together for this invocation only.
        // Keep the active GPU index independent and the exact narrow path
        // for a partial window (or when the fast path is disabled).
        std::uint32_t window[Mesh::MeshEntryWindow::EntryBytes/4];
        if(fast&&Mesh::Address(entry,sizeof(window))&&ReadBytes(entry,window,sizeof(window))){
            if(!Mesh::MeshEntryType(image,window[0],nativeLayout->skeleton)||
               !Read(image+nativeLayout->camera.gpuIndex,index)||index>1||
               window[0x15C/4+index]||!(geometry=window[0x198/4]))return reject(Ownership::Reject::EntryType);
        }else{
            std::uint32_t vt=0,instances=1;
            if(!Read(entry,vt)||!Mesh::MeshEntryType(image,vt,nativeLayout->skeleton)||
               !Read(image+nativeLayout->camera.gpuIndex,index)||index>1||!Read(entry+0x15C+index*4,instances)||instances||
               !Read(entry+0x198,geometry)||!geometry)return reject(Ownership::Reject::EntryType);
        }
    }
    if(!fast&&!readFrameKey())return false;
    const auto stamp=fast?GeometryTag(generation,index):generation;
    if(cache.generation!=generation) {
        Ownership::Snapshot attachments;
        const bool valid=Ownership::Capture(actor,ReadBytes,attachments);
        // A new attachment set starts a fresh negative cache even within
        // one stereo transaction. Never share the positive match or pose.
        if(!valid||!cache.valid||cache.transactionTag!=stamp||
           !Ownership::SameAttachments(attachments,cache.attachments))cache.negativeTag=generation;
        cache.transactionTag=stamp;cache.generation=generation;
        cache.valid=valid;cache.attachments=attachments;
        headAttachmentCount.store(cache.valid?cache.attachments.count:0);
        if(cache.valid)for(unsigned slot=0;slot<cache.attachments.count;++slot) {
            const auto& record=cache.attachments.records[slot];
            if(!Ownership::HeadRole(record.role))continue;
            std::uint32_t owner=0;Read(record.geometry+0x60,owner);
            headAttachmentRoot=record.geometry;headAttachmentOwner=owner;headAttachmentRole=record.role;break;
        }
    }
    if(!cache.valid)return reject(Ownership::Reject::AttachmentRead);
    const auto negativeTag=cache.transactionTag==stamp?cache.negativeTag:generation;
    const auto hash=((geometry>>7)^(geometry>>15))%cache.geometry.size();
    auto& found=cache.geometry[hash];
    if(found.generation!=generation||found.address!=geometry) {
        found={};found.generation=generation;found.address=geometry;
        if(fast&&negativeTag!=generation&&negativeHeadAncestors.Contains(geometry,cache.attachments,negativeTag)){
            found.reason=Ownership::Reject::Geometry;++stereoPathReused;
        }else{
            found.owned=Ownership::Resolve(cache.attachments,geometry,ReadBytes,found.match,found.reason,
                fast?&negativeHeadAncestors:nullptr,negativeTag,fast&&prefix&&prefix->generation==generation?prefix:nullptr);
        }
        if(prefix&&(found.owned||found.reason!=Ownership::Reject::Geometry))prefix->Discard();
    }
    if(!found.owned){
        if(fast&&binderFast&&(found.reason==Ownership::Reject::Geometry||found.reason==Ownership::Reject::NoHeadSlot))
            negativeHeadEntries.Reject(entry,cache.attachments,generation);
        return reject(found.reason);
    }
    const bool eyeDraw=NativeCameraKL2::OwnEyeDraw(actualState);
    const bool shadowDraw=!eyeDraw&&shadowTrackedArms.load(std::memory_order_relaxed)&&NativeCameraKL2::OwnShadowCasterDraw(actualState);
    if(!eyeDraw&&!shadowDraw)return reject(Ownership::Reject::NoFrame);
    if(eyeDraw&&!hideHead){++headAttachmentBypassed;return false;}
    CameraFrame camera;
    if(!FrameSnapshot(camera)||camera.generation!=generation||camera.rig.player!=actor||
       frameThread.load()!=GetCurrentThreadId())return reject(Ownership::Reject::Stale);
    std::uintptr_t player=0;std::uint32_t model=0;
    if(!LocalPlayer(player)||player!=camera.rig.player||
       !Read(player+0x70,model)||model!=camera.rig.model)return reject(Ownership::Reject::LocalPlayer);
    const auto& match=found.match;
    const unsigned bone=camera.rig.lookup[match.role],head=camera.rig.head;
    if(!bone||bone>=camera.rig.count||head>=camera.rig.count||
       !NativeRigMath::Descendant(bone,head,camera.rig.parents.data()))return reject(Ownership::Reject::Rig);
    if(!Ownership::StillAttached(cache.attachments,match.slot,ReadBytes)||!CurrentGeneration(camera))
        return reject(Ownership::Reject::Stale);
    if(shadowDraw){
        const auto failed=[&](Ownership::Reject reason){++shadowHeadRejected;return reject(reason);};
        Ownership::Match fresh;Ownership::Reject reason=Ownership::Reject::None;
        if(!Ownership::Resolve(cache.attachments,geometry,ReadBytes,fresh,reason)||fresh.root!=match.root||
           fresh.owner!=match.owner||fresh.slot!=match.slot||fresh.role!=match.role)return failed(Ownership::Reject::Stale);
        VisualFrame body;const auto ownership=nativeOwnershipEpoch.load();
        if(!SnapshotShadowVisual(actualState,body)||body.player!=camera.rig.player||body.model!=camera.rig.model||
           body.pairId!=camera.pairId||body.sourceGeneration!=camera.generation||body.recenterAck!=camera.recenterAck||
           !body.bodyAvailableForMesh)return failed(Ownership::Reject::NoFrame);
        // Geom native WORLD is immutable entry storage; cached BonesRigid
        // has its derived WORLD at E0. Direct1195D0 instead derives a stack
        // WORLD and installs state+9C without updating E0: only that exact
        // post-original hook may pass its fresh result. An arbitrary cached
        // state is never re-remapped or mistaken for the derived cache.
        std::uint32_t currentVtable=0,currentIndex=2,currentInstances=1,currentGeometry=0;
        std::uintptr_t offset=0;CameraPose nativeWorld,result;
        if(!Read(entry,currentVtable)||!Read(image+nativeLayout->camera.gpuIndex,currentIndex)||currentIndex>1||
           !Read(entry+0x15C+currentIndex*4,currentInstances))return failed(Ownership::Reject::World);
        const auto rawAddress=reinterpret_cast<std::uintptr_t>(raw);
        auto worldSource=NativeTrackedShadowKL2Math::HeadSource::UnknownState;
        if(nativeRigidResult&&actualState&&!lazyWorld)
            worldSource=NativeTrackedShadowKL2Math::HeadSource::NativeRigidResult;
        else if(rawAddress==entry+0xE0+currentIndex*0x30)
            worldSource=NativeTrackedShadowKL2Math::HeadSource::DerivedCache;
        if(!NativeTrackedShadowKL2Math::HeadWorldOffset(currentVtable-image,currentIndex,currentInstances,worldSource,offset)||
           !Read(offset?entry+offset:rawAddress,nativeWorld)||
           !NativeTrackedShadowKL2Math::HeadAttachment(body.rawRoot,body.renderRoot,nativeWorld,result))return failed(Ownership::Reject::World);
        CameraPose heldFrom,heldTo;bool holdHead=false;
        AcquireSRWLockShared(&preparedLock);
        if(preparedValid&&preparedCache.shadowHeadHeld&&preparedCache.visual.player==body.player&&preparedCache.visual.model==body.model&&
           preparedCache.entry==body.sourceEntry&&preparedCache.cache==body.sourceCache&&preparedCache.generation==body.sourceGeneration&&
           preparedCache.shadowKey.pair==body.pairId&&preparedCache.shadowKey.reference==body.recenterAck){
            heldFrom=preparedCache.shadowHeadFrom;heldTo=preparedCache.shadowHeadTo;holdHead=true;
        }
        ReleaseSRWLockShared(&preparedLock);
        if(holdHead){CameraPose held;if(!NativeWeaponKL2Math::Remap(heldFrom,heldTo,result,held))return failed(Ownership::Reject::World);result=held;}
        std::uint32_t afterIndex=2,bodyCache=0,currentRest=0;
        std::uintptr_t currentPlayer=0;std::uint32_t currentModel=0;
        if(!CurrentGeneration(camera)||nativeOwnershipEpoch.load()!=ownership||!NativeCameraKL2::OwnShadowCasterDraw(actualState)||
           !LocalPlayer(currentPlayer)||currentPlayer!=camera.rig.player||
           !Read(camera.rig.player+0x70,currentModel)||currentModel!=camera.rig.model||
           !Read(currentModel+4,currentRest)||currentRest!=camera.rig.rest||
           !Read(body.sourceEntry+0x258,bodyCache)||bodyCache!=body.sourceCache||
           !Read(image+nativeLayout->camera.gpuIndex,afterIndex)||afterIndex!=currentIndex||
           !Read(entry+0x198,currentGeometry)||currentGeometry!=geometry||
           !Ownership::StillAttached(cache.attachments,match.slot,ReadBytes)||
           nativeOwnershipEpoch.load()!=ownership||!CurrentGeneration(camera))return failed(Ownership::Reject::Stale);
        hidden=result;++shadowHeadAttachments;headAttachmentLastReject=0;
        headAttachmentRoot=match.root;headAttachmentOwner=match.owner;headAttachmentEntry=entry;headAttachmentRole=match.role;
        return true;
    }
    NativeAuthoredInteractionKL2::Snapshot interaction;
    if(NativeAuthoredInteractionKL2::Current(image,camera.rig.player,ReadBytes,interaction,*nativeLayout)){
        Vec3 nativeEye;
        if(GpuHeadAnchor(camera.rig.player,nativeEye,camera.recenterAck,camera.units)&&
           OriginalAuthoredHead(camera,interaction.action,nativeEye)){
            ++authoredHeadAttachmentPreserved;return false;
        }
    }
    CameraPose world;
    if(qualifiedInstances||lazyWorld){if(!Read(reinterpret_cast<std::uintptr_t>(raw),world))return reject(Ownership::Reject::World);}
    else world=*raw;
    float values[12];std::memcpy(values,&world,sizeof(values));
    for(float value:values)if(!std::isfinite(value))return reject(Ownership::Reject::World);
    // The shared binder copies this finite degenerate WORLD to its draw
    // state. Every vertex maps to one point behind the active eye, including
    // deformed hair vertices that never use the player's skeletal palette.
    CameraPose result;
    if(!NativeHeadMath::CollapseWorld(camera.centre,camera.units,result))return reject(Ownership::Reject::World);
    hidden=result;++headAttachmentHidden;headAttachmentLastReject=0;
    headAttachmentRoot=match.root;headAttachmentOwner=match.owner;headAttachmentEntry=entry;headAttachmentRole=match.role;
    return true;
}
bool HideHeadAttachment(std::uintptr_t entry,const CameraPose& raw,CameraPose& hidden,std::uintptr_t actualState,bool nativeRigidResult){
    return HideHeadAttachmentImpl(entry,&raw,hidden,nullptr,0,false,actualState,nativeRigidResult);
}
bool HideQualifiedHeadAttachment(std::uintptr_t entry,std::uint32_t geometry,const std::uint32_t instances[2],
                                const CameraPose* raw,CameraPose& hidden,std::uintptr_t actualState,bool nativeRigidResult,
                                NativeGeometryKL2::Prefix* prefix){
    if(!instances||!raw)return false;
    return HideHeadAttachmentImpl(entry,raw,hidden,instances,geometry,false,actualState,nativeRigidResult,prefix);
}
bool HideHeadAttachmentFromState(std::uintptr_t entry,std::uintptr_t state,CameraPose& hidden){
    if(!state)return false;
    return HideHeadAttachmentImpl(entry,reinterpret_cast<const CameraPose*>(state+0x9C),hidden,nullptr,0,true,state);
}
void SetMeshFastPath(bool enabled){meshFastPath.store(enabled,std::memory_order_relaxed);}
void SetGpuDrawReuse(bool enabled){gpuDrawReuse.store(enabled,std::memory_order_relaxed);}
void SetHeadBinderFastPath(bool enabled){headBinderFastPath.store(enabled,std::memory_order_relaxed);}
EyeAnchorDiagnostic EyeAnchor(){AcquireSRWLockShared(&eyeDiagnosticLock);auto copy=eyeDiagnostic;ReleaseSRWLockShared(&eyeDiagnosticLock);copy.idleRootHeld=bodyIdleRootHeld;copy.idleRootYCorrection=bodyIdleRootYCorrection;return copy;}
void SetEyeLevelOffset(float metres){eyeLevelOffsetMetres=std::isfinite(metres)&&std::fabs(metres)<=.15f?metres:0.f;}
void SetStableIdlePose(bool enabled){stableIdlePose.store(enabled,std::memory_order_relaxed);}
void SetShadowTrackedArms(bool enabled){shadowTrackedArms.store(enabled,std::memory_order_relaxed);}
const char* HeadAttachmentRejectName(unsigned reason) {
    return NativeHeadKL2Ownership::RejectName(static_cast<NativeHeadKL2Ownership::Reject>(reason));
}
void ObserveShaderConstants(const float* rows,unsigned count) {
    // The pinned consumer gathers at most 0x300 scalar floats at F1B248,
    // then hands that data to its native shader-constant uploader. A single
    // cached-pointer comparison keeps unrelated shader calls inexpensive.
    if(!installed.load()||!rows||count<3||count>0x300/4)return;
    const auto lastUploaded=*reinterpret_cast<const volatile std::uintptr_t*>(image+nativeLayout->skeleton.lastPalette);
    if(lastUploaded!=reinterpret_cast<std::uintptr_t>(gpuPalette.data()))return;
    if(std::memcmp(rows,reinterpret_cast<const void*>(image+nativeLayout->skeleton.paletteScratch),count*4*sizeof(float)))return;
    ++ownPaletteUploads;shaderRowsInspected.fetch_add(count);
    if(uploadedHead>=NativeRigMath::MaximumBones)return;
    // Gathering is a byte copy: match the exact three float4 head rows in
    // the actual D3D arguments, rather than counting a palette write attempt.
    for(unsigned row=0;row+3<=count;++row)
        if(!std::memcmp(rows+row*4,gpuPalette[uploadedHead].data(),12*sizeof(float))) {
            ++collapsedHeadUploads;break;
        }
}
bool GpuHeadAnchor(std::uintptr_t expectedPlayer,Vec3& output,std::uint32_t recenterAck,float units,Vec3* facing) {
    if(!installed.load()||!expectedPlayer||!HandsIPC::Fresh(GetTickCount(),lastOwnedEntryTick.load()))return false;
    const std::uintptr_t entry=lastOwnedEntry.load();
    std::uintptr_t vtable=0,geometry=0,owner=0,model=0,player=0,cache=0,rest=0,parentsAt=0;
    std::uint32_t modelCount=0,paletteCount=0;
    if(!entry||!Read(entry,vtable)||vtable!=image+nativeLayout->skeleton.bonesType||
       !Read(entry+0x198,geometry)||!Read(geometry+0x60,owner)||owner!=expectedPlayer||
       !Read(owner+0x70,model)||model!=lastOwnedModel.load()||!Player(model,player)||player!=expectedPlayer||
       !Read(entry+0x258,cache)||!cache||!Read(entry+0x268,paletteCount)||
       !Read(model+0x4A0,modelCount)||paletteCount<2||paletteCount>modelCount||modelCount>NativeRigMath::MaximumBones||
       !Read(model+4,rest)||!Read(model+0x10,parentsAt))return false;
    CameraPose root;
    if(!GpuRoot(entry,root))return false;
    CameraFrame::Rig metadata;
    if(!RigMetadata(model,expectedPlayer,metadata)||metadata.rest!=rest||metadata.parentsAddress!=parentsAt||metadata.count!=modelCount)return false;
    const unsigned head=metadata.lookup[7],attacher=metadata.lookup[36];
    if(!head||head>=paletteCount)return false;
    {
        const bool eyeMarker=attacher<paletteCount&&attacher>head&&
            NativeRigMath::Descendant(attacher,head,metadata.parents.data());
        const unsigned left=metadata.lookup[18],right=metadata.lookup[23];
        const bool shoulders=facing&&left&&right&&left!=right&&left<paletteCount&&right<paletteCount;
        unsigned count=(eyeMarker?attacher:head)+1;
        if(shoulders)count=std::max(count,std::max(left,right)+1);
        std::array<std::uint8_t,NativeRigMath::MaximumBones> parentBytes{};
        std::array<std::uint32_t,NativeRigMath::MaximumBones> parents{};
        std::array<NativeSkinMath::BindLocal,NativeRigMath::MaximumBones> local;
        std::array<CameraPose,NativeRigMath::MaximumBones> bind;
        float palette[12];Bone headPose;
        if(!ReadBytes(parentsAt,parentBytes.data(),count)||
           !ReadBytes(rest,local.data(),count*sizeof(local[0]))||
           !ReadBytes(cache+0x90+static_cast<std::uintptr_t>(head)*sizeof(palette),palette,sizeof(palette)))return false;
        for(unsigned i=1;i<count;++i){
            if(parentBytes[i]!=metadata.parents[i])return false;
            parents[i]=parentBytes[i];
        }
        if(!bindPoseCache.Resolve(local.data(),parents.data(),count,bind.data())||
           !NativeSkinMath::PoseFromValidatedBind(bind[head],palette,headPose))return false;
        if(shoulders){
            const auto joint=[&](unsigned index,Bone& bone){
                return ReadBytes(cache+0x90+std::uintptr_t(index)*sizeof(palette),palette,sizeof(palette))&&
                       NativeSkinMath::PoseFromValidatedBind(bind[index],palette,bone);
            };
            Bone a,b;
            if(joint(left,a)&&joint(right,b)){
                const auto line=Scale(NativeRigMath::Transform(root.basis,Subtract(b.position,a.position)),1.f/units);
                if(Dot(line,line)<.85f*.85f)*facing=Cross(line,{0,1,0});
            }
        }
        Vec3 eyeLocal;
        if(!NativeSkinMath::AnatomicalEye(bind[head],bind[eyeMarker?attacher:head],headPose,units,eyeLocal))return false;
        const auto eyeWorld=Add(root.position,NativeRigMath::Transform(root.basis,eyeLocal));
        if(!Finite(eyeWorld))return false;
        NativeAuthoredInteractionKL2::Snapshot interaction;
        NativeHumanShieldKL2::Snapshot heldShield;
        AcquireSRWLockShared(&frameLock);
        const bool originalAnimation=publishedFrame.characterScene;
        ReleaseSRWLockShared(&frameLock);
        if(originalAnimation||NativeAuthoredInteractionKL2::Current(image,expectedPlayer,ReadBytes,interaction,*nativeLayout)||
           NativeHumanShieldKL2::CaptureOwned(image,expectedPlayer,ReadBytes,heldShield,*nativeLayout)) {
            recoilBody={};idleBody={};idlePoseActive=false;recoilAnchor={};opticalEye={};reloadCamera={};output=eyeWorld;return true;
        }
        std::uint32_t shotTick=0;
        NativeWeaponKL2::RecentTrackedFire(expectedPlayer,recenterAck,shotTick);
        Vec3 stationaryEye;
        const NativeRecoilPoseKL2Math::Key key{expectedPlayer,model,rest,recenterAck,paletteCount,NativeWeaponKL2::RecoilSceneGeneration()};
        NativeLocomotionKL2Ownership::State motion;CameraPose actorRoot;
        const bool ground=GroundEyeRoot(expectedPlayer,actorRoot,motion);
        const auto& opticalRoot=ground?actorRoot:root;
        const bool throwing=NativeThrowableKL2::Throwing(expectedPlayer);
        if(throwing){recoilBody={};idleBody={};idlePoseActive=false;}
        Vec3 donorLive=eyeWorld;
        if(recoilBody.active&&recoilBody.cached&&NativeRecoilPoseKL2Math::Same(recoilBody.key,key)&&GetTickCount()-recoilBody.tick<=100&&recoilBody.recovered[head]){
            Vec3 heldEye;if(NativeSkinMath::AnatomicalEye(bind[head],bind[eyeMarker?attacher:head],recoilBody.pose[head],units,heldEye))
                donorLive=Add(root.position,NativeRigMath::Transform(root.basis,heldEye));
        }
        Vec3 idleEye;const bool stationaryAllowed=!throwing&&StationaryIdleAllowed(expectedPlayer,recenterAck,model);
        if(!NativeIdleKL2Math::Eye(idleBody,key,opticalRoot,donorLive,units,GetTickCount(),stationaryAllowed,idleEye,ground))return false;
        if(!NativeRecoilPoseKL2Math::Eye(recoilBody,key,root,eyeWorld,units,GetTickCount(),shotTick,
                                       !throwing&&StationaryRecoilAllowed(),stationaryEye))return false;
        Vec3 filtered;float weight=0;
        if(idleBody.active){
            ++idleEyeHeld;
            // The matching DRAW donor can establish ground neutral after
            // settling; transient firing/ownership frames cannot reseed it.
            const auto idleShift=Scale(Subtract(idleEye,eyeWorld),1.f/units);
            idleEyeShiftMetres=std::sqrt(Dot(idleShift,idleShift));
        }
        thread_local unsigned posture=0;thread_local DWORD postureTick=0;
        const bool postureKnown=ground;
        const unsigned current=((GetAsyncKeyState(VK_CONTROL)&0x8000)?1u:0u)|((GetAsyncKeyState('C')&0x8000)?2u:0u)|
            (postureKnown?((motion.flags&0x400)?4u:0u):(posture&4u));
        const auto now=GetTickCount();if(current!=posture){posture=current;postureTick=now;}
        const bool postureTransition=postureTick&&now-postureTick<300;
        const auto ownership=nativeOwnershipEpoch.load();
        if(!opticalEye.valid||opticalEye.ownership!=ownership)reloadCamera={};
        // Pose retention and optical retention have different lifetimes. Seed
        // from the current unmodified native anatomy, hold a qualified shot,
        // and rebase continuously. Only a fresh settled matching DRAW donor
        // can establish the neutral ground height; locomotion then follows root.
        if(!NativeCameraEyeKL2Math::Eye(opticalEye,key,ownership,opticalRoot,eyeWorld,units,now,
                shotTick,postureTransition,filtered,&weight,stationaryAllowed,ground,
                stationaryAllowed&&idleBody.active?&idleEye:nullptr,postureKnown))return false;
        const Vec3 shift=Scale(Subtract(filtered,eyeWorld),1.f/units);
        recoilAnchorShift[0]=shift.x;recoilAnchorShift[1]=shift.y;recoilAnchorShift[2]=shift.z;
        ++recoilAnchorCalls;if(weight>0)++recoilAnchorHeld;
        if(stableReloadCamera) {
            // A posture input edge must win immediately; root locomotion is
            // followed inside the filter. HMD tracking is composed afterwards.
            Vec3 stable;float reloadWeight=0;
            const NativeReloadCameraKL2Math::Key reloadKey{expectedPlayer,model,rest,recenterAck,key.scene};
            if(NativeReloadCameraKL2Math::Eye(reloadCamera,reloadKey,opticalRoot,filtered,units,now,
                NativeReloadKL2::Active(expectedPlayer),postureTransition,stable,reloadWeight)) {
                const auto delta=Scale(Subtract(stable,filtered),1.f/units);
                reloadCameraShiftMetres=std::sqrt(Dot(delta,delta));
                if(reloadWeight>0)++reloadCameraHeld;
                filtered=stable;
            }
        }
        output=Add(filtered,Scale(opticalRoot.basis.up,eyeLevelOffsetMetres.load(std::memory_order_relaxed)*units));
        if(ground)output=NativeCameraEyeKL2Math::GroundCentre(output,actorRoot.position,units);
        EyeAnchorDiagnostic d;d.player=expectedPlayer;d.tick=now;d.neutralKnown=opticalEye.neutralKnown;
        d.actorRoot=ground;d.liveHeight=(eyeWorld.y-opticalRoot.position.y)/units;d.neutralHeight=d.neutralKnown?opticalEye.neutral.y/units:0;
        d.filteredHeight=(output.y-opticalRoot.position.y)/units;
        const auto difference=Scale(Subtract(root.position,opticalRoot.position),1.f/units);
        const auto liveOffset=Scale(Subtract(eyeWorld,opticalRoot.position),1.f/units),filteredOffset=Scale(Subtract(filtered,opticalRoot.position),1.f/units);
        d.drawRootDelta[0]=difference.x;d.drawRootDelta[1]=difference.y;d.drawRootDelta[2]=difference.z;
        d.liveOffset[0]=liveOffset.x;d.liveOffset[1]=liveOffset.y;d.liveOffset[2]=liveOffset.z;
        d.filteredOffset[0]=filteredOffset.x;d.filteredOffset[1]=filteredOffset.y;d.filteredOffset[2]=filteredOffset.z;
        AcquireSRWLockExclusive(&eyeDiagnosticLock);eyeDiagnostic=d;ReleaseSRWLockExclusive(&eyeDiagnosticLock);return true;
    }
    return false;
}
bool SnapshotVisual(VisualFrame& output) {
    AcquireSRWLockShared(&visualLock);const VisualFrame copy=visual;const auto ownershipEpoch=visualOwnershipEpoch;ReleaseSRWLockShared(&visualLock);
    if(!copy.player||ownershipEpoch!=nativeOwnershipEpoch.load()||!HandsIPC::Fresh(GetTickCount(),copy.tick)||!VRBridge::Ready())return false;
    output=copy;return true;
}
bool SupportGripHeld(std::uintptr_t player,std::uintptr_t weapon,unsigned side) {
    if(side>1)return false;
    AcquireSRWLockShared(&supportDiagnosticLock);const auto copy=supportDiagnosticState;ReleaseSRWLockShared(&supportDiagnosticLock);
    return copy.player==player&&copy.weapon==weapon&&copy.supportHand==side&&copy.held&&copy.owned&&copy.sourceProved&&GetTickCount()-copy.tick<=150;
}
bool ForegripInReach(std::uintptr_t player,unsigned side){
    if(side>1||!player||!NativeWeaponKL2::RecoilSceneActive()||!handGameplayActive.load())return false;
    AcquireSRWLockShared(&supportDiagnosticLock);const auto d=supportDiagnosticState;ReleaseSRWLockShared(&supportDiagnosticLock);
    if(d.player!=player||!d.weapon||!d.eligible||!d.sourceProved||d.supportHand!=side||
       !d.owned||!d.gunTracked||!d.supportAvailable||d.reason==SupportGripReason::Reload||
       GetTickCount()-d.tick>100)return false;
    return d.held||(d.candidateValid&&d.requestValid&&d.captureDistanceMetres>=0&&d.captureDistanceMetres<=.18f);
}
bool SnapshotDrawCentre(std::uintptr_t player,std::uint64_t pair,std::uint64_t generation,
                        CameraPose& centre,float& units) {
    CameraFrame camera;std::uintptr_t current=0;
    if(!FrameSnapshot(camera)||frameThread.load()!=GetCurrentThreadId()||camera.pairId!=pair||
       camera.generation!=generation||!LocalPlayer(current)||current!=player||
       !ValidatePose(camera.centre,.05f)||!std::isfinite(camera.units)||camera.units<=0||camera.units>100000.f||
       !CurrentGeneration(camera))return false;
    centre=camera.centre;units=camera.units;return true;
}
bool SnapshotDrawVisual(VisualFrame& output) {
    CameraFrame camera;std::uintptr_t player=0;
    if(!FrameSnapshot(camera)||frameThread.load()!=GetCurrentThreadId()||!camera.rig.valid||
       !Player(camera.rig.model,player)||player!=camera.rig.player) {
        ++lazyVisualRejected;return false;
    }
    NativeAuthoredInteractionKL2::Snapshot interaction;
    if(NativeAuthoredInteractionKL2::Current(image,camera.rig.player,ReadBytes,interaction,*nativeLayout)) {
        CancelHandGestures();++lazyVisualRejected;return false;
    }
    VisualFrame cached;
    AcquireSRWLockShared(&visualLock);
    const bool hit=visualGeneration==camera.generation&&visual.player==camera.rig.player&&
        visual.pairId==camera.pairId&&visualOwnershipEpoch==nativeOwnershipEpoch.load()&&HandsIPC::Fresh(GetTickCount(),visual.tick);
    if(hit)cached=visual;
    ReleaseSRWLockShared(&visualLock);
    if(hit) {
        if(!CurrentGeneration(camera)) {++lazyVisualRejected;return false;}
        output=cached;++lazyVisualCacheHits;return true;
    }
    const auto entry=lastOwnedEntry.load();
    if(lastOwnedModel.load()!=camera.rig.model||!HandsIPC::Fresh(GetTickCount(),lastOwnedEntryTick.load())) {
        ++lazyVisualRejected;return false;
    }
    PreparedDraw draw;
    if(!PrepareDraw(camera,entry,draw)) {++lazyVisualRejected;return false;}
    // No TLS palette, renderer state, native source, uploader cache or twist
    // history is changed here. The body binder can publish this exact staging.
    AcquireSRWLockShared(&frameLock);
    if(!publishedFrame.valid||publishedFrame.generation!=camera.generation) {
        ReleaseSRWLockShared(&frameLock);++lazyVisualRejected;return false;
    }
    AcquireSRWLockExclusive(&visualLock);visual=draw.visual;visualGeneration=camera.generation;visualOwnershipEpoch=draw.ownershipEpoch;ReleaseSRWLockExclusive(&visualLock);
    ReleaseSRWLockShared(&frameLock);
    output=draw.visual;++lazyVisualPrepared;return true;
}
bool SnapshotShadowVisual(std::uintptr_t actualState,VisualFrame& output) {
    ProfileTiming::Scope shadowProfile(ProfileTiming::ShadowPalette);
    const auto reject=[](){++shadowVisualRejected;return false;};
    if(!shadowTrackedArms.load(std::memory_order_relaxed)||!NativeCameraKL2::OwnShadowCasterDraw(actualState)||
       !NativeCameraKL2::GuardTrackedShadow(actualState))return reject();
    CameraFrame camera;
    if(!FrameSnapshot(camera)||!camera.rig.valid||frameThread.load()!=GetCurrentThreadId())return reject();
    const auto hint=shadowBodyHint;const auto now=GetTickCount();
    // The hint authorizes no pose by itself: every source relationship and
    // the native root/cache are proved again below. First unknown caster
    // remains native until its body binder identifies the source entry.
    const NativeTrackedShadowKL2Math::Key wanted{camera.rig.player,camera.rig.model,camera.rig.rest,
        hint.key.entry,hint.key.cache,camera.pairId,camera.generation,camera.recenterAck,
        NativeWeaponKL2::RecoilSceneGeneration(),hint.key.count};
    if(!NativeTrackedShadowKL2Math::CanPrepareCaster(true,hint.key,hint.tick,wanted,now))return reject();
    std::uint32_t geometry=0,root=0,owner=0;
    if(!Read(hint.key.entry+0x198,geometry)||!Read(camera.rig.player+4,root)||geometry!=root||
       !Read(geometry+0x60,owner)||owner!=camera.rig.player)return reject();
    PreparedDraw draw;
    if(!PrepareDraw(camera,hint.key.entry,draw))return reject();
    const NativeTrackedShadowKL2Math::Key current{camera.rig.player,camera.rig.model,camera.rig.rest,
        hint.key.entry,draw.cache,camera.pairId,camera.generation,camera.recenterAck,
        NativeWeaponKL2::RecoilSceneGeneration(),draw.count};
    const NativeTrackedShadowKL2Math::VisualSource source{draw.visual.player,draw.visual.model,draw.visual.sourceEntry,
        draw.visual.sourceCache,draw.visual.pairId,draw.visual.sourceGeneration,draw.visual.recenterAck,draw.visual.tick};
    if(!NativeTrackedShadowKL2Math::Same(draw.shadowKey,current)||draw.cache!=hint.key.cache||draw.count!=hint.key.count||
       !NativeTrackedShadowKL2Math::FreshVisual(current,source,now)||
       !CurrentGeneration(camera)||draw.ownershipEpoch!=nativeOwnershipEpoch.load()||!NativeCameraKL2::OwnShadowCasterDraw(actualState))return reject();
    std::uintptr_t cache=0;unsigned count=0;
    if(!OwnedEntry(camera,current.entry,cache,count)||cache!=current.cache||count!=current.count||
       !Read(camera.rig.player+4,root)||root!=geometry||!Read(geometry+0x60,owner)||owner!=camera.rig.player)return reject();
    shadowVisualEntry=current.entry;shadowVisualCache=current.cache;
    shadowVisualPair=current.pair;shadowVisualGeneration=current.generation;
    output=draw.visual;++shadowVisualPrepared;return true;
}
bool SnapshotArmDiagnostic(unsigned side,ArmDiagnostic& output) {
    if(side>=2)return false;
    AcquireSRWLockShared(&diagnosticLock);const auto copy=lastDiagnostic[side];ReleaseSRWLockShared(&diagnosticLock);
    if(!copy.valid)return false;
    output=copy;return true;
}
Stats Snapshot() {
    Stats result{};result.installed=installed.load();result.virtualBinders=virtualBindings;result.calls=calls.load();result.playerCalls=playerCalls.load();
    result.handSourceReject=handSourceReject;result.handSourceTick=handSourceTick;
    result.stableIdlePose=stableIdlePose;result.idlePoseActive=idlePoseActive;result.idlePoseHeld=idlePoseHeld;
    result.idleEyeHeld=idleEyeHeld;result.idleEyeShiftMetres=idleEyeShiftMetres;
    result.shadowTrackedArms=shadowTrackedArms;result.shadowPalettes=shadowPalettes;result.shadowRejected=shadowRejected;
    result.shadowNativeHeadBones=shadowNativeHeadBones;
    result.shadowVisualPrepared=shadowVisualPrepared;result.shadowVisualRejected=shadowVisualRejected;
    result.shadowHeadAttachments=shadowHeadAttachments;result.shadowHeadRejected=shadowHeadRejected;
    result.preparedCacheHits=preparedCacheHits;result.preparedCacheMisses=preparedCacheMisses;
    result.shadowVisualEntry=shadowVisualEntry;result.shadowVisualCache=shadowVisualCache;
    result.shadowVisualPair=shadowVisualPair;result.shadowVisualGeneration=shadowVisualGeneration;
    result.recoilAnchorCalls=recoilAnchorCalls;result.recoilAnchorHeld=recoilAnchorHeld;
    result.reloadCameraHeld=reloadCameraHeld;result.reloadCameraShiftMetres=reloadCameraShiftMetres;
    result.supportGripApplied=supportGripApplied;
    AcquireSRWLockShared(&supportDiagnosticLock);result.supportGripDiagnostic=supportDiagnosticState;
    result.lastHeldSupportDiagnostic=lastHeldSupportDiagnosticState;ReleaseSRWLockShared(&supportDiagnosticLock);
    result.recoilBodyHeld=recoilBodyHeld;result.recoilBodyActive=recoilBodyActive;
    for(unsigned side=0;side<2;++side)result.handRecoilApplied[side]=handRecoilApplied[side];
    for(unsigned axis=0;axis<3;++axis)result.recoilAnchorShiftMetres[axis]=recoilAnchorShift[axis];
    result.headAttachmentInstalled=headAttachmentDrawHooksInstalled.load()&&hideHead;
    for(unsigned side=0;side<2;++side){result.applied[side]=applied[side].load();result.clamped[side]=clamped[side].load();
        result.requestedDistanceMetres[side]=requestedDistance[side].load();result.armReachMetres[side]=armReach[side].load();
        result.targetErrorMetres[side]=targetError[side].load();
        result.helperApplied[side]=helperApplied[side].load();result.residualTwistDegrees[side]=residualTwistDegrees[side].load();}
    result.rejected=rejected.load();result.player=lastPlayer.load();result.model=lastModel.load();result.ageMs=lastAge.load();
    result.insideRenderCalls=insideRenderCalls.load();result.outsideRenderCalls=outsideRenderCalls.load();
    result.gpuPalettes=gpuPalettes.load();result.gpuRejected=gpuRejected.load();result.headHidden=headHidden.load();
    result.headNeckHidden=headNeckHidden.load();result.headHelperHidden=headHelperHidden.load();result.headMaskBones=headMaskBones.load();
    result.headAttachmentHidden=headAttachmentHidden.load();
    result.nonEyePalettePreserved=nonEyePalettePreserved;result.authoredInteractionDraws=authoredInteractionDraws;
    result.authoredHeadPreserved=authoredHeadPreserved;result.authoredHeadAttachmentPreserved=authoredHeadAttachmentPreserved;
    result.authoredInteractionKind=authoredInteractionKind;result.authoredInteractionAction=authoredInteractionAction;
    result.headNegativeEntryHits=RenderCountersKL2::Total(RenderCountersKL2::NegativeHead);result.foreignPaletteRejected=foreignPaletteRejected;
    result.headBinderFastPath=headBinderFastPath;
    for(unsigned i=0;i<static_cast<unsigned>(NativeHeadKL2Ownership::Reject::Count);++i)
        result.headAttachmentRejects[i]=headAttachmentRejects[i].load();
    // Count each completed call once. A cached negative is a geometry
    // rejection, so one x86 atomic increment supplies all three statistics.
    result.headAttachmentRejects[static_cast<unsigned>(NativeHeadKL2Ownership::Reject::Geometry)]+=result.headNegativeEntryHits;
    result.headAttachmentCalls=headAttachmentBypassed.load()+result.headAttachmentHidden+
        result.shadowHeadAttachments+result.authoredHeadAttachmentPreserved;
    for(auto count:result.headAttachmentRejects)result.headAttachmentCalls+=count;
    result.headAttachmentLastReject=headAttachmentLastReject.load();result.headAttachmentRole=headAttachmentRole.load();
    result.headAttachmentCount=headAttachmentCount.load();result.headAttachmentRoot=headAttachmentRoot.load();
    result.headAttachmentOwner=headAttachmentOwner.load();result.headAttachmentEntry=headAttachmentEntry.load();
    result.stereoPathReused=stereoPathReused.load();result.gpuPaletteReused=gpuPaletteReused.load();result.gpuUploadInvalidated=gpuUploadInvalidated.load();result.gpuCacheRejected=gpuCacheRejected.load();
    result.ownPaletteUploads=ownPaletteUploads.load();result.collapsedHeadUploads=collapsedHeadUploads.load();
    result.shaderRowsInspected=shaderRowsInspected.load();
    result.gpuBinderCalls=gpuBinderCalls.load();result.gpuPlayerBinds=gpuPlayerBinds.load();result.gpuNoContext=gpuNoContext.load();
    result.lazyVisualPrepared=lazyVisualPrepared.load();result.lazyVisualCacheHits=lazyVisualCacheHits.load();
    result.lazyVisualRejected=lazyVisualRejected.load();
    result.handTransfers=handTransfers;result.weaponHand=WeaponHand();
    result.leftGripFingersApplied=leftGripFingersApplied;
    result.frameThread=frameThread.load();result.bindThread=bindThread.load();return result;
}
} // namespace NativeHandsKL2
