#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "render_read_kl2.hpp"
#include <atomic>
#include <cstring>
#include "MinHook.h"
#include "profile.hpp"
#include "hands_ipc.hpp"
#include "native_dual_kl2.hpp"
#include "hands_math.hpp"
#include "native_throwable_kl2.hpp"
#include "reload_parts_kl2.hpp"
#include "native_throwable_kl2_ownership.hpp"
#include "native_throwable_kl2_math.hpp"
#include "native_camera_kl2.hpp"
#include "native_weapon_kl2.hpp"
#include "vr_bridge.hpp"
#include "vr_inventory_kl2.hpp"
#include "vr_inventory_world_kl2.hpp"
#include "throwable_grip_kl2.hpp"
#include "weapon_hands/hand_transfer.hpp"
#include "weapon_hands/grip_pose.hpp"

namespace NativeThrowableKL2 { namespace {
using namespace NativeCameraMath;
namespace O=NativeThrowableKL2Ownership;
namespace W=NativeWeaponKL2Ownership;
using Launch=void(__thiscall*)(void*,const Vec3*,void*,float);
using Position=void(__thiscall*)(void*,const Vec3*);
using CarryPose=std::uintptr_t(__thiscall*)(void*,const Basis*,const Vec3*);
using PhysicsPose=NativeThrowableKL2Math::PhysicsPose;
using SetPhysicsPose=void(__thiscall*)(void*,const PhysicsPose*);
CarryPose originalCarryPose=nullptr;
Launch originalLaunch=nullptr;
SetPhysicsPose originalPhysicsPose=nullptr;
std::uintptr_t image=0;
const Kl2NativeStartLayout::Layout* nativeLayout=&Kl2NativeStartLayout::Standard;
SRWLOCK stateLock=SRWLOCK_INIT;
Stats stats;AnimationStats animation;
std::atomic<bool> installed{false},throwAnimationProfile{false};
struct HeldVisual {
    O::Snapshot source{};CameraPose socket{};unsigned side=2;float units=0;
    bool valid=false;
};
HeldVisual heldVisual;
bool directProfile=false;
ThrowableGripKL2::State gripState;
ThrowableGripKL2::State Gesture(const O::Snapshot& source){
    AcquireSRWLockShared(&stateLock);auto state=gripState;ReleaseSRWLockShared(&stateLock);
    if(!state.Matches(source.player,source.item,NativeWeaponKL2::RecoilSceneGeneration(),
                      VRBridge::RecenterAck(),GetTickCount()))return {};
    return state;
}
unsigned Side(const O::Snapshot& source){
    const auto hand=Gesture(source).hand;
    return hand<2?hand:1;
}
HeldVisual directVisual[2]{};
struct HeldCache {std::uint64_t generation=UINT64_MAX;std::uintptr_t player=0;bool okay=false;O::Snapshot source{};HeldVisual visual[2]{};};
thread_local HeldCache heldCache;
struct PhysicsRelease {
    O::Snapshot source{};
    std::uintptr_t body=0;
    std::uint32_t scene=0,tick=0;
    PhysicsPose pose{};
};
thread_local PhysicsRelease physicsRelease;
bool ReadSpan(std::uintptr_t at,void* out,std::size_t bytes){
    return W::Address(at,bytes)&&RenderReadKL2::Read(RenderReadKL2::Scene,at,out,bytes);
}
template<class T> bool Read(std::uintptr_t at,T& out){return ReadSpan(at,&out,sizeof(out));}
bool ThrowSource(std::uintptr_t player,O::Snapshot& output){
    if(!installed||!throwAnimationProfile||!player||!NativeWeaponKL2::RecoilSceneActive())return false;
    // Cheap negative path. The expensive owned component/item walk is only
    // needed for a typed current ThrowObject, not ordinary firearm frames.
    std::uint32_t manager=0,action=0,vt=0;
    return Read(player+0x19C,manager)&&manager&&Read(manager+4,action)&&action&&Read(action,vt)&&
        vt==image+nativeLayout->throwable.actionType&&O::Capture(image,player,ReadSpan,output,true,*nativeLayout);
}
bool CaptureCarried(std::uintptr_t player,O::Snapshot& output){
    O::Snapshot action;
    if(ThrowSource(player,action)){if(!O::PreRelease(action,ReadSpan))return false;output=action;return true;}
    std::uint32_t item=0;return Read(player+0x2D48,item)&&item&&O::Capture(image,player,ReadSpan,output,false,*nativeLayout);
}
std::uintptr_t __fastcall CarryPoseHook(void* item,void*,const Basis* nativeRotation,const Vec3* nativePosition){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    const auto passthrough=[&](){return originalCarryPose(item,nativeRotation,nativePosition);};
    const bool throwCaller=throwAnimationProfile&&(caller==image+nativeLayout->throwable.windupCall+5||caller==image+nativeLayout->throwable.releaseCall+5);
    if((caller!=image+nativeLayout->throwable.carryCall+5&&!throwCaller)||!NativeWeaponKL2::RecoilSceneActive())return passthrough();
    std::uintptr_t player=0;O::Snapshot source,checked;NativeHandsKL2::VisualFrame frame;CameraPose authored,socket;
    const auto reject=[&](){AcquireSRWLockExclusive(&stateLock);++stats.carryRejected;ReleaseSRWLockExclusive(&stateLock);return passthrough();};
    if(!W::CurrentPlayer(image,ReadSpan,player,nativeLayout->player)||!CaptureCarried(player,source)||
       source.item!=reinterpret_cast<std::uintptr_t>(item)||(throwCaller&&!source.action))return passthrough();
    const auto side=Side(source);
    if(!NativeHandsKL2::SnapshotVisual(frame)||frame.player!=player||!frame.active[side]||!frame.availableForMesh[side]||
       !frame.attachmentValid[1]||!HandsIPC::Fresh(GetTickCount(),frame.inputTick)||
       !Read(source.component+0x60,authored.position)||!Read(source.component+0x6C,authored.basis)||
       !NativeThrowableKL2Math::AuthoredSocket(frame.rawWrist[1],frame.rawAttachment[1],authored,frame.unitsPerMetre,socket))return reject();
    const auto target=NativeHandTransfer::Item(frame.finalWrist[side],socket,side,1);
    if(!ValidatePose(target,.05f)||!CaptureCarried(player,checked)||!O::Same(source,checked))return reject();
    // Run the native carry setter in its actual gameplay update, BEFORE scene
    // visibility collection. Its own root/bounds/kinematic update now follows
    // the VR hand, so late WORLD remapping cannot leave the old bounds behind.
    const auto result=originalCarryPose(item,&target.basis,&target.position);
    HeldVisual visual;AcquireSRWLockShared(&stateLock);visual=heldVisual;ReleaseSRWLockShared(&stateLock);
    if(!O::Same(visual.source,source)||visual.units!=frame.unitsPerMetre)visual={};
    visual.source=source;visual.socket=socket;visual.side=side;visual.units=frame.unitsPerMetre;visual.valid=true;
    AcquireSRWLockExclusive(&stateLock);heldVisual=visual;++stats.carryTracked;ReleaseSRWLockExclusive(&stateLock);
    return result;
}
void __fastcall PhysicsPoseHook(void* body,void*,const PhysicsPose* transform){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    if((caller==image+nativeLayout->throwable.initialPoseCall+5||caller==image+nativeLayout->throwable.releasePoseCall+5)&&NativeWeaponKL2::RecoilSceneActive()){
        std::uintptr_t player=0;std::uint32_t ownedBody=0;PhysicsRelease next;
        if(W::CurrentPlayer(image,ReadSpan,player,nativeLayout->player)&&ThrowSource(player,next.source)&&O::PreRelease(next.source,ReadSpan)&&
           Read(next.source.item+0x78,ownedBody)&&ownedBody==reinterpret_cast<std::uintptr_t>(body)&&
           Read(reinterpret_cast<std::uintptr_t>(transform),next.pose)){
            next.body=ownedBody;next.scene=NativeWeaponKL2::RecoilSceneGeneration();next.tick=GetTickCount();
            physicsRelease=next;
        }
    }
    originalPhysicsPose(body,transform);
}
void __fastcall LaunchHook(void* component,void*,const Vec3* nativeDirection,void* actor,float angular){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    // This is the real ThrowObject launch, not the generic drop/cleanup path,
    // scripted/NPC grenade toss, or the later animation cleanup release.
    O::Snapshot source;
    const auto player=reinterpret_cast<std::uintptr_t>(actor);
    if(caller!=image+nativeLayout->throwable.launchCall+5||!NativeWeaponKL2::RecoilSceneActive()||
       !O::Capture(image,player,ReadSpan,source,true,*nativeLayout)||source.component!=reinterpret_cast<std::uintptr_t>(component)){
        originalLaunch(component,nativeDirection,actor,angular);return;
    }
    const auto gesture=Gesture(source);
    const bool physical=gesture.hand<2&&gesture.released;
    const auto side=physical?gesture.hand:1u;
    auto physics=physicsRelease;physicsRelease={};
    Vec3 native{},direction;
    const auto now=GetTickCount();
    const auto reference=VRBridge::RecenterAck();
    const auto scene=NativeWeaponKL2::RecoilSceneGeneration();
    CameraPose centre,authored,socket;float units=0;O::Snapshot checked;NativeHandsKL2::VisualFrame frame;
    std::uint32_t currentBody=0;
    const auto ready=[&]{
        return physics.body&&physics.scene==scene&&HandsIPC::Fresh(now,physics.tick)&&
            physics.source.action==source.action&&physics.source.manager==source.manager&&O::Same(physics.source,source)&&
            VRBridge::Ready()&&NativeCameraKL2::ReadInteractionCentre(player,reference,centre,units)&&
            NativeHandsKL2::SnapshotVisual(frame)&&frame.player==player&&frame.recenterAck==static_cast<std::uint32_t>(reference)&&
            frame.unitsPerMetre==units&&frame.active[side]&&frame.availableForMesh[side]&&frame.attachmentValid[1]&&
            HandsIPC::Fresh(GetTickCount(),frame.inputTick)&&
            Read(source.component+0x60,authored.position)&&Read(source.component+0x6C,authored.basis)&&
            NativeThrowableKL2Math::AuthoredSocket(frame.rawWrist[1],frame.rawAttachment[1],authored,units,socket)&&
            Read(reinterpret_cast<std::uintptr_t>(nativeDirection),native);
    };
    const bool qualified=ready();
    const auto target=qualified?NativeHandTransfer::Item(physical?gesture.wrist:frame.finalWrist[side],socket,side,1):CameraPose{};
    if(physical){
        // The engine still owns launch, collision, angular motion and damage.
        // Supply a matching initial direction even before the velocity write.
        const float speed=std::sqrt(Dot(gesture.velocity,gesture.velocity));
        direction=speed>.01f?Scale(gesture.velocity,1.f/speed):Vec3{};
    }
    if(!qualified||!ValidatePose(target,.05f)||(!physical&&!NativeThrowableKL2Math::ThrowFromHand(native,centre,target.position,units,direction))||
       !NativeThrowableKL2Math::ReleasePose(target,physics.pose)||!O::Capture(image,player,ReadSpan,checked,true,*nativeLayout)||
       !O::Same(checked,source)||checked.action!=source.action||checked.manager!=source.manager||
       !Read(source.item+0x78,currentBody)||currentBody!=physics.body||
       scene!=NativeWeaponKL2::RecoilSceneGeneration()||reference!=VRBridge::RecenterAck()){
        AcquireSRWLockExclusive(&stateLock);++stats.throwsRejected;ReleaseSRWLockExclusive(&stateLock);
        originalLaunch(component,nativeDirection,actor,angular);return;
    }
    // The action writes a separate Havok transform before applying velocity.
    // Move both the entity and that exact body to the rendered hand socket.
    reinterpret_cast<Position>(source.setPosition)(reinterpret_cast<void*>(source.item),&target.position);
    originalPhysicsPose(reinterpret_cast<void*>(physics.body),&physics.pose);
    originalLaunch(component,&direction,actor,angular);
    bool applied=false;
    // The verified launch routine uses the +A0 motion object's +3C
    // velocity setter. Recheck the exact released body after native launch.
    std::uint32_t motion=0,speedFn=0,owner=0;
    if(physical&&nativeLayout==&Kl2NativeStartLayout::Standard&&
       Read(source.item+0x78,currentBody)&&currentBody==physics.body&&
       Read(source.component+0x24,owner)&&owner==source.item&&
       Read(currentBody+0xa0,motion)&&Read(motion+0x3c,speedFn)&&speedFn==image+0x6068c0){
        using Speed=void(__thiscall*)(void*,const float*);
        alignas(16) const float velocity[]={gesture.velocity.x,gesture.velocity.y,gesture.velocity.z,0};
        reinterpret_cast<Speed>(speedFn)(reinterpret_cast<void*>(currentBody+0xa0),velocity);
        applied=true;
    }
    AcquireSRWLockExclusive(&stateLock);++stats.throwsTracked;
    if(applied)++stats.gestureThrows;
    stats.item=source.item;stats.component=source.component;stats.hand=side;
    std::memcpy(stats.origin,&target.position,sizeof(stats.origin));std::memcpy(stats.direction,&direction,sizeof(stats.direction));
    if(O::Same(heldVisual.source,source))heldVisual={};
    ReleaseSRWLockExclusive(&stateLock);
}
}}
namespace NativeThrowableKL2 {
namespace {
struct DirectCarry {
    O::Snapshot source{};
    unsigned side=2;
    std::uint32_t scene=0,ack=0,last=0;
    CameraPose socket{};
    std::uint32_t body=0;
    float units=0;
    Vec3 centre{};
    bool fitted=false,modelFitted=false;
};
thread_local DirectCarry direct[2];
namespace T=NativeThrowableKL2Math;
struct HandleMesh { O::Snapshot source{};T::Portable model{};CameraPose local{}; };
HandleMesh handleMesh[2]; // stateLock, only used for nested render geometry
T::Portable PortableModel(std::uintptr_t geometry){
    std::uint32_t id=0,resource=0,type=0;
    Vec3 low{},high{};
    if(!Read(geometry+0x68,id)||!ReloadPartsKL2::Handle(image,id,ReadSpan,resource)||
       !Read(resource,type)||type!=0x70100||!Read(resource+32,low)||!Read(resource+44,high))
        return T::Portable::Other;
    return T::Model(low,high);
}
bool Motion(std::uintptr_t item,std::uint32_t& body){
    std::uint32_t vt=0,fn=0;
    return Read(item+0x78,body)&&body&&Read(body+0xa0,vt)&&vt&&
        Read(vt+0x3c,fn)&&fn==image+0x6068c0;
}
// Observe the released world object only while its original body is live.
struct Released {
    O::Snapshot source{};
    std::uint32_t scene=0,body=0,tick=0,last=0;
    Vec3 origin{};
    void Observe(std::uintptr_t player){
        if(!body)return;
        const auto now=GetTickCount();
        if(now-last<25)return;
        last=now;
        std::uint32_t root=0,owner=0,part=0,current=0;
        Basis axes;Vec3 pos;
        if(now-tick>1500||player!=source.player||scene!=NativeWeaponKL2::RecoilSceneGeneration()||
           !Read(source.item+4,root)||root!=source.root||!Read(root+0x60,owner)||owner!=source.item||
           !Read(source.item+0x64,part)||part!=source.component||!Read(part+0x24,owner)||owner!=source.item||
           !Read(part+0x9c,owner)||owner||!Motion(source.item,current)||current!=body||
           !VrInventoryWorldKL2::Detail::WorldPose(root,axes,pos)){
            *this={};return;
        }
        const auto delta=Subtract(pos,origin);
        const float travel=.01f*std::sqrt(Dot(delta,delta));
        if(!(travel<40.f)){*this={};return;}
        AcquireSRWLockExclusive(&stateLock);
        if(stats.item==source.item){
            stats.travelMetres=(std::max)(stats.travelMetres,travel);
            stats.horizontalMetres=(std::max)(stats.horizontalMetres,.01f*std::sqrt(delta.x*delta.x+delta.z*delta.z));
        }
        ReleaseSRWLockExclusive(&stateLock);
    }
};
thread_local Released released[2];
void MoveBody(std::uint32_t body,const Vec3& position){
    using Set=void(__thiscall*)(void*,const float*);
    alignas(16) const float point[]={position.x*.01f,position.y*.01f,position.z*.01f,0};
    reinterpret_cast<Set>(image+0x5fe840)(reinterpret_cast<void*>(body),point);
}
bool OwnedComponent(const O::Snapshot& source,O::Snapshot& live){
    return source.item&&O::Capture(image,source.player,ReadSpan,live,false,*nativeLayout,source.item)&&O::Same(source,live);
}
void PublishDirect(unsigned hand){
    const auto& d=direct[hand];
    AcquireSRWLockExclusive(&stateLock);
    directVisual[hand]={d.source,d.socket,d.side,d.units,d.side==hand};
    if(!O::Same(d.source,handleMesh[hand].source))handleMesh[hand]={};
    stats.carried[hand]=d.source.item;
    stats.heldMask=(stats.carried[0]?1u:0u)|(stats.carried[1]?2u:0u);
    ReleaseSRWLockExclusive(&stateLock);
}
}
bool TryTake(std::uintptr_t player,unsigned side,const NativeHandsKL2::VisualFrame& frame,const CameraPose& wrist,std::uint32_t item,std::uint32_t component){
    auto reject=[](unsigned reason){
        AcquireSRWLockExclusive(&stateLock);++stats.takeAttempts;stats.takeReject=reason;ReleaseSRWLockExclusive(&stateLock);
        return false;
    };
    if(!installed||!directProfile||side>1||direct[side].source.item||!NativeDualKL2::SimulationCallbackActive(player)||
       !VrInventoryKL2::Enabled()||!NativeWeaponKL2::RecoilSceneActive()||
       frame.player!=player||!frame.tracked[side]||!frame.controllerValid[side]||!frame.attachmentValid[1]||
       frame.recenterAck!=static_cast<std::uint32_t>(VRBridge::RecenterAck())||!HandsIPC::Fresh(GetTickCount(),frame.inputTick))return reject(1);
    O::Snapshot offered,checked;CameraPose authored,socket;std::uint32_t body=0;
    if(!O::Loose(image,player,item,ReadSpan,offered)||offered.component!=component||offered.item==direct[1-side].source.item)return reject(2);
    if(!Motion(offered.item,body))return reject(3);
    if(!Read(offered.component+0x60,authored.position)||!Read(offered.component+0x6c,authored.basis))return reject(4);
    if(!NativeThrowableKL2Math::AuthoredSocket(frame.rawWrist[1],frame.rawAttachment[1],authored,frame.unitsPerMetre,socket))return reject(5);
    // The authored attachment assumes the scripted hanging carry. Bring
    // the handle to the tracked palm once, in the canonical wrist space.
    // The identical socket drives physics, strikes, rendering and release.
    const auto handle=NativeWeaponKL2Math::ToLocal(frame.rawWrist[1],frame.rawAttachment[1]).position;
    const auto palm=frame.palmValid[side]?frame.palmLocal[side].position:Vec3{.1f*frame.unitsPerMetre,0,0};
    const auto centre=NativeThrowableKL2Math::HandleCentre(side,palm,nullptr,frame.unitsPerMetre);
    socket=NativeThrowableKL2Math::HandleCarry(socket,frame.unitsPerMetre,&handle,&centre);
    const CameraPose identity{{{0,0,1},{0,1,0},{1,0,0}},{}};
    const bool fitted=T::SeatPortable(socket,centre,PortableModel(offered.root),identity);
    const auto target=NativeHandTransfer::Item(wrist,socket,side,1);
    if(!ValidatePose(target,.05f)||!O::Loose(image,player,item,ReadSpan,checked)||!O::Same(offered,checked))return reject(6);
    // Invoke only the component part of PickupExplosive. The actor-level
    // wrapper stows the gun and replaces the single scripted carry slot.
    using Attach=void(__thiscall*)(void*,void*);
    reinterpret_cast<Attach>(image+0x2437e0)(reinterpret_cast<void*>(offered.component),reinterpret_cast<void*>(player));
    if(!OwnedComponent(offered,checked))return reject(7);
    direct[side]={checked,side,NativeWeaponKL2::RecoilSceneGeneration(),frame.recenterAck,GetTickCount(),socket,body,frame.unitsPerMetre,centre,false,fitted};
    PublishDirect(side);
    originalCarryPose(reinterpret_cast<void*>(checked.item),&target.basis,&target.position);
    std::uint32_t current=0;
    if(Motion(checked.item,current)&&current==body)MoveBody(body,target.position);
    AcquireSRWLockExclusive(&stateLock);++stats.directTakes;++stats.takeAttempts;stats.takeReject=0;stats.hand=side;stats.item=checked.item;
    ReleaseSRWLockExclusive(&stateLock);
    return true;
}
Pair CurrentCarry(std::uintptr_t player){
    Pair pair;
    for(unsigned h=0;h<2;++h){
        const auto& d=direct[h];
        if(d.side!=h||d.source.player!=player||d.scene!=NativeWeaponKL2::RecoilSceneGeneration())continue;
        pair.hand[h]={h,d.source.item,d.source.component,d.socket};
    }
    return pair;
}
static void AdvanceCarry(std::uintptr_t player,unsigned hand,const HandsIPC::Frame& input,
                         const HandsIPC::Releases& releases,const NativeHandsKL2::VisualFrame& frame){
    auto& d=direct[hand];
    if(d.side!=hand)return;
    O::Snapshot owned;
    std::uint32_t body=0;
    if(d.source.player!=player||!OwnedComponent(d.source,owned)||!Motion(owned.item,body)||body!=d.body){
        d={};PublishDirect(hand);return;
    }
    const auto now=GetTickCount();
    const auto scene=NativeWeaponKL2::RecoilSceneGeneration();
    const bool interrupted=now-d.last>150||d.ack!=input.recenterAck||d.scene!=scene;
    if(frame.player!=player||frame.recenterAck!=input.recenterAck||!frame.controllerValid[hand]||
       !frame.tracked[hand]||!HandsIPC::Fresh(now,frame.inputTick)||!HandsMath::ValidPose(input.hands[hand])||
       !std::isfinite(input.grip[hand])||input.grip[hand]<0||!NativeWeaponKL2::RecoilSceneActive())return;
    const bool hold=input.grip[hand]>ThrowMotion::Release&&d.scene==scene;
    const auto release=GripPose::Resolve(frame,hand,input,hold||interrupted?HandsIPC::ReleaseSample{}:releases.side[hand]);
    if(hold&&!d.modelFitted){
        AcquireSRWLockShared(&stateLock);const auto mesh=handleMesh[hand];ReleaseSRWLockShared(&stateLock);
        if(O::Same(d.source,mesh.source)&&T::SeatPortable(d.socket,d.centre,mesh.model,mesh.local)){
            d.modelFitted=true;
            PublishDirect(hand);
        }
    }
    if(hold&&!d.fitted&&frame.handleValid[hand]&&frame.palmValid[hand]){
        const auto centre=NativeThrowableKL2Math::HandleCentre(hand,frame.palmLocal[hand].position,&frame.handleCentre[hand],d.units);
        d.socket.position=Add(d.socket.position,Subtract(centre,d.centre));
        d.centre=centre;d.fitted=true;
        PublishDirect(hand);
    }
    const auto target=NativeHandTransfer::Item(release.wrist,d.socket,hand,1);
    if(!ValidatePose(target,.05f))return;
    d.last=now;d.ack=input.recenterAck;
    originalCarryPose(reinterpret_cast<void*>(owned.item),&target.basis,&target.position);
    std::uint32_t current=0,owner=0,part=0;
    if(!Motion(owned.item,current)||current!=body)return;
    MoveBody(body,target.position);
    if(hold){
        AcquireSRWLockExclusive(&stateLock);++stats.carryTracked;ReleaseSRWLockExclusive(&stateLock);
        return;
    }
    O::Snapshot final;
    if(!OwnedComponent(owned,final))return;
    // Same component launch as Drop, without its unrelated changes to
    // the actor's carry flags, weapon or the other hand.
    const auto velocity=NativeThrowableKL2Math::PortableLaunch(release.velocity);
    originalLaunch(reinterpret_cast<void*>(owned.component),&velocity,reinterpret_cast<void*>(player),0.f);
    if(!Read(owned.component+0x9c,owner)||owner==player)return;
    d={};PublishDirect(hand);
    if(owner||!Read(owned.item+0x64,part)||part!=owned.component||!Read(part+0x24,owner)||owner!=owned.item||
       !Motion(owned.item,current)||current!=body)return;
    VrInventoryWorldKL2::ObservePortableGroup(owned.component,body,true);
    PhysicsPose launchPose{};
    if(!NativeThrowableKL2Math::ReleasePose(target,launchPose))return;
    originalCarryPose(reinterpret_cast<void*>(owned.item),&target.basis,&target.position);
    if(!Motion(owned.item,current)||current!=body)return;
    originalPhysicsPose(reinterpret_cast<void*>(body),&launchPose);
    if(!Motion(owned.item,current)||current!=body)return;
    using Speed=void(__thiscall*)(void*,const float*);
    alignas(16) const float speed[]={velocity.x,velocity.y,velocity.z,0};
    reinterpret_cast<Speed>(image+0x6068c0)(reinterpret_cast<void*>(body+0xa0),speed);
    released[hand]={owned,scene,body,now,now,target.position};
    AcquireSRWLockExclusive(&stateLock);
    stats.travelMetres=stats.horizontalMetres=0;
    stats.releaseCaptured=release.captured;stats.launchSpeed=std::sqrt(Dot(velocity,velocity));
    ++stats.releaseCount[hand];++stats.throwsTracked;++stats.gestureThrows;
    stats.hand=hand;stats.item=owned.item;stats.component=owned.component;
    std::memcpy(stats.origin,&target.position,sizeof(stats.origin));std::memcpy(stats.direction,&velocity,sizeof(stats.direction));
    ReleaseSRWLockExclusive(&stateLock);
}
void CarryTick(std::uintptr_t player,const HandsIPC::Frame& input,const HandsIPC::Releases& releases){
    if(!directProfile||!NativeDualKL2::SimulationCallbackActive(player))return;
    for(auto& flight:released)flight.Observe(player);
    std::uint32_t action=0;
    if(player&&Read(player+0xcfc,action)&&action==17){
        O::Snapshot offered;std::uint32_t body=0;
        if(O::Offered(image,player,ReadSpan,offered)&&Motion(offered.item,body))
            VrInventoryWorldKL2::ObservePortableGroup(offered.component,body,false);
    }
    if(direct[0].side>1&&direct[1].side>1)return;
    NativeHandsKL2::VisualFrame frame;
    if(!NativeHandsKL2::SnapshotVisual(frame))return;
    for(unsigned h=0;h<2;++h)AdvanceCarry(player,h,input,releases,frame);
}
Interaction GripAction(std::uintptr_t player){
    if(installed&&directProfile&&VrInventoryKL2::Enabled()){
        std::uint32_t action=0,family=0,carried=0;
        const bool reserve=player&&Read(player+0xcfc,action)&&Read(player+0xd04,family)&&
            Read(player+0x2d48,carried)&&(carried||(action==17&&family==3)||(action==10&&!family));
        return {reserve,false};
    }
    static ThrowableGripKL2::State state;
    ThrowableGripKL2::Input in;
    const auto publish=[&](bool reserved){
        const bool pulse=state.Step(in);
        AcquireSRWLockExclusive(&stateLock);gripState=state;ReleaseSRWLockExclusive(&stateLock);
        return Interaction{reserved,pulse&&reserved};
    };
    if(!player||!installed||!VrInventoryKL2::Enabled()||!NativeWeaponKL2::RecoilSceneActive())
        return publish(false);
    std::uint32_t action=0,family=0,carry=0;
    if(!Read(player+0xcfc,action)||!Read(player+0xd04,family)||!Read(player+0x2d48,carry))return publish(false);
    // GOG 150954 offers PickupExplosive (17,3). 14E7B0 offers
    // ThrowObject (10,0). Weapon pickups, doors and QTEs keep their paths.
    in.offer=action==17&&family==3;
    in.canThrow=action==10&&family==0;
    const bool reserved=in.offer||in.canThrow||carry;
    NativeHandsKL2::VisualFrame frame;
    in.now=GetTickCount();in.player=player;in.scene=NativeWeaponKL2::RecoilSceneGeneration();in.ack=VRBridge::RecenterAck();
    O::Snapshot source;
    if(carry||state.item){
        in.throwing=ThrowSource(player,source);
        if(in.throwing||(carry&&O::Capture(image,player,ReadSpan,source,false,*nativeLayout)))in.item=source.item;
    }
    if(!NativeHandsKL2::SnapshotVisual(frame)||frame.player!=player||frame.recenterAck!=in.ack||
       !HandsIPC::Fresh(in.now,frame.inputTick))return publish(reserved);
    if(in.offer){
        const auto v=VrInventoryKL2::Snapshot();
        if(v.player==player&&in.now-v.tick<=120)in.free=v.freeHands;
    }
    for(unsigned h=0;h<2;++h){
        in.tracked[h]=frame.controllerValid[h]&&frame.tracked[h];
        in.grip[h]=frame.grip[h];in.wrist[h]=frame.finalWrist[h];
        in.velocity[h]=frame.linearVelocity[h];in.moving[h]=frame.velocityValid[h];
    }
    return publish(reserved);
}
bool Install(LogCallback log){
    if(installed.load())return true;
    wchar_t exe[MAX_PATH]{};ExecutableIdentity identity;
    const DWORD length=GetModuleFileNameW(nullptr,exe,MAX_PATH);
    if(!length||length>=MAX_PATH||!InspectExecutable(exe,identity))return false;
    const auto* layout=Kl2NativeStartLayout::Find(identity);
    if(!layout)return false;
    image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const auto readRva=[](std::uint32_t rva,void* out,std::size_t count){return ReadSpan(image+rva,out,count);};
    const auto& profile=layout->throwable;
    if(!O::Sites(readRva,static_cast<std::uint32_t>(image),profile))return false;
    nativeLayout=layout;
    directProfile=layout==&Kl2NativeStartLayout::Standard&&O::DirectSites(readRva);
    throwAnimationProfile=true;
    void* targets[]={reinterpret_cast<void*>(image+profile.launch),reinterpret_cast<void*>(image+profile.carry),reinterpret_cast<void*>(image+profile.physics)};
    void* detours[]={reinterpret_cast<void*>(&LaunchHook),reinterpret_cast<void*>(&CarryPoseHook),reinterpret_cast<void*>(&PhysicsPoseHook)};
    void** originals[]={reinterpret_cast<void**>(&originalLaunch),reinterpret_cast<void**>(&originalCarryPose),reinterpret_cast<void**>(&originalPhysicsPose)};
    unsigned created=0;bool okay=true;
    for(;created<3;++created)if(MH_CreateHook(targets[created],detours[created],originals[created])!=MH_OK){okay=false;break;}
    if(okay)for(unsigned i=0;i<3;++i)if(MH_QueueEnableHook(targets[i])!=MH_OK){okay=false;break;}
    if(okay)okay=MH_ApplyQueued()==MH_OK;
    if(!okay){for(unsigned i=0;i<created;++i){MH_DisableHook(targets[i]);MH_RemoveHook(targets[i]);}return false;}
    AcquireSRWLockExclusive(&stateLock);stats.installed=true;stats.directProfile=directProfile;ReleaseSRWLockExclusive(&stateLock);
    installed.store(true);
    if(log)log("KL2 throwable: owned carry and Havok release share the tracked hand socket; physical grip captures the release velocity.");
    return true;
}
bool Transform(std::uintptr_t player,std::uint64_t generation,std::uintptr_t entry,std::uintptr_t geometry,
               const CameraPose* sourcePose,CameraPose& output){
    if(!Holding(player,generation))return false;
    const auto& cache=heldCache;thread_local W::NegativeMeshCache negatives;
    const auto& second=cache.visual[1];
    const W::Held key{player,{cache.source.item,second.source.item}};
    if(negatives.Contains(geometry,generation,key))return false;
    const auto* active=&cache.visual[0];
    if(!O::Child(geometry,cache.source,ReadSpan)){
        if(!second.valid||!O::Child(geometry,second.source,ReadSpan)){negatives.Reject(geometry,generation,key);return false;}
        active=&second;
    }
    const auto capture=[&](O::Snapshot& result){
        return active->valid?OwnedComponent(active->source,result):
                CaptureCarried(player,result)&&O::Same(result,cache.source);
    };
    NativeHandsKL2::VisualFrame frame;O::Snapshot current;CameraPose raw;
    const auto reject=[](unsigned reason){AcquireSRWLockExclusive(&stateLock);++stats.renderRejected;
        stats.lastRenderReject=reason;if(reason<9)++stats.renderReasons[reason];ReleaseSRWLockExclusive(&stateLock);return false;};
    if(!NativeHandsKL2::SnapshotDrawVisual(frame)||frame.player!=player||!capture(current)||!Read(reinterpret_cast<std::uintptr_t>(sourcePose),raw)||!ValidatePose(raw,.05f))return reject(1);
    std::uint32_t slot=2;CameraPose childWorld,childToItem;childToItem.basis={{0,0,1},{0,1,0},{1,0,0}};
    if(!Read(image+nativeLayout->camera.gpuIndex,slot)||slot>1||!Read(entry+0x20+slot*0x30,childWorld))return reject(2);
    auto child=geometry;
    for(unsigned depth=0;child!=current.root&&depth<8;++depth){CameraPose local;std::uint32_t parent=0;
        if(!Read(child,local)||!ValidatePose(local,.05f)||!Read(child+0x50,parent))return reject(3);
        childToItem=NativeWeaponKL2Math::ToWorld(local,childToItem);child=parent;}
    CameraPose nativeItem;
    if(child!=current.root||!NativeWeaponKL2Math::ParentFrame(childWorld,childToItem,nativeItem))return reject(4);
    HeldVisual visual=*active;
    if(!active->valid){AcquireSRWLockShared(&stateLock);visual=heldVisual;ReleaseSRWLockShared(&stateLock);}
    if(!visual.valid||!O::Same(visual.source,current)||visual.units!=frame.unitsPerMetre){
        visual={};visual.source=current;visual.units=frame.unitsPerMetre;
        // Native carry update14E17F explicitly selects RIGHT_HAND_ATTACHER31.
        visual.side=Side(current);CameraPose authored;
        if(!frame.attachmentValid[1])return reject(5);
        if(!Read(current.component+0x60,authored.position)||!Read(current.component+0x6C,authored.basis)||
           !NativeThrowableKL2Math::AuthoredSocket(frame.rawWrist[1],frame.rawAttachment[1],authored,visual.units,visual.socket))return reject(6);
        visual.valid=true;
    }
    if(visual.side>1||!frame.active[visual.side]||!frame.availableForMesh[visual.side])return reject(7);
    const auto item=NativeHandTransfer::Item(frame.finalWrist[visual.side],visual.socket,visual.side,1);
    const auto part=NativeWeaponKL2Math::ToWorld(item,NativeWeaponKL2Math::ToLocal(nativeItem,raw));
    O::Snapshot after;
    if(!ValidatePose(part,.05f)||!capture(after)||!O::Same(current,after))return reject(8);
    output=part;
    // Some props parent the visible PRM to an empty physics root. Publish
    // the full local chain so physics and all passes use the same socket.
    const auto model=active->valid&&geometry!=current.root?PortableModel(geometry):T::Portable::Other;
    AcquireSRWLockExclusive(&stateLock);
    if(model!=T::Portable::Other&&O::Same(directVisual[visual.side].source,current))
        handleMesh[visual.side]={current,model,childToItem};
    if(!active->valid)heldVisual=visual;
    ++stats.rendered;++stats.renderCount[visual.side];stats.hand=visual.side;
    ReleaseSRWLockExclusive(&stateLock);
    return true;
}
bool Holding(std::uintptr_t player,std::uint64_t generation){
    if(!installed.load()||!player||!NativeWeaponKL2::RecoilSceneActive())return false;
    if(heldCache.generation!=generation||heldCache.player!=player){
        heldCache={};heldCache.generation=generation;heldCache.player=player;
        if(directProfile){
            HeldVisual pair[2];
            AcquireSRWLockShared(&stateLock);
            pair[0]=directVisual[0];pair[1]=directVisual[1];
            ReleaseSRWLockShared(&stateLock);
            unsigned n=0;
            for(const auto& v:pair){
                O::Snapshot live;
                if(v.valid&&v.source.player==player&&OwnedComponent(v.source,live))heldCache.visual[n++]=v;
            }
            if(n){heldCache.okay=true;heldCache.source=heldCache.visual[0].source;}
        }
        if(!heldCache.okay)heldCache.okay=CaptureCarried(player,heldCache.source);
        if(heldCache.okay){AcquireSRWLockExclusive(&stateLock);++stats.heldFrames;
            if(!heldCache.visual[0].valid){stats.item=heldCache.source.item;stats.component=heldCache.source.component;}
            ReleaseSRWLockExclusive(&stateLock);}
    }
    return heldCache.okay;
}
unsigned DrawHands(std::uintptr_t player,std::uint64_t generation){
    if(!Holding(player,generation))return 0;
    unsigned mask=0;
    for(const auto& item:heldCache.visual)
        if(item.valid&&item.side<2)mask|=1u<<item.side;
    return mask;
}
std::uintptr_t HeldRoot(std::uintptr_t player,std::uint64_t generation,std::uintptr_t& other){
    other=0;
    if(!Holding(player,generation))return 0;
    other=heldCache.visual[1].source.root;
    return heldCache.source.root;
}
bool Throwing(std::uintptr_t player){O::Snapshot source;return ThrowSource(player,source);}
bool ArmTarget(std::uintptr_t player,std::uint32_t reference,std::uint64_t pair,float units,
               const CameraPose& centre,const CameraPose& controller,CameraPose& output){
    thread_local NativeThrowableKL2Math::Motion motion;
    if(!installed||VrInventoryKL2::Enabled()||!NativeWeaponKL2::RecoilSceneActive()){motion={};return false;}
    O::Snapshot source;const bool active=ThrowSource(player,source);auto key=motion.key;
    const auto scene=NativeWeaponKL2::RecoilSceneGeneration();
    if(active)key={player,source.item,source.action,reference,scene};
    else{std::uint32_t item=0;
        if(!motion.valid||motion.key.player!=player||motion.key.reference!=reference||motion.key.scene!=scene||
           !Read(player+0x2D48,item)||(item&&item!=motion.key.item)){motion={};return false;}}
    std::uint8_t phase=0;
    if(active&&!Read(source.action+0x30,phase))return false;
    const bool preRelease=active&&phase==1;
    const auto now=GetTickCount();
    if(!NativeThrowableKL2Math::ArmMotion(motion,key,active,preRelease,centre,controller,units,now,pair,output))return false;
    const auto shift=Subtract(output.position,controller.position);
    AcquireSRWLockExclusive(&stateLock);if(motion.winding)++animation.applied;else ++animation.returned;
    animation.tick=now;animation.item=key.item;animation.action=key.action;animation.weight=(std::max)(motion.wind,motion.follow);
    animation.deltaMetres=std::sqrt(Dot(shift,shift))/units;ReleaseSRWLockExclusive(&stateLock);return true;
}
AnimationStats Animation(){AcquireSRWLockShared(&stateLock);auto value=animation;ReleaseSRWLockShared(&stateLock);value.profile=throwAnimationProfile;value.active=value.tick&&GetTickCount()-value.tick<=100&&value.weight>0;if(!value.active)value.weight=0;return value;}
Stats Snapshot(){AcquireSRWLockShared(&stateLock);const auto value=stats;ReleaseSRWLockShared(&stateLock);return value;}
}
