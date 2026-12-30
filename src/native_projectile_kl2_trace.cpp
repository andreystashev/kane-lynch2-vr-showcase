#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "MinHook.h"
#include "native_projectile_kl2_trace.hpp"
#include "profile.hpp"
#include <atomic>
#include <cmath>
#include <cstring>

namespace NativeProjectileKL2Trace {
namespace {
std::uintptr_t image=0;
std::atomic<bool> installed{false};
std::atomic<std::uint64_t> entityRejected{0},componentRejected{0};
std::atomic<std::uint64_t> genericQueries{0},genericHits{0},genericImpacts{0};
SRWLOCK traceLock=SRWLOCK_INIT;
Store store;
thread_local Token context;
thread_local Event* rayEvent=nullptr;
namespace Collision=NativeProjectileKL2Collision;
// Several callers ignore EAX, but these are shared native entrypoints. Forward
// the untouched native DWORD return even where its semantic type is unknown.
using VectorMethod=std::uintptr_t(__thiscall*)(void*,const Vec3*);
using Trajectory=std::uintptr_t(__thiscall*)(void*,const Vec3*,const Vec3*,const Vec3*,float,float);
VectorMethod originalPosition=nullptr,originalBallistic=nullptr,originalHavok=nullptr,originalBody=nullptr,originalGeneric=nullptr;
Trajectory originalTrajectory=nullptr;
using Update=std::uintptr_t(__thiscall*)(void*);
using Distance=float(__thiscall*)(void*,float);
using RoomRay=std::uintptr_t(__thiscall*)(void*,void*,std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t);
using Impact=std::uintptr_t(__thiscall*)(void*,void*);
Update originalUpdate=nullptr;
Distance originalDistance=nullptr;
RoomRay originalRoomRay=nullptr;
Impact originalImpact=nullptr;
bool ReadBytes(std::uintptr_t at,void* output,std::size_t bytes){
    if(!Address(at,bytes)||bytes>0x1000)return false;
    SIZE_T got=0;return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(at),output,bytes,&got)&&got==bytes;
}
template<class T> bool Read(std::uintptr_t at,T& value){return ReadBytes(at,&value,sizeof(value));}
bool Vector(const Vec3* source,Vec3& out){return source&&Read(reinterpret_cast<std::uintptr_t>(source),out)&&NativeCameraMath::Finite(out);}
bool Origin(const Entity& entity,Vec3& output){
    Entity current;if(!EntityOwner(image,entity.entity,ReadBytes,current)||current.geometry!=entity.geometry)return false;
    NativeCameraMath::CameraPose pose;
    if(!NativeCameraKL2Anchor::World(entity.geometry,ReadBytes,pose))return false;
    output=pose.position;return true;
}
void Append(const Event& event){AcquireSRWLockExclusive(&traceLock);store.Append(context.serial,event);ReleaseSRWLockExclusive(&traceLock);}
bool Component(std::uintptr_t component,Entity& entity,Event& event){
    std::uint32_t vt=0,owner=0;
    if(!context.serial||!Read(component,vt)||!ComponentType(image,vt)||!Read(component+0x24,owner)||
       !context.Owns(owner)||!EntityOwner(image,owner,ReadBytes,entity))return false;
    event.entity=entity.entity;event.entityVtable=entity.vtable;event.geometry=entity.geometry;
    event.component=component;event.componentVtable=vt;return true;
}
bool GenericQuery(std::uintptr_t component,std::uintptr_t query,Entity& entity,Event& event){
    return context.genericUpdate&&context.component==component&&context.query==query&&Component(component,entity,event)&&
        Collision::QueryOwner(image,component,entity.entity,entity.geometry,query,ReadBytes);
}
void CaptureCollisionReferences(Event& event){
    auto& probe=event.collision;
    Read(event.component+0x34,probe.sourceReference);Read(event.component+0x4C,probe.secondaryReference);
    Read(event.component+0x9C,probe.previousReference);Read(event.component+0x54,probe.componentFlags);
    probe.source=Collision::Resolve(image,probe.sourceReference,ReadBytes);
    probe.secondary=Collision::Resolve(image,probe.secondaryReference,ReadBytes);
    probe.previous=Collision::Resolve(image,probe.previousReference,ReadBytes);
    // ROOM leaves output fields available on a miss too. A readable old ZREF
    // must not become a claimed current contact unless native AL hit, or the
    // engine actually invoked this exact native impact callback with it.
    probe.contact={};probe.contact.reference=probe.after.hitReference;
    if(probe.after.hitReferenceKnown&&(event.stage==Stage::GenericImpact||(probe.hitKnown&&probe.hit)))
        probe.contact=Collision::Resolve(image,probe.after.hitReference,ReadBytes);
    const Collision::Reference references[]={probe.source,probe.secondary,probe.previous};
    for(unsigned i=0;i<3;++i)probe.exclusionGeometryFlagsKnown[i]=references[i].valid&&Read(references[i].geometry+0x3C,probe.exclusionGeometryFlags[i]);
}
std::uintptr_t __fastcall GenericUpdateHook(void* self,void*){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    if(!context.serial||caller!=image+0x10A8E3)return originalUpdate(self);
    const auto component=reinterpret_cast<std::uintptr_t>(self);Entity entity;Event proof;
    const bool owned=context.serial&&caller==image+0x10A8E3&&Component(component,entity,proof)&&
        proof.componentVtable==image+Collision::GenericVtable&&context.count&&entity.entity==context.entities[0];
    struct Restore {
        std::uintptr_t component=context.component,query=context.query;
        bool update=context.genericUpdate,distance=context.genericDistance;
        ~Restore(){context.component=component;context.query=query;context.genericUpdate=update;
            context.genericDistance=distance;}
    } restore;
    context.genericUpdate=false;context.genericDistance=false;
    if(owned){std::uint32_t query=0;
        if(Read(component+0x74,query)&&Collision::QueryOwner(image,component,entity.entity,entity.geometry,query,ReadBytes)){
            context.component=component;context.query=query;context.genericUpdate=true;
            context.genericDistance=false;
        }}
    const auto result=originalUpdate(self);
    if(context.genericUpdate&&context.ClaimRay()){
        Event event;event.stage=Stage::GenericRay;event.tick=GetTickCount();event.callerRva=0x10A8E3;
        Entity current;event.collision.qualified=GenericQuery(component,context.query,current,event);
        event.collision.updateOnly=true;event.collision.query=context.query;
        if(event.collision.qualified)CaptureCollisionReferences(event);Append(event);
    }
    return result;
}
float __fastcall GenericDistanceHook(void* self,void*,float distance){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    if(!context.genericUpdate||caller!=image+0x497582)return originalDistance(self,distance);
    const auto component=reinterpret_cast<std::uintptr_t>(self);Entity entity;Event event;
    const bool owned=context.serial&&caller==image+0x497582&&GenericQuery(component,context.query,entity,event);
    if(!owned)return originalDistance(self,distance);
    const bool sample=context.ClaimRay();
    struct Restore {Event* previous=rayEvent;bool distance=context.genericDistance;
        ~Restore(){rayEvent=previous;context.genericDistance=distance;}} restore;
    context.genericDistance=true;
    if(sample){event.stage=Stage::GenericRay;event.tick=GetTickCount();event.callerRva=0x497582;
        event.collision.query=context.query;event.collision.qualified=true;
        event.collision.requestedValid=std::isfinite(distance);if(event.collision.requestedValid)event.collision.requestedDistance=distance;
        CaptureCollisionReferences(event);rayEvent=&event;
    }else rayEvent=nullptr;
    const float result=originalDistance(self,distance);
    if(sample){event.collision.returnedValid=std::isfinite(result);if(event.collision.returnedValid)event.collision.returnedDistance=result;
        Append(event);}
    return result;
}
std::uintptr_t __fastcall GenericRoomRayHook(void* self,void*,void* query,std::uint32_t a1,std::uint32_t a2,std::uint32_t a3,
                                          std::uint32_t a4,std::uint32_t a5,std::uint32_t a6){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    if(!context.genericDistance||caller!=image+0xCD629)return originalRoomRay(self,query,a1,a2,a3,a4,a5,a6);
    const auto address=reinterpret_cast<std::uintptr_t>(query),world=reinterpret_cast<std::uintptr_t>(self);
    Entity entity;Event proof;std::uint32_t vt=0,method=0,app=0,engine=0,currentWorld=0;
    std::uint32_t reasons=0;
    if(!GenericQuery(context.component,address,entity,proof))reasons|=1;
    if(!Read(world,vt)||!Collision::RoomType(image,vt))reasons|=2;
    else if(!Read(vt+0x264,method)||method!=image+Collision::RoomRay)reasons|=4;
    if(!Read(image+0x9D2640,app)||!Read(app+0xAC,engine)||!Read(engine+0x8C,currentWorld)||currentWorld!=world)reasons|=8;
    if(a1!=0||a2!=6||a3!=UINT32_MAX||a4!=1||a5!=1||a6!=UINT32_MAX)reasons|=16;
    const bool owned=!reasons;
    if(rayEvent&&!rayEvent->collision.sampled){rayEvent->collision.qualificationMask|=reasons;
        rayEvent->collision.world=world;rayEvent->collision.worldVtable=vt;if(reasons)rayEvent->collision.qualified=false;}
    const bool sample=owned&&rayEvent&&!rayEvent->collision.sampled;
    if(owned){++genericQueries;if(rayEvent)++rayEvent->collision.queryCalls;}
    if(sample){auto& probe=rayEvent->collision;probe.sampled=true;probe.world=world;probe.worldVtable=vt;
        probe.nativeArguments={a1,a2,a3,a4,a5,a6};probe.before=Collision::ReadRay(address,ReadBytes);}
    const auto result=originalRoomRay(self,query,a1,a2,a3,a4,a5,a6);
    if(owned&&(result&0xFF))++genericHits;
    if(sample){auto& probe=rayEvent->collision;Event current;
        probe.qualified=GenericQuery(context.component,address,entity,current);
        probe.hitKnown=true;probe.hit=(result&0xFF)!=0;
        if(probe.qualified){probe.after=Collision::ReadRay(address,ReadBytes);CaptureCollisionReferences(*rayEvent);}}
    return result;
}
std::uintptr_t __fastcall GenericImpactHook(void* self,void*,void* query){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    if(!context.genericUpdate||caller!=image+0x4977CB)return originalImpact(self,query);
    Entity entity;Event event;
    const auto component=reinterpret_cast<std::uintptr_t>(self),address=reinterpret_cast<std::uintptr_t>(query);
    const bool owned=context.serial&&caller==image+0x4977CB&&GenericQuery(component,address,entity,event);
    const bool sample=owned&&context.ClaimImpact();
    if(owned)++genericImpacts;
    if(sample){event.stage=Stage::GenericImpact;event.tick=GetTickCount();event.callerRva=0x4977CB;
        event.collision.qualified=true;event.collision.sampled=true;event.collision.query=address;
        event.collision.before=Collision::ReadRay(address,ReadBytes);event.collision.after=event.collision.before;CaptureCollisionReferences(event);}
    const auto result=originalImpact(self,query);
    if(sample){Event current;event.collision.qualified=GenericQuery(component,address,entity,current);
        if(event.collision.qualified)event.collision.after=Collision::ReadRay(address,ReadBytes);Append(event);}
    return result;
}
std::uintptr_t __fastcall PositionHook(void* self,void*,const Vec3* argument){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    Entity entity;Event event;const auto address=reinterpret_cast<std::uintptr_t>(self);
    const bool candidate=context.serial&&caller==image+0xCC1E9;
    Qualification qualification;
    if(candidate)qualification=InspectEntity(image,address,ReadBytes);
    const bool owned=candidate&&!qualification.reasonMask&&context.Add(address);
    if(owned)entity=qualification.raw;
    if(owned){event.stage=Stage::EntityPosition;event.tick=GetTickCount();event.callerRva=0xCC1E9;
        event.entity=entity.entity;event.entityVtable=entity.vtable;event.geometry=entity.geometry;
        event.geometryOwner=qualification.geometryOwner;event.positionMethod=qualification.positionMethod;
        event.dispatchMethod=qualification.dispatchMethod;event.dispatchDelegateMethod=qualification.dispatchDelegateMethod;
        event.argumentValid=Vector(argument,event.argument);event.beforeValid=Origin(entity,event.before);}
    else if(candidate){++entityRejected;
        if(context.RecordReject(address)){Event rejected;rejected.stage=Stage::EntityQualificationReject;rejected.tick=GetTickCount();rejected.callerRva=0xCC1E9;
            rejected.entity=address;rejected.entityVtable=qualification.raw.vtable;rejected.geometry=qualification.raw.geometry;
            rejected.reasonMask=qualification.reasonMask?qualification.reasonMask:EntityBudget;
            rejected.geometryOwner=qualification.geometryOwner;rejected.positionMethod=qualification.positionMethod;rejected.dispatchMethod=qualification.dispatchMethod;
            rejected.dispatchDelegateMethod=qualification.dispatchDelegateMethod;
            Append(rejected);}}
    const auto result=originalPosition(self,argument);
    if(owned){Entity current;event.afterValid=EntityOwner(image,address,ReadBytes,current)&&current.geometry==entity.geometry&&Origin(current,event.after);Append(event);}
    return result;
}
std::uintptr_t Target(void* self,const Vec3* argument,VectorMethod native,Stage stage,std::uintptr_t caller){
    Event event;Entity entity;const auto component=reinterpret_cast<std::uintptr_t>(self);
    const bool candidate=context.serial&&caller==image+0x1A8CE3;
    const bool owned=candidate&&Component(component,entity,event);
    const auto previous=context;
    if(owned){event.stage=stage;event.tick=GetTickCount();event.callerRva=0x1A8CE3;
        event.argumentValid=Vector(argument,event.argument);event.beforeValid=Origin(entity,event.before);
        context.component=component;std::uint32_t body=0,trajectory=0;
        if(stage==Stage::HavokTarget&&Read(component+0x118,body))context.body=body;
        if(stage==Stage::BallisticTarget&&Read(component+0x10C,trajectory))context.trajectory=trajectory;
        event.body=context.body;event.trajectory=context.trajectory;
    }else if(candidate)++componentRejected;
    const auto result=native(self,argument);
    if(owned){Event proof;Entity current;event.afterValid=Component(component,current,proof)&&current.geometry==entity.geometry&&Origin(current,event.after);Append(event);context=previous;}
    return result;
}
std::uintptr_t __fastcall BallisticHook(void* self,void*,const Vec3* target){return Target(self,target,originalBallistic,Stage::BallisticTarget,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)));}
std::uintptr_t __fastcall HavokHook(void* self,void*,const Vec3* target){return Target(self,target,originalHavok,Stage::HavokTarget,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)));}
std::uintptr_t __fastcall GenericHook(void* self,void*,const Vec3* target){return Target(self,target,originalGeneric,Stage::GenericTarget,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)));}
std::uintptr_t __fastcall TrajectoryHook(void* self,void*,const Vec3* first,const Vec3* second,const Vec3* third,float a,float b){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));Event event;Entity entity;
    const bool owned=context.serial&&caller==image+0x1EF78F&&context.trajectory==reinterpret_cast<std::uintptr_t>(self)&&
        Component(context.component,entity,event);
    if(owned){event.stage=Stage::Trajectory;event.tick=GetTickCount();event.callerRva=0x1EF78F;event.trajectory=context.trajectory;
        event.vectorValid[0]=Vector(first,event.vectors[0]);event.vectorValid[1]=Vector(second,event.vectors[1]);event.vectorValid[2]=Vector(third,event.vectors[2]);
        if(std::isfinite(a))event.scalars[0]=a;if(std::isfinite(b))event.scalars[1]=b;
        event.beforeValid=Origin(entity,event.before);}
    const auto result=originalTrajectory(self,first,second,third,a,b);
    if(owned){event.afterValid=Origin(entity,event.after);Append(event);}
    return result;
}
std::uintptr_t __fastcall BodyHook(void* self,void*,const Vec3* argument){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));Event event;Entity entity;
    std::uint32_t currentBody=0;
    const bool owned=context.serial&&caller==image+0x4ACD1E&&context.body==reinterpret_cast<std::uintptr_t>(self)&&
        Component(context.component,entity,event)&&Read(context.component+0x118,currentBody)&&currentBody==context.body;
    if(owned){event.stage=Stage::BodyVector;event.tick=GetTickCount();event.callerRva=0x4ACD1E;event.body=context.body;
        std::uint32_t vt=0;if(Read(context.body,vt))event.bodyVtable=vt;if(Read(context.body+0xA0,vt))event.bodyInterfaceVtable=vt;
        event.argumentValid=Vector(argument,event.argument);event.beforeValid=Origin(entity,event.before);}
    const auto result=originalBody(self,argument);
    if(owned){event.afterValid=Origin(entity,event.after);Append(event);}
    return result;
}
bool Signature(std::uintptr_t rva,const unsigned char* wanted,std::size_t bytes){
    unsigned char actual[32]{};return bytes<=sizeof(actual)&&ReadBytes(image+rva,actual,bytes)&&!std::memcmp(actual,wanted,bytes);
}
}
FireScope::FireScope(const Input& input):previous(context){
    if(!installed.load()||!input.ffFire||!input.player||!input.weapon||!NativeCameraMath::Finite(input.muzzle)||!NativeCameraMath::Finite(input.target))return;
    AcquireSRWLockExclusive(&traceLock);serial=store.Begin(input,GetTickCount(),GetCurrentThreadId());ReleaseSRWLockExclusive(&traceLock);
    context={};context.serial=serial;context.weapon=input.weapon;
}
FireScope::~FireScope(){if(!serial)return;AcquireSRWLockExclusive(&traceLock);store.End(serial);ReleaseSRWLockExclusive(&traceLock);context=previous;}
SuspendForeignFire::SuspendForeignFire(std::uintptr_t weapon){if(context.serial&&context.weapon!=weapon){previous=context;context={};restore=true;}}
SuspendForeignFire::~SuspendForeignFire(){if(restore)context=previous;}
void ObserveOrigin(std::uint32_t caller,const Vec3* base,const Vec3* direction,float distance,const Vec3& nativeResult,const Vec3& finalResult){
    if(!context.serial)return;Event event;
    event.stage=caller==0xCBBC4?Stage::OriginBlend:Stage::OriginShift;event.tick=GetTickCount();event.callerRva=caller;
    event.before=nativeResult;event.after=finalResult;event.beforeValid=NativeCameraMath::Finite(nativeResult);event.afterValid=NativeCameraMath::Finite(finalResult);
    event.vectorValid[0]=Vector(base,event.vectors[0]);event.vectorValid[1]=Vector(direction,event.vectors[1]);
    if(std::isfinite(distance))event.scalars[0]=distance;Append(event);
}
void ObserveParameters(std::uintptr_t parameters){
    if(!context.serial)return;Event event;event.stage=Stage::Parameters;event.tick=GetTickCount();event.callerRva=0xCC1A6;
    event.argumentValid=Vector(reinterpret_cast<const Vec3*>(parameters+0x14),event.argument);
    event.vectorValid[0]=Vector(reinterpret_cast<const Vec3*>(parameters+8),event.vectors[0]);
    event.vectorValid[1]=Vector(reinterpret_cast<const Vec3*>(parameters+0x2C),event.vectors[1]);Append(event);
}
Snapshot ReadSnapshot(){Snapshot out;out.installed=installed;out.entityRejected=entityRejected;out.componentRejected=componentRejected;
    out.genericCollisionQualified=installed;out.genericQueries=genericQueries;out.genericHits=genericHits;out.genericImpacts=genericImpacts;
    AcquireSRWLockShared(&traceLock);out.store=store;ReleaseSRWLockShared(&traceLock);return out;}
bool ActiveOwnedFire(std::uintptr_t weapon){return installed.load()&&context.serial&&weapon&&context.weapon==weapon;}
std::string ShotJSON(const Shot& shot){
    std::string json;json.reserve(4096);
    const auto append=[&](const char* format,auto... args){
        if constexpr(sizeof...(args)==0)json.append(format);
        else {char text[2048];const int count=std::snprintf(text,sizeof(text),format,args...);
            if(count>0&&static_cast<std::size_t>(count)<sizeof(text))json.append(text,static_cast<std::size_t>(count));
            else if(count>0){const auto begin=json.size();json.resize(begin+static_cast<std::size_t>(count));
                std::snprintf(json.data()+begin,static_cast<std::size_t>(count)+1,format,args...);}}
    };
    const auto number=[](float value){return std::isfinite(value)?value:0.f;};
    const auto vector=[&](Vec3 value){append("[%.6f,%.6f,%.6f]",number(value.x),number(value.y),number(value.z));};
    const auto boolean=[](bool value){return value?"true":"false";};
    append("{\"serial\":%llu,\"tick\":%u,\"thread\":%u,\"complete\":%s,\"eventCount\":%u,\"droppedEvents\":%u,"
        "\"player\":%llu,\"weapon\":%llu,\"root\":%llu,\"hand\":%d,\"pairId\":%llu,\"recenterAck\":%u,\"unitsPerMetre\":%.4f,\"ffFire\":%s,\"nativeNearbyOrigin\":%s,\"nativeNearbyOriginMode\":%u,\"muzzle\":",
        static_cast<unsigned long long>(shot.serial),shot.tick,shot.thread,boolean(shot.complete),shot.count,shot.dropped,
        static_cast<unsigned long long>(shot.input.player),static_cast<unsigned long long>(shot.input.weapon),static_cast<unsigned long long>(shot.input.root),
        shot.input.hand,static_cast<unsigned long long>(shot.input.pairId),shot.input.recenterAck,number(shot.input.unitsPerMetre),boolean(shot.input.ffFire),boolean(shot.input.nativeNearbyOrigin),shot.input.nativeNearbyOriginMode);
    vector(shot.input.muzzle);append(",\"target\":");vector(shot.input.target);append(",\"events\":[");
    for(unsigned i=0;i<shot.count&&i<MaximumEvents;++i){const auto& event=shot.events[i];
        append("%s{\"stage\":\"%s\",\"tick\":%u,\"callerRva\":%u,\"entity\":%llu,\"entityVtable\":%llu,\"geometry\":%llu,"
            "\"component\":%llu,\"componentVtable\":%llu,\"body\":%llu,\"bodyVtable\":%llu,\"bodyInterfaceVtable\":%llu,\"trajectory\":%llu,"
            "\"reasonMask\":%u,\"geometryOwner\":%llu,\"positionMethod\":%llu,\"dispatchMethod\":%llu,\"dispatchDelegateMethod\":%llu,"
            "\"argumentValid\":%s,\"beforeValid\":%s,\"afterValid\":%s,\"argument\":",i?",":"",StageName(event.stage),event.tick,event.callerRva,
            static_cast<unsigned long long>(event.entity),static_cast<unsigned long long>(event.entityVtable),static_cast<unsigned long long>(event.geometry),
            static_cast<unsigned long long>(event.component),static_cast<unsigned long long>(event.componentVtable),static_cast<unsigned long long>(event.body),
            static_cast<unsigned long long>(event.bodyVtable),static_cast<unsigned long long>(event.bodyInterfaceVtable),static_cast<unsigned long long>(event.trajectory),
            event.reasonMask,static_cast<unsigned long long>(event.geometryOwner),static_cast<unsigned long long>(event.positionMethod),static_cast<unsigned long long>(event.dispatchMethod),static_cast<unsigned long long>(event.dispatchDelegateMethod),
            boolean(event.argumentValid),boolean(event.beforeValid),boolean(event.afterValid));
        vector(event.argument);append(",\"before\":");vector(event.before);append(",\"after\":");vector(event.after);
        append(",\"vectors\":[");for(unsigned n=0;n<3;++n){if(n)append(",");vector(event.vectors[n]);}
        append("],\"vectorValid\":[%s,%s,%s],\"scalars\":[%.6f,%.6f]",boolean(event.vectorValid[0]),boolean(event.vectorValid[1]),boolean(event.vectorValid[2]),number(event.scalars[0]),number(event.scalars[1]));
        if(event.stage==Stage::GenericRay||event.stage==Stage::GenericImpact){const auto& c=event.collision;
            append(",\"genericCollision\":{\"qualified\":%s,\"sampled\":%s,\"hitKnown\":%s,\"hit\":%s,\"query\":%llu,\"world\":%llu,\"worldVtable\":%llu,\"queryCalls\":%u,\"qualificationMask\":%u,\"updateOnly\":%s,"
                "\"requestedValid\":%s,\"returnedValid\":%s,\"requestedDistance\":%.6f,\"returnedDistance\":%.6f,\"componentFlags\":%u,"
                "\"sourceReference\":%u,\"secondaryReference\":%u,\"previousReference\":%u,\"nativeArguments\":[%u,%u,%u,%u,%u,%u],",
                boolean(c.qualified),boolean(c.sampled),boolean(c.hitKnown),boolean(c.hit),static_cast<unsigned long long>(c.query),
                static_cast<unsigned long long>(c.world),static_cast<unsigned long long>(c.worldVtable),c.queryCalls,c.qualificationMask,boolean(c.updateOnly),
                boolean(c.requestedValid),boolean(c.returnedValid),number(c.requestedDistance),number(c.returnedDistance),c.componentFlags,
                c.sourceReference,c.secondaryReference,c.previousReference,c.nativeArguments[0],c.nativeArguments[1],c.nativeArguments[2],c.nativeArguments[3],c.nativeArguments[4],c.nativeArguments[5]);
            const auto ray=[&](const char* name,const Collision::Ray& r){append("\"%s\":{\"startValid\":%s,\"deltaValid\":%s,\"resultVectorValid\":%s,\"fractionValid\":%s,\"start\":",name,
                    boolean(r.startValid),boolean(r.deltaValid),boolean(r.resultVectorValid),boolean(r.fractionValid));
                vector(r.start);append(",\"delta\":");vector(r.delta);append(",\"resultVector18\":");vector(r.resultVector18);
                append(",\"fraction\":%.7f,\"hitReference\":%u,\"hitReferenceKnown\":%s,\"resultFlags\":%u,\"resultFlagsKnown\":%s}",number(r.fraction),r.hitReference,boolean(r.hitReferenceKnown),r.resultFlags,boolean(r.resultFlagsKnown));};
            ray("before",c.before);append(",");ray("after",c.after);
            const auto reference=[&](const char* name,const Collision::Reference& r){append(",\"%s\":{\"valid\":%s,\"reference\":%u,\"entity\":%llu,\"vtable\":%llu,\"geometry\":%llu}",
                    name,boolean(r.valid),r.reference,static_cast<unsigned long long>(r.entity),static_cast<unsigned long long>(r.vtable),static_cast<unsigned long long>(r.geometry));};
            reference("source",c.source);reference("secondary",c.secondary);reference("previous",c.previous);reference("contact",c.contact);
            append(",\"exclusionGeometryFlags\":[%u,%u,%u],\"exclusionGeometryFlagsKnown\":[%s,%s,%s]}",c.exclusionGeometryFlags[0],c.exclusionGeometryFlags[1],c.exclusionGeometryFlags[2],
                boolean(c.exclusionGeometryFlagsKnown[0]),boolean(c.exclusionGeometryFlagsKnown[1]),boolean(c.exclusionGeometryFlagsKnown[2]));
        }
        append("}");
    }
    append("]}");return json;
}
void WriteShotJSON(std::FILE* output,const Shot& shot){
    if(!output)return;const auto json=ShotJSON(shot);std::fwrite(json.data(),1,json.size(),output);
}
bool Install(LogCallback log){
    if(installed)return true;
    wchar_t path[MAX_PATH]{};char digest[65]{};const auto length=GetModuleFileNameW(nullptr,path,MAX_PATH);
    if(!length||length>=MAX_PATH||!HashSupportedGameFile(path,digest))return false;
    image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const unsigned char position[]={0x8B,0x49,4,0xE9,0xF8,0xAA,0xE4,0xFF};
    const unsigned char ballistic[]={0x83,0xEC,0x24,0x56,0x57,0x8B,0x7C,0x24,0x30};
    const unsigned char havok[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x83,0xEC,0x68,0x56,0x57};
    const unsigned char trajectory[]={0xD9,0x44,0x24,0x10,0x56,0x8B,0xF1};
    const unsigned char body[]={0x8B,0x54,0x24,4,0x56,0x8B,0xF1,0x8B,0x86,0xA0,0,0,0};
    const unsigned char generic[]={0x83,0xEC,0x48,0xD9,0xEE,0x56,0xD9,0x54,0x24,0x18};
    const unsigned char stdDispatch[]={0x8B,0x01,0x8B,0x80,0x20,0x01,0,0,0xFF,0xE0};
    const unsigned char stdDelegate[]={0x53,0x8B,0x5C,0x24,8,0x56,0x57,0x8B,0x7C,0x24,0x14,0x8B,0xF1};
    const unsigned char update[]={0x81,0xEC,0xD0,0,0,0,0x56,0x8B,0xF1,0x8B,0x46,0x54,0xC1,0xE8,3,0xA8,1};
    const unsigned char distance[]={0xD9,0xEE,0x83,0xEC,0x54,0xD9,0x44,0x24,0x58,0x56,0xD8,0xD1,0x8B,0xF1,0xDF,0xE0};
    const unsigned char roomRay[]={0x8B,0x54,0x24,0x1C,0x83,0xEC,0x58,0x83,0xFA,0xFF,0x75,5,0xBA,0x0A,0,0};
    const unsigned char impact[]={0x81,0xEC,0x8C,0,0,0,0x53,0x55,0x56,0x57,0x8B,0xBC,0x24,0xA0,0,0,0};
    const unsigned char updateCaller[]={0x8B,0x16,0x8B,0x42,0x64,0x8B,0xCE,0xFF,0xD0,0xB8,1,0,0,0,0x5E,0xC2,8,0};
    const unsigned char distanceCaller[]={0xE8,0x7E,0x5E,0xC3,0xFF};
    const unsigned char roomCaller[]={0x6A,0xFF,0x6A,1,0x6A,1,0x6A,0xFF,0x6A,6,0x6A,0,0x50,0xFF,0xD2};
    const unsigned char impactCaller[]={0x8B,0x16,0x8B,0x46,0x74,0x8B,0x92,0x90,0,0,0,0x50,0x8B,0xCE,0xFF,0xD2};
    const unsigned char roomReturn[]={0x5E,0x83,0xC4,0x58,0xC2,0x1C,0};
    const unsigned char distanceReturn[]={0xD9,0x44,0x24,0x58,0x83,0xC4,0x54,0xC2,4,0};
    const unsigned char impactReturn[]={0x5F,0x5E,0x5D,0x5B,0x81,0xC4,0x8C,0,0,0,0xC2,4,0};
    const unsigned char referenceGeneration[]={0x56,0x8B,0x71,8,0x33,0xD2,0xF7,0xF6,0x8B,0x71,0x10,0x66,0x39,4,0x56,0x5E,0x75,0x0C,0x8B,0x41,4,0x0F,0xAF,0xC2,3,0x41,0x0C,0xC2,4,0};
    const unsigned char referenceOwner[]={0x8B,0x44,0x24,4,0x50,0xE8,0x86,0x38,0xC7,0xFF,0x85,0xC0,0x74,6,0x8B,0x40,0x60,0xC2,4,0};
    std::uint32_t stdPosition=0,stdDispatchSlot=0,stdDelegateSlot=0;
    if(!Signature(0x2A5E20,position,sizeof(position))||!Signature(0x1EF700,ballistic,sizeof(ballistic))||
       !Signature(0x4ACB30,havok,sizeof(havok))||!Signature(0x1D310,trajectory,sizeof(trajectory))||!Signature(0x5FE840,body,sizeof(body))||
       !Signature(0x7F7A0,generic,sizeof(generic))||!Signature(StdObjectDispatchRva,stdDispatch,sizeof(stdDispatch))||
       !Signature(StdObjectDelegateRva,stdDelegate,sizeof(stdDelegate))||
       !Read(image+StdObjectVtableRva+0x88,stdPosition)||stdPosition!=image+0x2A5E20||
       !Read(image+StdObjectVtableRva+0x130,stdDispatchSlot)||stdDispatchSlot!=image+StdObjectDispatchRva||
       !Read(image+StdObjectVtableRva+0x120,stdDelegateSlot)||stdDelegateSlot!=image+StdObjectDelegateRva)return false;
    std::uint32_t updateMethod=0,impactMethod=0;
    if(!Signature(0x497460,update,sizeof(update))||!Signature(0xCD400,distance,sizeof(distance))||
       !Signature(Collision::RoomRay,roomRay,sizeof(roomRay))||!Signature(0x2F7950,impact,sizeof(impact))||
       !Signature(0x10A8DA,updateCaller,sizeof(updateCaller))||!Signature(0x49757D,distanceCaller,sizeof(distanceCaller))||
       !Signature(0xCD61A,roomCaller,sizeof(roomCaller))||!Signature(0x4977BB,impactCaller,sizeof(impactCaller))||
       !Signature(0x229D1,roomReturn,sizeof(roomReturn))||!Signature(0xCD73F,distanceReturn,sizeof(distanceReturn))||
       !Signature(0x2F7D0E,impactReturn,sizeof(impactReturn))||!Signature(0xA8AD,referenceGeneration,sizeof(referenceGeneration))||
       !Signature(0x396FF0,referenceOwner,sizeof(referenceOwner))||
       !Read(image+Collision::GenericVtable+0x64,updateMethod)||updateMethod!=image+0x497460||
       !Read(image+Collision::GenericVtable+0x90,impactMethod)||impactMethod!=image+0x2F7950)return false;
    for(const auto room:{0x7A0764u,0x7A0A6Cu,0x7A131Cu}){std::uint32_t method=0;
        if(!Read(image+room+0x264,method)||method!=image+Collision::RoomRay)return false;}
    const std::uintptr_t rvas[]={0x2A5E20,0x1EF700,0x4ACB30,0x1D310,0x5FE840,0x7F7A0,0x497460,0xCD400,Collision::RoomRay,0x2F7950};
    void* hooks[]={reinterpret_cast<void*>(&PositionHook),reinterpret_cast<void*>(&BallisticHook),reinterpret_cast<void*>(&HavokHook),reinterpret_cast<void*>(&TrajectoryHook),reinterpret_cast<void*>(&BodyHook),reinterpret_cast<void*>(&GenericHook),
        reinterpret_cast<void*>(&GenericUpdateHook),reinterpret_cast<void*>(&GenericDistanceHook),reinterpret_cast<void*>(&GenericRoomRayHook),reinterpret_cast<void*>(&GenericImpactHook)};
    void** originals[]={reinterpret_cast<void**>(&originalPosition),reinterpret_cast<void**>(&originalBallistic),reinterpret_cast<void**>(&originalHavok),reinterpret_cast<void**>(&originalTrajectory),reinterpret_cast<void**>(&originalBody),reinterpret_cast<void**>(&originalGeneric),
        reinterpret_cast<void**>(&originalUpdate),reinterpret_cast<void**>(&originalDistance),reinterpret_cast<void**>(&originalRoomRay),reinterpret_cast<void**>(&originalImpact)};
    constexpr unsigned hookCount=sizeof(rvas)/sizeof(rvas[0]);
    unsigned created=0;for(;created<hookCount;++created)if(MH_CreateHook(reinterpret_cast<void*>(image+rvas[created]),hooks[created],originals[created])!=MH_OK)break;
    bool okay=created==hookCount;if(okay)for(unsigned i=0;i<hookCount;++i)if(MH_QueueEnableHook(reinterpret_cast<void*>(image+rvas[i]))!=MH_OK){okay=false;break;}
    if(okay)okay=MH_ApplyQueued()==MH_OK;
    if(!okay){for(unsigned i=0;i<created;++i){MH_DisableHook(reinterpret_cast<void*>(image+rvas[i]));MH_RemoveHook(reinterpret_cast<void*>(image+rvas[i]));}return false;}
    installed=true;if(log)log("KL2 projectile trace: bounded local Fire/entity/Generic native ray and impact observers enabled; Havok body-position and damage acceptance remain unqualified.");return true;
}
}
