#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <atomic>
#include <cstring>
#include "MinHook.h"
#include "native_original_view.hpp"
#include "profile.hpp"
#include "native_locomotion_kl2.hpp"
#include "native_locomotion_kl2_math.hpp"
#include "native_locomotion_kl2_ownership.hpp"
#include "native_locomotion_kl2_cover.hpp"
#include "native_camera_kl2.hpp"
#include "native_weapon_kl2.hpp"
#include "native_weapon_kl2_ownership.hpp"
#include "native_vault_kl2.hpp"
#include "native_root_pose_kl2.hpp"
#include "native_recovery_kl2.hpp"
#include "native_authored_interaction_kl2.hpp"
#include "native_helicopter_kl2.hpp"
#include "native_roomscale_math.hpp"
#include "native_aim_kl2.hpp"
#include "native_dual_kl2.hpp"
#include "native_dual_kl2_ownership.hpp"
#include "native_reload_kl2.hpp"
#include "vr_bridge.hpp"
#include <cstdio>
namespace NativeLocomotionKL2 { namespace {
using NativeCameraMath::Vec3;
using Motion=void(__thiscall*)(void*,std::uintptr_t,std::uintptr_t,Vec3*,Vec3*);
Motion original=nullptr;
using Integrate=std::uintptr_t(__thiscall*)(void*,std::uintptr_t,std::uintptr_t,std::uintptr_t,std::uintptr_t,std::uintptr_t);
Integrate originalIntegrate=nullptr;
using Direction=std::uintptr_t(__thiscall*)(void*,Vec3*);
using Yaw=std::uintptr_t(__thiscall*)(void*,NativeCameraMath::Basis*);
Direction originalDirection=nullptr,originalFacing=nullptr;Yaw originalYaw=nullptr;
std::atomic<std::uint64_t> coverYawApplied{0},coverDirectionApplied{0},coverFacingApplied{0},coverDirectionRejected{0};
std::atomic<DWORD> motionTick{0};std::atomic<bool> covered{false};
std::atomic<DWORD> stanceTick{0};std::atomic<bool> nativeCrouched{false};
std::atomic<std::uint32_t> motionScene{0},stanceScene{0};
std::atomic<std::uintptr_t> motionPlayer{0},motionMovement{0};
std::atomic<std::uint32_t> motionVtable{0},motionId{0};
SRWLOCK motionLock=SRWLOCK_INIT;
std::uintptr_t image=0;
std::atomic<bool> vaultAvailable{false};
std::atomic<bool> vaultMode{true};
std::atomic<std::uint64_t> vaultAttempts{0},vaultAccepted{0},vaultRejected{0};
LogCallback vaultLog=nullptr;
thread_local NativeVaultKL2::Edge vaultEdge;
using VaultContact=bool(__thiscall*)(void*);
using VaultBody=std::uintptr_t(__thiscall*)(void*);
VaultContact originalVaultContact=nullptr;VaultBody originalVaultBody=nullptr,originalVaultGraph=nullptr;
using VaultRoot=void(__thiscall*)(void*,NativeCameraMath::Basis*,Vec3*);
VaultRoot originalVaultRoot=nullptr;
thread_local std::uintptr_t vaultActor=0,vaultBody=0,vaultGraph=0;
thread_local std::uintptr_t vaultRoot=0;thread_local NativeCameraMath::CameraPose vaultEye{};
struct VaultPrompt {std::uintptr_t player=0;std::uint32_t scene=0,reference=0,tick=0;VRBridge::Tracking head{};};
SRWLOCK vaultPromptLock=SRWLOCK_INIT;VaultPrompt vaultPrompt;
thread_local DWORD lastVaultQuery=0;
bool __fastcall VaultContactHook(void* self,void*){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))-image;
    if(NativeVaultKL2::ScopedContact(reinterpret_cast<std::uintptr_t>(self),vaultActor,vaultBody,caller)&&
       NativeDualKL2::SimulationCallbackActive(vaultActor))return true;
    return originalVaultContact(self);
}
std::uintptr_t __fastcall VaultBodyHook(void* self,void*){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))-image;
    if(NativeVaultKL2::ScopedBody(reinterpret_cast<std::uintptr_t>(self),vaultActor,vaultBody,caller)&&
       NativeDualKL2::SimulationCallbackActive(vaultActor))return vaultBody;
    return originalVaultBody(self);
}
std::uintptr_t __fastcall VaultGraphHook(void* self,void*){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))-image;
    if(NativeVaultKL2::ScopedGraph(reinterpret_cast<std::uintptr_t>(self),vaultActor,vaultGraph,caller)&&
       NativeDualKL2::SimulationCallbackActive(vaultActor))return vaultGraph;
    return originalVaultGraph(self);
}
static_assert(NativeVaultKL2::GetRoot==NativeRootPoseKL2::Getter);
void ApplyVaultOrigin(std::uintptr_t node,std::uintptr_t caller,float* position){
    if(!position||!NativeVaultKL2::ScopedOrigin(node,vaultRoot,caller-image)||
       !NativeDualKL2::SimulationCallbackActive(vaultActor)||!NativeCameraMath::ValidatePose(vaultEye))return;
    Vec3 original{};
    std::memcpy(&original,position,sizeof(original));
    if(!NativeCameraMath::Finite(original))return;
    original.x=vaultEye.position.x;original.z=vaultEye.position.z;
    std::memcpy(position,&original,sizeof(original));
}
void __fastcall VaultRootHook(void* self,void*,NativeCameraMath::Basis* basis,Vec3* position){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    originalVaultRoot(self,basis,position);
    ApplyVaultOrigin(reinterpret_cast<std::uintptr_t>(self),caller,reinterpret_cast<float*>(position));
}
struct VaultScope {
    VaultScope(std::uintptr_t actor,std::uintptr_t body,std::uintptr_t graph=0,std::uintptr_t root=0,NativeCameraMath::CameraPose eye={}){
        vaultActor=actor;vaultBody=body;vaultGraph=graph;vaultRoot=root;vaultEye=eye;
        NativeRootPoseKL2::filter=&ApplyVaultOrigin;
    }
    ~VaultScope(){NativeRootPoseKL2::filter=nullptr;vaultActor=vaultBody=vaultGraph=vaultRoot=0;}
};
bool cabinSetterProfile=false;
std::atomic<DWORD> cabinTick{0};std::atomic<std::uint64_t> cabinSteps{0},cabinRejected{0};
NativeHelicopterKL2::Cabin cabinState;Vec3 cabinPosition{};
thread_local NativeHelicopterKL2::Cabin walkCabin;thread_local DWORD walkTick=0;
thread_local DWORD cabinWaitLogTick=0;
thread_local std::uint32_t walkScene=0;thread_local LONG walkOrigin=-1;thread_local Vec3 walkPosition{},walkCabinPoint{};
struct RoomCertificate {bool valid=false,penetrated=false;RoomRequest request{};float fade=0;Vec3 eye{};DWORD tick=0;NativeAimKL2::HeadSurface surface{};};
SRWLOCK roomLock=SRWLOCK_INIT;RoomRequest roomRequest;RoomCertificate roomCertificate;
std::atomic<std::uint64_t> roomRequests{0},roomCertificates{0},roomBlocked{0},roomQueries{0},roomMotion{0},roomRejected{0},roomPenetrated{0};
std::atomic<float> roomLean{0},roomStep{0};
struct RoomQuery {bool valid=false,contact=false;RoomRequest key{};Vec3 root{};DWORD tick=0;};
thread_local RoomQuery roomQuery;
thread_local float roomViewFade=0;thread_local DWORD roomViewTick=0,roomFadeStart=0;
thread_local std::uint32_t roomFadeScene=0,roomFadeReference=UINT32_MAX;thread_local std::uintptr_t roomFadePlayer=0;
std::atomic<float> roomFade{0},roomFadeSide{0},roomFadeError{0},roomFadeTarget{0};std::atomic<unsigned> roomFadeReason{0};
void RoomTick(std::uintptr_t player);
unsigned walkPercent=170,crouchPercent=60,runPercent=100;
std::atomic<bool> installed{false};std::atomic<std::uint64_t> walkApplied{0},crouchApplied{0},runApplied{0};
std::atomic<float> rawSpeed{0},scaledSpeed{0};
bool Read(std::uintptr_t at,void* out,std::size_t bytes){SIZE_T got=0;return NativeWeaponKL2Ownership::Address(at,bytes)&&
    ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(at),out,bytes,&got)&&got==bytes;}
// Inspect only this module's registered original instructions/slots. The
// projectile observer already detours the shared entity position setter.
bool ProfileRead(std::uintptr_t at,void* out,std::size_t bytes){
    if(!Read(at,out,bytes))return false;
    NativeOriginalView::Normalize(reinterpret_cast<const void*>(at),out,bytes);return true;
}
bool VaultProfile(bool sharedRoot){
    // Only the registered producer can already own GetRoot. All other
    // scanner and clearance contracts still have to match the native build.
    const auto readVault=[&](std::uintptr_t at,void* out,std::size_t bytes){
        if(sharedRoot&&at==image+NativeVaultKL2::GetRoot)return ProfileRead(at,out,bytes);
        return Read(at,out,bytes);
    };
    return NativeVaultKL2::Profile(image,readVault);
}
bool LocalRecovery(std::uintptr_t player){
    std::uintptr_t local=0;
    return vaultMode&&VRBridge::Ready()&&NativeWeaponKL2::RecoilSceneActive()&&
        NativeWeaponKL2Ownership::CurrentPlayer(image,Read,local)&&local==player;
}
extern "C" {
void* KL2RecoveryCommitOriginal=nullptr;
void* KL2RecoveryExecuteOriginal=nullptr;
[[maybe_unused,gnu::used]] std::uintptr_t KL2RecoveryContinue=0;
unsigned __cdecl KL2RecoverAction(std::uintptr_t player){
    return NativeRecoveryKL2::Action(13,5,LocalRecovery(player),true);
}
unsigned __cdecl KL2RecoveryRoute(std::uintptr_t player,std::uintptr_t record,unsigned action){
    if(!LocalRecovery(player)||!NativeRecoveryKL2::Wounded(player,Read,record))return NativeRecoveryKL2::Original;
    unsigned committed=0,family=0;
    const bool requested=VRBridge::ReadRecovery()&&Read(player+0xCFC,&committed,sizeof committed)&&
        Read(player+0xD04,&family,sizeof family);
    return NativeRecoveryKL2::Execution(action,committed,family,true,requested);
}
__attribute__((naked)) void KL2RecoveryCommitHook(){
    __asm__ volatile(
        "pushfl\n\t"
        "cmpl $13, %eax\n\t"
        "jne 1f\n\t"
        "cmpl $5, %edx\n\t"
        "jne 1f\n\t"
        "pushal\n\t"
        "pushl %esi\n\t"
        "call _KL2RecoverAction\n\t"
        "addl $4, %esp\n\t"
        "movl %eax, 28(%esp)\n\t"
        "popal\n\t"
        "1:\n\t"
        "popfl\n\t"
        "jmpl *_KL2RecoveryCommitOriginal\n\t");
}
__attribute__((naked)) void KL2RecoveryExecuteHook(){
    __asm__ volatile(
        "pushfl\n\t"
        "pushal\n\t"
        "movl 36(%esp), %eax\n\t"
        "pushl %eax\n\t"
        "pushl %esi\n\t"
        "pushl %ecx\n\t"
        "call _KL2RecoveryRoute\n\t"
        "addl $12, %esp\n\t"
        "testl %eax, %eax\n\t"
        "jz 1f\n\t"
        "movl $12, 36(%esp)\n\t"
        "andl $-256, 16(%esp)\n\t"
        "cmpl $2, %eax\n\t"
        "jne 1f\n\t"
        "movl $1, 28(%esp)\n\t"
        "popal\n\t"
        "popfl\n\t"
        "leal 4(%esp), %esp\n\t"
        "jmpl *_KL2RecoveryContinue\n\t"
        "1:\n\t"
        "popal\n\t"
        "popfl\n\t"
        "jmpl *_KL2RecoveryExecuteOriginal\n\t");
}
}
bool CoverEye(void* self,NativeCameraMath::CameraPose& eye){
    if(vaultRoot&&vaultActor==reinterpret_cast<std::uintptr_t>(self)&&
       NativeDualKL2::SimulationCallbackActive(vaultActor)){
        eye=vaultEye;return NativeCameraMath::ValidatePose(eye);
    }
    std::uintptr_t player=0;
    if(!NativeWeaponKL2::RecoilSceneActive()||
       !NativeWeaponKL2Ownership::CurrentPlayer(image,Read,player)||player!=reinterpret_cast<std::uintptr_t>(self))return false;
    DWORD focus=0;GetWindowThreadProcessId(GetForegroundWindow(),&focus);
    return focus==GetCurrentProcessId()&&NativeCameraKL2::ReadInteractionEye(player,eye);
}
std::uintptr_t __fastcall CoverDirectionHook(void* self,void*,Vec3* output){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    const auto result=originalDirection(self,output);
    // Only the cover candidate scanner gets physical heading. Movement,
    // scripted actors, NPCs, aiming and every other getter caller stay native.
    if(caller!=image+NativeLocomotionKL2Cover::kDirectionCaller)return result;
    NativeCameraMath::CameraPose eye;Vec3 direction;
    if(CoverEye(self,eye)&&NativeLocomotionKL2Cover::Direction(eye,*output,direction)){
        *output=direction;++coverDirectionApplied;
    }else ++coverDirectionRejected;
    return result;
}
std::uintptr_t __fastcall CoverYawHook(void* self,void*,NativeCameraMath::Basis* output){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    const auto result=originalYaw(self,output);
    if(caller!=image+NativeLocomotionKL2Cover::kYawCaller)return result;
    NativeCameraMath::CameraPose eye;NativeCameraMath::Basis yaw;
    if(CoverEye(self,eye)&&NativeLocomotionKL2Cover::Yaw(eye,*output,yaw)){
        *output=yaw;++coverYawApplied;
    }else ++coverDirectionRejected;
    return result;
}
std::uintptr_t __fastcall CoverFacingHook(void* self,void*,Vec3* output){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    const bool scoped=caller==image+NativeLocomotionKL2Cover::kFacingCaller;
    const bool forward=scoped&&NativeLocomotionKL2Cover::ForwardInput(*output);
    const auto result=originalFacing(self,output);
    if(!scoped)return result;
    NativeCameraMath::CameraPose eye;Vec3 direction;std::uint8_t inCover=0;std::uint32_t flags=0;
    const auto player=reinterpret_cast<std::uintptr_t>(self);
    if(forward&&CoverEye(self,eye)&&Read(player+0x2954,&inCover,sizeof(inCover))&&
       Read(player+0x818,&flags,sizeof(flags))&&(inCover||(flags&0x80))&&
       NativeLocomotionKL2Cover::Horizontal(eye,direction)){
        // Native cover retains its own angle/eligibility/exit policy. Its
        // turn-away comparison gets physical facing, not stale actor yaw.
        // The separate +5AC movement call at4F542 remains untouched.
        *output=direction;++coverFacingApplied;
    }else ++coverDirectionRejected;
    return result;
}
std::uintptr_t __fastcall IntegrateHook(void* self,void*,std::uintptr_t a,std::uintptr_t b,std::uintptr_t c,std::uintptr_t d,std::uintptr_t e){
    const auto result=originalIntegrate(self,a,b,c,d,e);
    const auto scene=NativeWeaponKL2::RecoilSceneGeneration();
    std::uintptr_t player=0;const auto at=reinterpret_cast<std::uintptr_t>(self);NativeLocomotionKL2Ownership::State movement;
    if(NativeWeaponKL2::RecoilSceneActive()&&NativeWeaponKL2Ownership::CurrentPlayer(image,Read,player)&&
       NativeLocomotionKL2Ownership::Capture(image,player,at,Read,movement)&&scene==NativeWeaponKL2::RecoilSceneGeneration()){
        AcquireSRWLockExclusive(&motionLock);
        motionPlayer=player;motionMovement=at;motionVtable=movement.vtable;motionId=movement.id;
        covered=movement.covered;nativeCrouched=(movement.flags&0x400)!=0;
        const auto now=GetTickCount();motionTick=stanceTick=now;motionScene=stanceScene=scene;
        ReleaseSRWLockExclusive(&motionLock);
    }
    return result;
}
void __fastcall MotionHook(void* self,void*,std::uintptr_t a,std::uintptr_t b,Vec3* linear,Vec3* angular){
    original(self,a,b,linear,angular);
    if(!NativeWeaponKL2::RecoilSceneActive())return;
    DWORD focus=0;GetWindowThreadProcessId(GetForegroundWindow(),&focus);if(focus!=GetCurrentProcessId())return;
    std::uint32_t vt=0;std::uintptr_t player=0;const auto movement=reinterpret_cast<std::uintptr_t>(self);
    // Exact ordinary locomotion instance, exact local player. Cover, roll,
    // vehicles, scripted movers, NPCs and other virtual overrides pass through.
    NativeLocomotionKL2Ownership::State state;
    if(!Read(movement,&vt,4)||vt!=image+0x7B56BC||!NativeWeaponKL2Ownership::CurrentPlayer(image,Read,player)||
       !NativeLocomotionKL2Ownership::Capture(image,player,movement,Read,state))return;
    const auto flags=state.flags;
    // Native 0x800 is the broad drag state, which also covers a shield.
    if(flags&0x800)return;
    Vec3 native{},scaled{};if(!Read(reinterpret_cast<std::uintptr_t>(linear),&native,sizeof(native)))return;
    const bool crouched=(flags&0x400)!=0;
    const bool walking=(GetAsyncKeyState(VK_CAPITAL)&0x8000)!=0;
    if(!crouched&&!walking&&(GetAsyncKeyState(VK_SHIFT)&0x8000))return;
    if(!NativeLocomotionKL2Math::ScaleHorizontal(native,crouched,walking,
        walkPercent,crouchPercent,scaled,runPercent))return;
    // Native output velocity, before the caller's timestep/collision movement.
    // Preserve Y and angular output, never teleport the actor or change time.
    std::uint32_t current=0;
    if(!Read(player+0x6B4,&current,4)||current!=movement||!NativeWeaponKL2::RecoilSceneActive())return;
    linear->x=scaled.x;linear->z=scaled.z;
    rawSpeed=std::sqrt(native.x*native.x+native.z*native.z);scaledSpeed=std::sqrt(scaled.x*scaled.x+scaled.z*scaled.z);
    if(crouched)++crouchApplied;else if(walking)++walkApplied;else ++runApplied;
}
bool RoomRoot(std::uintptr_t player,NativeCameraMath::CameraPose& root){
    std::uint32_t geometry=0,owner=0;return NativeWeaponKL2Ownership::Read(player+4,geometry,Read)&&
        NativeWeaponKL2Ownership::Read(geometry+0x60,owner,Read)&&owner==player&&NativeCameraKL2Anchor::World(geometry,Read,root);
}
void RoomTick(std::uintptr_t player){
    RoomRequest request;AcquireSRWLockShared(&roomLock);request=roomRequest;ReleaseSRWLockShared(&roomLock);
    const auto now=GetTickCount();const auto scene=NativeWeaponKL2::RecoilSceneGeneration();
    const auto invalidate=[](){roomQuery={};AcquireSRWLockExclusive(&roomLock);roomCertificate={};ReleaseSRWLockExclusive(&roomLock);};
    DWORD focus=0;GetWindowThreadProcessId(GetForegroundWindow(),&focus);std::uintptr_t current=0;std::uint32_t flags=0,movement=0,vt=0;
    NativeCameraMath::CameraPose root;NativeAuthoredInteractionKL2::Snapshot authored;
    if(request.player!=player||!request.tick||now-request.tick>100||request.scene!=scene||!NativeWeaponKL2::RecoilSceneActive()||
       !VRBridge::ReadVault().valid||focus!=GetCurrentProcessId()||!NativeWeaponKL2Ownership::CurrentPlayer(image,Read,current)||current!=player||
       !NativeWeaponKL2Ownership::Read(player+0x438,flags,Read)||(flags&0x800)||
       !NativeWeaponKL2Ownership::Read(player+0x6B4,movement,Read)||!NativeWeaponKL2Ownership::Read(movement,vt,Read)||
       (vt!=image+0x7B56BC&&vt!=image+0x7B5B6C&&vt!=image+NativeHelicopterKL2::PassengerVtable)||
       NativeAuthoredInteractionKL2::Current(image,player,Read,authored)||!RoomRoot(player,root)||!NativeAimKL2::SceneToken(player)){invalidate();return;}
    auto& r=roomQuery;
    Vec3 advance{};
    if(r.valid&&r.key.player==request.player&&r.key.scene==request.scene&&r.key.reference==request.reference&&r.key.units==request.units){
        const auto elapsed=now-r.tick;
        if(elapsed<16)return;
        const auto trackingChange=NativeCameraMath::Subtract(r.key.tracking,request.tracking);
        const auto rootChange=NativeCameraMath::Subtract(r.root,root.position);
        const auto eyeChange=NativeCameraMath::Subtract(r.key.base.position,request.base.position);
        if(!r.contact&&elapsed<100&&NativeCameraMath::Dot(trackingChange,trackingChange)<.000001f&&
           NativeCameraMath::Dot(rootChange,rootChange)<.000001f*request.units*request.units&&
           NativeCameraMath::Dot(eyeChange,eyeChange)<.000001f*request.units*request.units&&
           NativeCameraMath::Dot(r.key.base.basis.forward,request.base.basis.forward)>.9999f)return;
        const Vec3 walked{-rootChange.x,0,-rootChange.z};
        const float distance=NativeHeadClearanceKL2Math::Length(walked);
        if(vt!=image+NativeHelicopterKL2::PassengerVtable&&distance>.002f*request.units&&distance<.45f*request.units&&elapsed<=100)
            advance=NativeCameraMath::Scale(walked,(std::min)(45.f/float(elapsed),.20f*request.units/distance));
        if(elapsed<33&&NativeCameraMath::Dot(advance,advance)==0)return;
    }
    r.valid=true;r.key=request;r.root=root.position;r.tick=now;
    const auto offset=NativeRoomscaleMath::TrackingWorld(request.base.basis,request.tracking,request.units);
    const auto base=NativeCameraMath::Add(request.base.position,NativeCameraMath::Subtract(root.position,request.root));
    const auto eye=NativeCameraMath::Add(base,offset);float contact=0;unsigned count=0;bool penetrated=false;NativeAimKL2::HeadSurface surface;
    if(!NativeAimKL2::TraceHeadClearance(player,eye,request.units,contact,count,request.reference,&penetrated,&surface,advance)){
        roomQueries+=count;++roomRejected;AcquireSRWLockExclusive(&roomLock);roomCertificate={};ReleaseSRWLockExclusive(&roomLock);return;}
    roomQueries+=count;r.contact=contact>0||surface.valid;if(contact>0)++roomBlocked;if(penetrated)++roomPenetrated;
    RoomCertificate certificate;certificate.valid=true;certificate.tick=now;certificate.request=request;
    certificate.fade=contact;certificate.eye=eye;certificate.penetrated=penetrated;certificate.surface=surface;
    AcquireSRWLockExclusive(&roomLock);roomCertificate=certificate;ReleaseSRWLockExclusive(&roomLock);
    ++roomCertificates;
}
bool CabinTick(std::uintptr_t player){
    NativeHelicopterKL2::Cabin cabin;
    const auto now=GetTickCount();const auto scene=NativeWeaponKL2::RecoilSceneGeneration();const auto tracking=VRBridge::HeadPose();
    DWORD focus=0;GetWindowThreadProcessId(GetForegroundWindow(),&focus);
    if(!cabinSetterProfile||!NativeWeaponKL2::RecoilSceneActive()||!tracking.valid||!VRBridge::ReadVault().valid||focus!=GetCurrentProcessId()||
       !NativeHelicopterKL2::Capture(image,player,Read,cabin)){walkTick=0;return false;}
    NativeCameraMath::CameraPose eye;
    if(!NativeCameraKL2::ReadMovementReference(player,eye)){
        ++cabinRejected;walkTick=0;
        if(vaultLog&&(!cabinWaitLogTick||now-cabinWaitLogTick>=2000)){cabinWaitLogTick=now;vaultLog("KL2 cabin walk waiting: owned original movement-camera reference is missing or stale.");}
        return true;
    }
    std::uint32_t carrierGeometry=0;NativeCameraMath::CameraPose carrierWorld;
    if(!NativeWeaponKL2Ownership::Read(cabin.carrier+4,carrierGeometry,Read)||
       !NativeCameraKL2Anchor::World(carrierGeometry,Read,carrierWorld)){++cabinRejected;walkTick=0;return true;}
    const auto seatInHeli=NativeHelicopterKL2::Local(carrierWorld,cabin.frame);
    // Seat-reference changes may move the native group to another cover.
    // Keep the user's position in the cabin instead of adding that move again.
    const bool sameCabin=walkCabin.player==cabin.player&&walkCabin.movement==cabin.movement&&
        walkCabin.geometry==cabin.geometry&&walkCabin.parent==cabin.parent&&walkCabin.carrier==cabin.carrier;
    const bool fresh=!walkTick||now-walkTick>250||!sameCabin||walkScene!=scene||walkOrigin!=tracking.recenterAck;
    const auto change=NativeCameraMath::Subtract(cabin.local.position,walkPosition);
    const bool nativeMoved=NativeCameraMath::Dot(change,change)>1.f&&NativeCameraMath::Dot(cabin.local.position,cabin.local.position)>1.f;
    if(fresh||nativeMoved){walkPosition=cabin.local.position;
        walkCabinPoint=NativeHelicopterKL2::CabinPoint(seatInHeli,walkPosition);
    }else if(!NativeHelicopterKL2::FloorLocal(seatInHeli,walkCabinPoint.x,walkCabinPoint.z,cabin.local.position.y,walkPosition)){
        ++cabinRejected;walkTick=0;return true;
    }
    if(fresh&&vaultLog){char message[256];std::snprintf(message,sizeof(message),"KL2 cabin walk: player=%08lx movement=%08lx parent=%08lx heli=%08lx seats=%u/%u; heli-local bounds X[-135,65] Z[-355,205] native units.",
        static_cast<unsigned long>(player),static_cast<unsigned long>(cabin.movement),static_cast<unsigned long>(cabin.parent),static_cast<unsigned long>(cabin.carrier),cabin.bones[0],cabin.bones[1]);vaultLog(message);}
    const float seconds=fresh?0.f:(std::min)(.05f,float(now-walkTick)*.001f);
    walkTick=now;walkScene=scene;walkOrigin=tracking.recenterAck;walkCabin=cabin;
    const auto held=[](int key){return (GetAsyncKeyState(key)&0x8000)!=0;};
    const float right=float(held('D'))-float(held('A')),forward=float(held('W'))-float(held('S'));
    std::uint32_t flags=0;Read(player+0x438,&flags,4);Vec3 next;
    if(!NativeHelicopterKL2::Walk(walkPosition,seatInHeli,cabin.frame.basis,eye,right,forward,seconds,100.f,(flags&0x400)!=0,next)){++cabinRejected;return true;}
    NativeHelicopterKL2::Cabin current;
    if(!NativeDualKL2::SimulationCallbackActive(player)||!NativeHelicopterKL2::Capture(image,player,Read,current)||!NativeHelicopterKL2::Same(cabin,current)){++cabinRejected;walkTick=0;return true;}
    if(NativeCameraMath::Dot(NativeCameraMath::Subtract(next,current.local.position),NativeCameraMath::Subtract(next,current.local.position))>.000001f){
        using SetPosition=void(__thiscall*)(void*,const Vec3*);
        reinterpret_cast<SetPosition>(image+0x2A5E20)(reinterpret_cast<void*>(player),&next);++cabinSteps;
    }
    walkPosition=next;walkCabinPoint=NativeHelicopterKL2::CabinPoint(seatInHeli,next);
    AcquireSRWLockExclusive(&motionLock);cabinState=cabin;cabinPosition=next;cabinTick=now;
    motionPlayer=player;motionMovement=cabin.movement;motionVtable=image+NativeHelicopterKL2::PassengerVtable;motionId=NativeHelicopterKL2::PassengerId;
    motionScene=stanceScene=scene;motionTick=stanceTick=now;covered=false;nativeCrouched=(flags&0x400)!=0;
    ReleaseSRWLockExclusive(&motionLock);return true;
}
}}
namespace NativeLocomotionKL2 {
bool Install(unsigned walk,unsigned crouch,unsigned run,LogCallback log){
    if(installed)return true;if(walk<100||walk>250||crouch<30||crouch>100||run<100||run>130)return false;
    wchar_t exe[MAX_PATH];char hash[65];GetModuleFileNameW(nullptr,exe,MAX_PATH);
    if(!HashSupportedGameFile(exe,hash))return false;image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const unsigned char signature[]={0x83,0xEC,0x0C,0xD9,0xEE,0x56,0x57,0xD9,0x54,0x24,0x10,0x8B,0xF9};
    unsigned char bytes[sizeof(signature)];std::uint32_t slot=0;
    if(!Read(image+0x44D790,bytes,sizeof(bytes))||std::memcmp(bytes,signature,sizeof(bytes))||
       !Read(image+0x7B56BC+0x74,&slot,4)||slot!=image+0x44D790)return false;
    const unsigned char integrator[]={0xD9,0xEE,0x83,0xEC,0x1C,0x53,0x56,0x57,0x8B,0xF9};
    if(!Read(image+0x371C70,bytes,sizeof(integrator))||std::memcmp(bytes,integrator,sizeof(integrator))||
       !Read(image+0x7B56BC+0x78,&slot,4)||slot!=image+0x371C70||
       !Read(image+0x7B5B6C+0x78,&slot,4)||slot!=image+0x371C70)return false;
    const unsigned char movementGetter[]={0x8B,0x81,0xB4,6,0,0,0xC3};
    const unsigned char movementId[]={0x8B,0x81,0xB4,6,0,0,0x8B,0x40,0x44,0xC3};
    if(!Read(image+0x231670,bytes,sizeof(movementGetter))||std::memcmp(bytes,movementGetter,sizeof(movementGetter))||
       !Read(image+0xCD950,bytes,sizeof(movementId))||std::memcmp(bytes,movementId,sizeof(movementId))||
       !Read(image+NativeWeaponKL2Ownership::kPlayerVtableRva+0x5DC,&slot,4)||slot!=image+0x231670||
       !Read(image+NativeWeaponKL2Ownership::kPlayerVtableRva+0x5D8,&slot,4)||slot!=image+0xCD950)return false;
    const unsigned char yawGetter[]={0x83,0xEC,0x0C,0x56,0x57,0x8B,0x7C,0x24,0x18,0x8B,0xF1};
    const unsigned char directionGetter[]={0x83,0xEC,8,0xD9,0x81,0x34,9,0,0,0x8B,0x44,0x24,0x0C};
    const unsigned char yawCall[]={0x8B,0x0B,0x8D,0x84,0x24,0x58,1,0,0,0x50,0xE8};
    const unsigned char directionCall[]={0x8B,0x11,0x8B,0x92,0xAC,5,0,0,0x8D,0x84,0x24,0xA4,0,0,0,0x50,0xFF,0xD2};
    const unsigned char facingGetter[]={0x83,0xEC,0x30,0x56,0x8B,0xF1,0x8B,0x86,0xD8,0x0B,0,0,0x85,0xC0};
    const unsigned char facingCall[]={0x8D,0x44,0x24,0x24,0xD9,0x5C,0x24,0x44,0x50,0xD9,0xEE,0x8B,0xCD,
        0xD9,0x54,0x24,0x28,0xD9,0x5C,0x24,0x2C,0xD9,0xE8,0xD9,0x5C,0x24,0x30,0xFF,0xD2};
    const unsigned char facingDispatch[]={0x8B,0x92,0xC0,5,0,0};
    unsigned char coverBytes[sizeof(facingCall)]{};std::int32_t relative=0;
    if(!Read(image+NativeLocomotionKL2Cover::kYawGetter,coverBytes,sizeof(yawGetter))||std::memcmp(coverBytes,yawGetter,sizeof(yawGetter))||
       !Read(image+NativeLocomotionKL2Cover::kDirectionGetter,coverBytes,sizeof(directionGetter))||std::memcmp(coverBytes,directionGetter,sizeof(directionGetter))||
       !Read(image+0x449759,coverBytes,sizeof(yawCall))||std::memcmp(coverBytes,yawCall,sizeof(yawCall))||
       !Read(image+0x449764,&relative,4)||image+0x449768+relative!=image+NativeLocomotionKL2Cover::kYawGetter||
       !Read(image+0x4497B8,coverBytes,sizeof(directionCall))||std::memcmp(coverBytes,directionCall,sizeof(directionCall))||
       !Read(image+NativeWeaponKL2Ownership::kPlayerVtableRva+0x5AC,&slot,4)||slot!=image+NativeLocomotionKL2Cover::kDirectionGetter||
       !Read(image+NativeLocomotionKL2Cover::kFacingGetter,coverBytes,sizeof(facingGetter))||std::memcmp(coverBytes,facingGetter,sizeof(facingGetter))||
       !Read(image+0x4F3DD,coverBytes,sizeof(facingCall))||std::memcmp(coverBytes,facingCall,sizeof(facingCall))||
       !Read(image+0x4F3CD,coverBytes,sizeof(facingDispatch))||std::memcmp(coverBytes,facingDispatch,sizeof(facingDispatch))||
       !Read(image+NativeWeaponKL2Ownership::kPlayerVtableRva+0x5C0,&slot,4)||slot!=image+NativeLocomotionKL2Cover::kFacingGetter)return false;
    const bool sharedRoot=NativeRootPoseKL2::producerImage.load(std::memory_order_acquire)==image;
    const bool direct=VaultProfile(sharedRoot);
    void* targets[]={reinterpret_cast<void*>(image+0x371C70),reinterpret_cast<void*>(image+0x44D790),
        reinterpret_cast<void*>(image+NativeLocomotionKL2Cover::kYawGetter),reinterpret_cast<void*>(image+NativeLocomotionKL2Cover::kDirectionGetter),
        reinterpret_cast<void*>(image+NativeLocomotionKL2Cover::kFacingGetter),
        reinterpret_cast<void*>(image+NativeVaultKL2::Contact),reinterpret_cast<void*>(image+NativeVaultKL2::GetBody),reinterpret_cast<void*>(image+NativeVaultKL2::GetGraph),reinterpret_cast<void*>(image+NativeVaultKL2::GetRoot)};
    void* hooks[]={reinterpret_cast<void*>(&IntegrateHook),reinterpret_cast<void*>(&MotionHook),reinterpret_cast<void*>(&CoverYawHook),reinterpret_cast<void*>(&CoverDirectionHook),reinterpret_cast<void*>(&CoverFacingHook),reinterpret_cast<void*>(&VaultContactHook),reinterpret_cast<void*>(&VaultBodyHook),reinterpret_cast<void*>(&VaultGraphHook),reinterpret_cast<void*>(&VaultRootHook)};
    void** originals[]={reinterpret_cast<void**>(&originalIntegrate),reinterpret_cast<void**>(&original),reinterpret_cast<void**>(&originalYaw),reinterpret_cast<void**>(&originalDirection),reinterpret_cast<void**>(&originalFacing),reinterpret_cast<void**>(&originalVaultContact),reinterpret_cast<void**>(&originalVaultBody),reinterpret_cast<void**>(&originalVaultGraph),reinterpret_cast<void**>(&originalVaultRoot)};
    const unsigned count=direct?(sharedRoot?8:9):5;
    unsigned created=0;for(;created<count;++created)if(MH_CreateHook(targets[created],hooks[created],originals[created])!=MH_OK)break;
    bool ok=created==count;
    if(ok)for(unsigned i=0;i<count;++i)if(MH_QueueEnableHook(targets[i])!=MH_OK){ok=false;break;}
    if(ok)ok=MH_ApplyQueued()==MH_OK;
    if(!ok){for(unsigned i=0;i<created;++i){MH_DisableHook(targets[i]);MH_RemoveHook(targets[i]);}return false;}
    cabinSetterProfile=NativeHelicopterKL2::SetterProfile(image,ProfileRead);
    walkPercent=walk;crouchPercent=crouch;runPercent=run;installed=true;
    vaultAvailable=direct;vaultLog=log;
    if(NativeRecoveryKL2::Profile(image,Read)&&NativeRecoveryKL2::ExecuteProfile(image,Read)){
        auto* commit=reinterpret_cast<void*>(image+NativeRecoveryKL2::Commit);
        auto* execute=reinterpret_cast<void*>(image+NativeRecoveryKL2::Execute);
        KL2RecoveryContinue=image+NativeRecoveryKL2::AfterExecute;
        const bool hasCommit=MH_CreateHook(commit,reinterpret_cast<void*>(&KL2RecoveryCommitHook),&KL2RecoveryCommitOriginal)==MH_OK;
        const bool hasExecute=hasCommit&&MH_CreateHook(execute,reinterpret_cast<void*>(&KL2RecoveryExecuteHook),&KL2RecoveryExecuteOriginal)==MH_OK;
        const bool ready=hasExecute&&MH_QueueEnableHook(commit)==MH_OK&&MH_QueueEnableHook(execute)==MH_OK&&MH_ApplyQueued()==MH_OK;
        if(!ready){
            if(hasExecute)MH_RemoveHook(execute);
            if(hasCommit)MH_RemoveHook(commit);
        }
        if(log)log(ready?"KL2 VR GetUp: native selection and animation both use ordinary recovery; B is read at the native wounded action.":"KL2 VR GetUp hooks unavailable; native recovery retained.");
    }
    if(log)log(cabinSetterProfile?"KL2 cabin walk: native local-position setter qualified through registered original hook bytes.":"KL2 cabin walk disabled: native local-position setter profile differs.");
    if(log)log(vaultAvailable?(sharedRoot?"KL2 direct vault: shared renderer root, native scanner and clearance verified.":"KL2 direct vault: native scanner, scoped candidate/contact and original clearance/action contracts verified."):"KL2 direct vault unavailable: native contracts differ; no action will be forced.");
    if(log)log("KL2 locomotion: owned BaseMove horizontal velocity scaled; cover candidate yaw/direction follow the fresh physical view only at the native scanner callers.");return true;
}
Stats Snapshot(){Stats s;s.installed=installed;s.walkApplied=walkApplied;s.crouchApplied=crouchApplied;s.runApplied=runApplied;
    s.vaultAvailable=vaultAvailable;s.vaultAttempts=vaultAttempts;s.vaultAccepted=vaultAccepted;s.vaultRejected=vaultRejected;
    s.rawSpeed=rawSpeed;s.scaledSpeed=scaledSpeed;
    s.coverYawApplied=coverYawApplied;s.coverDirectionApplied=coverDirectionApplied;s.coverFacingApplied=coverFacingApplied;s.coverDirectionRejected=coverDirectionRejected;
    const auto scene=NativeWeaponKL2::RecoilSceneGeneration();const auto now=GetTickCount();const bool active=NativeWeaponKL2::RecoilSceneActive();
    AcquireSRWLockShared(&motionLock);
    s.motionKnown=NativeLocomotionKL2Math::FreshFeedback(motionScene,scene,motionTick,now,active);
    s.cabinActive=active&&cabinTick&&now-cabinTick<150;s.cabinSteps=cabinSteps;s.cabinRejected=cabinRejected;
    s.cabinParent=cabinState.parent;s.cabinCarrier=cabinState.carrier;s.cabinPosition[0]=cabinPosition.x;s.cabinPosition[1]=cabinPosition.y;s.cabinPosition[2]=cabinPosition.z;
    s.covered=covered;s.stanceKnown=NativeLocomotionKL2Math::FreshFeedback(stanceScene,scene,stanceTick,now,active);
    s.crouched=nativeCrouched;s.player=motionPlayer;s.movement=motionMovement;s.movementVtable=motionVtable;s.movementId=motionId;
    ReleaseSRWLockShared(&motionLock);
    std::uint32_t current=0;std::uintptr_t currentPlayer=0;
    if((s.motionKnown||s.stanceKnown)&&(!NativeWeaponKL2Ownership::CurrentPlayer(image,Read,currentPlayer)||currentPlayer!=s.player||
       !Read(s.player+0x6B4,&current,4)||current!=s.movement))
        s.motionKnown=s.stanceKnown=s.cabinActive=false;
    return s;}
void SimulationTick(std::uintptr_t player){
    if(!installed||!NativeDualKL2::SimulationCallbackActive(player))return;
    RoomTick(player);
    if(CabinTick(player)||!vaultAvailable||!vaultMode)return;
    const auto input=VRBridge::ReadVault();const auto head=VRBridge::HeadPose();
    const auto scene=NativeWeaponKL2::RecoilSceneGeneration();const auto now=GetTickCount();
    DWORD focus=0;GetWindowThreadProcessId(GetForegroundWindow(),&focus);
    const bool valid=input.valid&&head.valid&&NativeWeaponKL2::RecoilSceneActive()&&focus==GetCurrentProcessId();
    const bool request=vaultEdge.Step(valid,input.pressed,scene,static_cast<std::uint32_t>(head.recenterAck),now);
    if(!valid)return;
    if(!request&&lastVaultQuery&&now-lastVaultQuery<125)return;
    lastVaultQuery=now;if(request)++vaultAttempts;
    const auto context=[&](){
        std::uintptr_t current=0,action=0;std::uint32_t flags=0;std::uint16_t shield=0;std::uint8_t reload=0,cover=0;
        std::uint32_t movement=0;NativeLocomotionKL2Ownership::State motion;
        const auto fresh=VRBridge::ReadVault();const auto origin=VRBridge::HeadPose();
        DWORD currentFocus=0;GetWindowThreadProcessId(GetForegroundWindow(),&currentFocus);
        return fresh.valid&&origin.valid&&origin.recenterAck==head.recenterAck&&currentFocus==GetCurrentProcessId()&&
            NativeDualKL2::SimulationCallbackActive(player)&&NativeWeaponKL2::RecoilSceneActive()&&scene==NativeWeaponKL2::RecoilSceneGeneration()&&
            NativeWeaponKL2Ownership::CurrentPlayer(image,Read,current)&&current==player&&
            NativeWeaponKL2Ownership::Read(player+0x6B4,movement,Read)&&
            NativeLocomotionKL2Ownership::Capture(image,player,movement,Read,motion)&&!motion.covered&&
            NativeWeaponKL2Ownership::Read(player+0x438,flags,Read)&&!(flags&0x800)&&
            NativeWeaponKL2Ownership::Read(player+0xA54,shield,Read)&&!(shield&2)&&
            NativeWeaponKL2Ownership::Read(player+0xD80,reload,Read)&&!reload&&
            NativeWeaponKL2Ownership::Read(player+0x2954,cover,Read)&&!cover&&
            !NativeReloadKL2::Active(player)&&!NativeReloadKL2::HandGripActive(player,0)&&!NativeReloadKL2::HandGripActive(player,1)&&
            NativeDualKL2Ownership::GameAction(image,player,false,Read,action);
    };
    const char* reason="context";bool accepted=false,available=false;
    std::uint32_t scanner=0,body=0,bodyFlags=0;alignas(16) std::uint32_t candidate[64]{};
    if(context()){
        using Predicate=bool(__thiscall*)(void*);
        using Scan=bool(__thiscall*)(void*,bool,void*);
        using Attempt=bool(__thiscall*)(void*,std::uintptr_t,bool);
        auto* actor=reinterpret_cast<void*>(player);
        reason="scanner";
        std::uint32_t scannerOwner=0,root=0,rootOwner=0;NativeCameraMath::CameraPose eye;
        float units=0;
        if(!NativeCameraKL2::ReadInteractionCentre(player,head.recenterAck,eye,units)||!NativeWeaponKL2Ownership::Read(player+4,root,Read)||!root||
           !NativeWeaponKL2Ownership::Read(root+0x60,rootOwner,Read)||rootOwner!=player)return;
        VaultScope scope(player,0,0,root,eye);
        if(NativeWeaponKL2Ownership::Read(player+0x2810,scanner,Read)&&
           NativeWeaponKL2Ownership::Read(scanner,scannerOwner,Read)&&scannerOwner==player&&
           reinterpret_cast<Scan>(image+NativeVaultKL2::Scan)(reinterpret_cast<void*>(scanner),true,candidate)&&
           candidate[0]&&candidate[1]<4096){
            std::uint32_t after=0,stance=0;NativeCameraMath::Vec3 edgeA{},edgeB{};
            reason="candidate";
            if(NativeWeaponKL2Ownership::Read(std::uintptr_t(candidate[0])+0x90+4*candidate[1],body,Read)&&body&&
               NativeWeaponKL2Ownership::Read(player+0x2810,after,Read)&&after==scanner&&
               NativeWeaponKL2Ownership::Read(body+0x3C,bodyFlags,Read)&&!(bodyFlags&0x1000)&&
               NativeWeaponKL2Ownership::Read(body+0xC,edgeA,Read)&&NativeWeaponKL2Ownership::Read(body+0x18,edgeB,Read)&&
               NativeCameraMath::Finite(edgeA)&&NativeCameraMath::Finite(edgeB)&&
               NativeWeaponKL2Ownership::Read(player+0x818,stance,Read)&&context()){
                reason="camera_facing";
                const auto segment=NativeCameraMath::Subtract(edgeB,edgeA);
                const auto closest=[&](){const auto delta=NativeCameraMath::Subtract(eye.position,edgeA);
                    const float length=segment.x*segment.x+segment.z*segment.z;
                    const float t=length>1e-5f?std::max(0.f,std::min(1.f,(delta.x*segment.x+delta.z*segment.z)/length)):0.f;
                    return NativeCameraMath::Add(edgeA,NativeCameraMath::Scale(segment,t));};
                if(NativeVaultKL2::Facing(eye,closest(),units)){
                    vaultBody=body;vaultGraph=candidate[0];reason="native_geometry";
                    available=reinterpret_cast<Predicate>(image+NativeVaultKL2::CanVault)(actor);
                    if(available&&request&&VRBridge::ReadVault().pressed){
                        accepted=reinterpret_cast<Attempt>(image+NativeVaultKL2::TryVault)(actor,body,(stance&0x400)!=0);
                        reason=accepted?"queued":"native_rejected";
                    }
                }
            }
        }
    }
    AcquireSRWLockExclusive(&vaultPromptLock);vaultPrompt=available&&!accepted?VaultPrompt{player,scene,static_cast<std::uint32_t>(head.recenterAck),now,head}:VaultPrompt{};ReleaseSRWLockExclusive(&vaultPromptLock);
    if(request){if(accepted)++vaultAccepted;else ++vaultRejected;}
    static thread_local const char* lastReason=nullptr;static thread_local DWORD lastQueryLog=0;
    if(vaultLog&&(request||(lastReason!=reason&&now-lastQueryLog>=1000))){char message[360];std::snprintf(message,sizeof(message),"Direct vault tick=%lu player=%08lX scene=%u inputTick=%lu action=%u available=%u result=%s scanner=%08X graph=%08X node=%u body=%08X flags=%08X.",
        now,static_cast<unsigned long>(player),scene,input.tick,unsigned(request),unsigned(available),reason,scanner,candidate[0],candidate[1],body,bodyFlags);vaultLog(message);lastReason=reason;lastQueryLog=now;}
}
bool VaultActionAvailable(std::uintptr_t player){
    VaultPrompt prompt;AcquireSRWLockShared(&vaultPromptLock);prompt=vaultPrompt;ReleaseSRWLockShared(&vaultPromptLock);
    const auto head=VRBridge::HeadPose();
    if(!vaultMode||!player||player!=prompt.player||!prompt.tick||GetTickCount()-prompt.tick>200||
       prompt.scene!=NativeWeaponKL2::RecoilSceneGeneration()||!NativeWeaponKL2::RecoilSceneActive()||
       !head.valid||static_cast<std::uint32_t>(head.recenterAck)!=prompt.reference||std::fabs(head.turnYaw-prompt.head.turnYaw)>.08f)return false;
    float dot=0,move=0;for(unsigned i=0;i<4;++i)dot+=head.orientation[i]*prompt.head.orientation[i];
    for(unsigned i=0;i<3;++i){const auto d=head.position[i]-prompt.head.position[i];move+=d*d;}
    return std::fabs(dot)>.995f&&move<.01f;
}
void SetVaultMode(bool enabled){vaultMode=enabled;}
bool RoomscaleEye(const RoomRequest& request,Vec3& offset,float* fade){
    if(!request.player||request.reference==UINT32_MAX||!NativeCameraMath::ValidatePose(request.base)||!NativeCameraMath::Finite(request.root))return false;
    Vec3 displacement;
    if(!NativeRoomscaleMath::Displacement(request.tracking,request.units,request.nativeCrouchMetres,displacement))return false;
    auto query=request;query.tracking=displacement;
    RoomCertificate c;AcquireSRWLockExclusive(&roomLock);roomRequest=query;c=roomCertificate;ReleaseSRWLockExclusive(&roomLock);++roomRequests;
    const auto now=GetTickCount();
    if(roomFadeScene!=request.scene||roomFadeReference!=request.reference||roomFadePlayer!=request.player||!roomFadeStart||roomViewTick==0||roomViewTick>now){
        roomFadeScene=request.scene;roomFadeReference=request.reference;roomFadePlayer=request.player;roomFadeStart=now;roomViewFade=0;
    }
    offset=NativeRoomscaleMath::TrackingWorld(request.base.basis,displacement,request.units);
    const auto eye=NativeCameraMath::Add(request.base.position,offset);
    const auto changed=NativeCameraMath::Subtract(eye,c.eye);
    // A freshly measured wall may limit horizontal eye travel. Other
    // obstructions, deep crossings and the moving cabin use the existing fade.
    const bool fresh=c.valid&&c.request.player==request.player&&c.request.scene==request.scene&&c.request.reference==request.reference&&
        c.request.units==request.units&&now-c.tick<=120&&NativeCameraMath::Dot(changed,changed)<=
            (c.surface.valid?.20f*.20f:.06f*.06f)*request.units*request.units;
    float target=0,side=0;unsigned reason=fresh?0u:4u;bool inside=false;
    Vec3 correction;
    if(fresh&&NativeHeadClearanceKL2Math::WallCorrection(c.surface,eye,request.units,correction)){
        offset=NativeCameraMath::Add(offset,correction);reason=6;
    }else if(now-roomFadeStart>=350&&fresh){
        if(!c.penetrated){target=(std::min)(.55f,c.fade);reason=target>0?1:0;}
        else{
            auto surface=c.surface;
            if(surface.valid&&surface.carrier){
                NativeHelicopterKL2::Cabin cabin;std::uint32_t geometry=0;NativeCameraMath::CameraPose currentFrame;
                if(!NativeHelicopterKL2::Capture(image,request.player,Read,cabin)||cabin.carrier!=surface.carrier||
                   !NativeWeaponKL2Ownership::Read(cabin.carrier+4,geometry,Read)||!NativeCameraKL2Anchor::World(geometry,Read,currentFrame))surface.valid=false;
                else{surface.point=NativeCameraMath::Add(currentFrame.position,NativeHelicopterKL2::WorldVector(currentFrame.basis,
                    NativeHelicopterKL2::LocalVector(surface.carrierFrame.basis,NativeCameraMath::Subtract(surface.point,surface.carrierFrame.position))));
                    surface.outward=NativeHelicopterKL2::WorldVector(currentFrame.basis,NativeHelicopterKL2::LocalVector(surface.carrierFrame.basis,surface.outward));}
            }
            inside=NativeHeadClearanceKL2Math::Behind(surface,eye,request.units,&side);
            target=inside?1.f:0.f;reason=!surface.valid?5u:inside?2u:3u;
        }
    }
    roomFadeSide=side;roomFadeError=std::sqrt(NativeCameraMath::Dot(changed,changed))/request.units;roomFadeTarget=target;roomFadeReason=reason;
    if(inside)roomViewFade=1;
    roomViewFade=NativeRoomscaleMath::Fade(roomViewFade,target,roomViewTick?float(now-roomViewTick)*.001f:0.f,14.f);
    roomViewTick=now;roomFade=roomViewFade;
    roomLean=std::sqrt(displacement.x*displacement.x+displacement.z*displacement.z);
    if(fade)*fade=roomViewFade;return true;
}
RoomFadeDiagnostic RoomFade(){return {roomFadeReason.load(),roomFadeSide.load(),roomFadeError.load(),roomFadeTarget.load()};}
RoomStats RoomscaleStats(){RoomStats s;s.requests=roomRequests;s.certificates=roomCertificates;s.blocked=roomBlocked;s.queries=roomQueries;
    s.motion=roomMotion;s.rejected=roomRejected;s.penetrated=roomPenetrated;s.leanMetres=roomLean;s.stepMetres=roomStep;s.fade=roomFade;return s;}
bool VaultInProgress(std::uintptr_t player){
    NativeAuthoredInteractionKL2::Snapshot action;
    return player&&NativeAuthoredInteractionKL2::Current(image,player,Read,action)&&action.kind==NativeAuthoredInteractionKL2::Kind::Vault;
}
}
