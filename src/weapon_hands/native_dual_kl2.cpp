#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "MinHook.h"
#include "native_original_view.hpp"
#include "native_dual_kl2.hpp"
#include "native_dual_kl2_ownership.hpp"
#include "native_dual_kl2_transaction.hpp"
#include "native_dual_kl2_trigger.hpp"
#include "native_hands_kl2.hpp"
#include "native_weapon_kl2.hpp"
#include "native_reload_kl2.hpp"
#include "native_locomotion_kl2.hpp"
#include "profile.hpp"
#include "profile_timing.hpp"
#include "vr_bridge.hpp"
#include "hand_transfer.hpp"
#include "native_pickup_hand_kl2.hpp"
#include "native_hand_guard.hpp"
#include "native_aim_kl2.hpp"
#include "native_hud_kl2.hpp"
#include "hands_math.hpp"
#include "vr_inventory_kl2.hpp"
#include "native_helicopter_kl2.hpp"
#include "native_throwable_kl2.hpp"
#include "vr_inventory_world_kl2.hpp"
#include "native_stowed_weapon_kl2_ownership.hpp"
#include "reload_body_pocket_kl2.hpp"
#include "physical_strike.hpp"
#include "grip_pose.hpp"
#include <atomic>
#include <cstring>
#include <limits>

namespace NativeDualKL2 { namespace {
namespace D=NativeDualKL2Ownership;namespace W=NativeWeaponKL2Ownership;
using Control=std::uintptr_t(__thiscall*)(void*);
using Change=std::uintptr_t(__thiscall*)(void*,std::uint32_t,std::uint32_t);
using SideGetter=std::uintptr_t(__thiscall*)(void*,std::uint32_t*);
using HandAttach=void(__thiscall*)(void*,void*,void*);
using HandDetach=std::uintptr_t(__thiscall*)(void*,void*,std::uint32_t);
using NativeReference=std::uint32_t(__thiscall*)(void*);
using Trigger=void(__thiscall*)(void*,std::uint32_t);
using ItemUpdate=void(__thiscall*)(void*);
using Ammo=std::int32_t(__thiscall*)(void*);
using HandSetter=std::uint32_t(__thiscall*)(void*,void*,std::uint32_t);
HandSetter originalHandSetter=nullptr;
Control originalControl=nullptr,originalCurrent=nullptr;
Change originalChange=nullptr;SideGetter originalSide=nullptr;
std::uintptr_t image=0;
const Kl2NativeStartLayout::Layout* nativeLayout=&Kl2NativeStartLayout::Standard;
std::atomic<bool> installed{false},enabled{false},gameplay{false};std::atomic<DWORD> gameplayTick{0};
std::atomic<DWORD> gameplaySequence{0},gameplayEpoch{1},gameplayActivationTick{0};
std::atomic<SimulationCallback> simulationCallback{nullptr};
SRWLOCK statsLock=SRWLOCK_INIT;Stats stats;
struct Pinned {D::Inventory inventory{};D::Item left{};std::uint32_t scene=0,reference=UINT32_MAX;DWORD thread=0;};
thread_local Pinned pinned;
SRWLOCK guardPinLock=SRWLOCK_INIT;Pinned guardPin;
std::atomic<std::uintptr_t> guardPlayer{0};
void UpdateGuardPin(){
    AcquireSRWLockExclusive(&guardPinLock);guardPin=pinned;
    guardPlayer.store(pinned.left.item?pinned.inventory.player:0,std::memory_order_release);
    ReleaseSRWLockExclusive(&guardPinLock);
}
struct Switch {bool active=false;D::Pair pair{};D::Item next{};std::uint32_t scene=0,reference=UINT32_MAX;std::uintptr_t action=0,controller=0;bool idle=false;};
thread_local Switch switching;
struct PickupRestore {D::Inventory inventory{};D::Item oldRight{},incoming{};std::uint32_t scene=0,reference=UINT32_MAX,tick=0;bool valid=false;};
thread_local PickupRestore pickupRestore;
thread_local NativeDualKL2Trigger::State triggerState;
thread_local NativeDualKL2Trigger::GameplayEpochGate gameplayGate;
struct TriggerOwner {D::Inventory inventory{};D::Item item{};std::uint32_t mode=0;};
thread_local TriggerOwner triggerOwner;
thread_local bool insideControl=false,insideChange=false;
thread_local bool explicitHandMove=false;
thread_local std::uintptr_t simulationPermitPlayer=0;
bool ReadBytes(std::uintptr_t at,void* out,std::size_t size){SIZE_T got=0;return W::Address(at,size)&&
    ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(at),out,size,&got)&&got==size;}
template<class T>bool Read(std::uintptr_t at,T& out){return W::Read(at,out,ReadBytes);}
void Result(Reason reason,bool rejected=false){AcquireSRWLockExclusive(&statsLock);stats.reason=reason;stats.tick=GetTickCount();
    if(rejected)++stats.transferRejected;ReleaseSRWLockExclusive(&statsLock);}
struct GameplaySample {bool valid=false,active=false;DWORD tick=0,epoch=0,activation=0;};
GameplaySample ReadGameplay(){
    for(unsigned attempt=0;attempt<2;++attempt){
        const auto first=gameplaySequence.load(std::memory_order_acquire);if(first&1u)continue;
        GameplaySample out;out.active=gameplay.load(std::memory_order_relaxed);out.tick=gameplayTick.load(std::memory_order_relaxed);
        out.epoch=gameplayEpoch.load(std::memory_order_relaxed);out.activation=gameplayActivationTick.load(std::memory_order_relaxed);
        if(first==gameplaySequence.load(std::memory_order_acquire)){out.valid=true;return out;}
    }
    return {};
}
bool Gameplay(){const auto state=ReadGameplay();return enabled&&state.valid&&state.active&&
    GetTickCount()-state.tick<=100&&NativeWeaponKL2::RecoilSceneActive();}
bool GameplayEpochIs(DWORD epoch){const auto state=ReadGameplay();return state.valid&&state.epoch==epoch&&state.active&&
    GetTickCount()-state.tick<=100;}
NativeDualKL2Trigger::FilteredInput FilteredLeftFire(){const auto input=VRBridge::ReadSecondaryFire();
    return {input.valid,input.pressed,input.tick};}
bool Controller(std::uintptr_t player,D::Controller& out){
    const bool known=D::CaptureController(image,player,ReadBytes,out);
    AcquireSRWLockExclusive(&statsLock);stats.controllerQualified=known;stats.controller=out.address;stats.controllerItem=out.item;
    stats.controllerModel=out.model;stats.controllerVtable=out.vtable;stats.controllerOwner=out.owner;
    stats.controllerAlternateOwner=out.alternateOwner;stats.controllerReject=static_cast<unsigned>(out.reject);ReleaseSRWLockExclusive(&statsLock);
    return known;
}
// Native +388 action getter uses manager+4 and the action virtual+4. During
// a change commit only the exact owned ChangeWeapon action may be active.
bool Context(std::uintptr_t player,bool changing,std::uintptr_t* currentAction=nullptr,bool allowCovered=false){
    std::uint32_t flags=0;std::uint16_t shield=0;std::uint8_t reload=0;std::uintptr_t action=0;
    if(!Gameplay()||!Read(player+0x438,flags)||(flags&0x800)||!Read(player+0xA54,shield)||(shield&2)||
       !Read(player+0xD80,reload)||reload||!NativeReloadKL2::Snapshot().installed||NativeReloadKL2::Active(player)||
       !D::GameAction(image,player,changing,ReadBytes,action))return false;
    const auto movement=NativeLocomotionKL2::Snapshot();if(!movement.motionKnown||(movement.covered&&!allowCovered))return false;
    D::Controller controller;if(!Controller(player,controller))return false;
    if(switching.active){if(controller.address!=switching.controller)return false;}
    else {
        std::uint32_t right=0,left=0;
        if(!Read(player+W::kHandOffset[1]+0x60,right)||!Read(player+W::kHandOffset[0]+0x60,left)||
           controller.item!=(right?right:left))return false;
    }
    if(currentAction)*currentAction=action;return true;
}
bool Visual(std::uintptr_t player,NativeHandsKL2::VisualFrame& out){
    return NativeHandsKL2::SnapshotVisual(out)&&out.player==player&&GetTickCount()-out.tick<=100&&out.pairId&&
        out.recenterAck!=UINT32_MAX&&out.active[0]&&out.active[1]&&out.tracked[0]&&out.tracked[1];
}
void Publish(const D::Pair& pair,std::uint32_t reference,Reason reason){
    UpdateGuardPin();
    AcquireSRWLockExclusive(&statsLock);stats.player=pair.inventory.player;stats.left=pair.leftHeld?pair.left.item:0;
    stats.right=pair.rightHeld?pair.right.item:0;stats.leftSelection=pair.leftHeld?pair.left.selection:0;
    stats.rightSelection=pair.rightHeld?pair.right.selection:0;stats.leftReference=pair.leftHeld?pair.left.reference:0;
    stats.rightReference=pair.rightHeld?pair.right.reference:0;stats.pinned=pair.leftHeld&&pinned.left.item==pair.left.item;
    stats.dualEquipped=pair.leftHeld&&pair.rightHeld;stats.recenterAck=reference;stats.scene=NativeWeaponKL2::RecoilSceneGeneration();
    stats.thread=GetCurrentThreadId();stats.reason=reason;stats.tick=GetTickCount();ReleaseSRWLockExclusive(&statsLock);
}
bool NativeRef(const D::Item& item){return reinterpret_cast<NativeReference>(image+0x2ECE90)(reinterpret_cast<void*>(item.item))==item.reference;}
bool PinnedCurrent(std::uintptr_t player,D::Pair& pair,std::uint32_t reference){
    return pinned.left.item&&pinned.thread==GetCurrentThreadId()&&pinned.inventory.player==player&&
        pinned.reference==reference&&pinned.scene==NativeWeaponKL2::RecoilSceneGeneration()&&
        D::Capture(image,player,ReadBytes,pair)&&pair.leftHeld&&D::Same(pair.left,pinned.left)&&
        D::SameIdentity(pair.inventory,pinned.inventory);
}
std::uint32_t __fastcall HandSetterHook(void* self,void*,void* actor,std::uint32_t reference){
    const auto player=reinterpret_cast<std::uintptr_t>(actor),hand=reinterpret_cast<std::uintptr_t>(self);
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    if(!enabled||explicitHandMove||guardPlayer.load(std::memory_order_acquire)!=player)
        return originalHandSetter(self,actor,reference);
    Pinned keep;AcquireSRWLockShared(&guardPinLock);keep=guardPin;ReleaseSRWLockShared(&guardPinLock);
    if(!keep.left.item||keep.inventory.player!=player)return originalHandSetter(self,actor,reference);
    unsigned side=2;for(unsigned i=0;i<2;++i)if(hand==player+W::kHandOffset[i])side=i;
    if(side>1)return originalHandSetter(self,actor,reference);
    D::Pair fresh;std::uint32_t carried=0;
    const bool context=Gameplay()&&keep.scene==NativeWeaponKL2::RecoilSceneGeneration()&&
        Read(player+0x2D48,carried)&&!carried&&Context(player,switching.active&&!switching.idle,nullptr,true)&&
        D::Capture(image,player,ReadBytes,fresh)&&D::Current(image,keep.inventory,keep.left,ReadBytes)&&NativeRef(keep.left);
    const auto decision=NativeHandGuardKL2::Decide(keep.inventory,keep.left,fresh,side,reference,context,explicitHandMove);
    AcquireSRWLockExclusive(&statsLock);stats.handGuardCaller=static_cast<std::uint32_t>(caller-image);
    stats.handGuardSide=side;stats.handGuardReference=reference;stats.handGuardDecision=static_cast<unsigned>(decision);
    if(decision==NativeHandGuardKL2::Decision::KeepLeft)++stats.handGuardKeptLeft;
    if(decision==NativeHandGuardKL2::Decision::RejectRightReclaim)++stats.handGuardRejectedRight;
    ReleaseSRWLockExclusive(&statsLock);
    if(decision!=NativeHandGuardKL2::Decision::Native)
        return side==0?keep.left.reference:fresh.rightHeld?fresh.right.reference:0;
    return originalHandSetter(self,actor,reference);
}
void Transfer(std::uintptr_t player){
    if(NativeHandsKL2::WeaponHand()!=0)return;
    NativeHandsKL2::VisualFrame visual;
    if(!Visual(player,visual)||visual.weaponHand!=0)return;
    // Pistols/revolvers and one-handed SMGs share the proved ranged backend.
    std::uint32_t right=0,model=0,category=UINT32_MAX;
    if(!Read(player+W::kHandOffset[1]+0x60,right)||!right||!Read(right+0xC4,model)||
       !Read(model+0xAC,category)||!D::SingleHanded(category))return;
    if(!NativeWeaponKL2::CanonicalGripReady(player,right,1,visual.recenterAck,NativeWeaponKL2::RecoilSceneGeneration()))return;
    AcquireSRWLockExclusive(&statsLock);++stats.transferAttempts;ReleaseSRWLockExclusive(&statsLock);
    if(!Context(player,false)){Result(Reason::Context,true);return;}
    const auto scene=NativeWeaponKL2::RecoilSceneGeneration();
    // Detach and attach use the exact native Hand* selector and common equip
    // routine. They execute native owner/geometry/enabled callbacks in order.
    // No native slot, selection, context or reference field is assigned here.
    struct Native {
        bool Reference(const D::Item& item){return NativeRef(item);}
        bool Context(std::uintptr_t at){return NativeDualKL2::Context(at,false);}
        bool Scene(std::uint32_t expected){return NativeWeaponKL2::RecoilSceneActive()&&NativeWeaponKL2::RecoilSceneGeneration()==expected;}
        void DetachRight(std::uintptr_t at){reinterpret_cast<HandDetach>(image+0x4D15C0)(reinterpret_cast<void*>(at),reinterpret_cast<void*>(at+W::kHandOffset[1]),0);}
        void AttachLeft(std::uintptr_t at,std::uintptr_t item){reinterpret_cast<HandAttach>(image+0x4C4E40)(reinterpret_cast<void*>(at),reinterpret_cast<void*>(at+W::kHandOffset[0]),reinterpret_cast<void*>(item));}
        void InvalidateVisual(){NativeHandsKL2::NativeOwnershipChanged();}
    } native;
    D::Pair after;const auto result=NativeDualKL2Transaction::MoveRightToLeft(image,player,scene,ReadBytes,native,after);
    if(result!=NativeDualKL2Transaction::MoveResult::Ready){
        const auto reason=result==NativeDualKL2Transaction::MoveResult::Inventory?Reason::Inventory:
            result==NativeDualKL2Transaction::MoveResult::Reference?Reason::Reference:
            result==NativeDualKL2Transaction::MoveResult::SourceChanged?Reason::SourceChanged:Reason::Postcondition;
        pinned={};Result(reason,true);return;
    }
    pinned={after.inventory,after.left,scene,visual.recenterAck,GetCurrentThreadId()};
    AcquireSRWLockExclusive(&statsLock);++stats.transfers;ReleaseSRWLockExclusive(&statsLock);Publish(after,visual.recenterAck,Reason::None);
}
void ReleaseTrigger();
void ReturnLeft(std::uintptr_t player){
    thread_local NativeHandTransfer::State gesture;
    thread_local DWORD inputEpoch=0;const auto epoch=gameplayEpoch.load();
    if(inputEpoch!=epoch){gesture={};inputEpoch=epoch;}
    NativeHandsKL2::VisualFrame visual;D::Pair pair;
    std::uint32_t rawLeft=0,rawRight=0;
    if(!Read(player+W::kHandOffset[0]+0x60,rawLeft)||!rawLeft||
       !Read(player+W::kHandOffset[1]+0x60,rawRight)||rawRight){gesture={};return;}
    // Track intent cheaply. The inventory/controller proof belongs at the
    // native command boundary, not on every ordinary simulation update.
    const bool eligible=Visual(player,visual)&&visual.active[0]&&visual.active[1]&&
        visual.controllerValid[0]&&visual.controllerValid[1]&&
        visual.trigger[0]<.2f&&visual.trigger[1]<.2f&&std::isfinite(visual.unitsPerMetre)&&
        visual.unitsPerMetre>=1&&visual.unitsPerMetre<=1000;
    NativeCameraMath::Vec3 positions[2]{};
    if(eligible&&std::isfinite(visual.unitsPerMetre)&&visual.unitsPerMetre>0)
        for(unsigned side=0;side<2;++side)positions[side]=NativeCameraMath::Scale(visual.controllerWrist[side].position,1.f/visual.unitsPerMetre);
    const auto now=GetTickCount();const auto scene=NativeWeaponKL2::RecoilSceneGeneration();
    const auto previous=gesture.hand;
    const auto hand=gesture.Step({player,eligible?rawLeft:0,visual.recenterAck,scene},positions,visual.grip,
        eligible,false,now,0);
    if(!eligible||previous!=0||hand!=1)return;
    if(!D::Capture(image,player,ReadBytes,pair)||!pair.leftHeld||pair.rightHeld||
       pair.left.item!=rawLeft||!Context(player,false)){gesture={};return;}
    struct Native {
        bool Reference(const D::Item& item){return NativeRef(item);}
        bool Context(std::uintptr_t at){return NativeDualKL2::Context(at,false);}
        bool Scene(std::uint32_t expected){return Gameplay()&&NativeWeaponKL2::RecoilSceneGeneration()==expected;}
        void DetachLeft(std::uintptr_t at){reinterpret_cast<HandDetach>(image+0x4D15C0)(reinterpret_cast<void*>(at),reinterpret_cast<void*>(at+W::kHandOffset[0]),0);}
        void AttachRight(std::uintptr_t at,std::uintptr_t item){reinterpret_cast<HandAttach>(image+0x4C4E40)(reinterpret_cast<void*>(at),reinterpret_cast<void*>(at+W::kHandOffset[1]),reinterpret_cast<void*>(item));}
        void InvalidateVisual(){NativeHandsKL2::NativeOwnershipChanged();}
    } native;
    ReleaseTrigger();D::Pair after;
    struct MoveScope{bool previous;MoveScope():previous(explicitHandMove){explicitHandMove=true;}~MoveScope(){explicitHandMove=previous;}} moveScope;
    const auto result=NativeDualKL2Transaction::MoveLeftToRight(image,player,scene,ReadBytes,native,after);
    gesture={};
    if(result!=NativeDualKL2Transaction::MoveResult::Ready){Result(Reason::Postcondition,true);return;}
    pinned={};triggerState={};
    AcquireSRWLockExclusive(&statsLock);++stats.returnTransfers;ReleaseSRWLockExclusive(&statsLock);Publish(after,visual.recenterAck,Reason::None);
}
bool TriggerFunction(const D::Item& item,Trigger& out){
    std::uint32_t vt=0,method=0;
    if(!Read(item.item,vt)||(vt!=image+W::kFFWeaponVtableRva&&vt!=image+W::kBaseWeaponVtableRva)||
       !Read(std::uintptr_t(vt)+0x2F8,method)||method!=image+(vt==image+W::kFFWeaponVtableRva?0x49E040:0x259AD0))return false;
    out=reinterpret_cast<Trigger>(method);return true;
}
void ReleaseTrigger(){
    if(!triggerOwner.item.item)return;
    std::uintptr_t player=0;Trigger native=nullptr;
    if(W::CurrentPlayer(image,ReadBytes,player)&&player==triggerOwner.inventory.player&&
       D::Current(image,triggerOwner.inventory,triggerOwner.item,ReadBytes)&&
       W::HeldBy(image,player,triggerOwner.item.item,0,ReadBytes)&&NativeRef(triggerOwner.item)&&TriggerFunction(triggerOwner.item,native)){
        native(reinterpret_cast<void*>(triggerOwner.item.item),0);
        AcquireSRWLockExclusive(&statsLock);++stats.leftTriggerReleases;ReleaseSRWLockExclusive(&statsLock);
    }
    triggerOwner={};
}
void IndependentLeftFire(std::uintptr_t player){
    if(!pinned.left.item){
        ReleaseTrigger();triggerState={};gameplayGate={};
        AcquireSRWLockExclusive(&statsLock);stats.leftTriggerHeld=false;stats.leftTriggerBlocked=false;
        stats.leftFireEligible=false;stats.gameplayReleaseRequired=true;stats.gameplayObservedEpoch=0;
        stats.leftInputTick=0;stats.filteredLeftFire=false;stats.filteredInputFresh=false;stats.filteredInputTick=0;
        ReleaseSRWLockExclusive(&statsLock);return;
    }
    NativeHandsKL2::VisualFrame visual;D::Pair pair;
    const bool haveVisual=Visual(player,visual);
    const auto filtered=FilteredLeftFire();const auto inputNow=GetTickCount();
    const auto trigger=NativeDualKL2Trigger::Value(filtered,inputNow);
    const auto game=ReadGameplay();
    const auto permission=gameplayGate.Step(game.epoch,game.valid&&game.active&&GetTickCount()-game.tick<=100,
        game.activation,haveVisual,visual.tick,visual.inputTick,trigger,filtered.tick);
    if(permission.reset){ReleaseTrigger();triggerState={};}
    const bool havePair=haveVisual&&pinned.left.item&&PinnedCurrent(player,pair,visual.recenterAck)&&pair.rightHeld;
    NativeDualKL2Trigger::Key key;
    if(havePair){const auto& item=pair.left;key={player,item.item,item.source.root,item.source.model,item.source.marker,item.source.markerGeometry,
        item.reference,NativeWeaponKL2::RecoilSceneGeneration(),visual.recenterAck};}
    const bool eligible=permission.allow&&havePair&&visual.weaponHand==1&&GameplayEpochIs(game.epoch)&&Gameplay()&&Context(player,false,nullptr,true);
    const auto command=triggerState.Step(key,trigger,eligible,GetTickCount());
    AcquireSRWLockExclusive(&statsLock);stats.leftTriggerHeld=triggerState.pressed;stats.leftTriggerBlocked=triggerState.blocked;
    stats.leftFireEligible=eligible;stats.gameplayReleaseRequired=gameplayGate.waitingRelease;
    stats.gameplayObservedEpoch=gameplayGate.epoch;stats.leftInputTick=haveVisual?visual.inputTick:0;
    stats.filteredLeftFire=filtered.pressed;stats.filteredInputFresh=NativeDualKL2Trigger::Fresh(filtered,inputNow);
    stats.filteredInputTick=filtered.tick;ReleaseSRWLockExclusive(&statsLock);
    if(command.release)ReleaseTrigger();
    if(!command.press&&(!eligible||!triggerState.nativeDown||triggerState.blocked||!triggerOwner.item.item||triggerOwner.mode!=2))return;
    AcquireSRWLockExclusive(&statsLock);++stats.leftFireAttempts;stats.leftAmmoBefore=stats.leftAmmoAfter=-1;ReleaseSRWLockExclusive(&statsLock);
    const auto reject=[](Reason reason){AcquireSRWLockExclusive(&statsLock);++stats.leftFireRejected;stats.leftFireReason=reason;ReleaseSRWLockExclusive(&statsLock);};
    Trigger nativeTrigger=nullptr;D::Controller controller;float rate=0;std::uint32_t vt=0,ammoGetter=0,update=0,state=0,mode=0,itemState=0;
    const auto& item=pair.left;
    if(!D::Current(image,pair.inventory,item,ReadBytes)||!W::HeldBy(image,player,item.item,0,ReadBytes)||
       !NativeRef(item)||!TriggerFunction(item,nativeTrigger)||!Read(item.item,vt)||
       !Read(std::uintptr_t(vt)+0x15C,update)||update!=image+0x88AD0||
       !Read(std::uintptr_t(vt)+0x25C,state)||state!=image+0x4A3510){reject(Reason::SourceChanged);return;}
    if(!Controller(player,controller)||controller.item!=pair.right.item){reject(Reason::Controller);return;}
    if(!Read(std::uintptr_t(vt)+0x2FC,ammoGetter)||ammoGetter!=image+0x111F50){reject(Reason::Ammo);return;}
    const auto before=reinterpret_cast<Ammo>(ammoGetter)(reinterpret_cast<void*>(item.item));
    AcquireSRWLockExclusive(&statsLock);stats.leftAmmoBefore=before;ReleaseSRWLockExclusive(&statsLock);
    if(before<=0||before>1000000){reject(Reason::Ammo);return;}
    const bool haveRate=Read(item.source.model+0xEC,rate),haveMode=Read(item.item+0x104,mode),haveState=Read(item.item+0x50,itemState);
    AcquireSRWLockExclusive(&statsLock);stats.leftFireMode=haveMode?mode:UINT32_MAX;stats.leftItemState=haveState?itemState:UINT32_MAX;
    stats.leftFireRateSeconds=haveRate&&std::isfinite(rate)?rate:0;ReleaseSRWLockExclusive(&statsLock);
    if(!haveRate||!std::isfinite(rate)||rate<=0||rate>60){reject(Reason::Rate);return;}
    if(!haveMode||(mode!=1&&mode!=2)){reject(Reason::FireMode);return;}
    const bool sameOwner=triggerOwner.item.item&&D::SameIdentity(triggerOwner.inventory,pair.inventory)&&D::Same(triggerOwner.item,pair.left);
    if(!NativeDualKL2Trigger::UpdateRequested(command,triggerState.nativeDown,triggerState.blocked,sameOwner,mode))return;
    if(!haveState||itemState!=1){reject(Reason::Context);return;}
    if(!NativeWeaponKL2::RenderedShotReady(player,item.item,0,visual.recenterAck,key.scene)){reject(Reason::RenderedShot);return;}
    if(!Context(player,false,nullptr,true)||!D::Current(image,pair.inventory,item,ReadBytes)||!NativeRef(item)||
       !W::HeldBy(image,player,item.item,0,ReadBytes)||!GameplayEpochIs(game.epoch)||
       !NativeDualKL2Trigger::SamePressed(filtered,FilteredLeftFire(),GetTickCount())){reject(Reason::SourceChanged);return;}
    if(command.press){nativeTrigger(reinterpret_cast<void*>(item.item),1);triggerOwner={pair.inventory,item,mode};}
    // Automatic mode keeps the native held trigger and runs its complete
    // time/rate/state/ammo update on simulation ticks. It does not synthesize
    // new trigger edges, write a cooldown or invoke Fire directly.
    // Native trigger callbacks may themselves retire a reference. Keep the
    // full source/held proof before the native complete firing update.
    if(!Context(player,false,nullptr,true)||key.scene!=NativeWeaponKL2::RecoilSceneGeneration()||
       !NativeWeaponKL2::RenderedShotReady(player,item.item,0,visual.recenterAck,key.scene)||
       !D::Current(image,pair.inventory,item,ReadBytes)||!NativeRef(item)||
       !W::HeldBy(image,player,item.item,0,ReadBytes)||!GameplayEpochIs(game.epoch)||
       !NativeDualKL2Trigger::SamePressed(filtered,FilteredLeftFire(),GetTickCount())){ReleaseTrigger();reject(Reason::SourceChanged);return;}
    reinterpret_cast<ItemUpdate>(image+0xBF140)(reinterpret_cast<void*>(item.item));
    std::int32_t after=-1;
    if(D::Current(image,pair.inventory,item,ReadBytes)&&W::HeldBy(image,player,item.item,0,ReadBytes))
        after=reinterpret_cast<Ammo>(ammoGetter)(reinterpret_cast<void*>(item.item));
    if(mode!=4)ReleaseTrigger();
    AcquireSRWLockExclusive(&statsLock);++stats.leftFireRequests;stats.leftFireTick=GetTickCount();stats.leftAmmoBefore=before;
    stats.leftAmmoAfter=after;stats.leftFireReason=Reason::None;ReleaseSRWLockExclusive(&statsLock);
}
void Pickup(std::uintptr_t player){
    thread_local NativePickupHandKL2::State pending;
    thread_local D::Item observedRight;
    thread_local std::uintptr_t observedAddress=0;thread_local DWORD observedTick=0;
    thread_local std::uint32_t observedScene=0,observedReference=UINT32_MAX;
    thread_local DWORD inputEpoch=0;const auto epoch=gameplayEpoch.load();
    if(inputEpoch!=epoch){pending={};pickupRestore={};observedRight={};observedAddress=0;observedTick=0;inputEpoch=epoch;}
    if(!Gameplay()){pending={};pickupRestore={};observedRight={};observedAddress=0;observedTick=0;return;}
    NativeHandsKL2::VisualFrame visual;std::uint32_t right=0;
    if(!Visual(player,visual)||!Read(player+W::kHandOffset[1]+0x60,right))return;
    const auto input=VRBridge::ReadPickup();const auto now=GetTickCount();
    const auto oldRequest=pending.requested;
    const auto hand=pending.Step(player,NativeWeaponKL2::RecoilSceneGeneration(),visual.recenterAck,right,
        input.valid,input.hand,input.tick,now);
    AcquireSRWLockExclusive(&statsLock);
    if(pending.requested&&pending.requested!=oldRequest)++stats.pickupQueued;
    stats.pickupPending=pending.hand<2;stats.pickupRequestedHand=pending.hand;stats.pickupRequestTick=pending.requested;
    ReleaseSRWLockExclusive(&statsLock);
    if(pending.requested&&pending.requested!=oldRequest&&(pending.hand==0||hand==0)){
        // Preserve the identity of an ALREADY observed old right pistol. A
        // newly picked address is never guessed to be the previous weapon.
        pickupRestore={};D::Inventory fresh;D::Item retained;
        if(observedRight.item&&observedRight.item==pending.before&&observedScene==pending.scene&&observedReference==pending.reference&&
           D::CaptureInventory(image,player,ReadBytes,fresh)&&D::CaptureItem(image,fresh,observedRight.item,ReadBytes,retained)&&D::Same(retained,observedRight))
            pickupRestore={fresh,retained,{},pending.scene,pending.reference,now,true};
    }
    if(right!=observedAddress||observedScene!=pending.scene||observedReference!=pending.reference||now-observedTick>=500){
        observedAddress=right;observedScene=pending.scene;observedReference=pending.reference;observedTick=now;
        observedRight={};D::Inventory inv;D::Item item;
        if(right&&D::CaptureInventory(image,player,ReadBytes,inv)&&D::CaptureItem(image,inv,right,ReadBytes,item)){
            observedRight=item;observedScene=pending.scene;observedReference=pending.reference;
        }
    }
    if(hand>1)return;
    W::ShotSource source;std::uint32_t model=0,category=UINT32_MAX;
    if(!W::HeldBy(image,player,right,1,ReadBytes)||!W::CaptureShotSourceWindow(image,right,ReadBytes,source)||
       !Read(right+0xC4,model)||model!=source.model||!Read(model+0xAC,category)||
       !NativeHandTransfer::Transferable(true,category)){
        AcquireSRWLockExclusive(&statsLock);++stats.pickupRejected;ReleaseSRWLockExclusive(&statsLock);return;
    }
    NativeHandsKL2::PreferPickupHand(player,right,source.root,source.model,hand,
        NativeWeaponKL2::RecoilSceneGeneration(),visual.recenterAck);
    if(hand==0&&pickupRestore.valid){
        D::Inventory inv;D::Item incoming;
        if(D::CaptureInventory(image,player,ReadBytes,inv)&&D::CaptureItem(image,inv,right,ReadBytes,incoming)){
            pickupRestore.inventory=inv;pickupRestore.incoming=incoming;
        }else pickupRestore={}; // two independent native single-handed firearms only
    }
    AcquireSRWLockExclusive(&statsLock);++stats.pickupApplied;stats.pickupHand=hand;ReleaseSRWLockExclusive(&statsLock);
}
namespace Inventory {void Tick(std::uintptr_t player);}
void RestorePickupRight(std::uintptr_t player);
std::uintptr_t __fastcall ControlHook(void* self,void*){
    const auto result=originalControl(self);
    if(insideControl)return result;
    std::uintptr_t player=0;const auto at=reinterpret_cast<std::uintptr_t>(self);std::uint32_t vt=0;
    if(!Read(at,vt)||vt!=image+nativeLayout->player.playerType||!W::CurrentPlayer(image,ReadBytes,player,nativeLayout->player)||player!=at)return result;
    insideControl=true;
    ProfileTiming::Scope profile(ProfileTiming::DualControl);
    AcquireSRWLockExclusive(&statsLock);++stats.controlCalls;ReleaseSRWLockExclusive(&statsLock);
    if(enabled)Pickup(player);
    if(enabled&&Gameplay())ReturnLeft(player);
    NativeHandsKL2::VisualFrame visual;D::Pair pair;
    if(!enabled)Result(Reason::Disabled);
    else if(!Gameplay())Result(Reason::GameplayStale);
    else if(pinned.left.item){
        // A tracking hitch cannot unequip a native item or forget its owned
        // identity. It only closes command permission until fresh proof.
        if(pinned.inventory.player!=player||pinned.thread!=GetCurrentThreadId()){
            pinned={};Result(Reason::Scene);
        }else if(!Visual(player,visual))Result(Reason::Tracking);
        else if(D::Capture(image,player,ReadBytes,pair)){
            if(!pair.leftHeld||!D::SameIdentity(pair.inventory,pinned.inventory)||!D::Same(pair.left,pinned.left)){
                pinned={};Result(Reason::SourceChanged);
            }
            else {
                const auto scene=NativeWeaponKL2::RecoilSceneGeneration();
                if(pinned.scene!=scene||pinned.reference!=visual.recenterAck){
                    D::Controller controller;
                    // No native equip is repeated on resume. Re-establish
                    // permission only from fresh inventory, reference,
                    // held/source and typed active-controller proof.
                    if(!Context(player,false)||!Controller(player,controller)||
                       !NativeDualKL2Transaction::RebindOwnedLeft(pinned.inventory,pinned.left,pair,controller)||
                       !D::Current(image,pair.inventory,pair.left,ReadBytes)||!NativeRef(pair.left)||
                       !W::HeldBy(image,player,pair.left.item,0,ReadBytes)||
                       !Gameplay()||NativeWeaponKL2::RecoilSceneGeneration()!=scene){
                        Result(Reason::Reference);
                    }else{
                        ReleaseTrigger();triggerState={};
                        pinned.scene=scene;pinned.reference=visual.recenterAck;
                        NativeHandsKL2::NativeOwnershipChanged();Publish(pair,visual.recenterAck,Reason::None);
                    }
                }else Publish(pair,visual.recenterAck,Reason::None);
            }
        }else Result(Reason::SourceChanged);
    }else Transfer(player);
    if(enabled)RestorePickupRight(player);
    // With only native LEFT equipped, ordinary host input already selects
    // that hand. This path requires two different actual native items.
    if(enabled)IndependentLeftFire(player);else ReleaseTrigger();
    const auto callback=simulationCallback.load(std::memory_order_acquire);std::uintptr_t current=0;
    if(callback&&W::CurrentPlayer(image,ReadBytes,current)&&current==player){
        const auto previous=simulationPermitPlayer;simulationPermitPlayer=player;
        struct RestorePermit{std::uintptr_t previous;~RestorePermit(){simulationPermitPlayer=previous;}} restore{previous};
        if(VrInventoryKL2::Enabled())Inventory::Tick(player);
        callback(player);
    }
    UpdateGuardPin();insideControl=false;return result;
}
bool ScopedGetter(std::uintptr_t player,std::uintptr_t& item,unsigned& side){
    D::Pair fresh;std::uintptr_t action=0;
    const NativeDualKL2Transaction::Route route{switching.active,switching.pair.inventory.player,
        switching.pair.rightHeld?switching.pair.right.item:0,switching.next.item,switching.pair.left,switching.scene};
    return switching.active&&switching.pair.inventory.player==player&&Gameplay()&&
        switching.scene==NativeWeaponKL2::RecoilSceneGeneration()&&Context(player,!switching.idle,&action)&&action==switching.action&&
        D::Capture(image,player,ReadBytes,fresh)&&D::Current(image,switching.pair.inventory,switching.next,ReadBytes)&&
        NativeDualKL2Transaction::RightOnly(route,player,NativeWeaponKL2::RecoilSceneGeneration(),fresh,item,side);
}
std::uintptr_t __fastcall CurrentHook(void* self,void*){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    const auto player=reinterpret_cast<std::uintptr_t>(self);
    std::uintptr_t item=0;unsigned side=2;
    if(caller==image+0x30D618&&ScopedGetter(player,item,side)){
        AcquireSRWLockExclusive(&statsLock);++stats.getterOverrides;ReleaseSRWLockExclusive(&statsLock);
        return item;
    }
    return originalCurrent(self);
}
std::uintptr_t __fastcall SideHook(void* self,void*,std::uint32_t* side){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    const auto player=reinterpret_cast<std::uintptr_t>(self);
    std::uintptr_t item=0;unsigned nativeSide=2;
    if(side&&caller==image+0x287774&&ScopedGetter(player,item,nativeSide)){
        // Native caller owns this stack output. Choosing RIGHT even while
        // empty is essential; native side2 would otherwise fall back left.
        *side=nativeSide;AcquireSRWLockExclusive(&statsLock);++stats.getterOverrides;ReleaseSRWLockExclusive(&statsLock);
        return item;
    }
    return originalSide(self,side);
}
void RestorePickupRight(std::uintptr_t player){
    if(!pickupRestore.valid)return;
    const auto request=pickupRestore;
    if(!Gameplay()||request.inventory.player!=player||GetTickCount()-request.tick>3500||
       NativeWeaponKL2::RecoilSceneGeneration()!=request.scene){pickupRestore={};return;}
    NativeHandsKL2::VisualFrame visual;D::Pair pair;D::Controller controller;std::uintptr_t action=0;
    if(!Visual(player,visual)||visual.recenterAck!=request.reference){return;}
    if(!request.incoming.item||!PinnedCurrent(player,pair,visual.recenterAck)||!D::Same(pair.left,request.incoming))return;
    if(pair.rightHeld){pickupRestore={};return;}
    if(!Context(player,false,&action)||!Controller(player,controller))return;
    if(!D::Current(image,pair.inventory,request.oldRight,ReadBytes)||!NativeRef(request.oldRight)||
       !D::Current(image,pair.inventory,request.incoming,ReadBytes)||!NativeRef(request.incoming)){
        pickupRestore={};Result(Reason::SourceChanged,true);return;
    }
    // Same right-only native selection scope as a normal switch, authorized
    // here by this completed pickup and positively proved native idle action.
    // Flag0 matches the pinned ChangeWeapon constructor's default.
    pickupRestore={};ReleaseTrigger();triggerState={};
    const auto previous=switching;switching={true,pair,request.oldRight,request.scene,request.reference,action,controller.address,true};
    insideChange=true;originalChange(reinterpret_cast<void*>(player),request.oldRight.selection,0);
    insideChange=false;switching=previous;NativeHandsKL2::NativeOwnershipChanged();
    D::Pair after;
    if(!D::Capture(image,player,ReadBytes,after)||!after.leftHeld||!after.rightHeld||
       !D::Same(after.left,request.incoming)||!D::Same(after.right,request.oldRight)){
        pinned={};Result(Reason::Postcondition,true);return;
    }
    pinned={after.inventory,after.left,request.scene,request.reference,GetCurrentThreadId()};
    AcquireSRWLockExclusive(&statsLock);++stats.pickupRestored;ReleaseSRWLockExclusive(&statsLock);Publish(after,request.reference,Reason::None);
}
std::uintptr_t __fastcall ChangeHook(void* self,void*,std::uint32_t selection,std::uint32_t flag){
    const auto player=reinterpret_cast<std::uintptr_t>(self);
    if(insideChange||!pinned.left.item||pinned.inventory.player!=player)return originalChange(self,selection,flag);
    if(!Gameplay())return 0;
    NativeHandsKL2::VisualFrame visual;D::Pair pair;std::uintptr_t action=0;D::Controller controller;
    if(!Visual(player,visual)||!Context(player,true,&action)||!PinnedCurrent(player,pair,visual.recenterAck)){
        // The unscoped native getter can fall back to LEFT while RIGHT is
        // empty. Unknown epoch/tracking/context must not steal that item.
        return 0;
    }
    AcquireSRWLockExclusive(&statsLock);++stats.switchAttempts;ReleaseSRWLockExclusive(&statsLock);
    D::Item next;const auto item=D::Find(pair.inventory,selection);
    if(!item||item==pair.left.item||!D::CaptureItem(image,pair.inventory,item,ReadBytes,next)||!NativeRef(pair.left)||!NativeRef(next)){
        AcquireSRWLockExclusive(&statsLock);++stats.switchRejected;stats.reason=Reason::Selection;ReleaseSRWLockExclusive(&statsLock);
        return 0;
    }
    if(!Controller(player,controller))return 0;
    ReleaseTrigger();triggerState={};
    const auto previous=switching;switching={true,pair,next,NativeWeaponKL2::RecoilSceneGeneration(),visual.recenterAck,action,controller.address};insideChange=true;
    const auto result=originalChange(self,selection,flag);
    insideChange=false;switching=previous;NativeHandsKL2::NativeOwnershipChanged();
    D::Pair after;
    if(!D::Capture(image,player,ReadBytes,after)||!after.leftHeld||!D::Same(after.left,pinned.left)||
       !after.rightHeld||after.right.item!=next.item||!D::Same(after.right,next)){
        pinned={};AcquireSRWLockExclusive(&statsLock);++stats.switchRejected;stats.reason=Reason::Postcondition;ReleaseSRWLockExclusive(&statsLock);return result;
    }
    AcquireSRWLockExclusive(&statsLock);++stats.rightSwitches;ReleaseSRWLockExclusive(&statsLock);Publish(after,visual.recenterAck,Reason::None);return result;
}
bool Match(std::uintptr_t rva,const unsigned char* bytes,std::size_t size){
    unsigned char actual[48]{};if(size>sizeof(actual)||!ReadBytes(image+rva,actual,size))return false;
    NativeOriginalView::Normalize(reinterpret_cast<const void*>(image+rva),actual,size);
    return !std::memcmp(actual,bytes,size);
}
#include "vr_inventory_runtime_kl2.inl"
}}
namespace NativeDualKL2 {
const char* ReasonName(Reason value){static constexpr const char* names[]={"none","disabled","gameplay_stale","scene","tracking","context","inventory","ownership","reference","native_attach","postcondition","selection","source_changed","ammo","rate","rendered_shot","controller","fire_mode"};const auto i=static_cast<unsigned>(value);return i<sizeof(names)/sizeof(names[0])?names[i]:"unknown";}
const char* ControllerRejectName(unsigned value){return D::ControllerRejectName(static_cast<D::ControllerReject>(value));}
bool Install(bool active,LogCallback log){
    static_assert(sizeof(void*)==4,"native dual hooks are x86");enabled=active;if(installed)return true;
    wchar_t exe[MAX_PATH]{};
    const DWORD length=GetModuleFileNameW(nullptr,exe,MAX_PATH);
    ExecutableIdentity identity;
    if(!length||length>=MAX_PATH||!InspectExecutable(exe,identity))return false;
    const auto* profile=Kl2NativeStartLayout::Find(identity);
    if(!profile||(active&&profile!=&Kl2NativeStartLayout::Standard))return false;
    image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const unsigned char control[]={0x83,0xEC,0x10,0x53,0x56,0x8D,0x44,0x24,0x0C,0x57,0x50,0x8B,0xF1};
    const unsigned char change[]={0x83,0xEC,0x30,0x53,0x55,0x56,0x8B,0xF1,0x80,0xBE,0x50,0x27,0,0,0};
    const unsigned char current[]={0x56,0x8B,0xF1,0x8B,0x06,0x8B,0x90,0xCC,4,0,0,0x57,0x33,0xFF,0xFF,0xD2};
    const unsigned char side[]={0x56,0x8B,0xF1,0x8B,0x06,0x8B,0x90,0xCC,4,0,0,0x57,0x33,0xFF,0xFF,0xD2};
    const unsigned char attach[]={0x53,0x55,0x56,0x8B,0x74,0x24,0x10,0x8B,0x06,0x8B,0x50,8};
    const unsigned char detach[]={0x8B,0x44,0x24,4,0x8D,0x91,0x10,3,0,0};
    const unsigned char handSetter[]={0x83,0xEC,0x30,0x53,0x8B,0x5C,0x24,0x3C,0x56,0x57,0x53,0x8B,0xF9};
    const unsigned char fireHelper[]={0x56,0x8B,0xF1,0x8B,0x06,0x8B,0x90,0x5C,2,0,0,0x6A,0,0x6A,8,0xFF,0xD2,
        0x8B,0x06,0x8B,0x90,0x5C,1,0,0,0x8B,0xCE,0xFF,0xD2,0x8B,0x06,0x8B,0x90,0x5C,2,0,0,0x6A,0,0x6A,1,0x8B,0xCE,0xFF,0xD2,0x5E,0xC3};
    const unsigned char updateHead[]={0x83,0xEC,8,0x56,0x8B,0xF1,0x80,0xBE,0xED,0,0,0,0};
    const unsigned char triggerBase[]={0x56,0x8B,0xF1,0x8B,0x06,0x8B,0x90,0xFC,2,0,0,0xFF,0xD2,0x85,0xC0};
    const unsigned char triggerFF[]={0x8B,0x44,0x24,4,0x56,0x50,0x8B,0xF1,0xE8};
    const unsigned char actionGetter[]={0x8B,0x41,4,0xC3};
    std::uint32_t slot=0;
    if(!Match(profile->playerControl,control,sizeof(control)))return false;
    nativeLayout=profile;
    // The recovery path installs only ControlHook. Optional native dual
    // inventory/trigger methods cannot disable this shared simulation callback.
    if(active){
    if(!Match(0x30D5C0,change,sizeof(change))||!Match(0x327B40,current,sizeof(current))||
       !Match(0x451C00,side,sizeof(side))||!Match(0x4C4E40,attach,sizeof(attach))||!Match(0x4D15C0,detach,sizeof(detach))||
       !Match(0x4D31F0,handSetter,sizeof(handSetter))||
       !Read(image+W::kPlayerVtableRva+0x4E8,slot)||slot!=image+0x4D15C0||
       !Match(0xBF140,fireHelper,sizeof(fireHelper))||!Match(0x88AD0,updateHead,sizeof(updateHead))||
       !Match(0x259AD0,triggerBase,sizeof(triggerBase))||!Match(0x49E040,triggerFF,sizeof(triggerFF))||
       !Match(0x562850,actionGetter,sizeof(actionGetter)))return false;
    for(const auto vt:{W::kBaseWeaponVtableRva,W::kFFWeaponVtableRva}){
        if(!Read(image+vt+0x15C,slot)||slot!=image+0x88AD0||!Read(image+vt+0x25C,slot)||slot!=image+0x4A3510||
           !Read(image+vt+0x2F8,slot)||slot!=image+(vt==W::kFFWeaponVtableRva?0x49E040:0x259AD0)||
           !Read(image+vt+0x2FC,slot)||slot!=image+0x111F50)return false;
    }
    for(const auto vt:{W::kBaseTemplateVtableRva,W::kFFTemplateVtableRva})
        if(!Read(image+vt+0x2B8,slot)||slot!=image+0x3AD7A0)return false;
    if(!Read(image+0x7CADEC+8,slot)||slot!=image+0x109BD0||!Read(image+0x7CADEC+0xC,slot)||slot!=image+0x1202E0)return false;
    }
    void* targets[]={reinterpret_cast<void*>(image+profile->playerControl),reinterpret_cast<void*>(image+0x30D5C0),reinterpret_cast<void*>(image+0x327B40),reinterpret_cast<void*>(image+0x451C00),reinterpret_cast<void*>(image+0x4D31F0)};
    void* hooks[]={reinterpret_cast<void*>(&ControlHook),reinterpret_cast<void*>(&ChangeHook),reinterpret_cast<void*>(&CurrentHook),reinterpret_cast<void*>(&SideHook),reinterpret_cast<void*>(&HandSetterHook)};
    void** originals[]={reinterpret_cast<void**>(&originalControl),reinterpret_cast<void**>(&originalChange),reinterpret_cast<void**>(&originalCurrent),reinterpret_cast<void**>(&originalSide),reinterpret_cast<void**>(&originalHandSetter)};
    const unsigned count=active?sizeof(targets)/sizeof(targets[0]):1; // Stable recovery retains only the read-only collision simulation callback.
    unsigned created=0;for(;created<count;++created)if(MH_CreateHook(targets[created],hooks[created],originals[created])!=MH_OK)break;
    bool okay=created==count;for(unsigned i=0;okay&&i<count;++i)okay=MH_QueueEnableHook(targets[i])==MH_OK;
    if(okay)okay=MH_ApplyQueued()==MH_OK;
    if(!okay){for(unsigned i=0;i<created;++i){MH_DisableHook(targets[i]);MH_RemoveHook(targets[i]);}return false;}
    installed=true;
    const unsigned char retire[]={0x53,0x8B,0x5C,0x24,8,0x8B,3,0x8B,0x50,8,0x55,0x56,0x8B,0xF1};
    const unsigned char singleShot[]={0x83,0xBE,0x04,1,0,0,1,0x75,0x0D};
    // Find selects Standard only for a recognized GOG or Steam identity.
    // Keep the shared Control callback available on other layouts.
    const bool physical=!active&&profile==&Kl2NativeStartLayout::Standard&&Match(0x88C65,singleShot,sizeof(singleShot))&&
        Match(0x41BD0,retire,sizeof(retire))&&Match(0x4C4E40,attach,sizeof(attach))&&Match(0x4D15C0,detach,sizeof(detach))&&
        Match(0xBF140,fireHelper,sizeof(fireHelper))&&Match(0x88AD0,updateHead,sizeof(updateHead))&&
        Match(0x259AD0,triggerBase,sizeof(triggerBase))&&Match(0x49E040,triggerFF,sizeof(triggerFF))&&
        Match(0x562850,actionGetter,sizeof(actionGetter))&&VrInventoryWorldKL2::Init(image);
    VrInventoryKL2::enabled.store(physical);
    if(log){log(physical?"KL2 standard profile uses physical hands, two shoulder pockets and independent triggers.":active?"KL2 dual: owned native pistol/revolver/SMG hand transactions; independent left trigger uses the full native state/ammo/cooldown update.":
        "KL2 owned simulation callback installed; native dual hand transactions disabled.");}
    return true;
}
void SetSimulationCallback(SimulationCallback callback){simulationCallback.store(callback,std::memory_order_release);}
bool SimulationAvailable(){return installed&&simulationCallback.load(std::memory_order_acquire)!=nullptr;}
bool SimulationCallbackActive(std::uintptr_t player){return player&&simulationPermitPlayer==player;}
void SetGameplayActive(bool active){
    const auto now=GetTickCount();gameplaySequence.fetch_add(1,std::memory_order_acq_rel);
    const bool previous=gameplay.exchange(active,std::memory_order_relaxed);
    if(!active&&VrInventoryKL2::Enabled())VrInventoryKL2::Suspend();
    if(previous!=active){gameplayEpoch.fetch_add(1,std::memory_order_relaxed);NativeHandsKL2::GameplayTransition(active);
        if(active)gameplayActivationTick.store(now,std::memory_order_relaxed);}
    gameplayTick.store(now,std::memory_order_relaxed);gameplaySequence.fetch_add(1,std::memory_order_release);
}
Stats Snapshot(){AcquireSRWLockShared(&statsLock);auto result=stats;ReleaseSRWLockShared(&statsLock);result.installed=installed;result.enabled=enabled||VrInventoryKL2::Enabled();
    const auto state=ReadGameplay();result.gameplayEpoch=state.valid?state.epoch:0;result.gameplayActivationTick=state.valid?state.activation:0;
    if(!state.valid||result.gameplayObservedEpoch!=state.epoch){result.gameplayReleaseRequired=true;result.leftFireEligible=false;}
    result.pinned=result.pinned&&GetTickCount()-result.tick<=150&&
        (VrInventoryKL2::Enabled()?state.valid&&state.active&&result.gameplayObservedEpoch==state.epoch:Gameplay()&&result.reason==Reason::None);
    result.pickupPending=result.pickupPending&&Gameplay()&&GetTickCount()-result.pickupRequestTick<=2000;
    if(!result.pickupPending)result.pickupRequestedHand=2;
    result.dualEquipped=result.dualEquipped&&result.pinned;return result;}
}
