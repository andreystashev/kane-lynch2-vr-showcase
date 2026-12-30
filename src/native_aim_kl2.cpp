#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "native_aim_kl2.hpp"
#include "native_dual_kl2.hpp"
#include "native_hands_kl2.hpp"
#include "vr_inventory_kl2.hpp"
#include "native_projectile_kl2_collision.hpp"
#include "native_weapon_kl2_ownership.hpp"
#include "profile.hpp"
#include "profile_timing.hpp"
#include "native_helicopter_kl2.hpp"
#include "native_head_clearance_kl2_math.hpp"
#include "native_throwable_kl2_ownership.hpp"
#include <atomic>
#include <cstring>
namespace NativeAimKL2 {namespace {
namespace W=NativeWeaponKL2Ownership;
namespace M=NativeAimKL2Math;
namespace C=NativeProjectileKL2Collision;
using Vec3=NativeCameraMath::Vec3;
using RoomRay=std::uintptr_t(__thiscall*)(void*,M::Query*,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned);
std::uintptr_t image=0;
const Kl2NativeStartLayout::Layout* nativeLayout=&Kl2NativeStartLayout::Standard;
std::atomic<bool> installed{false},enabled{false};
std::atomic<std::uint64_t> epoch{1},queries{0},hits{0},misses{0},rejected{0},selfRejected{0},threadRejected{0},rateLimited{0};
std::atomic<DWORD> latestTick{0},latestThread{0};
SRWLOCK endpointLock=SRWLOCK_INIT;
Endpoint endpoints[2];
struct DisplayContact {Endpoint endpoint{};unsigned physical=2;};
DisplayContact displayContacts[2];
thread_local DWORD lastQuery=0;
thread_local unsigned nextSide=1;
namespace O=NativeWeaponObstacleKL2Math;
struct WeaponCertificate {bool valid=false,blocked=false,occluded=false;O::Request request{};NativeCameraMath::CameraPose safe{};DWORD tick=0;std::uintptr_t carrier=0;};
SRWLOCK weaponLock=SRWLOCK_INIT;O::Request weaponRequests[2];WeaponCertificate weaponCertificates[2];
std::atomic<bool> weaponCollision{true};
std::atomic<std::uint64_t> obstacleRequests{0},obstacleQueries{0},obstacleContacts{0},obstacleApplied{0},obstacleRejected{0},obstacleOccluded{0};
struct ObstaclePhysics {O::State pose{};DWORD tick=0;std::uintptr_t carrier=0;NativeCameraMath::CameraPose carrierFrame{};};
thread_local ObstaclePhysics obstaclePhysics[2];
std::atomic<std::uintptr_t> obstacleItem{0},obstacleModel{0};std::atomic<unsigned> obstacleHand{0},obstacleReason{0};std::atomic<float> obstacleCorrection{0},obstacleLift{0};
void WeaponTick(std::uintptr_t player);
bool Read(std::uintptr_t at,void* out,std::size_t bytes){SIZE_T got=0;return W::Address(at,bytes)&&
    ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(at),out,bytes,&got)&&got==bytes;}
template<class T>bool Value(std::uintptr_t at,T& out){return Read(at,&out,sizeof(out));}
M::Pose Pose(const NativeWeaponKL2::VisualSample& s,float units,std::uint32_t scene,unsigned side){
    M::Pose p;p.player=s.player;p.weapon=s.weapon;p.scene=scene;p.recenterAck=s.recenterAck;p.tick=s.tick;p.pairId=s.pairId;p.side=side;p.units=units;
    p.muzzle={s.muzzle[0],s.muzzle[1],s.muzzle[2]};p.direction={s.aim[0],s.aim[1],s.aim[2]};return p;
}
bool MuzzleSample(const NativeHandsKL2::VisualFrame& hands,unsigned side,const NativeWeaponKL2::VisualSample& observed,
                  NativeWeaponKL2::VisualSample& output,bool& rebased){
    rebased=false;
    const bool inventory=VrInventoryKL2::Enabled();
    const auto physical=M::RayHand(side,hands.weaponHand,inventory);
    if(physical>1||!hands.active[physical])return false;
    // Hidden native items can still supply socket calibration. Require
    // matching physical ownership even on the current-pair fast path.
    std::uintptr_t item=0;
    if(inventory){
        const auto view=VrInventoryKL2::Snapshot();
        if(view.player!=hands.player||view.primary!=hands.weaponHand||!(view.held&(1u<<physical))||
           !view.slots.hand[physical])return false;
        item=view.slots.hand[physical].address;
    }
    if(observed.valid&&observed.player==hands.player&&observed.hand==int(side)&&
       (!inventory||observed.weapon==item)&&observed.recenterAck==hands.recenterAck&&
       observed.physicalHand==physical&&observed.pairId==hands.pairId){
        output=observed;return true;
    }
    rebased=NativeWeaponKL2::CaptureLaserMuzzle(hands,side,output)&&output.physicalHand==physical&&
        (!inventory||output.weapon==item);
    return rebased;
}
bool DrawHands(std::uint64_t pair,std::uint32_t ack,NativeHandsKL2::VisualFrame& hands){
    const auto matches=[&](){return hands.pairId==pair&&hands.recenterAck==ack;};
    return (NativeHandsKL2::SnapshotVisual(hands)&&matches())||(NativeHandsKL2::SnapshotDrawVisual(hands)&&matches());
}
struct World {std::uint32_t app=0,engine=0,room=0,roomVtable=0,backend=0,backendVtable=0;};
bool CurrentWorld(World& w){std::uint32_t method=0;
    return Value(image+nativeLayout->fence.globals,w.app)&&Value(w.app+0xAC,w.engine)&&Value(w.engine+0x8C,w.room)&&
        Value(w.room,w.roomVtable)&&C::RoomType(image,w.roomVtable,nativeLayout->collision)&&Value(w.roomVtable+0x264,method)&&method==image+nativeLayout->collision.roomRay&&
        Value(image+nativeLayout->collision.backend,w.backend)&&Value(w.backend,w.backendVtable)&&
        (w.backendVtable==image+nativeLayout->collision.backendTypes[0]||w.backendVtable==image+nativeLayout->collision.backendTypes[1])&&
        Value(w.backendVtable+0x2C,method)&&method==image+nativeLayout->collision.backendRay;
}
// Shared simulation-only segment query. Self/held meshes cannot become a
// head or firearm obstacle, and no gameplay flags are temporarily modified.
bool Segment(const World& world,std::uintptr_t player,Vec3 from,Vec3 to,float units,float& fraction,unsigned& count,bool forHead=false,
             StrikeContact* strike=nullptr,std::uintptr_t flyingGun=0){
    const auto delta=NativeCameraMath::Subtract(to,from);const float length=std::sqrt(NativeCameraMath::Dot(delta,delta));
    if(!NativeCameraMath::Finite(from)||!NativeCameraMath::Finite(to)||length>3.f*units)return false;
    if(length<.0001f*units){fraction=1;return true;}auto start=from;
    for(unsigned attempt=0;attempt<4;++attempt){
        M::Query ray;ray.start=start;ray.delta=NativeCameraMath::Subtract(to,start);const auto before=ray;++count;
        const auto result=reinterpret_cast<RoomRay>(image+nativeLayout->collision.roomRay)(reinterpret_cast<void*>(world.room),&ray,0,6,UINT32_MAX,1,1,UINT32_MAX);
        if(!(result&0xFF)){if(std::memcmp(&before.start,&ray.start,sizeof(Vec3))||std::memcmp(&before.delta,&ray.delta,sizeof(Vec3)))return false;fraction=1;return true;}
        Vec3 point;if(!M::Hit(before,ray,result,point))return false;
        const auto contact=C::Resolve(image,ray.reference,Read,nativeLayout->collision);if(ray.reference&&!contact.valid)return false;
        bool self=contact.valid&&(contact.entity==player||W::HeldBy(image,player,contact.entity,0,Read,*nativeLayout)||W::HeldBy(image,player,contact.entity,1,Read,*nativeLayout));
        if(strike&&contact.valid&&flyingGun&&contact.entity==flyingGun)self=true;
        if((forHead||strike)&&contact.valid&&!self){
            std::uint32_t playerRoot=0,owner=0;
            if(Value(player+4,playerRoot)&&Value(playerRoot+0x60,owner)&&owner==player){
                auto geometry=contact.geometry;std::uintptr_t visited[8]{};
                for(unsigned depth=0;geometry&&depth<8;++depth){if(geometry==playerRoot){self=true;break;}
                    bool cycle=false;for(unsigned i=0;i<depth;++i)if(visited[i]==geometry)cycle=true;if(cycle)break;
                    visited[depth]=geometry;std::uint32_t parent=0;if(!Value(geometry+0x50,parent))break;geometry=parent;}
            }
            std::uint32_t carried=0;
            if(!self&&Value(player+0x2D48,carried)&&carried==contact.entity){NativeThrowableKL2Ownership::Snapshot item;
                self=NativeThrowableKL2Ownership::Capture(image,player,Read,item,false,*nativeLayout)&&item.item==contact.entity;}
        }
        if(self){
            start=NativeCameraMath::Add(point,NativeCameraMath::Scale(delta,.01f*units/length));
            if(NativeCameraMath::Dot(NativeCameraMath::Subtract(to,start),delta)<=0){fraction=1;return true;}continue;
        }
        if(strike){
            strike->blocked=true;
            strike->point=point;
            if(contact.valid&&contact.vtable==image+nativeLayout->interaction.shieldVictim)
                strike->actor=contact.entity;
        }
        fraction=(std::min)(.999999f,std::clamp(NativeCameraMath::Dot(NativeCameraMath::Subtract(point,from),delta)/(length*length),0.f,1.f));return true;
    }return false;
}
bool Same(const W::ShotSource& a,const W::ShotSource& b){return a.root==b.root&&a.model==b.model&&a.marker==b.marker&&a.markerGeometry==b.markerGeometry;}
bool Same(const M::Pose& a,const M::Pose& b){return M::SameSource(a,b)&&a.tick==b.tick&&a.pairId==b.pairId&&
    !std::memcmp(&a.muzzle,&b.muzzle,sizeof(a.muzzle))&&!std::memcmp(&a.direction,&b.direction,sizeof(a.direction));}
void Clear(unsigned side,bool keepDisplay=false){AcquireSRWLockExclusive(&endpointLock);
    endpoints[side]={};if(!keepDisplay)displayContacts[side]={};ReleaseSRWLockExclusive(&endpointLock);}
}
bool Install(LogCallback log){
    if(installed)return true;
    wchar_t exe[MAX_PATH]{};
    const auto length=GetModuleFileNameW(nullptr,exe,MAX_PATH);
    ExecutableIdentity identity;
    if(!length||length>=MAX_PATH||!InspectExecutable(exe,identity))return false;
    const auto* profile=Kl2NativeStartLayout::Find(identity);
    if(!profile)return false;
    image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const auto readRva=[](std::uint32_t at,void* out,std::size_t bytes){return Read(image+at,out,bytes);};
    if(!C::RaySites(readRva,static_cast<std::uint32_t>(image),profile->collision))return false;
    nativeLayout=profile;
    installed=true;if(log)log("KL2 laser/original reticle: shared native ROOM contact with bounded muzzle/angle agreement; reticle uses current muzzle direction between contacts.");return true;
}
void SetEnabled(bool value){if(enabled.exchange(value)==value)return;++epoch;
    AcquireSRWLockExclusive(&endpointLock);
    for(unsigned side=0;side<2;++side){endpoints[side]={};displayContacts[side]={};}
    ReleaseSRWLockExclusive(&endpointLock);}
void SimulationTick(std::uintptr_t player){
    WeaponTick(player);
    if(!enabled||!installed)return;
    if(!NativeDualKL2::SimulationCallbackActive(player)){++threadRejected;return;}
    const DWORD tick=GetTickCount();if(lastQuery&&tick-lastQuery<M::MinimumQueryIntervalMs){++rateLimited;return;}
    lastQuery=tick;latestTick=tick;latestThread=GetCurrentThreadId();
    if(!NativeWeaponKL2::RecoilSceneActive()){Clear(0);Clear(1);return;}
    const auto scene=NativeWeaponKL2::RecoilSceneGeneration();const auto generation=epoch.load();
    NativeHandsKL2::VisualFrame hands;
    if(!NativeHandsKL2::SnapshotVisual(hands)||hands.player!=player){Clear(0,true);Clear(1,true);++rejected;return;}
    const auto visual=NativeWeaponKL2::SnapshotVisualDiagnostics();const auto now=GetTickCount();
    if(!hands.tick||now-hands.tick>M::MaximumAgeMs){Clear(0,true);Clear(1,true);++rejected;return;}
    unsigned side=nextSide;
    if(!visual.latest[side].valid||!visual.latest[side].weapon||!VrInventoryKL2::Visible(player,visual.latest[side].weapon)||
       !W::HeldBy(image,player,visual.latest[side].weapon,side,Read,*nativeLayout))side=1-side;
    nextSide=1-side;
    // Keep the last rendered contact over a missing render sample. An actual
    // miss or failed post-query ownership proof still clears both slots.
    struct Invalidate {unsigned side;bool published=false,attempted=false;
        ~Invalidate(){if(!published)Clear(side,!attempted);}} invalidate{side};
    NativeWeaponKL2::VisualSample raw;bool rebased=false;
    if(!MuzzleSample(hands,side,visual.latest[side],raw,rebased)){++rejected;return;}
    const auto pose=Pose(raw,hands.unitsPerMetre,scene,side);M::Query ray;
    const unsigned physical=raw.physicalHand;
    W::ShotSource source;World world;
    if(!M::Prepare(pose,now,ray)||!W::HeldBy(image,player,raw.weapon,side,Read,*nativeLayout)||
       !W::CaptureShotSourceWindow(image,raw.weapon,Read,source,nativeLayout->weapon)||
       !NativeWeaponKL2::RenderedShotReady(player,raw.weapon,side,raw.recenterAck,scene)||!CurrentWorld(world)){++rejected;return;}
    ProfileTiming::Scope profile(ProfileTiming::AimPreview);
    const auto before=ray;invalidate.attempted=true;++queries;
    const auto result=reinterpret_cast<RoomRay>(image+nativeLayout->collision.roomRay)(reinterpret_cast<void*>(world.room),&ray,0,6,UINT32_MAX,1,1,UINT32_MAX);
    Vec3 point;if(!M::Hit(before,ray,result,point)){++misses;return;}
    // Never temporarily clear player/item geometry flags as projectile Fire
    // does. A proven self/held contact is discarded, not shown as a target.
    const auto contact=C::Resolve(image,ray.reference,Read,nativeLayout->collision);
    if(ray.reference&&!contact.valid){++rejected;return;}
    if(contact.valid&&(contact.entity==player||W::HeldBy(image,player,contact.entity,0,Read,*nativeLayout)||W::HeldBy(image,player,contact.entity,1,Read,*nativeLayout))){++selfRejected;return;}
    World afterWorld;W::ShotSource afterSource;std::uintptr_t afterPlayer=0;
    const auto afterVisual=NativeWeaponKL2::SnapshotVisualDiagnostics();
    const auto& afterRaw=afterVisual.latest[side];
    const auto afterPose=Pose(afterRaw,hands.unitsPerMetre,scene,side);
    const bool newerPair=afterPose.pairId>pose.pairId&&M::NearbyPair(pose.pairId,afterPose.pairId);
    bool sameRender=afterRaw.valid&&afterRaw.hand==raw.hand&&afterRaw.physicalHand==physical&&
        M::SameSource(pose,afterPose)&&(Same(pose,afterPose)||newerPair);
    if(rebased&&!sameRender){
        NativeWeaponKL2::VisualSample checked;
        sameRender=NativeWeaponKL2::CaptureLaserMuzzle(hands,side,checked)&&Same(pose,Pose(checked,hands.unitsPerMetre,scene,side));
    }
    if(!enabled||generation!=epoch||!NativeDualKL2::SimulationCallbackActive(player)||!NativeWeaponKL2::RecoilSceneActive()||
       scene!=NativeWeaponKL2::RecoilSceneGeneration()||!W::CurrentPlayer(image,Read,afterPlayer,nativeLayout->player)||afterPlayer!=player||
       !W::HeldBy(image,player,raw.weapon,side,Read,*nativeLayout)||!W::CaptureShotSourceWindow(image,raw.weapon,Read,afterSource,nativeLayout->weapon)||!Same(source,afterSource)||
       !NativeWeaponKL2::RenderedShotReady(player,raw.weapon,side,raw.recenterAck,scene)||
       !CurrentWorld(afterWorld)||std::memcmp(&world,&afterWorld,sizeof(world))||!sameRender){++rejected;return;}
    Endpoint out;out.valid=true;out.pose=pose;out.point=point;out.tick=now;out.reference=ray.reference;out.world=world.room;
    if(!M::Match(pose,out.tick,point,pose,GetTickCount())){++rejected;return;}
    AcquireSRWLockExclusive(&endpointLock);if(enabled&&generation==epoch){
        endpoints[side]=out;displayContacts[side]={out,physical};invalidate.published=true;
    }ReleaseSRWLockExclusive(&endpointLock);++hits;
}
namespace {
void WeaponTick(std::uintptr_t player){
    if(!installed||!weaponCollision||!NativeDualKL2::SimulationCallbackActive(player))return;
    for(unsigned hand=0;hand<2;++hand){
        O::Request r;AcquireSRWLockShared(&weaponLock);r=weaponRequests[hand];ReleaseSRWLockShared(&weaponLock);
        auto& state=obstaclePhysics[hand];const auto now=GetTickCount();
        const auto retire=[&](){state={};AcquireSRWLockExclusive(&weaponLock);weaponCertificates[hand]={};ReleaseSRWLockExclusive(&weaponLock);};
        if(O::Valid(r)&&r.key.player==player&&now-r.tick<=120){obstacleItem=r.key.item;obstacleModel=r.key.model;obstacleHand=hand;}
        if(O::Valid(r)&&r.key.player==player&&now-r.tick<=120&&O::Same(state.pose.request.key,r.key)){
            if(state.tick&&now-state.tick<33)continue;
            if(state.tick&&now-state.tick<100&&O::Distance(r.wrist.position,state.pose.request.wrist.position)<.001f*r.units&&
               NativeCameraMath::Dot(r.wrist.basis.forward,state.pose.request.wrist.basis.forward)>.99999f&&
               NativeCameraMath::Dot(r.wrist.basis.up,state.pose.request.wrist.basis.up)>.99999f)continue;
        }
        std::uintptr_t current=0;W::ShotSource source;std::uint32_t rig=0;World world;
        if(!O::Valid(r)||r.key.player!=player||now-r.tick>120||!NativeWeaponKL2::RecoilSceneActive()||r.key.scene!=NativeWeaponKL2::RecoilSceneGeneration()||
           !W::CurrentPlayer(image,Read,current,nativeLayout->player)||current!=player||!Value(player+0x70,rig)||rig!=r.key.rig||
           (!W::HeldBy(image,player,r.key.item,0,Read,*nativeLayout)&&!W::HeldBy(image,player,r.key.item,1,Read,*nativeLayout))||
           !W::CaptureShotSourceWindow(image,r.key.item,Read,source,nativeLayout->weapon)||source.root!=r.key.root||source.model!=r.key.model||
           source.marker!=r.key.marker||source.markerGeometry!=r.key.markerGeometry||!CurrentWorld(world)){
            if(O::Valid(r)&&r.key.player==player&&now-r.tick<=120){++obstacleRejected;obstacleReason=1;}retire();continue;}
        NativeHelicopterKL2::Cabin cabin;std::uintptr_t carrier=0;NativeCameraMath::CameraPose carrierFrame;
        if(nativeLayout==&Kl2NativeStartLayout::Standard&&NativeHelicopterKL2::Capture(image,player,Read,cabin)){
            std::uint32_t geometry=0;if(!Value(cabin.carrier+4,geometry)||!NativeCameraKL2Anchor::World(geometry,Read,carrierFrame)){retire();continue;}
            carrier=cabin.carrier;
            // Requests are queued render poses; move them with the cabin to
            // the current simulation time, without rebasing ordinary walking.
            const auto actorWorld=NativeHelicopterKL2::World(cabin.frame,cabin.local);
            r.wrist=NativeHelicopterKL2::World(actorWorld,NativeHelicopterKL2::Local(r.actorRoot,r.wrist));r.actorRoot=actorWorld;
        }
        if(state.carrier!=carrier)state.pose={};state.carrier=carrier;state.tick=now;
        auto next=state.pose;
        if(carrier&&next.barrier.valid){
            const auto move=[&](Vec3 p){return NativeCameraMath::Add(carrierFrame.position,NativeHelicopterKL2::WorldVector(carrierFrame.basis,
                NativeHelicopterKL2::LocalVector(state.carrierFrame.basis,NativeCameraMath::Subtract(p,state.carrierFrame.position))));};
            next.barrier.previous=move(next.barrier.previous);next.barrier.point=move(next.barrier.point);
            next.barrier.outward=NativeHelicopterKL2::WorldVector(carrierFrame.basis,NativeHelicopterKL2::LocalVector(state.carrierFrame.basis,next.barrier.outward));
        }
        NativeCameraMath::CameraPose safe;bool blocked=false;unsigned count=0;
        const bool solved=O::Solve(next,r,[&](Vec3 a,Vec3 b,float& fraction){return Segment(world,player,a,b,r.units,fraction,count);},safe,blocked);
        obstacleQueries+=count;
        World after;W::ShotSource afterSource;std::uintptr_t afterPlayer=0;
        if(!solved||!weaponCollision||!NativeDualKL2::SimulationCallbackActive(player)||!NativeWeaponKL2::RecoilSceneActive()||r.key.scene!=NativeWeaponKL2::RecoilSceneGeneration()||
           !W::CurrentPlayer(image,Read,afterPlayer,nativeLayout->player)||afterPlayer!=player||!W::CaptureShotSourceWindow(image,r.key.item,Read,afterSource,nativeLayout->weapon)||!Same(source,afterSource)||
           (!W::HeldBy(image,player,r.key.item,0,Read,*nativeLayout)&&!W::HeldBy(image,player,r.key.item,1,Read,*nativeLayout))||!CurrentWorld(after)||std::memcmp(&world,&after,sizeof(world))){++obstacleRejected;obstacleReason=2;retire();continue;}
        obstacleReason=0;obstacleCorrection=O::Distance(safe.position,r.wrist.position)/r.units;
        NativeCameraMath::Quat rotation;if(NativeRigMath::RelativeRotation(r.wrist.basis,safe.basis,rotation))obstacleLift=2.f*std::acos(std::clamp(rotation.w,-1.f,1.f))*57.2957795f;
        state.pose=next;state.carrierFrame=carrierFrame;WeaponCertificate c;c.valid=true;c.blocked=blocked;c.occluded=next.occluded;c.request=r;c.safe=safe;c.tick=now;c.carrier=carrier;
        AcquireSRWLockExclusive(&weaponLock);weaponCertificates[hand]=c;ReleaseSRWLockExclusive(&weaponLock);if(blocked)++obstacleContacts;
    }
}
}
bool ConstrainWeapon(const WeaponRequest& r,NativeCameraMath::CameraPose& target){
    if(!installed||!weaponCollision||!O::Valid(r))return false;
    WeaponCertificate c;AcquireSRWLockExclusive(&weaponLock);weaponRequests[r.key.hand]=r;c=weaponCertificates[r.key.hand];ReleaseSRWLockExclusive(&weaponLock);++obstacleRequests;
    struct Applied {bool valid=false,corrected=false;O::Key key{};std::uint64_t pair=UINT64_MAX;DWORD tick=0;float lift=0,tuck=0;};
    thread_local Applied history[2];auto& last=history[r.key.hand];const auto now=GetTickCount();
    if(last.valid&&O::Same(last.key,r.key)&&last.pair==r.pair){if(last.corrected)O::HighReady(r,last.lift,last.tuck,target);return last.corrected;}
    const bool same=last.valid&&O::Same(last.key,r.key)&&now-last.tick<=150;
    const bool fresh=c.valid&&O::Same(c.request.key,r.key)&&now-c.tick<=100&&
        O::Distance(c.request.wrist.position,r.wrist.position)<=.08f*r.units&&
        NativeCameraMath::Dot(c.request.wrist.basis.forward,r.wrist.basis.forward)>.9063f&&
        NativeCameraMath::Dot(c.request.wrist.basis.up,r.wrist.basis.up)>.9063f;
    const bool blocked=fresh&&c.blocked;float lift=0,tuck=0;
    if(blocked){
        NativeCameraMath::Quat rotation;
        if(!NativeRigMath::RelativeRotation(c.request.wrist.basis,c.safe.basis,rotation))return false;
        lift=2.f*std::acos(std::clamp(std::fabs(rotation.w),0.f,1.f))*57.2957795f;
        tuck=(std::min)(.06f,O::Distance(c.safe.position,c.request.wrist.position)/r.units);}
    {const float dt=same?(std::min)(.05f,float(now-last.tick)*.001f):1.f/90.f;
        const float t=1.f-std::exp(-dt/(blocked?.075f:.055f)),oldLift=same?last.lift:0,oldTuck=same?last.tuck:0;
        lift=oldLift+(lift-oldLift)*t;tuck=oldTuck+(tuck-oldTuck)*t;
        // Rate cap also applies to the very first contact for a new item.
        lift=oldLift+std::clamp(lift-oldLift,-540.f*dt,360.f*dt);}
    const bool corrected=lift>.1f||tuck>.001f;last={true,corrected,r.key,r.pair,now,lift,tuck};
    const bool occluded=fresh&&c.occluded;
    if(occluded)++obstacleOccluded;if(corrected){if(!O::HighReady(r,lift,tuck,target))return false;++obstacleApplied;}return corrected;
}

void SetWeaponCollisionEnabled(bool value){weaponCollision=value;if(!value){AcquireSRWLockExclusive(&weaponLock);
    for(unsigned i=0;i<2;++i){weaponRequests[i]={};weaponCertificates[i]={};}ReleaseSRWLockExclusive(&weaponLock);}}
WeaponCollisionStats WeaponCollisions(){WeaponCollisionStats s;s.requests=obstacleRequests;s.queries=obstacleQueries;s.contacts=obstacleContacts;s.applied=obstacleApplied;s.rejected=obstacleRejected;s.occludedSamples=obstacleOccluded;s.item=obstacleItem;s.model=obstacleModel;s.hand=obstacleHand;s.lastReject=obstacleReason;s.correctionMetres=obstacleCorrection;s.liftDegrees=obstacleLift;return s;}
bool ReadEndpoint(const NativeWeaponKL2::VisualSample& current,float units,Endpoint& output){
    if(!enabled||!installed||!current.valid||current.hand<0||current.hand>1||!NativeWeaponKL2::RecoilSceneActive()||
       !VrInventoryKL2::Visible(current.player,current.weapon))return false;
    Endpoint value;AcquireSRWLockShared(&endpointLock);value=endpoints[current.hand];ReleaseSRWLockShared(&endpointLock);
    const auto pose=Pose(current,units,NativeWeaponKL2::RecoilSceneGeneration(),unsigned(current.hand));
    if(!value.valid||!M::Match(value.pose,value.tick,value.point,pose,GetTickCount()))return false;output=value;return true;
}
RenderRays SnapshotRenderRays(std::uint64_t pair,std::uint32_t ack,bool compareWrist){
    RenderRays rays{};
    if(!enabled||!installed||!NativeWeaponKL2::RecoilSceneActive())return rays;
    const auto scene=NativeWeaponKL2::RecoilSceneGeneration();
    const auto generation=epoch.load();
    NativeHandsKL2::VisualFrame hands;
    if(!DrawHands(pair,ack,hands))return rays;
    const auto visual=NativeWeaponKL2::SnapshotVisualDiagnostics();
    DisplayContact contacts[2];
    AcquireSRWLockShared(&endpointLock);
    contacts[0]=displayContacts[0];contacts[1]=displayContacts[1];
    ReleaseSRWLockShared(&endpointLock);
    const auto now=GetTickCount();
    if(!hands.tick||now-hands.tick>M::RenderAgeMs)return rays;
    for(unsigned side=0;side<rays.size();++side){
        NativeWeaponKL2::VisualSample sample;bool rebased=false;
        if(!MuzzleSample(hands,side,visual.latest[side],sample,rebased))continue;
        const auto pose=Pose(sample,hands.unitsPerMetre,scene,side);
        const auto& hit=contacts[side].endpoint;
        const auto physical=sample.physicalHand;
        if(!M::Valid(pose,now,M::RenderAgeMs)||
           !W::HeldBy(image,hands.player,sample.weapon,side,Read,*nativeLayout))continue;
        auto direction=pose.direction;
        const bool sameContact=hit.valid&&contacts[side].physical==physical&&M::SameSource(hit.pose,pose);
        const bool hasContact=sameContact&&M::RenderContact(hit.pose,hit.tick,hit.point,pose,now,direction);
        float preview=AimRayMath::MaximumMuzzlePreviewMetres;
        if(!hasContact&&sameContact&&now-hit.tick<=M::RenderAgeMs){
            const auto delta=Subtract(hit.point,pose.muzzle);
            const float length=std::sqrt(Dot(delta,delta));
            Vec3 axis;
            if(AimRayMath::Unit(pose.direction,axis)&&Dot(delta,axis)>=.82f*length)
                preview=std::clamp(length/pose.units-.035f,0.f,preview);
        }
        rays[side]={pose.muzzle,direction,compareWrist?hands.finalWrist[physical].basis.right:direction,
            hasContact?hit.point:Vec3{},pose.units,preview,hasContact};
    }
    if(generation!=epoch.load()||scene!=NativeWeaponKL2::RecoilSceneGeneration()||!NativeWeaponKL2::RecoilSceneActive())return {};
    return rays;
}
bool ReadTarget(std::uintptr_t player,std::uint64_t pair,std::uint32_t ack,float units,
                unsigned physicalHand,bool dualHeld,bool nativeLeftOnly,Target& output,Target* secondary){
    if(!enabled||!installed||!NativeWeaponKL2::RecoilSceneActive())return false;
    const auto scene=NativeWeaponKL2::RecoilSceneGeneration();const auto generation=epoch.load();
    NativeHandsKL2::VisualFrame hands;
    if(!DrawHands(pair,ack,hands)||hands.player!=player||hands.unitsPerMetre!=units)return false;
    const auto now=GetTickCount();
    if(!hands.tick||now-hands.tick>M::RenderAgeMs)return false;
    const auto visual=NativeWeaponKL2::SnapshotVisualDiagnostics();M::Pose poses[2];bool owned[2]{};
    NativeWeaponKL2::VisualSample samples[2];
    for(unsigned side=0;side<2;++side){
        auto& sample=samples[side];bool rebased=false;
        if(!MuzzleSample(hands,side,visual.latest[side],sample,rebased))continue;
        poses[side]=Pose(sample,units,scene,side);
        owned[side]=sample.valid&&sample.hand==int(side)&&W::HeldBy(image,player,sample.weapon,side,Read,*nativeLayout);
    }
    const auto side=M::SelectSide(poses,owned,player,pair,ack,now,physicalHand,dualHeld,nativeLeftOnly,M::RenderAgeMs,
        VrInventoryKL2::Enabled()?hands.weaponHand:1u);
    if(side>1)return false;
    // Use one ownership snapshot for both weapons and both eyes.
    DisplayContact contacts[2];
    AcquireSRWLockShared(&endpointLock);
    contacts[0]=displayContacts[0];contacts[1]=displayContacts[1];
    ReleaseSRWLockShared(&endpointLock);
    const auto solve=[&](unsigned native,Target& target){
        const auto& previous=contacts[native];
        const auto& hit=previous.endpoint;
        const auto contactTick=hit.valid&&previous.physical==samples[native].physicalHand?hit.tick:0;
        target.ray=samples[native];
        return M::ReticlePoint(poses[native],now,hit.pose,contactTick,hit.point,target.point,target.hasContact);
    };
    Target value,other;
    if(!solve(side,value))return false;
    if(secondary){
        *secondary={};
        if(dualHeld&&samples[side].physicalHand==physicalHand&&samples[1-side].physicalHand==1-physicalHand&&
           solve(1-side,other))*secondary=other;
    }
    if(generation!=epoch.load()||scene!=NativeWeaponKL2::RecoilSceneGeneration()||!NativeWeaponKL2::RecoilSceneActive())return false;
    output=value;return true;
}
std::uintptr_t SceneToken(std::uintptr_t player){
    if(!installed||!NativeDualKL2::SimulationCallbackActive(player)||!NativeWeaponKL2::RecoilSceneActive())return 0;
    std::uintptr_t current=0;World world;return W::CurrentPlayer(image,Read,current,nativeLayout->player)&&current==player&&CurrentWorld(world)?world.room:0;
}
bool TraceStrike(std::uintptr_t player,Vec3 from,Vec3 to,float units,std::uintptr_t flyingGun,StrikeContact& contact){
    contact={};
    if(!std::isfinite(units)||units<1||units>1000||!SceneToken(player))return false;
    World world,after;
    float fraction=1;
    unsigned count=0;
    StrikeContact first;
    if(!CurrentWorld(world)||!Segment(world,player,from,to,units,fraction,count,false,&first,flyingGun)||
       !CurrentWorld(after)||std::memcmp(&world,&after,sizeof(world))||
       !NativeDualKL2::SimulationCallbackActive(player))return false;
    contact=first;
    return true;
}
bool TraceFloor(std::uintptr_t player,Vec3 from,float units,float& floor){
    if(!NativeCameraMath::Finite(from)||!std::isfinite(units)||units<1||units>1000||!SceneToken(player))return false;
    World world;if(!CurrentWorld(world))return false;auto start=NativeCameraMath::Add(from,{0,.08f*units,0});const float bottom=from.y-8.f*units;
    for(unsigned attempt=0;attempt<4&&start.y>bottom;++attempt){
        M::Query ray;ray.start=start;ray.delta={0,bottom-start.y,0};const auto before=ray;
        const auto result=reinterpret_cast<RoomRay>(image+nativeLayout->collision.roomRay)(reinterpret_cast<void*>(world.room),&ray,0,6,UINT32_MAX,1,1,UINT32_MAX);
        Vec3 point;if(!M::Hit(before,ray,result,point))return false;
        const auto contact=C::Resolve(image,ray.reference,Read,nativeLayout->collision);
        if(ray.reference&&!contact.valid)return false;
        World after;if(!CurrentWorld(after)||std::memcmp(&world,&after,sizeof(world))||!NativeDualKL2::SimulationCallbackActive(player))return false;
        if(ray.reference&&(contact.entity==player||W::HeldBy(image,player,contact.entity,0,Read,*nativeLayout)||W::HeldBy(image,player,contact.entity,1,Read,*nativeLayout))){start=NativeCameraMath::Add(point,{0,-.06f*units,0});continue;}
        floor=point.y;return true;
    }return false;
}
bool TraceHeadClearance(std::uintptr_t player,Vec3 eye,float units,float& fade,unsigned& count,std::uint32_t reference,
                        bool* penetrated,HeadSurface* surface,Vec3 advance){
    count=0;if(!NativeCameraMath::Finite(eye)||!std::isfinite(units)||units<1||units>1000||!SceneToken(player))return false;
    World world;if(!CurrentWorld(world))return false;
    struct Tracked {std::uintptr_t player=0,room=0,carrier=0;NativeCameraMath::CameraPose carrierFrame{};std::uint32_t scene=0,reference=0;DWORD tick=0,start=0;float units=0;NativeHeadClearanceKL2Math::State head{};};
    thread_local Tracked tracked;const auto now=GetTickCount();const auto scene=NativeWeaponKL2::RecoilSceneGeneration();
    if(tracked.player!=player||tracked.room!=world.room||tracked.scene!=scene||tracked.reference!=reference||tracked.units!=units||now-tracked.tick>250){
        tracked={};tracked.player=player;tracked.room=world.room;tracked.scene=scene;tracked.reference=reference;tracked.units=units;tracked.start=now;
    }
    auto next=tracked.head;NativeHelicopterKL2::Cabin cabin;std::uintptr_t carrier=0;NativeCameraMath::CameraPose carrierFrame;
    if(nativeLayout==&Kl2NativeStartLayout::Standard&&NativeHelicopterKL2::Capture(image,player,Read,cabin)){
        std::uint32_t geometry=0;if(!Value(cabin.carrier+4,geometry)||!NativeCameraKL2Anchor::World(geometry,Read,carrierFrame))return false;carrier=cabin.carrier;
        if(tracked.carrier==carrier&&next.valid){
            const auto move=[&](Vec3 p){return NativeCameraMath::Add(carrierFrame.position,NativeHelicopterKL2::WorldVector(carrierFrame.basis,
                NativeHelicopterKL2::LocalVector(tracked.carrierFrame.basis,NativeCameraMath::Subtract(p,tracked.carrierFrame.position))));};
            next.previous=move(next.previous);next.point=move(next.point);
            next.outward=NativeHelicopterKL2::WorldVector(carrierFrame.basis,NativeHelicopterKL2::LocalVector(tracked.carrierFrame.basis,next.outward));
        }
    }
    if(carrier!=tracked.carrier||now-tracked.start<350)next={};float target=0;bool inside=false;
    const auto trace=[&](Vec3 a,Vec3 b,float& fraction){return Segment(world,player,a,b,units,fraction,count,true);};
    if(!NativeHeadClearanceKL2Math::Probe(next,eye,units,trace,target,inside))return false;
    auto plane=next;
    if(!plane.contact)plane={};
    if(!carrier&&!plane.fitted&&surface&&NativeCameraMath::Dot(advance,advance)>.001f*.001f*units*units){
        NativeHeadClearanceKL2Math::State ahead;
        if(NativeHeadClearanceKL2Math::Ahead(eye,advance,units,trace,ahead)&&ahead.fitted){
            plane=ahead;
            if(NativeCameraMath::Dot(NativeCameraMath::Subtract(eye,plane.point),plane.outward)<.10f*units){
                next.contact=next.fitted=true;
                next.point=plane.point;next.outward=plane.outward;
            }
        }
    }
    World after;if(!CurrentWorld(after)||std::memcmp(&world,&after,sizeof(world))||!NativeDualKL2::SimulationCallbackActive(player))return false;
    tracked.head=next;tracked.carrier=carrier;tracked.carrierFrame=carrierFrame;tracked.tick=now;fade=target;if(penetrated)*penetrated=inside;
    if(surface){HeadSurface out;out.valid=plane.fitted;out.point=plane.point;out.outward=plane.outward;
        out.carrier=carrier;out.carrierFrame=carrierFrame;*surface=out;}return true;
}
bool TraceHeadMotion(std::uintptr_t player,Vec3 from,Vec3 to,float units,Vec3& safe,bool& blocked,unsigned& count){
    count=0;if(!NativeCameraMath::Finite(from)||!NativeCameraMath::Finite(to)||!std::isfinite(units)||units<1||units>1000||!SceneToken(player))return false;
    const auto delta=NativeCameraMath::Subtract(to,from);const float distance=std::sqrt(NativeCameraMath::Dot(delta,delta));
    if(distance>.65f*units)return false;if(distance<.001f*units){safe=to;blocked=false;return true;}
    World world;if(!CurrentWorld(world))return false;float fraction=1.f;
    // Nine parallel traces guard a padded head volume, rather than allowing
    // the eye centre to touch a wall. Native actor capsule handles foot motion.
    for(unsigned sample=0;sample<9;++sample){
        const float radius=.09f*units;
        Vec3 pad=sample?Vec3{((sample-1)&1)?radius:-radius,((sample-1)&2)?radius:-radius,((sample-1)&4)?radius:-radius}:Vec3{};
        auto start=NativeCameraMath::Add(from,pad);const auto end=NativeCameraMath::Add(to,pad);bool complete=false;
        for(unsigned attempt=0;attempt<4;++attempt){
            M::Query ray;ray.start=start;ray.delta=NativeCameraMath::Subtract(end,start);const auto before=ray;++count;
            const auto result=reinterpret_cast<RoomRay>(image+nativeLayout->collision.roomRay)(reinterpret_cast<void*>(world.room),&ray,0,6,UINT32_MAX,1,1,UINT32_MAX);
            if(!(result&0xFF)){if(std::memcmp(&before.start,&ray.start,sizeof(Vec3))||std::memcmp(&before.delta,&ray.delta,sizeof(Vec3)))return false;complete=true;break;}
            Vec3 point;if(!M::Hit(before,ray,result,point))return false;
            const auto contact=C::Resolve(image,ray.reference,Read,nativeLayout->collision);if(ray.reference&&!contact.valid)return false;
            if(contact.valid&&(contact.entity==player||W::HeldBy(image,player,contact.entity,0,Read,*nativeLayout)||W::HeldBy(image,player,contact.entity,1,Read,*nativeLayout))){
                start=NativeCameraMath::Add(point,NativeCameraMath::Scale(delta,.01f*units/distance));
                if(NativeCameraMath::Dot(NativeCameraMath::Subtract(end,start),delta)<=0){complete=true;break;}continue;
            }
            const auto travel=NativeCameraMath::Subtract(point,NativeCameraMath::Add(from,pad));
            fraction=(std::min)(fraction,(std::max)(0.f,NativeCameraMath::Dot(travel,delta)/(distance*distance)-.005f*units/distance));complete=true;break;
        }
        if(!complete)return false;
    }
    World after;if(!CurrentWorld(after)||std::memcmp(&world,&after,sizeof(world))||!NativeDualKL2::SimulationCallbackActive(player))return false;
    safe=NativeCameraMath::Add(from,NativeCameraMath::Scale(delta,fraction));blocked=fraction<.999f;return true;
}
Stats Snapshot(){Stats out;out.installed=installed;out.enabled=enabled;out.queries=queries;out.hits=hits;out.misses=misses;out.rejected=rejected;
    out.selfRejected=selfRejected;out.threadRejected=threadRejected;out.rateLimited=rateLimited;out.tick=latestTick;out.thread=latestThread;return out;}
}
