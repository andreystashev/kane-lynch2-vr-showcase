#pragma once
#include "native_camera_kl2_anchor.hpp"
#include "native_projectile_kl2_collision.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <string>

// Observation only. Entity geometry position, component target setup and
// arguments entering native trajectory/body setters are distinct evidence.
// Nothing here claims that an unqualified +88 method is a physics position.
namespace NativeProjectileKL2Trace {
using Vec3=NativeCameraMath::Vec3;
constexpr unsigned MaximumShots=32,MaximumEvents=16,MaximumEntities=4;
enum class Stage:unsigned {EntityPosition=1,BallisticTarget,HavokTarget,Trajectory,BodyVector,OriginBlend,OriginShift,Parameters,GenericTarget,EntityQualificationReject,GenericRay,GenericImpact};
inline const char* StageName(Stage stage){
    constexpr const char* names[]={"unknown","entity_geometry_position","ballistic_target","havok_target","trajectory_inputs",
        "body_setter_vector","native_origin_blend","native_origin_shift","parameters","generic_projectile_target","entity_qualification_reject",
        "generic_native_ray","generic_native_impact"};
    const auto index=static_cast<unsigned>(stage);return index<sizeof(names)/sizeof(names[0])?names[index]:names[0];
}
struct Input {
    std::uintptr_t player=0,weapon=0,root=0;
    std::uint64_t pairId=0;
    std::uint32_t recenterAck=0;
    int hand=-1;float unitsPerMetre=0;
    Vec3 muzzle{},target{};
    bool ffFire=false,nativeNearbyOrigin=false;
    unsigned nativeNearbyOriginMode=0;
};
struct Event {
    struct Collision {
        bool qualified=false,sampled=false,hitKnown=false,hit=false,requestedValid=false,returnedValid=false,updateOnly=false;
        std::uintptr_t query=0,world=0,worldVtable=0;
        unsigned queryCalls=0;
        std::uint32_t qualificationMask=0;
        float requestedDistance=0,returnedDistance=0;
        std::uint32_t componentFlags=0,sourceReference=0,secondaryReference=0,previousReference=0;
        std::array<std::uint32_t,3> exclusionGeometryFlags{};
        std::array<bool,3> exclusionGeometryFlagsKnown{};
        std::array<std::uint32_t,6> nativeArguments{};
        NativeProjectileKL2Collision::Ray before,after;
        NativeProjectileKL2Collision::Reference source,secondary,previous,contact;
    } collision;
    Stage stage=Stage::EntityPosition;
    std::uint32_t tick=0,callerRva=0;
    std::uintptr_t entity=0,entityVtable=0,geometry=0,component=0,componentVtable=0;
    std::uintptr_t body=0,bodyVtable=0,bodyInterfaceVtable=0,trajectory=0;
    std::uint32_t reasonMask=0;
    std::uintptr_t geometryOwner=0,positionMethod=0,dispatchMethod=0,dispatchDelegateMethod=0;
    bool argumentValid=false,beforeValid=false,afterValid=false;
    Vec3 argument{},before{},after{};
    std::array<Vec3,3> vectors{};std::array<bool,3> vectorValid{};
    float scalars[2]{};
};
struct Shot {
    std::uint64_t serial=0;
    std::uint32_t tick=0,thread=0;
    Input input;
    bool complete=false;
    unsigned count=0,dropped=0;
    std::array<Event,MaximumEvents> events{};
};
// Portable bounded recorder. Serial identity prevents a late/foreign callback
// from modifying a ring slot already reused by another local tracked Fire.
struct Store {
    std::uint64_t serial=0,totalEvents=0,droppedEvents=0;
    std::array<Shot,MaximumShots> shots{};
    std::uint64_t Begin(const Input& input,std::uint32_t tick,std::uint32_t thread){
        if(!++serial)++serial;
        auto& shot=shots[(serial-1)%MaximumShots];shot={};shot.serial=serial;shot.input=input;shot.tick=tick;shot.thread=thread;
        return serial;
    }
    bool Append(std::uint64_t id,const Event& event){
        if(!id)return false;auto& shot=shots[(id-1)%MaximumShots];
        if(shot.serial!=id||shot.complete){++droppedEvents;return false;}
        if(shot.count==MaximumEvents){++shot.dropped;++droppedEvents;return false;}
        shot.events[shot.count++]=event;++totalEvents;return true;
    }
    void End(std::uint64_t id){if(id&&shots[(id-1)%MaximumShots].serial==id)shots[(id-1)%MaximumShots].complete=true;}
};
struct Entity {
    std::uintptr_t entity=0,vtable=0,geometry=0;
};
inline bool Address(std::uintptr_t at,std::size_t bytes){return at>=0x10000&&bytes<=UINT32_MAX&&at<=UINT32_MAX-bytes;}
enum QualificationReason:std::uint32_t {
    EntityAddress=1u,EntityVtableRead=2u,EntityVtableRange=4u,PositionRead=8u,PositionMismatch=16u,
    DispatchRead=32u,DispatchMismatch=64u,GeometryRead=128u,GeometryAddress=256u,
    GeometryOwnerRead=512u,GeometryOwnerMismatch=1024u,EntityBudget=2048u,
    DispatchDelegateRead=4096u,DispatchDelegateMismatch=8192u
};
// ZSTDOBJ forwards virtual +130 through its separately pinned +120.
// This does not authorize other classes sharing the forwarding function.
constexpr std::uintptr_t StdObjectVtableRva=0x7A113C,StdObjectDispatchRva=0x3DA000,StdObjectDelegateRva=0x387250;
struct Qualification {
    Entity raw;
    std::uint32_t reasonMask=0;
    std::uintptr_t geometryOwner=0,positionMethod=0,dispatchMethod=0,dispatchDelegateMethod=0;
};
// A failed qualification may be logged from the exact native setter scope.
// Raw words below never authorize World(), a body read, or a simulation write.
template<class Read> Qualification InspectEntity(std::uintptr_t image,std::uintptr_t entity,Read read){
    Qualification out;out.raw.entity=entity;
    const auto word=[&](std::uintptr_t at,std::uint32_t& value){return Address(at,4)&&read(at,&value,4);};
    std::uint32_t vt=0,geometry=0,owner=0,position=0,dispatch=0,delegate=0;
    if(!Address(entity,8)){out.reasonMask=EntityAddress;return out;}
    if(!word(entity,vt))out.reasonMask|=EntityVtableRead;
    else if(vt<image+0x710000||vt>=image+0x8D7000)out.reasonMask|=EntityVtableRange;
    else {
        if(!word(vt+0x88,position))out.reasonMask|=PositionRead;
        else if(position!=image+0x2A5E20)out.reasonMask|=PositionMismatch;
        if(!word(vt+0x130,dispatch))out.reasonMask|=DispatchRead;
        else if(vt==image+StdObjectVtableRva){
            if(dispatch!=image+StdObjectDispatchRva)out.reasonMask|=DispatchMismatch;
            if(!word(vt+0x120,delegate))out.reasonMask|=DispatchDelegateRead;
            else if(delegate!=image+StdObjectDelegateRva)out.reasonMask|=DispatchDelegateMismatch;
        }else if(dispatch!=image+0x1A4A0)out.reasonMask|=DispatchMismatch;
    }
    if(!word(entity+4,geometry))out.reasonMask|=GeometryRead;
    else if(!Address(geometry,0x64))out.reasonMask|=GeometryAddress;
    else if(!word(geometry+0x60,owner))out.reasonMask|=GeometryOwnerRead;
    else if(owner!=entity)out.reasonMask|=GeometryOwnerMismatch;
    out.raw.vtable=vt;out.raw.geometry=geometry;out.geometryOwner=owner;out.positionMethod=position;out.dispatchMethod=dispatch;out.dispatchDelegateMethod=delegate;
    return out;
}
template<class Read> bool EntityOwner(std::uintptr_t image,std::uintptr_t entity,Read read,Entity& output){
    const auto probe=InspectEntity(image,entity,read);if(probe.reasonMask)return false;output=probe.raw;return true;
}
inline bool ComponentType(std::uintptr_t image,std::uintptr_t vtable){
    return vtable==image+0x7A910C||vtable==image+0x7A91BC||vtable==image+0x7C08B4||vtable==image+0x7A925C;
}
struct Token {
    std::uint64_t serial=0;
    std::uintptr_t weapon=0,component=0,body=0,trajectory=0;
    unsigned count=0;std::array<std::uintptr_t,MaximumEntities> entities{};
    unsigned rejectedCount=0;std::array<std::uintptr_t,MaximumEntities> rejectedEntities{};
    std::uintptr_t query=0;
    bool genericUpdate=false,genericDistance=false,raySampled=false,impactSampled=false;
    bool ClaimRay(){if(raySampled)return false;raySampled=true;return true;}
    bool ClaimImpact(){if(impactSampled)return false;impactSampled=true;return true;}
    bool Owns(std::uintptr_t entity)const{for(unsigned i=0;i<count;++i)if(entities[i]==entity)return true;return false;}
    bool Add(std::uintptr_t entity){if(Owns(entity))return true;if(count==MaximumEntities)return false;entities[count++]=entity;return true;}
    bool RecordReject(std::uintptr_t entity){for(unsigned i=0;i<rejectedCount;++i)if(rejectedEntities[i]==entity)return false;
        if(rejectedCount==MaximumEntities)return false;rejectedEntities[rejectedCount++]=entity;return true;}
};
struct Snapshot {
    bool installed=false;
    // These legacy flags do not describe the separately qualified synchronous
    // Generic query/impact chain below. No Havok body position getter or full
    // collision-to-NPC-damage path is qualified by this observer.
    bool contactQualified=false,physicsPositionQualified=false;
    bool genericCollisionQualified=false;
    std::uint64_t genericQueries=0,genericHits=0,genericImpacts=0;
    std::uint64_t entityRejected=0,componentRejected=0;
    Store store;
};
using LogCallback=void(*)(const char*);
bool Install(LogCallback log);
Snapshot ReadSnapshot();
bool ActiveOwnedFire(std::uintptr_t weapon);
std::string ShotJSON(const Shot& shot);
// Worker only: one bounded JSON object, no newline. Hooks never call this.
void WriteShotJSON(std::FILE* output,const Shot& shot);
class FireScope {
    Token previous;std::uint64_t serial=0;
public:
    explicit FireScope(const Input& input);
    ~FireScope();
    FireScope(const FireScope&)=delete;
};
class SuspendForeignFire {
    Token previous;bool restore=false;
public:
    explicit SuspendForeignFire(std::uintptr_t weapon);
    ~SuspendForeignFire();
};
void ObserveOrigin(std::uint32_t callerRva,const Vec3* base,const Vec3* direction,float distance,
                   const Vec3& nativeResult,const Vec3& finalResult);
void ObserveParameters(std::uintptr_t parameters);
}
