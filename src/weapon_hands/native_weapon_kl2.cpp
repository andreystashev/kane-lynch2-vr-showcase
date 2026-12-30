#include "profile_timing.hpp"
#include "render_counters_kl2.hpp"
#include "render_read_kl2.hpp"
#include "smg_bolt_kl2.hpp"
#include "hand_transfer.hpp"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "MinHook.h"
#include "native_weapon_kl2.hpp"
#include "stable_029.hpp"
#include "native_throwable_kl2.hpp"
#include "native_held_socket_kl2.hpp"
#include "native_weapon_kl2_math.hpp"
#include "native_weapon_kl2_ownership.hpp"
#include "native_weapon_integration_kl2_profile.hpp"
#include "native_weapon_spread_kl2.hpp"
#include "native_weapon_kl2_scope.hpp"
#include "native_world_identity_kl2.hpp"
#include "native_world_preparation_kl2.hpp"
#include "native_weapon_world_entry_kl2.hpp"
#include "native_stowed_weapon_kl2_ownership.hpp"
#include "vr_inventory_kl2.hpp"
#include "vr_weapon_draws_kl2.hpp"
#include "native_projectile_kl2_trace.hpp"
#include "native_weapon_kl2_nearby.hpp"
#include "native_weapon_kl2_optic.hpp"
#include "native_head_math.hpp"
#include "native_support_grip_kl2_math.hpp"
#include "native_hands_kl2.hpp"
#include "hands_ipc.hpp"
#include "native_camera_kl2.hpp"
#include "native_tracked_shadow_kl2_math.hpp"
#include "native_weapon_fx_kl2.hpp"
#include "native_reload_kl2.hpp"
#include "reload_cached_part_kl2.hpp"
#include "profile.hpp"
#include <atomic>
#include <cstring>
#include <limits>

namespace NativeWeaponKL2 {
namespace {
using namespace NativeCameraMath;
namespace Ownership=NativeWeaponKL2Ownership;
namespace Integration=NativeWeaponIntegrationKL2Profile;
const Kl2NativeStartLayout::Layout* nativeLayout=&Kl2NativeStartLayout::Standard;
constexpr std::uintptr_t kWorldInState=0x9C;
using SetTarget=void(__thiscall*)(void*,const Vec3*);
using WorldBind=void(__thiscall*)(void*,const CameraPose*);
using RigidBind=void(__thiscall*)(void*,void*,std::uintptr_t);
using Fire=void(__thiscall*)(void*);
using Attachment=void(__thiscall*)(void*,Basis*,Vec3*);
using Owner=void*(__thiscall*)(void*);
using OriginBlend=void(__fastcall*)(Vec3*,const Vec3*,const Vec3*,float);
using OriginShift=void(__fastcall*)(Vec3*,const Vec3*,float);
using PlayerAimTarget=std::uintptr_t(__thiscall*)(void*,Vec3*);
using ShotParameters=void*(__thiscall*)(void*,std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t,
    std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t,
    std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t);
SetTarget originalTarget=nullptr;
SetTarget setPendingMuzzle=nullptr;
WorldBind originalWorld=nullptr;
RigidBind originalRigid=nullptr;
Fire originalFireBase=nullptr,originalFireFF=nullptr;
Attachment originalAttachment=nullptr;
OriginBlend originalOriginBlend=nullptr;
OriginShift originalOriginShift=nullptr;
PlayerAimTarget originalPlayerAimTarget=nullptr;
ShotParameters originalShotParameters=nullptr;
using AddPoint=void(__fastcall*)(Vec3*,const Vec3*);
AddPoint originalMuzzleAdd=nullptr;
std::atomic<std::uint64_t> muzzleFlashAligned{0},muzzleFlashSocketAligned{0},muzzleFlashSocketRejected{0};
bool muzzleFlashInstalled=false;
std::atomic<std::uint64_t> nativeParamsTracked{0};
bool useBarrelAim=true;
bool reducedSpreadActive=false;
std::atomic<std::uint64_t> reducedSpreadApplied{0},reducedSpreadSmg{0},reducedSpreadSupported{0};
std::atomic<std::uint64_t> barrelAimDraws{0},barrelAimFallbackDraws{0};
std::atomic<float> nativeParamsTargetError{0},nativeParamsRayError{0},nativeParamsReferenceOrigin[3]{},nativeParamsTarget[3]{};
std::atomic<std::uint64_t> latePlayerTargetRestored{0},lateEntityTargetRestored{0};
std::atomic<unsigned> nativeNearbyOriginMode{0};
std::atomic<std::uint64_t> nativeNearbyOriginApplied{0},nativeNearbyOriginRejected{0};
SRWLOCK partDiagnosticLock=SRWLOCK_INIT;
PartDiagnostics partDiagnostics;
CameraPose partLatestRaw[32],partLatestRendered[32];
void ObservePart(std::uintptr_t entry,std::uintptr_t geometry,std::uintptr_t player,std::uintptr_t weapon,
                 unsigned scene,const CameraPose& raw,const CameraPose& rendered,float units) {
    if(!ValidatePose(raw,.05f)||!ValidatePose(rendered,.05f))return;
    const auto slot=(entry>>4)%32;const auto now=GetTickCount();
    AcquireSRWLockExclusive(&partDiagnosticLock);
    auto& d=partDiagnostics.parts[slot];
    if(d.entry!=entry||d.geometry!=geometry||d.player!=player||d.weapon!=weapon||d.scene!=scene||now-d.tick>250) {
        d={};d.entry=entry;d.geometry=geometry;d.player=player;d.weapon=weapon;d.scene=scene;
    }
    if(d.shotTick&&now-d.shotTick<1000) {
        CameraPose beforeRaw,beforeRendered;
        std::memcpy(&beforeRaw,d.beforeRaw,sizeof(beforeRaw));std::memcpy(&beforeRendered,d.beforeRendered,sizeof(beforeRendered));
        float metres=0,degrees=0;
        if(NativeWeaponKL2Math::PoseDifference(beforeRaw,raw,units,metres,degrees)) {
            if(metres>d.rawMetres||degrees>d.rawDegrees)std::memcpy(d.peakRaw,&raw,sizeof(raw));
            if(metres>d.rawMetres)d.rawMetres=metres;if(degrees>d.rawDegrees)d.rawDegrees=degrees;
        }
        if(NativeWeaponKL2Math::PoseDifference(beforeRendered,rendered,units,metres,degrees)) {
            if(metres>d.renderedMetres||degrees>d.renderedDegrees)std::memcpy(d.peakRendered,&rendered,sizeof(rendered));
            if(metres>d.renderedMetres)d.renderedMetres=metres;if(degrees>d.renderedDegrees)d.renderedDegrees=degrees;
        }
    }
    partLatestRaw[slot]=raw;partLatestRendered[slot]=rendered;d.tick=now;
    ReleaseSRWLockExclusive(&partDiagnosticLock);
}
void ArmPartDiagnostics(std::uintptr_t player,std::uintptr_t weapon,unsigned scene,DWORD now) {
    AcquireSRWLockExclusive(&partDiagnosticLock);
    for(unsigned i=0;i<32;++i) {
        auto& d=partDiagnostics.parts[i];
        if(!d.entry||d.player!=player||d.weapon!=weapon||d.scene!=scene||now-d.tick>150)continue;
        d.shotTick=now;d.rawMetres=d.rawDegrees=d.renderedMetres=d.renderedDegrees=0;
        std::memcpy(d.beforeRaw,&partLatestRaw[i],sizeof(CameraPose));std::memcpy(d.peakRaw,d.beforeRaw,sizeof(CameraPose));
        std::memcpy(d.beforeRendered,&partLatestRendered[i],sizeof(CameraPose));std::memcpy(d.peakRendered,d.beforeRendered,sizeof(CameraPose));
    }
    ReleaseSRWLockExclusive(&partDiagnosticLock);
}
std::uintptr_t image=0;
std::atomic<bool> installed{false};
std::atomic<std::uint64_t> calls{0},tracked{0},passthrough{0};
std::atomic<std::uint64_t> meshOwned{0},meshTracked{0};
std::atomic<std::uint64_t> rigidCalls{0},rigidTracked{0},freshRejected{0};
std::atomic<std::uint64_t> rigidInnerWorldBypassed{0};
std::atomic<bool> identityWorldQualified{false};
std::atomic<std::uint64_t> identityWorldBypassed{0};
std::atomic<std::uint64_t> fireCalls{0},fireTracked{0},fireRejected{0},attachmentCalls{0},attachmentTracked{0};
std::atomic<std::uint64_t> localFireCalls{0},firePassthrough{0};
std::atomic<std::uint64_t> targetRestored{0},targetRestoreRejected{0},headAttachmentWorlds{0};
std::atomic<std::uint64_t> renderedMuzzleCaptured{0},renderedMuzzleRejected{0};
std::atomic<std::uint64_t> pendingMuzzleTracked{0},pendingMuzzleConsumed{0},pendingMuzzleRestored{0},pendingMuzzleChanged{0};
std::atomic<std::uint64_t> nativeOriginRestored{0};
std::atomic<std::uint64_t> gripRecoilEvaluated{0},gripRecoilHeld{0},gripRecoilBypassed{0},gripRecoilResets{0};
std::atomic<float> gripRawMetres[2]{},gripRawDegrees[2]{},gripRenderedMetres[2]{},gripRenderedDegrees[2]{};
std::atomic<bool> recoilSceneActive{false};
std::atomic<std::uint32_t> recoilSceneEpoch{1};
SRWLOCK gripLock=SRWLOCK_INIT;
NativeWeaponKL2Math::SocketState gripState[2];
NativeWeaponKL2Math::SocketArchive gripArchive;
NativeHeldSocketKL2::Settling socketSettling[2];
std::atomic<std::uint64_t> settledSocketAcquisitions{0};
std::atomic<std::uint64_t> fireRejectCounts[8]{};
std::atomic<unsigned> lastFireReject{0};
std::atomic<DWORD> fireThread{0};
std::atomic<float> shotOrigin[3]{},shotDirection[3]{};
std::atomic<std::uintptr_t> lastWeapon{0};
std::atomic<int> lastHand{-1};
thread_local bool insideTarget=false,insideWorld=false,insideRigid=false;
thread_local unsigned rigidNativeDepth=0;
struct Cache {Ownership::Held held{};DWORD tick=0;};
thread_local Cache cache;
thread_local Ownership::NegativeMeshCache negativeMeshes;
thread_local Ownership::NegativeMeshCache negativeWeaponAncestors;
thread_local Ownership::NegativeMeshCacheSet<512> baselineNegativeMeshes;
std::atomic<bool> meshFastPath{true};
std::atomic<bool> meshWindowFastPath{true};
bool inlineGeomWorldQualified=false;
namespace Prep=NativeWorldPreparationKL2;
std::atomic<bool> preparationQualified{false};
std::atomic<unsigned> requestedPreparation{0},preparationMode{0},appliedPreparation{0};
std::atomic<std::uint64_t> preparedBasis{0},preparedAcrossEyes{0},preparedMiss{0},preparedUnrelated{0};
std::atomic<std::uint64_t> verifiedBasis{0},verifiedUnrelated{0},preparationErrors{0};
thread_local Prep::Cache worldProducts;
// Accumulate render-thread counters locally and publish once per Present.
// No contended 64-bit atomic increment on each native WORLD command.
struct WorldCounts {
    unsigned hits=0,otherEye=0,misses=0,entry=0,geometry=0,checkedBasis=0,checkedMesh=0;
};
thread_local WorldCounts pendingWorld;
std::atomic<std::uint64_t> preparedEntry{0};
void BadPreparation(){
    ++preparationErrors;preparationMode.store(0,std::memory_order_relaxed);
}
std::atomic<std::uint64_t> stowedCaptures{0},stowedOwned{0},stowedHidden{0},stowedViewRejected{0};
std::atomic<std::uint64_t> stowedShadowHidden{0};
std::atomic<std::uint64_t> opticGunHidden{0};
std::atomic<std::uint64_t> shadowWeaponTracked{0},shadowWeaponRejected{0};
std::atomic<std::uint64_t> projectedShadowWorldPreserved{0};
std::atomic<std::uintptr_t> lastStowedWeapon{0};
std::atomic<unsigned> lastStowedRole{0};
struct StowedCache {
    std::uint64_t generation=0;
    std::uintptr_t player=0;
    bool valid=false,carryValid=false;
    NativeStowedWeaponKL2Ownership::Snapshot snapshot{};
    NativeStowedWeaponKL2Ownership::CarryBodySnapshot carry{};
};
thread_local StowedCache stowedCache;
thread_local NativeStowedWeaponKL2Ownership::NegativeAncestors stowedNegativeAncestors;
enum class HiddenAttachment {None,Head,Stowed,Optic
};
struct ShotContext {
    bool active=false;
    bool ffFire=false;
    NativeWeaponKL2Nearby::Policy nearbyOrigin;
    NativeWeaponKL2Nearby::Projected projectedNearby;
    unsigned nearbyMode=0;
    Ownership::ShotSource source;
    std::uintptr_t weapon=0,player=0,root=0;
    int side=-1;
    NativeHandsKL2::VisualFrame hands{};
    CameraPose attachment{};
    NativeWeaponKL2Math::PendingMuzzle pendingMuzzle{};
    Vec3 savedTarget{},target{},origin{};
    VisualSample visual{};
    NativeWeaponKL2Math::GripKey gripKey{};
    CameraPose renderedGrip{};
    CameraPose cpuBefore{};
    bool cpuBeforeValid=false;
    std::uint64_t visualEvent=0;
};
thread_local ShotContext shot;
// The FF parameter observer also owns the opt-in cone adjustment. Preserve
// all other stack words, the engine's random sampling and the EAX return.
void* __fastcall ShotParametersHook(void* self,void*,std::uint32_t a1,std::uint32_t a2,std::uint32_t a3,std::uint32_t a4,
    std::uint32_t a5,std::uint32_t a6,std::uint32_t a7,std::uint32_t a8,std::uint32_t a9,std::uint32_t a10,std::uint32_t a11,
    std::uint32_t a12,std::uint32_t a13,std::uint32_t a14,std::uint32_t a15,std::uint32_t a16,std::uint32_t a17,std::uint32_t a18,std::uint32_t a19);
// A shot must use the SAME GPU item frame and wrist solve as the visible gun.
// CPU attachment animation can already be a later recoil/gait frame. The
// simulation thread takes one immutable rendered snapshot for the whole Fire.
struct RenderedGun {
    Ownership::ShotSource source{};
    std::uintptr_t player=0,weapon=0;
    int side=-1;
    NativeHandsKL2::VisualFrame hands{};
    CameraPose attachment{};
    Vec3 origin{},target{};
    VisualSample visual{};
    NativeWeaponKL2Math::GripKey gripKey{};
    CameraPose renderedGrip{};
    CameraPose supportAnchor{};
    CameraPose sourcePalm{};
    CameraPose canonicalGrip{};
    bool palmKnown=false;
    std::uintptr_t supportRigModel=0;
    bool supportAnchorValid=false,supportCloseGrip=false,gripStable=false;
    DWORD tick=0;
};
SRWLOCK renderedGunLock=SRWLOCK_INIT;
RenderedGun renderedGun[2];
SRWLOCK visualDiagnosticLock=SRWLOCK_INIT;
VisualDiagnostics visualDiagnostic;

bool ReadBytes(std::uintptr_t address,void* value,std::size_t size) {
    return Ownership::Address(address,size)&&RenderReadKL2::Read(RenderReadKL2::Weapon,address,value,size);
}
template<class T> bool Read(std::uintptr_t address,T& output) {
    return ReadBytes(address,&output,sizeof(output));
}
void Store(Vec3 point,float (&output)[3]) {output[0]=point.x;output[1]=point.y;output[2]=point.z;}
CameraPose SampleGrip(const VisualSample& sample) {
    CameraPose result;
    result.position={sample.gripPositionMetres[0],sample.gripPositionMetres[1],sample.gripPositionMetres[2]};
    auto row=[&](unsigned index){return Vec3{sample.gripBasisFUR[index],sample.gripBasisFUR[index+1],sample.gripBasisFUR[index+2]};};
    result.basis={row(0),row(3),row(6)};return result;
}
bool SampleVisible(const RenderedGun& gun,const CameraPose& marker,VisualSample& output) {
    if(gun.side<0||gun.side>1)return false;
    const auto side=static_cast<unsigned>(gun.side);
    CameraPose worldMarker;Vec3 direction,dots;
    if(!NativeWeaponKL2Math::MarkerAim(gun.attachment,marker,Subtract(gun.target,gun.origin),worldMarker,direction,dots))return false;
    const auto physical=side==1?gun.hands.weaponHand:VrInventoryKL2::Enabled()?1u-gun.hands.weaponHand:side;
    const auto grip=gun.renderedGrip;
    if(!ValidatePose(grip,.05f))return false;
    VisualSample next;next.valid=true;next.player=gun.player;next.weapon=gun.weapon;next.hand=gun.side;
    next.tick=gun.tick;next.pairId=gun.hands.pairId;next.recenterAck=gun.hands.recenterAck;
    Store(worldMarker.position,next.muzzle);Store(direction,next.aim);
    Store(worldMarker.basis.forward,next.markerForward);Store(worldMarker.basis.up,next.markerUp);
    Store(worldMarker.basis.right,next.markerRight);Store(dots,next.markerAimDot);
    Store(Scale(grip.position,1.f/gun.hands.unitsPerMetre),next.gripPositionMetres);
    const Vec3 rows[3]={grip.basis.forward,grip.basis.up,grip.basis.right};
    for(unsigned row=0;row<3;++row) {
        next.gripBasisFUR[row*3]=rows[row].x;next.gripBasisFUR[row*3+1]=rows[row].y;next.gripBasisFUR[row*3+2]=rows[row].z;
    }
    next.physicalHand=physical;next.rigModel=gun.gripKey.rigModel;next.rigRest=gun.gripKey.rigRest;
    next.canonical=gun.gripStable;CameraPose mapping;
    Store(Scale(gun.canonicalGrip.position,1.f/gun.hands.unitsPerMetre),next.canonicalGripPositionMetres);
    next.palmsKnown=physical<2&&gun.palmKnown&&gun.hands.palmValid[physical]&&
        NativeWeaponKL2Math::ParentFrame(gun.renderedGrip,gun.canonicalGrip,mapping);
    if(next.palmsKnown){
        Store(Scale(gun.sourcePalm.position,1.f/gun.hands.unitsPerMetre),next.sourcePalmPositionMetres);
        const Vec3 sourceBasis[3]={gun.sourcePalm.basis.forward,gun.sourcePalm.basis.up,gun.sourcePalm.basis.right};
        const auto& palm=gun.hands.palmLocal[physical];
        const Vec3 targetBasis[3]={palm.basis.forward,palm.basis.up,palm.basis.right};
        for(unsigned row=0;row<3;++row){
            next.sourcePalmBasisFUR[row*3]=sourceBasis[row].x;next.sourcePalmBasisFUR[row*3+1]=sourceBasis[row].y;next.sourcePalmBasisFUR[row*3+2]=sourceBasis[row].z;
            next.targetPalmBasisFUR[row*3]=targetBasis[row].x;next.targetPalmBasisFUR[row*3+1]=targetBasis[row].y;next.targetPalmBasisFUR[row*3+2]=targetBasis[row].z;
        }
        for(unsigned hand=0;hand<2;++hand)Store(Scale(gun.hands.palmLocal[hand].position,1.f/gun.hands.unitsPerMetre),next.palmPositionMetres[hand]);
        Store(Scale(mapping.position,1.f/gun.hands.unitsPerMetre),next.palmMappingPositionMetres);
        const Vec3 basis[3]={mapping.basis.forward,mapping.basis.up,mapping.basis.right};
        for(unsigned row=0;row<3;++row){next.palmMappingBasisFUR[row*3]=basis[row].x;
            next.palmMappingBasisFUR[row*3+1]=basis[row].y;next.palmMappingBasisFUR[row*3+2]=basis[row].z;}
    }
    output=next;return true;
}
void ObserveVisible(const VisualSample& sample) {
    if(!sample.valid||sample.hand<0||sample.hand>1)return;
    const auto now=GetTickCount();
    AcquireSRWLockExclusive(&visualDiagnosticLock);
    visualDiagnostic.latest[sample.hand]=sample;
    const auto& fire=visualDiagnostic.atFire;
    if(fire.valid&&sample.player==fire.player&&sample.weapon==fire.weapon&&sample.hand==fire.hand&&
       sample.recenterAck==fire.recenterAck&&sample.pairId!=fire.pairId&&now-visualDiagnostic.eventTick<=300) {
        if(!visualDiagnostic.firstAfterFire.valid)visualDiagnostic.firstAfterFire=sample;
        float metres=0,degrees=0;
        if(NativeWeaponKL2Math::PoseDifference(SampleGrip(fire),SampleGrip(sample),1,metres,degrees)) {
            if(metres>visualDiagnostic.postFireMaxGripMetres)visualDiagnostic.postFireMaxGripMetres=metres;
            if(degrees>visualDiagnostic.postFireMaxGripDegrees)visualDiagnostic.postFireMaxGripDegrees=degrees;
        }
    }
    ReleaseSRWLockExclusive(&visualDiagnosticLock);
}
void ObserveTrackedOrigin() {
    if(shot.visualEvent||!shot.visual.valid)return;
    const auto now=GetTickCount();
    AcquireSRWLockExclusive(&visualDiagnosticLock);
    const auto serial=visualDiagnostic.eventSerial+1;
    visualDiagnostic.atFire=shot.visual;visualDiagnostic.firstAfterFire={};
    visualDiagnostic.eventSerial=serial;visualDiagnostic.eventTick=now;
    visualDiagnostic.postFireMaxGripMetres=0;visualDiagnostic.postFireMaxGripDegrees=0;
    visualDiagnostic.cpuBeforeValid=shot.cpuBeforeValid;visualDiagnostic.cpuAfterValid=false;
    visualDiagnostic.cpuLocalDeltaMetres=0;visualDiagnostic.cpuLocalDeltaDegrees=0;
    ReleaseSRWLockExclusive(&visualDiagnosticLock);
    shot.visualEvent=serial;
    ArmPartDiagnostics(shot.player,shot.weapon,shot.gripKey.scene,now);
    // The physical socket is established before Fire by tracked rendering.
    // Do not re-baseline it from the native firing stance at this late point.
}
void ObserveFireReturn() {
    if(!shot.visualEvent||!shot.cpuBeforeValid)return;
    std::uint32_t root=0,owner=0;CameraPose after;
    if(!Read(shot.weapon+4,root)||root!=shot.root||!Read(root+0x60,owner)||owner!=shot.weapon||!Read(root,after))return;
    float metres=0,degrees=0;
    if(!NativeWeaponKL2Math::PoseDifference(shot.cpuBefore,after,shot.hands.unitsPerMetre,metres,degrees))return;
    AcquireSRWLockExclusive(&visualDiagnosticLock);
    if(visualDiagnostic.eventSerial==shot.visualEvent) {
        visualDiagnostic.cpuAfterValid=true;visualDiagnostic.cpuLocalDeltaMetres=metres;visualDiagnostic.cpuLocalDeltaDegrees=degrees;
    }
    ReleaseSRWLockExclusive(&visualDiagnosticLock);
}
Ownership::Held CurrentHeld() {
    const DWORD now=GetTickCount();
    if(cache.tick&&now-cache.tick<=10)return cache.held;
    Ownership::Held next;
    Ownership::Capture(image,ReadBytes,next,*nativeLayout);
    cache={next,now};return next;
}
unsigned DisplayHand(const NativeHandsKL2::VisualFrame& frame,unsigned native){return native==1?frame.weaponHand:VrInventoryKL2::Enabled()?1u-frame.weaponHand:native;}
CameraPose GunWrist(const NativeHandsKL2::VisualFrame& frame,unsigned native){
    const unsigned physical=DisplayHand(frame,native);
    return Stable029Transfer::Wrist(frame.finalWrist[physical],physical,native);
}
bool Point(std::uintptr_t weapon,Vec3& output,unsigned& side) {
    NativeHandsKL2::VisualFrame visual;
    std::uintptr_t player=0;
    if(!NativeHandsKL2::SnapshotVisual(visual)||GetTickCount()-visual.tick>250||
       !Ownership::CurrentPlayer(image,ReadBytes,player,nativeLayout->player)||player!=visual.player)return false;
    // A long gun can occupy both native IK hands; the right wrist owns its
    // authored grip and aim. Left-only firearms remain supported explicitly.
    for(int candidate=1;candidate>=0;--candidate) {
        if(!visual.active[DisplayHand(visual,candidate)]||!Ownership::HeldBy(image,player,weapon,candidate,ReadBytes,*nativeLayout))continue;
        if(!NativeWeaponKL2Math::AimPoint(GunWrist(visual,candidate),visual.unitsPerMetre,output))return false;
        side=static_cast<unsigned>(candidate);return true;
    }
    return false;
}
void __fastcall SetTargetHook(void* item,void*,const Vec3* originalPoint) {
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    ++calls;
    // Establish the controller ray once, retaining the native projectile loop.
    if(shot.active&&shot.weapon==reinterpret_cast<std::uintptr_t>(item)) {
        // CBE7F replaces the controller target with item+FC's native entity
        // aim position. CBEFB separately handles the grenade launcher.
        if(shot.ffFire&&caller==image+nativeLayout->weapon.friendlyFire+Integration::FriendlyEntityAimReturn&&
           Ownership::HeldBy(image,shot.player,shot.weapon,shot.side,ReadBytes,*nativeLayout)) {
            originalTarget(item,&shot.target);++lateEntityTargetRestored;return;
        }
        originalTarget(item,originalPoint);++passthrough;return;
    }
    if(insideTarget){originalTarget(item,originalPoint);return;}
    insideTarget=true;Vec3 target;unsigned side=0;
    if(Point(reinterpret_cast<std::uintptr_t>(item),target,side)) {
        originalTarget(item,&target);++tracked;
        lastWeapon=reinterpret_cast<std::uintptr_t>(item);lastHand=static_cast<int>(side);
    } else {originalTarget(item,originalPoint);++passthrough;}
    insideTarget=false;
}
std::uintptr_t __fastcall PlayerAimTargetHook(void* player,void*,Vec3* target) {
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    const auto result=originalPlayerAimTarget(player,target);
    // CBE5C writes DIRECTLY to item+C8, bypassing the target-setter hook.
    // Preserve the native helper's work and return value everywhere else.
    if(shot.active&&shot.ffFire&&caller==image+nativeLayout->weapon.friendlyFire+Integration::FriendlyPlayerAimSite+14&&
       reinterpret_cast<std::uintptr_t>(player)==shot.player&&
       reinterpret_cast<std::uintptr_t>(target)==shot.weapon+0xC8&&
       Ownership::HeldBy(image,shot.player,shot.weapon,shot.side,ReadBytes,*nativeLayout)) {
        originalTarget(reinterpret_cast<void*>(shot.weapon),&shot.target);++latePlayerTargetRestored;
    }
    return result;
}
bool VirtualAttachmentBranch(std::uintptr_t player) {
    std::uint32_t geometry=0,flags=0,playerId=0,mask=0,classId=0;
    if(!Read(player+4,geometry)||!Read(geometry+0x3C,flags))return false;
    if(flags&0x1000)return true;
    // FFPlayer::GetClassID (RVA0A7C60) returns this exact class ID. The same
    // two native comparisons at CB802..CB838 authorize Fire's +250 getter;
    // its alternate attachment-role25 path must not be silently remapped.
    return Read(image+nativeLayout->weaponIntegration.playerClass,playerId)&&Read(image+nativeLayout->weaponIntegration.classMask,mask)&&
        Read(image+nativeLayout->weaponIntegration.classId,classId)&&classId&&(playerId&mask)==classId;
}
bool PrepareShot(std::uintptr_t weapon,ShotContext& output,unsigned& reason) {
    ShotContext candidate;candidate.weapon=weapon;
    reason=1;
    if(!NativeHandsKL2::SnapshotVisual(candidate.hands)||GetTickCount()-candidate.hands.tick>250)return false;
    reason=2;
    if(!Ownership::CurrentPlayer(image,ReadBytes,candidate.player)||candidate.player!=candidate.hands.player)return false;
    Ownership::ShotSource source;
    reason=3;
    if(!Ownership::CaptureShotSource(image,weapon,ReadBytes,source,nativeLayout->weapon))return false;
    candidate.root=source.root;
    candidate.source=source;
    reason=4;
    // This is the same native ZREF owner resolution used by Fire itself.
    // It is a read-only preview performed only during an actual owned Fire.
    if(reinterpret_cast<Owner>(image+nativeLayout->weaponIntegration.owner)(reinterpret_cast<void*>(weapon))!=
       reinterpret_cast<void*>(candidate.player))return false;
    std::uint32_t vtable=0;
    reason=5;
    if(!Read(weapon,vtable)||
       (vtable==image+nativeLayout->weapon.friendlyType&&!VirtualAttachmentBranch(candidate.player)))return false;
    reason=6;
    if(!Read(weapon+0xC8,candidate.savedTarget)||!Finite(candidate.savedTarget))return false;
    reason=7;
    for(int side=1;side>=0;--side) {
        if(!candidate.hands.active[DisplayHand(candidate.hands,side)]||!candidate.hands.availableForMesh[side]||
           !Ownership::HeldBy(image,candidate.player,weapon,side,ReadBytes,*nativeLayout))continue;
        AcquireSRWLockShared(&renderedGunLock);const auto visible=renderedGun[side];ReleaseSRWLockShared(&renderedGunLock);
        if(!visible.tick||GetTickCount()-visible.tick>150||visible.player!=candidate.player||
           !visible.hands.active[DisplayHand(visible.hands,side)]||candidate.hands.recenterAck==UINT32_MAX||
           visible.hands.recenterAck!=candidate.hands.recenterAck||
           visible.hands.weaponHand!=candidate.hands.weaponHand||
           visible.gripKey.scene!=recoilSceneEpoch.load()||
           visible.weapon!=weapon||visible.side!=side||visible.source.root!=source.root||
           visible.source.model!=source.model||visible.source.marker!=source.marker||
           visible.source.markerGeometry!=source.markerGeometry||
           !Ownership::HeldBy(image,candidate.player,weapon,side,ReadBytes,*nativeLayout))continue;
        candidate.hands=visible.hands;candidate.attachment=visible.attachment;
        candidate.gripKey=visible.gripKey;candidate.renderedGrip=visible.renderedGrip;
        candidate.origin=visible.origin;candidate.target=visible.target;
        candidate.visual=visible.visual;
        candidate.cpuBeforeValid=Read(candidate.root,candidate.cpuBefore)&&ValidatePose(candidate.cpuBefore,.05f);
        if(vtable==image+nativeLayout->weapon.friendlyType) {
            Vec3 pending;
            if(!Read(weapon+Ownership::kPendingMuzzleOffset,pending)||!Finite(pending))continue;
            if(!NativeWeaponKL2Math::ZeroMuzzle(pending)&&!candidate.pendingMuzzle.Prepare(pending,candidate.origin))continue;
        }
        candidate.side=side;candidate.active=true;output=candidate;reason=0;return true;
    }
    return false;
}
void ScopedFire(void* item,Fire native,std::uintptr_t nativeCaller) {
    NativeProjectileKL2Trace::SuspendForeignFire projectileForeign(reinterpret_cast<std::uintptr_t>(item));
    ++fireCalls;
    if(shot.active) {
        NativeWeaponKL2Scope::SuspendForeignFire<ShotContext> nested(shot,reinterpret_cast<std::uintptr_t>(item));
        native(item);return;
    }
    std::uintptr_t player=0;const auto weapon=reinterpret_cast<std::uintptr_t>(item);
    if(!Ownership::CurrentPlayer(image,ReadBytes,player,nativeLayout->player)||
       (!Ownership::HeldBy(image,player,weapon,1,ReadBytes,*nativeLayout)&&!Ownership::HeldBy(image,player,weapon,0,ReadBytes,*nativeLayout))) {
        ++firePassthrough;native(item);return;
    }
    if(!VrInventoryKL2::Visible(player,weapon))return;
    ++localFireCalls;
    if(NativeReloadKL2::BlockPhysicalFire(player,weapon,nativeCaller))return;
    ShotContext candidate;unsigned reason=0;
    if(!PrepareShot(reinterpret_cast<std::uintptr_t>(item),candidate,reason)) {
        ++fireRejected;lastFireReject=reason;if(reason<8)++fireRejectCounts[reason];native(item);return;
    }
    // The optional WORLD muzzle belongs only to the pinned FF Fire body.
    // A base Fire call on an FF-derived item must not consume/edit that field.
    if(native!=originalFireFF)candidate.pendingMuzzle={};
    candidate.ffFire=native==originalFireFF;
    candidate.nearbyMode=nativeLayout==&Kl2NativeStartLayout::Standard?
        nativeNearbyOriginMode.load(std::memory_order_relaxed):0;
    candidate.nearbyOrigin=NativeWeaponKL2Nearby::Policy(candidate.nearbyMode==1);
    const auto previous=shot;shot=candidate;
    struct Restore {
        ShotContext previous;
        ~Restore() {
            std::uint32_t root=0,owner=0;
            // An empty magazine may unequip the gun. Do not restore through
            // a replaced/deleted entity; the precise original root must live.
            if(Ownership::Firearm(image,shot.weapon,ReadBytes,nativeLayout->weapon)&&Read(shot.weapon+4,root)&&root==shot.root&&
               Read(root+0x60,owner)&&owner==shot.weapon) {
                if(shot.pendingMuzzle.active) {
                    Vec3 current;std::uint32_t vtable=0;
                    if(Read(shot.weapon,vtable)&&vtable==image+nativeLayout->weapon.friendlyType&&
                       Read(shot.weapon+Ownership::kPendingMuzzleOffset,current)) {
                        using Exit=NativeWeaponKL2Math::PendingMuzzle::Exit;
                        switch(shot.pendingMuzzle.Resolve(current)) {
                        case Exit::Restore:
                            setPendingMuzzle(reinterpret_cast<void*>(shot.weapon),&shot.pendingMuzzle.previous);
                            ++pendingMuzzleRestored;break;
                        case Exit::Consumed:++pendingMuzzleConsumed;break;
                        default:++pendingMuzzleChanged;break;
                        }
                    } else ++pendingMuzzleChanged;
                }
                originalTarget(reinterpret_cast<void*>(shot.weapon),&shot.savedTarget);++targetRestored;
            } else ++targetRestoreRejected;
            shot=previous;
        }
    } restore{previous};
    originalTarget(item,&shot.target);
    if(shot.pendingMuzzle.active) {
        // RVA0CB924 consumes +140 directly and bypasses the composed
        // attachment/marker origin. Replace that pending origin as well.
        setPendingMuzzle(item,&shot.pendingMuzzle.temporary);++pendingMuzzleTracked;
    }
    ++fireTracked;lastFireReject=0;fireThread=GetCurrentThreadId();
    const auto direction=Subtract(shot.target,shot.origin);
    const float length=std::sqrt(Dot(direction,direction));
    const float origin[3]={shot.origin.x,shot.origin.y,shot.origin.z};
    const float ray[3]={direction.x/length,direction.y/length,direction.z/length};
    for(unsigned axis=0;axis<3;++axis){shotOrigin[axis]=origin[axis];shotDirection[axis]=ray[axis];}
    NativeProjectileKL2Trace::Input projectileInput;
    projectileInput.player=shot.player;projectileInput.weapon=shot.weapon;projectileInput.root=shot.root;
    projectileInput.pairId=shot.hands.pairId;projectileInput.recenterAck=shot.hands.recenterAck;
    projectileInput.hand=shot.side;projectileInput.unitsPerMetre=shot.hands.unitsPerMetre;
    projectileInput.muzzle=shot.origin;projectileInput.target=shot.target;projectileInput.ffFire=shot.ffFire;
    projectileInput.nativeNearbyOrigin=shot.nearbyMode!=0;projectileInput.nativeNearbyOriginMode=shot.nearbyMode;
    NativeProjectileKL2Trace::FireScope projectileTrace(projectileInput);
    native(item);
    ObserveFireReturn();
}
void __fastcall FireBaseHook(void* item,void*) {ScopedFire(item,originalFireBase,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)));}
void __fastcall FireFFHook(void* item,void*) {ScopedFire(item,originalFireFF,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)));}
void __fastcall AttachmentHook(void* item,void*,Basis* basis,Vec3* position) {
    originalAttachment(item,basis,position);++attachmentCalls;
    if(!shot.active||shot.weapon!=reinterpret_cast<std::uintptr_t>(item)||shot.side<0||
       !basis||!position||!Ownership::HeldBy(image,shot.player,shot.weapon,shot.side,ReadBytes,*nativeLayout))return;
    // Do not mix a newer CPU animation attachment into the rendered snapshot
    // mid-shot. The original getter still runs with its native side effects.
    const auto& corrected=shot.attachment;
    *basis=corrected.basis;*position=corrected.position;++attachmentTracked;
}
void __fastcall MuzzleFlashPointHook(Vec3* point,const Vec3* origin){
    originalMuzzleAdd(point,origin);
    if(!shot.active||!shot.ffFire||shot.side<0||!point||!Finite(shot.origin)||
       !recoilSceneActive.load(std::memory_order_relaxed)||shot.gripKey.scene!=recoilSceneEpoch.load(std::memory_order_relaxed)||
       GetTickCount()-shot.hands.tick>250||
       !Ownership::HeldBy(image,shot.player,shot.weapon,static_cast<unsigned>(shot.side),ReadBytes,*nativeLayout))return;
    // This exact caller has finished the flash marker's local->world add.
    // Compose the authored flash socket in the rendered item's frame. Its
    // local offset differs from the ballistic marker used by Fire.
    CameraPose flashSocket;std::uint32_t model=0;
    if(Read(shot.weapon+0xC4,model)&&model==shot.source.model&&NativeWeaponFxKL2::FlashSocket(image,model,ReadBytes,flashSocket)&&
       Dot(flashSocket.position,flashSocket.position)<=9.f*shot.hands.unitsPerMetre*shot.hands.unitsPerMetre){
        *point=NativeWeaponKL2Math::ToWorld(shot.attachment,flashSocket).position;++muzzleFlashSocketAligned;
    }else{*point=shot.origin;++muzzleFlashSocketRejected;}
    ++muzzleFlashAligned;
}
void __fastcall OriginBlendHook(Vec3* output,const Vec3* base,const Vec3* direction,float distance) {
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    originalOriginBlend(output,base,direction,distance);
    // FFPlayer Fire first replaces the muzzle with its third-person firing
    // link, then projects it toward the actor plane (+20cm) and can shift it
    // back by 150cm. These exact three stack-local blends precede the native
    // projectile SetPosition. They are not collision or damage functions.
    // For a tracked shot keep the rendered muzzle as origin at every stage;
    // retain the original target, native collision and projectile body.
    if(!shot.active||!shot.ffFire||!output||caller!=image+nativeLayout->weapon.friendlyFire+Integration::FriendlyOriginBlendCall+5||
       !Ownership::HeldBy(image,shot.player,shot.weapon,static_cast<unsigned>(shot.side),ReadBytes,*nativeLayout))return;
    Vec3 nativeResult{};const bool nativeRead=Read(reinterpret_cast<std::uintptr_t>(output),nativeResult);
    if(NativeWeaponKL2Math::RestoreNativeOrigin(NativeWeaponKL2Math::OriginHelper::Blend,
                                              caller-image,shot.origin,*output)) {
        ++nativeOriginRestored;ObserveTrackedOrigin();
    }
    if(nativeRead)NativeProjectileKL2Trace::ObserveOrigin(static_cast<std::uint32_t>(caller-image),base,direction,distance,nativeResult,*output);
}
NativeWeaponKL2Nearby::Request NearbyRequest(std::uintptr_t caller,float distance,Vec3 nativeResult,bool nativeRead){
    Ownership::ShotSource current;
    const bool source=GetTickCount()-shot.hands.tick<=250&&recoilSceneActive.load()&&shot.gripKey.scene==recoilSceneEpoch.load()&&
        Ownership::CaptureShotSource(image,shot.weapon,ReadBytes,current,nativeLayout->weapon)&&current.root==shot.source.root&&current.model==shot.source.model&&
        current.marker==shot.source.marker&&current.markerGeometry==shot.source.markerGeometry;
    NativeWeaponKL2Nearby::Request request;
    request.ffFire=shot.ffFire;request.traceOwned=NativeProjectileKL2Trace::ActiveOwnedFire(shot.weapon);
    request.currentSource=source&&nativeRead;request.weapon=shot.weapon;request.tracedWeapon=shot.weapon;
    request.categoryKnown=source&&Read(current.model+0xAC,request.category);
    request.callerRva=static_cast<std::uint32_t>(caller-image);request.distance=distance;request.unitsPerMetre=shot.hands.unitsPerMetre;
    request.muzzle=shot.origin;request.target=shot.target;request.nativeResult=nativeResult;return request;
}
void __fastcall OriginShiftHook(Vec3* output,const Vec3* direction,float distance) {
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    const bool projected=shot.active&&shot.ffFire&&shot.nearbyMode==2;
    Vec3 preBase{};const bool baseRead=projected&&output&&Read(reinterpret_cast<std::uintptr_t>(output),preBase)&&Finite(preBase);
    originalOriginShift(output,direction,distance);
    if(!shot.active||!shot.ffFire||!output||(caller!=image+nativeLayout->weapon.friendlyFire+Integration::FriendlyOriginFirstShiftCall+5&&caller!=image+nativeLayout->weapon.friendlyFire+Integration::FriendlyOriginSecondShiftCall+5)||
       !Ownership::HeldBy(image,shot.player,shot.weapon,static_cast<unsigned>(shot.side),ReadBytes,*nativeLayout)){
        if(projected)shot.projectedNearby.Clear();return;}
    Vec3 nativeResult{};const bool nativeRead=Read(reinterpret_cast<std::uintptr_t>(output),nativeResult);
    bool preserveNearby=false;
    if(shot.nearbyMode==2){Vec3 nativeDirection{};
        const bool directionRead=direction&&Read(reinterpret_cast<std::uintptr_t>(direction),nativeDirection)&&Finite(nativeDirection);
        const auto request=NearbyRequest(caller,distance,nativeResult,nativeRead&&directionRead);
        if(caller==image+nativeLayout->weapon.friendlyFire+Integration::FriendlyOriginFirstShiftCall+5){if(baseRead)shot.projectedNearby.First(request,preBase,nativeDirection);else shot.projectedNearby.Clear();}
        else {Vec3 result;
            preserveNearby=shot.projectedNearby.Final(request,nativeDirection,result);
            if(preserveNearby)*output=result;
            if(preserveNearby)++nativeNearbyOriginApplied;else ++nativeNearbyOriginRejected;
        }
    }else if(shot.nearbyOrigin.enabled&&caller==image+nativeLayout->weapon.friendlyFire+Integration::FriendlyOriginSecondShiftCall+5){
        preserveNearby=shot.nearbyOrigin.Preserve(NearbyRequest(caller,distance,nativeResult,nativeRead));
        if(preserveNearby)++nativeNearbyOriginApplied;else ++nativeNearbyOriginRejected;
    }
    if(!preserveNearby&&NativeWeaponKL2Math::RestoreNativeOrigin(NativeWeaponKL2Math::OriginHelper::Shift,
                                              caller-image,shot.origin,*output)) {
        ++nativeOriginRestored;ObserveTrackedOrigin();
    }
    if(nativeRead)NativeProjectileKL2Trace::ObserveOrigin(static_cast<std::uint32_t>(caller-image),nullptr,direction,distance,nativeResult,*output);
}
bool RenderHeldBy(std::uintptr_t player,std::uintptr_t weapon,unsigned side,bool window) {
    return window?Ownership::HeldByWindow(image,player,weapon,side,ReadBytes,*nativeLayout):
                  Ownership::HeldBy(image,player,weapon,side,ReadBytes,*nativeLayout);
}
bool ReadGeometryLocal(std::uintptr_t geometry,CameraPose& local,std::uint32_t& parent,bool window) {
    if(window){
        struct GeometryFields {CameraPose local;unsigned char padding[0x20];std::uint32_t parent;};
        static_assert(offsetof(GeometryFields,parent)==0x50&&sizeof(GeometryFields)==0x54);
        GeometryFields fields;
        if(Read(geometry,fields)){
            if(!ValidatePose(fields.local,.05f))return false;
            local=fields.local;parent=fields.parent;return true;
        }
    }
    return Read(geometry,local)&&ValidatePose(local,.05f)&&Read(geometry+0x50,parent);
}
// Caller holds gripLock for the archive lookup. Only a native binding
// from this specific item (or its own retained counterpart) is eligible.
bool CurrentAttachment(const NativeHandsKL2::VisualFrame& visual,const NativeWeaponKL2Math::GripKey& key,
                       const CameraPose& marker,DWORD now,CameraPose& authoredItem,CameraPose& authoredGrip){
    const auto side=key.hand;
    CameraPose binding;
    const bool bindingKnown=NativeHeldSocketKL2::Capture(image,visual.player,key.item,
        key.root,side,ReadBytes,binding);
    bool authored=bindingKnown&&visual.attachmentValid[side]&&
        HeldWeaponPose::AuthoredGrip(visual.rawWrist[side],visual.rawAttachment[side],binding,authoredItem,authoredGrip);
    // KL2 animates LEFT_HAND_ATTACHER as support for the primary
    // weapon, even after a different firearm is attached. Reconstruct
    // this item's authored socket on the firing wrist, then map the
    // actual MCP contact into the opposite hand. Never learn from
    // the rifle's foregrip animation or another gun's WORLD.
    if(side==0&&VrInventoryKL2::Enabled()&&visual.rawPalmValid[0]&&visual.rawPalmValid[1]){
        CameraPose rightItem,rightGrip,leftGrip;
        auto rightKey=key;rightKey.hand=1;
        NativeWeaponKL2Math::SocketState saved;
        const bool cached=gripArchive.Restore(rightKey,visual.unitsPerMetre,now,saved)&&saved.palmKnown;
        if(cached)rightGrip=saved.socket;
        const bool known=cached||(bindingKnown&&visual.attachmentValid[1]&&
            HeldWeaponPose::AuthoredGrip(visual.rawWrist[1],visual.rawAttachment[1],binding,rightItem,rightGrip));
        if(known&&HeldWeaponPose::MapGrip(rightGrip,cached?saved.sourcePalm:visual.rawPalmLocal[1],true,
           visual.rawPalmLocal[0],true,0,1,leftGrip)){
            const auto leftItem=NativeWeaponKL2Math::ToWorld(visual.rawWrist[0],leftGrip);
            if(NativeWeaponKL2Math::CanAcquireAuthoredSocket(visual.rawWrist[0],leftItem,marker,visual.unitsPerMetre)){
                authored=true;authoredItem=leftItem;authoredGrip=leftGrip;
            }
        }
    }
    return authored;
}
bool CaptureRenderedGun(std::uintptr_t entry,std::uintptr_t geometry,std::uintptr_t weapon,unsigned side,
                        const NativeHandsKL2::VisualFrame& visual,const CameraPose& rawPart,CameraPose& outputPart,
                        bool shadowOnly,bool renderWindow,unsigned category,bool changingHands) {
    const auto partGeometry=geometry;
    const auto captureSource=[&](Ownership::ShotSource& proof){
        return meshWindowFastPath.load(std::memory_order_relaxed)?
            Ownership::CaptureShotSourceWindow(image,weapon,ReadBytes,proof,nativeLayout->weapon):
            Ownership::CaptureShotSource(image,weapon,ReadBytes,proof,nativeLayout->weapon);
    };
    Ownership::ShotSource source;
    if(side>1||!visual.active[DisplayHand(visual,side)]||visual.recenterAck==UINT32_MAX||
       !captureSource(source))return false;
    std::uint32_t index=2;
    CameraPose childWorld,childToItem;
    childToItem.basis={{0,0,1},{0,1,0},{1,0,0}};
    if(renderWindow)index=*reinterpret_cast<const volatile std::uint32_t*>(image+nativeLayout->camera.gpuIndex);
    else if(!Read(image+nativeLayout->camera.gpuIndex,index))return false;
    if(index>1||!Read(entry+0x20+index*0x30,childWorld))return false;
    std::uintptr_t seen[8]{};unsigned depth=0;
    while(geometry!=source.root) {
        if(!geometry||depth==8)return false;
        for(unsigned n=0;n<depth;++n)if(seen[n]==geometry)return false;
        seen[depth++]=geometry;CameraPose local;std::uint32_t parent=0;
        if(!ReadGeometryLocal(geometry,local,parent,renderWindow))return false;
        childToItem=NativeWeaponKL2Math::ToWorld(local,childToItem);geometry=parent;
    }
    CameraPose itemFrame,marker;RenderedGun visible;
    if(!NativeWeaponKL2Math::ParentFrame(childWorld,childToItem,itemFrame)||
       !Read(source.markerGeometry,marker)||!ValidatePose(rawPart,.05f))return false;
    const auto physical=DisplayHand(visual,side);
    auto rawGrip=NativeWeaponKL2Math::ToLocal(visual.rawWrist[side],itemFrame);
    const auto partLocal=NativeWeaponKL2Math::ToLocal(itemFrame,rawPart);
    CameraPose stableGrip=rawGrip,sourcePalm{},fixedTargetPalm{};bool palmKnown=false,fixedTargetKnown=false;
    NativeWeaponKL2Math::GripObservation observed;
    visible.gripKey={visual.player,weapon,source.root,source.model,source.marker,source.markerGeometry,
                     visual.recenterAck,recoilSceneEpoch.load(),side,visual.model,visual.rest};
    if(recoilSceneActive.load()) {
        const auto now=GetTickCount();std::uint32_t previousShot=0;
        AcquireSRWLockExclusive(&gripLock);
        if(!shadowOnly&&!NativeWeaponKL2Math::RetainsSocket(gripState[side],visible.gripKey,visual.unitsPerMetre)){
            gripArchive.Remember(gripState[side]);
            gripArchive.Restore(visible.gripKey,visual.unitsPerMetre,now,gripState[side]);
        }
        bool acquire=false,authoredPose=false;
        if(!shadowOnly&&!NativeWeaponKL2Math::RetainsSocket(gripState[side],visible.gripKey,visual.unitsPerMetre)){
            CameraPose authoredItem,authoredGrip;
            const bool authored=CurrentAttachment(visual,visible.gripKey,marker,now,authoredItem,authoredGrip);
            // Learn the fixed native item-to-hand attachment, not a GPU WORLD
            // that may already be an equip/cover/previous animation frame.
            if(authored){rawGrip=authoredGrip;authoredPose=true;}
            const bool eligible=visual.trigger[DisplayHand(visual,side)]<.2f&&
                (!RecentTrackedFire(visual.player,visual.recenterAck,previousShot)||now-previousShot>1000)&&
                !NativeReloadKL2::Active(visual.player)&&authored&&NativeWeaponKL2Math::CanAcquireAuthoredSocket(
                    visual.rawWrist[side],authoredItem,marker,visual.unitsPerMetre);
            CameraPose settled;
            acquire=socketSettling[side].Step(visible.gripKey,rawGrip,visual.unitsPerMetre,now,visual.pairId,eligible,settled);
            if(acquire){rawGrip=settled;++settledSocketAcquisitions;}
        }
        const bool good=visible.gripKey.scene==recoilSceneEpoch.load()&&
            (shadowOnly?NativeTrackedShadowKL2Math::Socket(gripState[side],visible.gripKey,rawGrip,visual.unitsPerMetre,
                                                now,visual.pairId,stableGrip,observed,acquire):
                NativeWeaponKL2Math::StabilizeTrackedGrip(gripState[side],visible.gripKey,rawGrip,visual.unitsPerMetre,
                                                now,visual.pairId,stableGrip,observed,acquire,false));
        if(good&&!shadowOnly&&!observed.bypassed){
            if(!gripState[side].palmKnown&&visual.rawPalmValid[side]){
                gripState[side].sourcePalm=visual.rawPalmLocal[side];gripState[side].palmKnown=true;
            }
            if(!gripState[side].targetPalmKnown&&visual.palmValid[side]){
                gripState[side].targetPalm=visual.palmLocal[side];gripState[side].targetPalmKnown=true;
            }
            if(physical!=side&&!gripState[side].oppositePalmKnown&&visual.palmValid[physical]){
                gripState[side].oppositePalm=visual.palmLocal[physical];gripState[side].oppositePalmKnown=true;
            }
            gripArchive.Remember(gripState[side]);
        }
        visible.gripStable=good&&!observed.bypassed&&NativeWeaponKL2Math::RetainsSocket(gripState[side],visible.gripKey,visual.unitsPerMetre);
        palmKnown=HeldWeaponPose::ContactPalm(gripState[side],visible.gripKey,visual.unitsPerMetre,
            visual.rawPalmLocal[side],visual.rawPalmValid[side],sourcePalm);
        const auto& contact=gripState[side];
        fixedTargetKnown=visible.gripStable&&(physical==side?contact.targetPalmKnown:contact.oppositePalmKnown);
        if(fixedTargetKnown)fixedTargetPalm=physical==side?contact.targetPalm:contact.oppositePalm;
        ReleaseSRWLockExclusive(&gripLock);
        // An equip animation can supply a valid WORLD in a different
        // pose. During the hand change only use a retained or authored grip.
        if(!good||(changingHands&&observed.bypassed&&!authoredPose))return false;
        if(!shadowOnly){
            ++gripRecoilEvaluated;if(observed.held)++gripRecoilHeld;if(observed.bypassed)++gripRecoilBypassed;
            if(observed.reset)++gripRecoilResets;
            gripRawMetres[side]=observed.rawMetres;gripRawDegrees[side]=observed.rawDegrees;
            gripRenderedMetres[side]=observed.renderedMetres;gripRenderedDegrees[side]=observed.renderedDegrees;
        }
    }
    const auto trackedGun=GunWrist(visual,side);
    CameraPose mappedGrip;
    if(!HeldWeaponPose::MapGrip(stableGrip,sourcePalm,palmKnown,fixedTargetKnown?fixedTargetPalm:visual.palmLocal[physical],fixedTargetKnown||visual.palmValid[physical],
        physical,side,mappedGrip))return false;
    if(!physical&&visual.leftWeapon==weapon)
        HeldWeaponPose::FitTriggerHand(mappedGrip,physical,visual.leftSelection,visual.unitsPerMetre,visual.leftCategory);
    else if(category==1)
        HeldWeaponPose::FitTriggerHand(mappedGrip,physical,0,visual.unitsPerMetre,category);
    const auto renderItem=NativeWeaponKL2Math::ToWorld(visual.finalWrist[physical],mappedGrip);
    if(shadowOnly){
        CameraPose part;Ownership::ShotSource current;
        if(!NativeTrackedShadowKL2Math::Part(renderItem,itemFrame,rawPart,part)||
           !RenderHeldBy(visual.player,weapon,side,renderWindow)||!captureSource(current)||
           current.root!=source.root||current.model!=source.model||current.marker!=source.marker||
           current.markerGeometry!=source.markerGeometry||visible.gripKey.scene!=recoilSceneEpoch.load())return false;
        // A caster's source pose may differ from the eye entry/cache. It must
        // never replace the eye's canonical grip, aim diagnostics or Fire ray.
        outputPart=part;return true;
    }
    const auto renderPart=NativeWeaponKL2Math::ToWorld(renderItem,partLocal);
    bool usedBarrel=false;
    if(!ValidatePose(renderPart,.05f)||
       !NativeWeaponKL2Math::Shot(trackedGun,trackedGun,renderItem,marker,
                                visual.unitsPerMetre,visible.attachment,visible.origin,visible.target,useBarrelAim,&usedBarrel)||
       !RenderHeldBy(visual.player,weapon,side,renderWindow))return false;
    if(usedBarrel)++barrelAimDraws;else if(useBarrelAim)++barrelAimFallbackDraws;
    Ownership::ShotSource current;
    if(!captureSource(current)||current.root!=source.root||
       current.model!=source.model||current.marker!=source.marker||current.markerGeometry!=source.markerGeometry||
       visible.gripKey.scene!=recoilSceneEpoch.load())return false;
    visible.source=source;visible.player=visual.player;visible.weapon=weapon;visible.side=static_cast<int>(side);
    visible.hands=visual;visible.tick=GetTickCount();visible.renderedGrip=mappedGrip;
    visible.sourcePalm=sourcePalm;visible.palmKnown=palmKnown;
    visible.canonicalGrip=stableGrip;
    std::uint32_t rigModel=0;
    if(side==1&&Read(visual.player+0x70,rigModel)&&rigModel&&rigModel==visual.model) {
        visible.supportRigModel=rigModel;
        visible.supportAnchorValid=visual.availableForMesh[0]&&visual.availableForMesh[1]&&
            Stable029Support::AuthoredSocket(visual.rawWrist[1],visual.rawWrist[0],
                itemFrame,stableGrip,visual.unitsPerMetre,visible.supportAnchor);
    }
    ObservePart(entry,partGeometry,visual.player,weapon,visible.gripKey.scene,partLocal,
                NativeWeaponKL2Math::ToLocal(visual.finalWrist[physical],renderPart),visual.unitsPerMetre);
    SampleVisible(visible,marker,visible.visual);
    AcquireSRWLockExclusive(&renderedGunLock);renderedGun[side]=visible;ReleaseSRWLockExclusive(&renderedGunLock);
    ObserveVisible(visible.visual);
    outputPart=renderPart;++renderedMuzzleCaptured;return true;
}
bool MeshFromEntry(std::uintptr_t entry,const CameraPose* source,CameraPose& output,HiddenAttachment& hiddenKind,bool* recognized=nullptr,std::uintptr_t actualState=0,bool nativeRigidResult=false,Ownership::MeshEntryWindow* entryWindow=nullptr,bool borrowGeom=false,bool posePage=false) {
    ProfileTiming::Scope profile(ProfileTiming::WeaponMesh);
    const bool fast=meshFastPath.load(std::memory_order_relaxed);
    const auto recognize=[&](){
        std::uint32_t vtable=0;if(!Read(entry,vtable))return false;
        if(!Ownership::MeshEntryType(image,vtable,nativeLayout->skeleton))return false;
        if(recognized)*recognized=true;RenderCountersKL2::Increment(RenderCountersKL2::Mesh);return true;
    };
    if(!fast&&!recognize())return false;
    std::uint64_t pair=0,generation=0;
    if(!NativeHandsKL2::DrawFrameActive(pair,&generation))return false;
    const auto held=CurrentHeld();
    std::uintptr_t otherRoot=0;
    const auto carried=NativeThrowableKL2::HeldRoot(held.player,generation,otherRoot);
    if(fast?negativeMeshes.Contains(entry,generation,held):(!carried&&baselineNegativeMeshes.Contains(entry,generation,held))){
        if(recognized)*recognized=true;RenderCountersKL2::Increment(RenderCountersKL2::NegativeMesh);return false;
    }
    std::uint32_t geometry=0;
    // One bounded entry window contains both pose-buffer instance counts
    // (+15C/+160) and geometry (+198). Native head hiding rejects any active
    // nonzero instance count; if BOTH are nonzero it cannot apply at either
    // GPU index. Avoid the expensive rig/attachment proof for these entries.
    std::uint32_t tail[16]{};
    const bool renderWindow=fast&&meshWindowFastPath.load(std::memory_order_relaxed);
    if(renderWindow){
        Ownership::MeshEntry proof;bool type=false;
        const auto readEntry=[&](std::uintptr_t at,void* bytes,std::size_t count){
            return entryWindow?entryWindow->Read(at,bytes,count,ReadBytes):ReadBytes(at,bytes,count);
        };
        bool complete=false;
        if(borrowGeom&&NativeWeaponWorldEntryKL2::Capture(image,entry,proof)){
            type=true;complete=proof.geometry!=0;
        }else if(posePage){
            type=NativeWeaponWorldEntryKL2::CapturePage(image,entry,proof,nativeLayout->skeleton);
            complete=type&&proof.geometry!=0;
        }else complete=Ownership::CaptureMeshEntry(image,entry,readEntry,proof,type,nativeLayout->skeleton);
        if(type){if(recognized)*recognized=true;RenderCountersKL2::Increment(RenderCountersKL2::Mesh);}
        if(!complete)return false;
        tail[0]=proof.instances[0];tail[1]=proof.instances[1];geometry=proof.geometry;
    }else{
        if(fast&&!recognize())return false;
        if(!ReadBytes(entry+0x15C,tail,sizeof(tail))||!(geometry=tail[15]))return false;
    }
    CameraPose raw;bool rawRead=false;
    NativeGeometryKL2::Prefix prefix(generation);
    if(!tail[0]||!tail[1]){
        if(fast){
            if(NativeHandsKL2::HideQualifiedHeadAttachment(entry,geometry,tail,source,output,actualState,nativeRigidResult,renderWindow?&prefix:nullptr)){hiddenKind=HiddenAttachment::Head;return true;}
        }else{
            if(!Read(reinterpret_cast<std::uintptr_t>(source),raw))return false;rawRead=true;
            if(NativeHandsKL2::HideHeadAttachment(entry,raw,output,actualState,nativeRigidResult)){hiddenKind=HiddenAttachment::Head;return true;}
        }
    }
    if(held.player&&nativeLayout==&Kl2NativeStartLayout::Standard&&VrInventoryKL2::Enabled()){
        thread_local VrWeaponDrawsKL2::Survey survey;
        if(survey.generation!=generation){
            survey.generation=generation;survey.tick=GetTickCount();
            survey.scene=RecoilSceneGeneration();
            const auto vr=VrInventoryKL2::Snapshot();
            survey.remaining=vr.player==held.player&&vr.freeHands&&RecoilSceneActive()?32u:0u;
            survey.positions=survey.remaining&&NativeHandsKL2::SnapshotDrawCentre(
                held.player,pair,generation,survey.camera,survey.units)?256u:0u;
        }
        if(survey.remaining)
            survey.Visit(image,held.player,geometry,prefix,ReadBytes,
                         [&]{return NativeCameraKL2::OwnEyeDraw(actualState);},
                         reinterpret_cast<std::uintptr_t>(source));
    }
    // Head, portable, stowed and hand models all walk the same hierarchy.
    // Reuse only complete negative paths, never a positive ownership result.
    if(carried&&renderWindow){
        thread_local NativeGeometryKL2::Prefix::DrawLinks links;
        prefix.Complete(geometry,ReadBytes,&links);
    }
    const bool possibleProp=(carried&&!prefix.Excludes(geometry,carried,generation))||
                            (otherRoot&&!prefix.Excludes(geometry,otherRoot,generation));
    if(possibleProp&&NativeThrowableKL2::Transform(held.player,generation,entry,geometry,source,output))return true;
    const auto negativeTag=renderWindow?NativeHandsKL2::NegativeGeometryTag(generation):generation;
    if(held.player&&nativeLayout==&Kl2NativeStartLayout::Standard) {
        if(stowedCache.generation!=generation||stowedCache.player!=held.player) {
            stowedCache={};stowedCache.generation=generation;stowedCache.player=held.player;
            stowedCache.valid=NativeStowedWeaponKL2Ownership::Capture(image,held.player,ReadBytes,stowedCache.snapshot);
            stowedCache.carryValid=NativeStowedWeaponKL2Ownership::CaptureCarryBody(image,held.player,ReadBytes,stowedCache.carry,VrInventoryKL2::Enabled());
            ++stowedCaptures;
        }
        // An instanced entry can represent more than this owned attachment.
        // Never collapse it. Exact positives recheck handle generation,
        // current player, raw hand slots and the live body attachment record.
        std::uint32_t poseIndex=2;
        if((stowedCache.valid||stowedCache.carryValid)&&(!tail[0]||!tail[1])) {
            if(fast)poseIndex=*reinterpret_cast<const volatile std::uint32_t*>(image+nativeLayout->camera.gpuIndex);
            else Read(image+nativeLayout->camera.gpuIndex,poseIndex);
        }
        NativeStowedWeaponKL2Ownership::Match stowed;
        bool possibleBody=false;
        if(stowedCache.carryValid)for(unsigned i=0;i<stowedCache.carry.count;++i)
            if(!prefix.Excludes(geometry,stowedCache.carry.guns[i].root,generation)){possibleBody=true;break;}
        if(poseIndex<=1&&!tail[poseIndex]&&
           ((stowedCache.valid&&!prefix.Excludes(geometry,stowedCache.snapshot.root,generation)&&NativeStowedWeaponKL2Ownership::Resolve(stowedCache.snapshot,geometry,ReadBytes,stowed,&stowedNegativeAncestors,negativeTag))||
            (possibleBody&&NativeStowedWeaponKL2Ownership::ResolveCarryBody(stowedCache.carry,geometry,ReadBytes,stowed)))&&
           // A door can leave an old body record for the exact gun now
           // attached to a hand. Let the full mesh and wrist checks below
           // decide that item. Separate copies must remain hidden.
           !(VrInventoryKL2::Enabled()&&
             (held.weapon[0]==stowed.weapon||held.weapon[1]==stowed.weapon)&&
             VrInventoryKL2::Visible(held.player,stowed.weapon))) {
            ++stowedOwned;
            // Hiding a stored attachment needs its fresh ownership and the
            // qualified eye/caster camera, never a body palette or solved wrist. The
            // old IK dependency restored the native back attachment whenever
            // the body was culled/unavailable, independent of stored ownership.
            CameraPose centre;float units=0;
            const bool caster=NativeCameraKL2::OwnShadowCasterDraw(actualState);
            if((!NativeCameraKL2::OwnEyeDraw(actualState)&&!caster)||
               !NativeHandsKL2::SnapshotDrawCentre(held.player,pair,generation,centre,units)||
               !Read(reinterpret_cast<std::uintptr_t>(source),raw)){++stowedViewRejected;return false;}
            const float values[]={raw.basis.forward.x,raw.basis.forward.y,raw.basis.forward.z,
                raw.basis.up.x,raw.basis.up.y,raw.basis.up.z,raw.basis.right.x,raw.basis.right.y,raw.basis.right.z,
                raw.position.x,raw.position.y,raw.position.z};
            for(float value:values)if(!std::isfinite(value))return false;
            std::uint64_t currentPair=0,currentGeneration=0;
            if(!NativeHandsKL2::DrawFrameActive(currentPair,&currentGeneration)||currentPair!=pair||currentGeneration!=generation||
               !NativeHeadMath::CollapseWorld(centre,units,output))return false;
            hiddenKind=HiddenAttachment::Stowed;++stowedHidden;
            if(caster)++stowedShadowHidden;
            lastStowedWeapon=stowed.weapon;lastStowedRole=stowed.role;
            return true;
        }
    }
    if(!held.player||(!held.weapon[0]&&!held.weapon[1]))return false;
    std::uintptr_t weapon=0;unsigned side=0;
    if(!Ownership::MeshOwner(image,held,geometry,ReadBytes,weapon,side,fast?&negativeWeaponAncestors:nullptr,generation,renderWindow,*nativeLayout,prefix.count?&prefix:nullptr,negativeTag)){
        // Head hiding was checked above, for this same immutable frame's
        // topology. A negative result expires at the next camera generation.
        if(fast){if(!possibleProp)negativeMeshes.Reject(entry,generation,held);}
        else baselineNegativeMeshes.Reject(entry,generation,held);
        return false;
    }
    // Unowned scene geometry never consumes the WORLD pose. Read it only
    // after the full, unchanged firearm ownership proof succeeds.
    if(!rawRead&&!Read(reinterpret_cast<std::uintptr_t>(source),raw))return false;
    ++meshOwned;
    NativeHandsKL2::VisualFrame visual;std::uintptr_t player=0;
    const bool shadow=NativeCameraKL2::OwnShadowCasterDraw(actualState);
    // A projected StaticShadowMesh can carry the weapon's owned geometry
    // and the eye camera, but its WORLD belongs to the native projector.
    // Moving that receiver to the VR wrist stretches it past its projection
    // bounds. Only the actual eye or a typed caster may move a firearm.
    if(!shadow&&!NativeCameraKL2::OwnEyeDraw(actualState)){
        std::uint32_t instance=0,type=0;
        if(actualState&&Read(actualState+0x14,instance)&&instance&&Read(instance,type)&&type==image+0x79894C)++projectedShadowWorldPreserved;
        ++shadowWeaponRejected;return false;
    }
    const bool haveVisual=shadow?NativeHandsKL2::SnapshotShadowVisual(actualState,visual):NativeHandsKL2::SnapshotDrawVisual(visual);
    const bool inventory=VrInventoryKL2::Enabled();
    const auto currentHands=inventory?VrInventoryKL2::Snapshot():VrInventoryKL2::View{};
    const bool transition=inventory&&currentHands.player==held.player&&currentHands.ownershipTick&&
        GetTickCount()-currentHands.ownershipTick<120;
    const bool visible=!inventory||currentHands.Visible(held.player,weapon);
    // A streamed room can withhold the wrist solve for more than 120 ms.
    // Never show the raw actor attachment for a missing VR wrist.
    if(inventory&&(!haveVisual||visual.pairId!=pair||visual.player!=held.player||!visual.availableForMesh[side])){
        CameraPose centre;float units=0;
        if(RenderHeldBy(held.player,weapon,side,renderWindow)&&
           NativeHandsKL2::SnapshotDrawCentre(held.player,pair,generation,centre,units)&&
           NativeHeadMath::CollapseWorld(centre,units,output)){
            hiddenKind=HiddenAttachment::Stowed;++stowedHidden;return true;
        }
    }
    if(!haveVisual||visual.pairId!=pair||visual.player!=held.player||
       !Ownership::CurrentPlayer(image,ReadBytes,player,nativeLayout->player)||player!=visual.player||
       !visual.availableForMesh[side]||!RenderHeldBy(player,weapon,side,renderWindow)) {
        if(shadow)++shadowWeaponRejected;
        ++freshRejected;return false;
    }
    const auto solvedHand=DisplayHand(visual,side);
    if(inventory&&visible&&(!currentHands.MatchesWrist(player,weapon,solvedHand)||
        visual.inventoryWeapon[solvedHand]!=weapon||
        visual.inventoryReference[solvedHand]!=currentHands.slots.hand[solvedHand].reference||
        visual.inventoryTick!=currentHands.ownershipTick)){
        // The visual can have the right player, pair and native attachment
        // yet still refer to the old controller. Never cache that muzzle.
        if(!NativeHeadMath::CollapseWorld(visual.centre,visual.unitsPerMetre,output))return false;
        hiddenKind=HiddenAttachment::Stowed;++stowedHidden;return true;
    }
    const auto physical=DisplayHand(visual,side);
    const auto category=inventory&&physical<2&&currentHands.ammo[physical].item.address==weapon&&
        currentHands.ammo[physical].item==currentHands.slots.hand[physical]?currentHands.ammo[physical].category:UINT32_MAX;
    const bool captured=CaptureRenderedGun(entry,geometry,weapon,side,visual,raw,output,shadow,renderWindow,category,transition);
    // Capture the socket even while KL2 still has a holstered gun equipped.
    // Suppress all its parts, including manual reload and shadow geometry.
    if((!VrInventoryKL2::Visible(player,weapon)||(transition&&!captured))&&NativeHeadMath::CollapseWorld(visual.centre,visual.unitsPerMetre,output)){
        hiddenKind=HiddenAttachment::Stowed;++stowedHidden;return true;
    }
    if(shadow){
        std::uint64_t currentPair=0,currentGeneration=0;
        if(!captured||!NativeCameraKL2::OwnShadowCasterDraw(actualState)||
           !NativeHandsKL2::DrawFrameActive(currentPair,&currentGeneration)||currentPair!=pair||
           currentGeneration!=generation||visual.sourceGeneration!=generation){++shadowWeaponRejected;return false;}
        ++shadowWeaponTracked;return true;
    }
    if(!captured) {
        ++renderedMuzzleRejected;
        // A failed item/marker proof may retain the ordinary visual remap,
        // but must not leave a different, previously stabilized Fire snapshot.
        AcquireSRWLockExclusive(&renderedGunLock);
        if(renderedGun[side].weapon==weapon&&renderedGun[side].player==player)renderedGun[side]={};
        ReleaseSRWLockExclusive(&renderedGunLock);
        if(!NativeWeaponKL2Math::Remap(visual.rawWrist[side],visual.finalWrist[DisplayHand(visual,side)],raw,output))return false;
    }
    // The current authored socket/muzzle/ray has already been retained above.
    // Collapse only this draw-local WORLD for the exact owned optic eye;
    // caster/foreign views and the immutable Fire snapshot remain ordinary.
    if(captured&&NativeCameraKL2::OwnOpticDraw(actualState)&&
       NativeHeadMath::CollapseWorld(visual.centre,visual.unitsPerMetre,output)){
        hiddenKind=HiddenAttachment::Optic;++opticGunHidden;
    }
    if(inventory&&visible&&currentHands.held==3&&physical<2&&hiddenKind!=HiddenAttachment::Optic){
        thread_local std::uint64_t marked[2]{};
        if(marked[physical]!=generation){
            marked[physical]=generation;
            VrWeaponDrawsKL2::MarkHand(physical,{currentHands.slots.hand[physical],player,geometry,
                                              RecoilSceneGeneration(),GetTickCount()});
        }
    }
    lastWeapon=weapon;lastHand=static_cast<int>(side);return true;
}
bool Mesh(const CameraPose* source,CameraPose& output,HiddenAttachment& hiddenKind,std::uintptr_t actualState,std::uintptr_t nativeGeom) {
    // A fixed DWORD inside the SHA256-qualified main EXE's mapped data, not
    // an arbitrary heap pointer. Its lifetime is the game's lifetime; avoid
    // a self-ReadProcessMemory syscall for every native WORLD binder call.
    const bool fast=meshFastPath.load(std::memory_order_relaxed);
    std::uint32_t index=2;
    if(fast)index=*reinterpret_cast<const volatile std::uint32_t*>(image+nativeLayout->camera.gpuIndex);
    else if(!Read(image+nativeLayout->camera.gpuIndex,index))return false;
    const auto address=reinterpret_cast<std::uintptr_t>(source);
    if(index>1||address<0x10000+0x20+index*0x30)return false;
    // KL2 inline GPU root begins at entry+20, unlike KL1's entry+10.
    // Stack temporaries used by skin/rigid binders fail the exact vtable gate.
    bool recognized=false;
    const auto inlineEntry=address-0x20-index*0x30;
    const bool borrowGeom=fast&&nativeGeom==inlineEntry&&NativeWeaponWorldEntryKL2::Inline(source,nativeGeom,index);
    Ownership::MeshEntryWindow localWindow(inlineEntry);
    auto* entryWindow=fast&&meshWindowFastPath.load(std::memory_order_relaxed)?&localWindow:nullptr;
    // Construction is read-free. Negative cache hits above CaptureMeshEntry
    // retain their zero-entry-read path; only a miss requests this window.
    const bool borrowPage=entryWindow&&inlineGeomWorldQualified;
    const bool inlinePage=borrowPage&&NativeWeaponWorldEntryKL2::PosePage(inlineEntry,address,index,false);
    if(MeshFromEntry(inlineEntry,source,output,hiddenKind,&recognized,actualState,false,entryWindow,borrowGeom,inlinePage))return true;
    // A real inline entry already answered the question. Only a non-entry
    // pointer can be a BonesRigid derived WORLD at +E0; avoid probing that
    // unrelated address again for every rejected wall/prop/NPC mesh.
    if(fast&&recognized)return false;
    // BonesRigid slot7/8 cache their completely derived bone/part WORLD at
    // entry+E0+index*30, then call the camera-owned cached WV sink. That sink
    // forwards the ORIGINAL WORLD pointer here; remap it once, not the root.
    std::uint32_t vtable=0;
    if(address<0x10000+0xE0+index*0x30)return false;
    const auto entry=address-0xE0-index*0x30;
    const bool rigidPage=borrowPage&&NativeWeaponWorldEntryKL2::PosePage(entry,address,index,true);
    bool readVtable=true;
    if(rigidPage)vtable=*reinterpret_cast<const volatile std::uint32_t*>(entry);
    else readVtable=entryWindow?entryWindow->Read(entry,&vtable,sizeof(vtable),ReadBytes):Read(entry,vtable);
    if(!readVtable||vtable!=image+nativeLayout->skeleton.rigidGeometryType)return false;
    if(!MeshFromEntry(entry,source,output,hiddenKind,nullptr,actualState,false,entryWindow,false,rigidPage)){
        if(!NativeReloadKL2::HasDetachedMagazines())return false;
        const auto hide=[](std::uintptr_t partEntry,std::uintptr_t extra,const CameraPose&,CameraPose& to){
            return NativeReloadKL2::HideDetachedMagazine(partEntry,extra,to,ReadBytes);
        };
        return ReloadCachedPartKL2::Apply(image,entry,actualState,address,index,output,output,ReadBytes,hide,nativeLayout->skeleton.rigidGeometryType);
    }
    if(hiddenKind==HiddenAttachment::None){CameraPose manual;
        const auto remap=[&](std::uintptr_t partEntry,std::uintptr_t extra,const CameraPose& from,CameraPose& to){
            return NativeReloadKL2::RemapRigidPart(partEntry,extra,from,to,!NativeCameraKL2::OwnShadowCasterDraw(actualState),actualState)||
                   NativeReloadKL2::HideDetachedMagazine(partEntry,extra,to,ReadBytes);};
        if(ReloadCachedPartKL2::Apply(image,entry,actualState,address,index,output,manual,ReadBytes,remap,nativeLayout->skeleton.rigidGeometryType))output=manual;
    }
    return true;
}
// Classify only at the live inline Geom call site, before preparing a
// mesh or walking any model. These are the same complete negative proofs
// the attachment resolvers use separately. Never infer from an entry pointer
// alone. Props, pending captures and all potential positives take Mesh().
bool PreparedSceneEntry(std::uintptr_t entry,const Ownership::MeshEntry& live,unsigned slot,bool verify){
    if(!meshFastPath.load(std::memory_order_relaxed)||!meshWindowFastPath.load(std::memory_order_relaxed)||
       !live.geometry)return false;
    const auto generation=stowedCache.generation;
    const auto held=CurrentHeld();
    if(!generation||!held.player||held.player!=stowedCache.player||stowedCache.carryValid)return false;
    const auto tag=NativeHandsKL2::PreparedGeometryTag(generation,held.player,slot);
    if(!tag)return false;
    std::uintptr_t other=0;
    if(NativeThrowableKL2::HeldRoot(held.player,generation,other)||other)return false;
    // This is the exact entry/generation proof that would be checked at
    // MeshFromEntry. It expires per eye. No HEAD verdict is imported here.
    if(negativeMeshes.Contains(entry,generation,held)){
        ++pendingWorld.entry;
        return true;
    }
    // Across eyes allow only full negative ancestor proofs with the same
    // current snapshots. A changed entry is matched by its live geometry.
    if(live.instances[slot]||!negativeWeaponAncestors.Contains(live.geometry,tag,held)||
       !NativeHandsKL2::ForeignHeadGeometry(generation,held.player,live.geometry,tag))return false;
    if(stowedCache.valid&&!stowedNegativeAncestors.Contains(live.geometry,stowedCache.snapshot,tag))return false;
    if(!verify){
        NativeHandsKL2::RecordForeignHead(entry,generation);
        negativeMeshes.Reject(entry,generation,held);
    }
    ++pendingWorld.geometry;
    return true;
}
// Only use an unmodified WORLD at the pinned inline Geom call site.
// Remapped WORLDs, temporary poses and rigid parts take the original path.
void BindPreparedWorld(void* state,const CameraPose* source,std::uint64_t ticket,unsigned side,unsigned slot,bool verify){
    std::uint16_t control;
    __asm__ volatile("fnstcw %0":"=m"(control));
    const Prep::Key key{ticket,side,slot,control};
    auto* data=static_cast<unsigned char*>(state);
    auto* view=reinterpret_cast<const CameraPose*>(data+Prep::View);
    auto* result=reinterpret_cast<CameraPose*>(data+Prep::WorldView);
    auto* world=reinterpret_cast<CameraPose*>(data+Prep::World);
    if(const auto* cached=worldProducts.Find(key,source->basis,view->basis)){
        std::memcpy(world,source,sizeof(*source));
        std::memcpy(&result->basis,&cached->result,sizeof(Basis));
        using Rotate=void(__fastcall*)(Vec3*,const Vec3*,const Basis*);
        using Add=void(__fastcall*)(Vec3*,const Vec3*);
        reinterpret_cast<Rotate>(image+Prep::Rotate)(&result->position,&world->position,&view->basis);
        reinterpret_cast<Add>(image+Prep::Add)(&result->position,&view->position);
        ++pendingWorld.hits;
        if(side!=cached->side)++pendingWorld.otherEye;
        if(verify){
            const CameraPose candidate=*result;
            originalWorld(state,source);
            if(std::memcmp(&candidate,result,sizeof candidate)||std::memcmp(world,source,sizeof *world))BadPreparation();
            else ++pendingWorld.checkedBasis;
        }
    }else{
        originalWorld(state,source);
        worldProducts.Store(key,world->basis,view->basis,result->basis);
        ++pendingWorld.misses;
    }
}
extern "C" __attribute__((used)) void __cdecl KL2WeaponWorldBind(void* state,const CameraPose* source,
                                                               std::uintptr_t caller,std::uintptr_t nativeGeom) {
    RenderCountersKL2::Increment(RenderCountersKL2::World);
    if(rigidNativeDepth&&caller==image+nativeLayout->weaponIntegration.rigidBinder+Integration::RigidInnerWorldCall+5){
        ++rigidInnerWorldBypassed;originalWorld(state,source);return;
    }
    if(insideWorld){originalWorld(state,source);return;}
    SmgBoltKL2::next.vertices=0;
    insideWorld=true;
    // This one qualified native caller constructs its own local identity
    // pose. It is never an inline held/head/stowed entry. Retain the original
    // call inside the recursion guard, without probing unrelated mesh memory.
    if(meshFastPath.load(std::memory_order_relaxed)&&
       NativeWorldIdentityKL2::Bypass(identityWorldQualified.load(std::memory_order_relaxed),caller-image)) {
        ++identityWorldBypassed;originalWorld(state,source);insideWorld=false;return;
    }
    CameraPose remapped;HiddenAttachment hiddenKind=HiddenAttachment::None;
    const bool inlineCaller=inlineGeomWorldQualified&&caller==image+NativeWeaponWorldEntryKL2::Return;
    const auto mode=preparationMode.load(std::memory_order_relaxed);
    const bool verify=(mode&4)!=0;
    unsigned side=2,slot=2;
    std::uint64_t ticket=0;
    Ownership::MeshEntry live;
    if(inlineCaller&&(mode&3)&&preparationQualified.load(std::memory_order_relaxed)){
        ticket=NativeCameraKL2::WorldTicket(reinterpret_cast<std::uintptr_t>(state),side);
        if(ticket){
            slot=*reinterpret_cast<const volatile std::uint32_t*>(image+nativeLayout->camera.gpuIndex);
            if(!NativeWeaponWorldEntryKL2::Inline(source,nativeGeom,slot)||
               !NativeWeaponWorldEntryKL2::Capture(image,nativeGeom,live))ticket=0;
        }
    }
    const bool unrelated=ticket&&(mode&2)&&PreparedSceneEntry(nativeGeom,live,slot,verify);
    const bool remap=(!unrelated||verify)&&Mesh(source,remapped,hiddenKind,reinterpret_cast<std::uintptr_t>(state),inlineCaller?nativeGeom:0);
    if(unrelated&&verify){
        if(remap)BadPreparation();else ++pendingWorld.checkedMesh;
    }
    if(remap) {
        originalWorld(state,&remapped);if(hiddenKind==HiddenAttachment::Head)++headAttachmentWorlds;
        else if(hiddenKind==HiddenAttachment::None)++meshTracked;
    }
    else if(ticket&&(mode&1))BindPreparedWorld(state,source,ticket,side,slot,verify);
    else originalWorld(state,source);
    insideWorld=false;
}
__attribute__((naked)) void __fastcall WorldBindHook(void*,void*,const CameraPose*) {
    // The pinned Geom method retains its this pointer in EDI. Collect it
    // before the compiler can use the register, preserving the one native
    // stack argument, original return address and thiscall cleanup.
    __asm__ volatile(
        "pushl %ebp\n\t"
        "movl %esp, %ebp\n\t"
        "andl $-16, %esp\n\t"
        "pushl %edi\n\t"
        "pushl 4(%ebp)\n\t"
        "pushl 8(%ebp)\n\t"
        "pushl %ecx\n\t"
        "calll _KL2WeaponWorldBind\n\t"
        "movl %ebp, %esp\n\t"
        "popl %ebp\n\t"
        "retl $4\n\t");
}
void __fastcall RigidBindHook(void* entry,void*,void* state,std::uintptr_t extra) {
    ++rigidCalls;
    {NativeWeaponKL2Scope::RigidNativeCall native(rigidNativeDepth);originalRigid(entry,state,extra);}
    if(insideRigid||!state)return;
    insideRigid=true;CameraPose remapped;HiddenAttachment hiddenKind=HiddenAttachment::None;
    // Native RVA1195D0 derives a rigid part's bone/mesh pose, calls SetWorld,
    // then returns. Reuse that actual result at state+9C so slides/magazines
    // keep their authored per-part offsets rather than using the gun root.
    const auto raw=reinterpret_cast<const CameraPose*>(reinterpret_cast<std::uintptr_t>(state)+kWorldInState);
    if(MeshFromEntry(reinterpret_cast<std::uintptr_t>(entry),raw,remapped,hiddenKind,nullptr,reinterpret_cast<std::uintptr_t>(state),true)) {
        CameraPose manual;
        const auto part=reinterpret_cast<std::uintptr_t>(entry),draw=reinterpret_cast<std::uintptr_t>(state);
        if(hiddenKind==HiddenAttachment::None&&
           (NativeReloadKL2::RemapRigidPart(part,extra,remapped,manual,!NativeCameraKL2::OwnShadowCasterDraw(draw),draw)||
            NativeReloadKL2::HideDetachedMagazine(part,extra,manual,ReadBytes)))remapped=manual;
        originalWorld(state,&remapped);
        if(hiddenKind==HiddenAttachment::Head)++headAttachmentWorlds;
        else if(hiddenKind==HiddenAttachment::None){++meshTracked;++rigidTracked;}
    }else if(NativeReloadKL2::HideDetachedMagazine(reinterpret_cast<std::uintptr_t>(entry),extra,remapped,ReadBytes)){
        originalWorld(state,&remapped);
    }
    insideRigid=false;
}
void* __fastcall ShotParametersHook(void* self,void*,std::uint32_t a1,std::uint32_t a2,std::uint32_t a3,std::uint32_t a4,
    std::uint32_t a5,std::uint32_t a6,std::uint32_t a7,std::uint32_t a8,std::uint32_t a9,std::uint32_t a10,std::uint32_t a11,
    std::uint32_t a12,std::uint32_t a13,std::uint32_t a14,std::uint32_t a15,std::uint32_t a16,std::uint32_t a17,std::uint32_t a18,std::uint32_t a19) {
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    const bool local=caller==image+nativeLayout->weapon.friendlyFire+Integration::FriendlyParametersCall+5&&
        shot.active&&shot.ffFire&&shot.side>=0&&shot.side<2;
    if(local&&reducedSpreadActive&&recoilSceneActive.load()&&shot.gripKey.scene==recoilSceneEpoch.load()&&
       GetTickCount()-shot.hands.tick<=250){
        const unsigned hand=DisplayHand(shot.hands,shot.side);
        std::uint32_t category=0;
        if(hand<2&&shot.hands.controllerValid[hand]&&(!VrInventoryKL2::Enabled()||shot.hands.grip[hand]>.4f)&&
           NativeWeaponSpreadKL2::OwnedCategory(image,shot.player,shot.weapon,shot.side,shot.source,a8,a11,ReadBytes,category)){
            const unsigned other=1-hand;
            const bool supported=shot.hands.controllerValid[other]&&shot.hands.grip[other]>.4f&&
                NativeHandsKL2::SupportGripHeld(shot.player,shot.weapon,other);
            unsigned selection=0;
            if(category==4&&VrInventoryKL2::Enabled()){
                const auto inventory=VrInventoryKL2::Snapshot();
                const auto* gun=inventory.AmmoFor(hand,shot.player,GetTickCount());
                if(gun&&gun->item.address==shot.weapon)selection=gun->selection;
            }
            if(NativeWeaponSpreadKL2::Reduce(a9,category,supported,shot.hands.stockStrength,selection)){
                ++reducedSpreadApplied;
                if(NativeWeaponSpreadKL2::Compact(category,selection))++reducedSpreadSmg;
                if(supported)++reducedSpreadSupported;
            }
        }
    }
    void* result=originalShotParameters(self,a1,a2,a3,a4,a5,a6,a7,a8,a9,a10,a11,a12,a13,a14,a15,a16,a17,a18,a19);
    if(local&&result==self&&
       Ownership::HeldBy(image,shot.player,shot.weapon,static_cast<unsigned>(shot.side),ReadBytes,*nativeLayout)) {
        NativeProjectileKL2Trace::ObserveParameters(reinterpret_cast<std::uintptr_t>(self));
        const Vec3 origin=shot.origin;Vec3 target{};const auto at=reinterpret_cast<std::uintptr_t>(self);
        // +14 is the copied native target. +2C..34 are scalar ballistics
        // parameters (e.g. 1000,2,1000), NOT an observed projectile origin.
        if(Read(at+0x14,target)&&Finite(origin)&&Finite(target)) {
            const auto actual=Subtract(target,origin),expected=Subtract(shot.target,shot.origin),offset=Subtract(target,shot.target);
            const float aa=Dot(actual,actual),bb=Dot(expected,expected);
            if(aa>1e-8f&&bb>1e-8f) {
                nativeParamsTargetError=std::sqrt(Dot(offset,offset))/shot.hands.unitsPerMetre;
                nativeParamsRayError=std::acos(std::clamp(Dot(actual,expected)/std::sqrt(aa*bb),-1.f,1.f))*57.2957795f;
                const float* p=&origin.x;const float* t=&target.x;
                for(unsigned i=0;i<3;++i){nativeParamsReferenceOrigin[i]=p[i];nativeParamsTarget[i]=t[i];}++nativeParamsTracked;
            }
        }
    }return result;
}
}

bool Install(bool enabled,LogCallback log,bool barrelAim,unsigned diagnosticHooks,bool reducedSpread) {
    static_assert(sizeof(void*)==4,"KL2 weapon hooks require x86");
    if(installed.load())return true;
    if(!enabled)return false;
    wchar_t path[MAX_PATH]{};
    const DWORD length=GetModuleFileNameW(nullptr,path,MAX_PATH);
    ExecutableIdentity identity;
    if(!length||length>=MAX_PATH||!InspectExecutable(path,identity))return false;
    const auto* layout=Kl2NativeStartLayout::Find(identity);
    if(!layout){
        if(log)log("KL2 native weapon: executable profile is unsupported; native item/mesh behavior retained.");
        return false;
    }
    image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const auto readRva=[](std::uint32_t rva,void* out,std::size_t bytes){return ReadBytes(image+rva,out,bytes);};
    if(!Integration::Sites(readRva,static_cast<std::uint32_t>(image),*layout)){
        if(log)log("KL2 native weapon: target/world/rigid/Fire/attachment signatures differ; hooks disabled.");
        return false;
    }
    nativeLayout=layout;
    useBarrelAim=barrelAim;
    const bool standard=layout==&Kl2NativeStartLayout::Standard;
    constexpr unsigned fireAndParameters=(1u<<4)|(1u<<9);
    reducedSpreadActive=reducedSpread&&standard&&(diagnosticHooks&fireAndParameters)==fireAndParameters&&
        NativeWeaponSpreadKL2::Qualified(readRva,static_cast<std::uint32_t>(image));
    identityWorldQualified.store(standard&&NativeWorldIdentityKL2::Qualified(ReadBytes,image),std::memory_order_relaxed);
    SYSTEM_INFO system{};GetSystemInfo(&system);
    inlineGeomWorldQualified=standard&&NativeWeaponWorldEntryKL2::Qualified(image,system.dwPageSize,ReadBytes);
    preparationQualified=inlineGeomWorldQualified&&Prep::Qualified(image,layout->camera.bindWorld,ReadBytes);
    const auto& w=layout->weapon;
    const auto& i=layout->weaponIntegration;
    setPendingMuzzle=reinterpret_cast<SetTarget>(image+i.pendingMuzzle);
    void* targets[]={reinterpret_cast<void*>(image+w.targetSetter),reinterpret_cast<void*>(image+layout->camera.bindWorld),
        reinterpret_cast<void*>(image+i.rigidBinder),reinterpret_cast<void*>(image+w.baseFire),reinterpret_cast<void*>(image+w.friendlyFire),
        reinterpret_cast<void*>(image+w.attachment),reinterpret_cast<void*>(image+i.originBlend),reinterpret_cast<void*>(image+i.originShift),
        reinterpret_cast<void*>(image+i.playerAim),reinterpret_cast<void*>(image+i.shotParameters)};
    void* hooks[]={reinterpret_cast<void*>(&SetTargetHook),reinterpret_cast<void*>(&WorldBindHook),
        reinterpret_cast<void*>(&RigidBindHook),reinterpret_cast<void*>(&FireBaseHook),
        reinterpret_cast<void*>(&FireFFHook),reinterpret_cast<void*>(&AttachmentHook),reinterpret_cast<void*>(&OriginBlendHook),
        reinterpret_cast<void*>(&OriginShiftHook),reinterpret_cast<void*>(&PlayerAimTargetHook),reinterpret_cast<void*>(&ShotParametersHook)};
    void** originals[]={reinterpret_cast<void**>(&originalTarget),reinterpret_cast<void**>(&originalWorld),
        reinterpret_cast<void**>(&originalRigid),reinterpret_cast<void**>(&originalFireBase),
        reinterpret_cast<void**>(&originalFireFF),reinterpret_cast<void**>(&originalAttachment),reinterpret_cast<void**>(&originalOriginBlend),
        reinterpret_cast<void**>(&originalOriginShift),reinterpret_cast<void**>(&originalPlayerAimTarget),reinterpret_cast<void**>(&originalShotParameters)};
    bool created[10]{};
    constexpr unsigned hookCount=sizeof(targets)/sizeof(targets[0]);
    bool okay=true;
    for(unsigned n=0;n<hookCount;++n){
        *originals[n]=targets[n];
        if(!(diagnosticHooks&(1u<<n)))continue;
        if(MH_CreateHook(targets[n],hooks[n],originals[n])!=MH_OK){okay=false;break;}
        created[n]=true;
    }
    if(okay)for(unsigned n=0;n<hookCount;++n)if(created[n]&&MH_QueueEnableHook(targets[n])!=MH_OK){okay=false;break;}
    if(okay)okay=MH_ApplyQueued()==MH_OK;
    if(!okay) {
        for(unsigned n=0;n<hookCount;++n)if(created[n]){MH_DisableHook(targets[n]);MH_RemoveHook(targets[n]);}
        if(log)log("KL2 native weapon hook installation failed; native behavior retained.");return false;
    }
    if(standard){
        originalMuzzleAdd=reinterpret_cast<AddPoint>(image+NativeWeaponFxKL2::Add);
        muzzleFlashInstalled=NativeWeaponFxKL2::Install(image,reinterpret_cast<void*>(&MuzzleFlashPointHook),ReadBytes);
    }
    if(log)log(muzzleFlashInstalled?"KL2 native muzzle flash: exact FF emitter uses the rendered barrel origin; shell ejection unchanged.":"KL2 muzzle flash caller differs; native emitter position retained.");
    installed=true;
    if(standard&&(diagnosticHooks&1024u)&&!NativeProjectileKL2Trace::Install(log)&&log)log("KL2 projectile observation hooks unavailable; native weapon behavior retained.");
    if(log)log(reducedSpreadActive?
        "KL2 native weapon: tracked Fire uses reduced bullet spread. SMGs and confirmed foregrips get tighter groups.":
        "KL2 native weapon: tracked Fire retains native spread.");
    if(log&&reducedSpread&&!reducedSpreadActive)log("KL2 reduced spread unavailable for this executable or hook selection.");
    return true;
}
bool CanonicalGripReady(std::uintptr_t,std::uintptr_t,unsigned,std::uint32_t,std::uint32_t){
    return false; // Native dual migration is suspended in the stable recovery.
}
bool CaptureHeldPose(const NativeHandsKL2::VisualFrame& visual,std::uintptr_t weapon,std::uint32_t scene,
                     HeldWeaponPose::Definition& output,unsigned nativeSide){
    const auto player=visual.player,rigModel=visual.model;
    const auto reference=visual.recenterAck;
    const float units=visual.unitsPerMetre;
    if(nativeSide>1||!installed||!player||!rigModel||!weapon||reference==UINT32_MAX||
       !RecoilSceneActive()||scene!=RecoilSceneGeneration())return false;
    std::uintptr_t local=0;std::uint32_t model=0,rest=0,category=UINT32_MAX;Ownership::ShotSource current;CameraPose marker;
    if(!Ownership::CurrentPlayer(image,ReadBytes,local,nativeLayout->player)||local!=player||!Read(player+0x70,model)||model!=rigModel||
       !Read(model+4,rest)||!rest||
       !Ownership::HeldBy(image,player,weapon,nativeSide,ReadBytes,*nativeLayout)||!Ownership::CaptureShotSourceWindow(image,weapon,ReadBytes,current,nativeLayout->weapon)||
       !Read(current.model+0xAC,category)||!Read(current.markerGeometry,marker))return false;
    const NativeWeaponKL2Math::GripKey key{player,weapon,current.root,current.model,current.marker,current.markerGeometry,
        reference,scene,nativeSide,rigModel,rest};
    NativeWeaponKL2Math::SocketState retained;
    AcquireSRWLockShared(&gripLock);
    retained=gripState[nativeSide];
    if(!NativeWeaponKL2Math::RetainsSocket(retained,key,units))
        gripArchive.Restore(key,units,GetTickCount(),retained);
    ReleaseSRWLockShared(&gripLock);
    HeldWeaponPose::Definition next;
    if(!HeldWeaponPose::Define(retained,key,rigModel,category,marker,units,useBarrelAim,next))return false;
    // An immediate trigger press postpones socket settling. Until then,
    // align from this frame's authenticated attachment, never a GPU WORLD
    // or the previous gun. Keep this preview out of the retained archive.
    if(!next.canonical&&useBarrelAim&&VrInventoryKL2::Enabled()&&rest==visual.rest){
        CameraPose item,grip;
        AcquireSRWLockShared(&gripLock);
        const bool authored=CurrentAttachment(visual,key,marker,GetTickCount(),item,grip);
        ReleaseSRWLockShared(&gripLock);
        if(authored&&NativeWeaponKL2Math::CanAcquireAuthoredSocket(visual.rawWrist[nativeSide],item,marker,units)){
            next.grip=grip;next.preview=true;
            next.palmKnown=visual.rawPalmValid[nativeSide];next.sourcePalm=visual.rawPalmLocal[nativeSide];
        }
    }
    // The draw snapshot supplies only an optional fresh authored foregrip.
    // Never use its timestamp/visibility to authorize the primary contact:
    // low FPS, culling and draw order used to switch wrist correction off.
    RenderedGun gun;AcquireSRWLockShared(&renderedGunLock);gun=renderedGun[nativeSide];ReleaseSRWLockShared(&renderedGunLock);
    const bool sameDraw=gun.player==player&&gun.weapon==weapon&&gun.side==int(nativeSide)&&gun.supportRigModel==rigModel&&
        gun.hands.unitsPerMetre==units&&gun.gripKey.recenterAck==reference&&gun.gripKey.scene==scene&&
        gun.source.root==current.root&&gun.source.model==current.model&&gun.source.marker==current.marker&&
        gun.source.markerGeometry==current.markerGeometry;
    if(sameDraw){
        next.drawAgeMs=GetTickCount()-gun.tick;
        const auto separation=Subtract(gun.hands.rawWrist[0].position,gun.hands.rawWrist[1].position);
        next.nativeSeparationMetres=std::sqrt(Dot(separation,separation))/units;
    }
    if(next.canonical&&sameDraw&&gun.gripStable&&gun.tick&&GetTickCount()-gun.tick<=100&&
       gun.supportAnchorValid&&ValidatePose(gun.supportAnchor,.05f)){
        next.support=gun.supportAnchor;next.supportCandidate=true;
    }
    if(!RecoilSceneActive()||scene!=RecoilSceneGeneration()||!Ownership::HeldBy(image,player,weapon,nativeSide,ReadBytes,*nativeLayout))return false;
    output=next;return true;
}
bool SupportAnchor(std::uintptr_t player,std::uintptr_t rigModel,std::uintptr_t weapon,
                   std::uint32_t reference,std::uint32_t scene,float units,
                   CameraPose& wristToSupport,SupportAnchorSource* source,unsigned nativeSide,unsigned physicalHand) {
    if(nativeSide!=1||physicalHand!=1)return false;
    if(source)*source={};
    const auto reject=[&](unsigned reason){if(source)source->reject=reason;return false;};
    if(!installed.load())return reject(1);
    if(!player||!rigModel||!weapon||reference==UINT32_MAX)return reject(2);
    if(!recoilSceneActive.load()||scene!=recoilSceneEpoch.load())return reject(3);
    AcquireSRWLockShared(&renderedGunLock);const auto gun=renderedGun[1];ReleaseSRWLockShared(&renderedGunLock);
    if(source)source->ageMs=GetTickCount()-gun.tick;
    if(gun.player!=player||gun.weapon!=weapon||gun.side!=1)return reject(4);
    if(gun.supportRigModel!=rigModel)return reject(5);
    if(gun.hands.weaponHand!=1)return reject(6);
    if(gun.hands.unitsPerMetre!=units)return reject(7);
    if(gun.hands.recenterAck!=reference)return reject(8);
    if(gun.gripKey.scene!=scene)return reject(9);
    if(GetTickCount()-gun.tick>100)return reject(10);
    std::uintptr_t currentPlayer=0;std::uint32_t currentModel=0;Ownership::ShotSource current;
    if(!Ownership::CurrentPlayer(image,ReadBytes,currentPlayer,nativeLayout->player)||currentPlayer!=player)return reject(11);
    if(!Read(player+0x70,currentModel)||currentModel!=rigModel)return reject(12);
    if(!Ownership::HeldBy(image,player,weapon,1,ReadBytes,*nativeLayout))return reject(13);
    if(!Ownership::CaptureShotSource(image,weapon,ReadBytes,current,nativeLayout->weapon))return reject(14);
    if(current.root!=gun.source.root||current.model!=gun.source.model||
       current.marker!=gun.source.marker||current.markerGeometry!=gun.source.markerGeometry)return reject(15);
    if(!recoilSceneActive.load()||scene!=recoilSceneEpoch.load())return reject(16);
    const bool candidate=gun.supportAnchorValid&&ValidatePose(gun.supportAnchor,.05f);
    if(candidate)wristToSupport=gun.supportAnchor;
    if(source){
        source->root=current.root;source->model=current.model;source->marker=current.marker;source->markerGeometry=current.markerGeometry;
        source->anchorValid=candidate;
        if(std::isfinite(units)&&units>0){const auto delta=Subtract(gun.hands.rawWrist[0].position,gun.hands.rawWrist[1].position);
            source->nativeSeparationMetres=std::sqrt(Dot(delta,delta))/units;}
    }
    return true;
}
Stats Snapshot() {
    Stats result{installed.load(),calls.load(),tracked.load(),passthrough.load(),lastWeapon.load(),lastHand.load(),
        RenderCountersKL2::Total(RenderCountersKL2::World),RenderCountersKL2::Total(RenderCountersKL2::Mesh),meshOwned.load(),meshTracked.load(),
        rigidCalls.load(),rigidTracked.load(),freshRejected.load()};
    result.fireCalls=fireCalls;result.fireTracked=fireTracked;result.fireRejected=fireRejected;
    result.negativeMeshHits=RenderCountersKL2::Total(RenderCountersKL2::NegativeMesh);
    result.meshWindowFastPath=meshWindowFastPath;
    result.stowedCaptures=stowedCaptures;result.stowedOwned=stowedOwned;result.stowedHidden=stowedHidden;result.stowedViewRejected=stowedViewRejected;
    result.stowedShadowHidden=stowedShadowHidden;
    result.opticGunHidden=opticGunHidden;
    result.shadowWeaponTracked=shadowWeaponTracked;result.shadowWeaponRejected=shadowWeaponRejected;
    result.projectedShadowWorldPreserved=projectedShadowWorldPreserved;
    result.stowedWeapon=lastStowedWeapon;result.stowedRole=lastStowedRole;
    result.rigidInnerWorldBypassed=rigidInnerWorldBypassed;
    result.identityWorldQualified=identityWorldQualified.load(std::memory_order_relaxed);
    result.preparationQualified=preparationQualified;result.preparationMode=appliedPreparation;
    result.preparationEffective=preparationMode;
    result.preparedBasis=preparedBasis;result.preparedAcrossEyes=preparedAcrossEyes;
    result.preparedMiss=preparedMiss;result.preparedUnrelated=preparedUnrelated;result.preparedEntry=preparedEntry;
    result.verifiedBasis=verifiedBasis;result.verifiedUnrelated=verifiedUnrelated;result.preparationErrors=preparationErrors;
    result.identityWorldBypassed=identityWorldBypassed.load(std::memory_order_relaxed);
    result.meshFastPath=meshFastPath.load(std::memory_order_relaxed);
    result.nativeParamsTracked=nativeParamsTracked;result.nativeParamsTargetErrorMetres=nativeParamsTargetError;result.nativeParamsRayErrorDegrees=nativeParamsRayError;
    result.barrelAimConfigured=useBarrelAim;result.barrelAimDraws=barrelAimDraws;result.barrelAimFallbackDraws=barrelAimFallbackDraws;
    result.reducedSpreadActive=installed&&reducedSpreadActive;result.reducedSpreadApplied=reducedSpreadApplied;
    result.reducedSpreadSmg=reducedSpreadSmg;result.reducedSpreadSupported=reducedSpreadSupported;
    for(unsigned i=0;i<3;++i){result.nativeParamsReferenceOrigin[i]=nativeParamsReferenceOrigin[i];result.nativeParamsTarget[i]=nativeParamsTarget[i];}
    result.localFireCalls=localFireCalls;result.firePassthrough=firePassthrough;
    result.attachmentCalls=attachmentCalls;result.attachmentTracked=attachmentTracked;
    result.targetRestored=targetRestored;result.targetRestoreRejected=targetRestoreRejected;
    result.renderedMuzzleCaptured=renderedMuzzleCaptured;result.renderedMuzzleRejected=renderedMuzzleRejected;
    result.pendingMuzzleTracked=pendingMuzzleTracked;result.pendingMuzzleConsumed=pendingMuzzleConsumed;
    result.pendingMuzzleRestored=pendingMuzzleRestored;result.pendingMuzzleChanged=pendingMuzzleChanged;
    result.muzzleFlashInstalled=muzzleFlashInstalled;result.muzzleFlashAligned=muzzleFlashAligned;result.muzzleFlashSocketAligned=muzzleFlashSocketAligned;result.muzzleFlashSocketRejected=muzzleFlashSocketRejected;
    result.nativeOriginRestored=nativeOriginRestored;
    result.nativeNearbyOriginMode=nativeNearbyOriginMode;result.nativeNearbyOriginConfigured=result.nativeNearbyOriginMode!=0;result.nativeNearbyOriginApplied=nativeNearbyOriginApplied;
    result.nativeNearbyOriginRejected=nativeNearbyOriginRejected;
    result.latePlayerTargetRestored=latePlayerTargetRestored;result.lateEntityTargetRestored=lateEntityTargetRestored;
    result.settledSocketAcquisitions=settledSocketAcquisitions;result.gripRecoilEvaluated=gripRecoilEvaluated;result.gripRecoilHeld=gripRecoilHeld;
    result.gripRecoilBypassed=gripRecoilBypassed;result.gripRecoilResets=gripRecoilResets;
    for(unsigned side=0;side<2;++side) {
        result.gripRawDeltaMetres[side]=gripRawMetres[side];result.gripRawDeltaDegrees[side]=gripRawDegrees[side];
        result.gripRenderedDeltaMetres[side]=gripRenderedMetres[side];result.gripRenderedDeltaDegrees[side]=gripRenderedDegrees[side];
    }
    result.headAttachmentWorlds=headAttachmentWorlds;result.fireThread=fireThread;result.lastFireReject=lastFireReject;
    for(unsigned reason=0;reason<8;++reason)result.fireRejectCounts[reason]=fireRejectCounts[reason];
    for(unsigned axis=0;axis<3;++axis){result.shotOrigin[axis]=shotOrigin[axis];result.shotDirection[axis]=shotDirection[axis];}
    std::uintptr_t player=0;
    if(!image||!Ownership::CurrentPlayer(image,ReadBytes,player,nativeLayout->player))return result;
    result.heldPlayer=player;
    for(unsigned side=0;side<2;++side) {
        const auto hand=player+Ownership::kHandOffset[side];
        std::uint32_t handVtable=0,item=0,attacher=0,itemVtable=0,setter=0,geometry=0,owner=0;
        std::uint8_t enabled=0;
        Read(hand,handVtable);Read(hand+0x60,item);Read(hand+0x64,enabled);Read(hand+0x68,attacher);
        if(item) {
            Read(item,itemVtable);
            if(itemVtable)Read(itemVtable+Ownership::kTargetSetterSlot,setter);
            Read(item+4,geometry);
            if(geometry)Read(geometry+0x60,owner);
        }
        result.rawItem[side]=item;result.handVtable[side]=handVtable;
        result.handEnabled[side]=enabled;result.handAttacher[side]=attacher;
        result.itemVtable[side]=itemVtable;result.targetSetter[side]=setter;
        result.itemGeometry[side]=geometry;result.geometryOwner[side]=owner;
        result.geometryBacklinkValid[side]=item&&geometry&&owner==item;
        result.heldValid[side]=Ownership::HeldBy(image,player,item,side,ReadBytes,*nativeLayout);
    }
    return result;
}
VisualDiagnostics SnapshotVisualDiagnostics() {
    AcquireSRWLockShared(&visualDiagnosticLock);const auto result=visualDiagnostic;ReleaseSRWLockShared(&visualDiagnosticLock);
    return result;
}
bool CaptureLaserMuzzle(const NativeHandsKL2::VisualFrame& hands,unsigned side,VisualSample& output){
    if(!installed||side>1||!RecoilSceneActive()||!hands.player||!hands.model||!hands.rest)return false;
    const auto physical=DisplayHand(hands,side);
    const auto now=GetTickCount();const auto scene=RecoilSceneGeneration();
    if(physical>1||!hands.active[physical]||!hands.availableForMesh[side]||
       !HandsIPC::Fresh(now,hands.inputTick)||!HandsIPC::Fresh(now,hands.tick))return false;
    RenderedGun donor;
    AcquireSRWLockShared(&renderedGunLock);donor=renderedGun[side];ReleaseSRWLockShared(&renderedGunLock);
    if(!VrInventoryKL2::Visible(hands.player,donor.weapon)||!donor.visual.valid||donor.side!=int(side)||donor.player!=hands.player||donor.hands.model!=hands.model||
       donor.hands.rest!=hands.rest||donor.hands.recenterAck!=hands.recenterAck||donor.hands.unitsPerMetre!=hands.unitsPerMetre||
       donor.visual.physicalHand!=physical||donor.gripKey.scene!=scene||!donor.tick||now-donor.tick>220||
       !donor.hands.pairId||donor.hands.pairId>hands.pairId)return false;
    Ownership::ShotSource source;
    if(!Ownership::HeldBy(image,hands.player,donor.weapon,side,ReadBytes,*nativeLayout)||
       !Ownership::CaptureShotSourceWindow(image,donor.weapon,ReadBytes,source,nativeLayout->weapon)||
       source.root!=donor.source.root||source.model!=donor.source.model||
       source.marker!=donor.source.marker||source.markerGeometry!=donor.source.markerGeometry)return false;
    const auto& sample=donor.visual;
    Vec3 muzzle{sample.muzzle[0],sample.muzzle[1],sample.muzzle[2]},aim{sample.aim[0],sample.aim[1],sample.aim[2]};
    if(!NativeWeaponKL2Math::RebaseMuzzle(donor.hands.finalWrist[physical],hands.finalWrist[physical],
        hands.unitsPerMetre,muzzle,aim)||!RecoilSceneActive()||scene!=RecoilSceneGeneration())return false;
    output=sample;output.tick=hands.tick;output.pairId=hands.pairId;
    Store(muzzle,output.muzzle);Store(aim,output.aim);return true;
}
WeaponContext SnapshotContext(){
    WeaponContext out;if(!installed||!image||!RecoilSceneActive())return out;
    NativeWeaponKL2Context::Snapshot native;
    if(!NativeWeaponKL2Context::Capture(image,ReadBytes,native))return out;
    static_cast<NativeWeaponKL2Context::Snapshot&>(out)=native;
    out.tick=GetTickCount();out.scene=RecoilSceneGeneration();out.sceneActive=true;
    // Existing native reload observation proves the right native hand only.
    // A future actual left item must not inherit that negative reload proof.
    out.reloadKnown[1]=NativeReloadKL2::Snapshot().installed;
    out.reloading[1]=out.reloadKnown[1]&&NativeReloadKL2::Active(native.player);
    out.physicalHand[1]=NativeHandsKL2::WeaponHand();
    if(VrInventoryKL2::Enabled())out.physicalHand[0]=1u-out.physicalHand[1];
    // A scene transition can race worker observation. Never publish the old
    // actor/category tuple as a freshly eligible gameplay context.
    std::uintptr_t afterPlayer=0;
    if(!VrInventoryKL2::Visible(native.player,native.hands[1].item)||!RecoilSceneActive()||out.scene!=RecoilSceneGeneration()||!Ownership::CurrentPlayer(image,ReadBytes,afterPlayer,nativeLayout->player)||afterPlayer!=native.player)return {};
    return out;
}
bool RenderedShotReady(std::uintptr_t player,std::uintptr_t item,unsigned side,std::uint32_t reference,std::uint32_t scene){
    if(!installed||side>1||!RecoilSceneActive()||RecoilSceneGeneration()!=scene||reference==UINT32_MAX)return false;
    ShotContext candidate;unsigned reason=0;
    return PrepareShot(item,candidate,reason)&&candidate.player==player&&candidate.side==static_cast<int>(side)&&
        candidate.hands.recenterAck==reference&&candidate.gripKey.scene==scene&&RecoilSceneActive()&&RecoilSceneGeneration()==scene;
}
bool CaptureScopeAim(const NativeHandsKL2::VisualFrame& visual,ScopeAim& output){
    const auto now=GetTickCount();const auto scene=RecoilSceneGeneration();std::uintptr_t player=0;
    if(!installed||!RecoilSceneActive()||!visual.player||now-visual.tick>150||visual.recenterAck==UINT32_MAX||
       !ValidatePose(visual.centre,.05f)||!Ownership::CurrentPlayer(image,ReadBytes,player,nativeLayout->player)||player!=visual.player||
       NativeReloadKL2::Active(player))return false;
    // Native reload proof and current scoped Fire ownership are right-side
    // contracts. True left-equipped sniper lifecycle remains unqualified.
    constexpr unsigned side=1;const auto physical=DisplayHand(visual,side);
    if(physical>1||!visual.active[physical]||!visual.availableForMesh[side])return false;
    RenderedGun source;AcquireSRWLockShared(&renderedGunLock);source=renderedGun[side];ReleaseSRWLockShared(&renderedGunLock);
    if(!source.tick||now-source.tick>250||source.player!=player||source.side!=int(side)||
       source.gripKey.scene!=scene||source.gripKey.recenterAck!=visual.recenterAck||source.hands.weaponHand!=visual.weaponHand||
       !Ownership::HeldBy(image,player,source.weapon,side,ReadBytes,*nativeLayout))return false;
    Ownership::ShotSource current;std::uint32_t category=0;float authoredFov=0;CameraPose marker;
    NativeWeaponKL2Context::Camera camera;
    if(!Ownership::CaptureShotSourceWindow(image,source.weapon,ReadBytes,current,nativeLayout->weapon)||
       current.root!=source.source.root||current.model!=source.source.model||current.marker!=source.source.marker||current.markerGeometry!=source.source.markerGeometry||
       !Read(current.model+0xAC,category)||!Read(current.model+0x2A8,authoredFov)||
       !NativeWeaponKL2Context::CaptureCamera(image,player,ReadBytes,camera)||
       !NativeWeaponKL2Context::ScopeCapable(camera,category,true,authoredFov)||!Read(current.markerGeometry,marker))return false;
    ScopeAim next;next.player=player;next.weapon=source.weapon;next.root=current.root;next.model=current.model;next.marker=current.marker;next.markerGeometry=current.markerGeometry;
    next.tick=visual.tick;next.sourceTick=source.tick;next.scene=scene;next.recenterAck=visual.recenterAck;next.pairId=visual.pairId;
    next.nativeSide=side;next.physicalHand=physical;next.physicalCentre=visual.centre;
    // renderedGrip already belongs to the physical wrist; do not mirror it a
    // second time when this optional existing consumer composes its item.
    if(!NativeWeaponKL2Optic::Aim(visual.finalWrist[physical],source.renderedGrip,marker,physical,physical,visual.unitsPerMetre,useBarrelAim,next.muzzle,next.target))return false;
    Ownership::ShotSource after;std::uint32_t afterCategory=0;float afterAuthoredFov=0;std::uintptr_t afterPlayer=0;
    NativeWeaponKL2Context::Camera afterCamera;
    if(!RecoilSceneActive()||scene!=RecoilSceneGeneration()||!Ownership::HeldBy(image,player,source.weapon,side,ReadBytes,*nativeLayout)||
       !Ownership::CaptureShotSourceWindow(image,source.weapon,ReadBytes,after,nativeLayout->weapon)||
       current.root!=after.root||current.model!=after.model||current.marker!=after.marker||current.markerGeometry!=after.markerGeometry||
       !Read(after.model+0xAC,afterCategory)||afterCategory!=category||!Read(after.model+0x2A8,afterAuthoredFov)||afterAuthoredFov!=authoredFov||
       !NativeWeaponKL2Context::CaptureCamera(image,player,ReadBytes,afterCamera)||!NativeWeaponKL2Context::Same(camera,afterCamera)||
       !NativeWeaponKL2Context::ScopeCapable(afterCamera,afterCategory,true,afterAuthoredFov)||
       !Ownership::CurrentPlayer(image,ReadBytes,afterPlayer,nativeLayout->player)||afterPlayer!=player||NativeReloadKL2::Active(player))return false;
    output=next;return true;
}
PartDiagnostics SnapshotPartDiagnostics() {
    AcquireSRWLockShared(&partDiagnosticLock);const auto result=partDiagnostics;ReleaseSRWLockShared(&partDiagnosticLock);
    return result;
}
bool RecentTrackedFire(std::uintptr_t player,std::uint32_t recenterAck,std::uint32_t& tick,int* side) {
    if(!player||recenterAck==UINT32_MAX)return false;
    AcquireSRWLockShared(&visualDiagnosticLock);
    const bool valid=visualDiagnostic.eventSerial&&visualDiagnostic.atFire.valid&&
        visualDiagnostic.atFire.player==player&&visualDiagnostic.atFire.recenterAck==recenterAck;
    const auto value=visualDiagnostic.eventTick;
    const int hand=visualDiagnostic.atFire.hand;
    ReleaseSRWLockShared(&visualDiagnosticLock);
    if(!valid)return false;
    tick=value;if(side)*side=hand;return true;
}
void PublishWorldCounters(){
    auto& c=pendingWorld;
    static thread_local std::uint64_t priorShared=0;
    const auto shared=NativeHandsKL2::SharedGeometryCount();
    const bool reuse=shared!=priorShared||c.geometry!=0;
    priorShared=shared;
    if(c.hits||c.misses||c.entry||c.geometry){
        preparedBasis.fetch_add(c.hits,std::memory_order_relaxed);
        preparedAcrossEyes.fetch_add(c.otherEye,std::memory_order_relaxed);
        preparedMiss.fetch_add(c.misses,std::memory_order_relaxed);
        preparedEntry.fetch_add(c.entry,std::memory_order_relaxed);
        preparedUnrelated.fetch_add(c.geometry,std::memory_order_relaxed);
        verifiedBasis.fetch_add(c.checkedBasis,std::memory_order_relaxed);
        verifiedUnrelated.fetch_add(c.checkedMesh,std::memory_order_relaxed);
        c={};
    }
    // Settings arrive on a worker. Latch them only after publishing counts
    // for the preceding pair, so neither eye changes mode mid-frame.
    const unsigned request=requestedPreparation.load(std::memory_order_relaxed);
    preparationMode.store(Prep::Select(request,preparationQualified.load(std::memory_order_relaxed),
                          preparationErrors.load(std::memory_order_relaxed)!=0,reuse),std::memory_order_relaxed);
    appliedPreparation.store(request,std::memory_order_release);
}
void SetWorldPreparation(unsigned mode){
    requestedPreparation.store(mode,std::memory_order_relaxed);
}
void SetMeshFastPath(bool enabled){meshFastPath.store(enabled,std::memory_order_relaxed);NativeHandsKL2::SetMeshFastPath(enabled);}
void SetMeshWindowFastPath(bool enabled){meshWindowFastPath.store(enabled,std::memory_order_relaxed);}
void SetNativeNearbyOriginMode(unsigned mode){nativeNearbyOriginMode.store(mode<=2?mode:0,std::memory_order_relaxed);}
void SetNativeNearbyOrigin(bool enabled){SetNativeNearbyOriginMode(enabled?1:0);}
bool RecoilSceneActive(){return recoilSceneActive.load();}
std::uint32_t RecoilSceneGeneration(){return recoilSceneEpoch.load();}
void SetRecoilSceneActive(bool active) {
    if(recoilSceneActive.exchange(active)==active)return;
    recoilSceneEpoch.fetch_add(1);
    // Shot snapshots expire at every scene/input boundary. The canonical
    // authored grip may survive for the same fully qualified owned item;
    // otherwise resuming a crouched/covered pause would capture its TPS pose.
    AcquireSRWLockExclusive(&renderedGunLock);renderedGun[0]={};renderedGun[1]={};ReleaseSRWLockExclusive(&renderedGunLock);
    ++gripRecoilResets;
}
}
