#pragma once
#include "native_camera_kl2_math.hpp"
#include "native_scope_kl2_render.hpp"
#include <array>
#include <cstdint>
#include <cstring>

// A source FOV alone cannot identify a projection across the asynchronous
// native command queue. Carry the original matrix alongside one exact Kind1
// packet, without writing to the packet, native camera or render entry.
namespace NativeScopeKL2Projection {
using Space=NativeCameraKL2Math::Space;
constexpr std::uint32_t BuilderRva=0x25BCD0,BuilderCaller=0x279280;
constexpr std::uint32_t NegateRva=0x30FA70,ProducerCaller=0x2798DC,SecondaryProducerCaller=0x27AD74;
constexpr unsigned Capacity=128,MaximumCopyPackets=16,GpuCacheCapacity=8;
inline std::uintptr_t HeaderOffset(std::uintptr_t caller){return caller==ProducerCaller?0x2E0:caller==SecondaryProducerCaller?0x394:0;}
struct CpuCopy {
    bool valid=false,built=false;
    std::uint64_t epoch=0;
    std::uint32_t tick=0;
    std::uintptr_t space=0,source=0,entry=0;
    Space native{};
    float nativeProjection[16]{},trackedProjection[16]{};
    unsigned produced=0;std::array<std::uintptr_t,MaximumCopyPackets> packets{};
};
inline bool Address(std::uintptr_t at,std::size_t bytes){return at>=0x10000&&bytes<=UINT32_MAX&&at<=UINT32_MAX-bytes;}
inline bool Fresh(std::uint32_t now,std::uint32_t tick){return now-tick<250;}
inline bool Arm(CpuCopy& pending,std::uintptr_t space,const Space& native,std::uint32_t now,std::uint64_t epoch){
    pending={};
    if(!epoch||!Address(space,sizeof(Space))||!Address(native.sourceCamera,8)||native.orthographic||
       native.planeCount<6||native.planeCount>12||!NativeCameraMath::ValidatePose({native.basis,native.position})||
       !std::isfinite(native.horizontalFov)||native.horizontalFov<=.05f||native.horizontalFov>=3.1f)return false;
    pending.valid=true;pending.epoch=epoch;pending.tick=now;pending.space=space;pending.source=native.sourceCamera;pending.native=native;return true;
}
inline bool BuilderEligible(const CpuCopy& pending,std::uintptr_t callerRva,std::uintptr_t space,
                            std::uintptr_t entry,std::uintptr_t source,std::uint32_t now,std::uint64_t epoch){
    return pending.valid&&!pending.built&&callerRva==BuilderCaller&&pending.space==space&&pending.source==source&&
        Address(entry,0x1F8)&&epoch==pending.epoch&&Fresh(now,pending.tick);
}
inline bool Built(CpuCopy& pending,std::uintptr_t entry,const float* native,const float* tracked){
    if(!pending.valid||pending.built||!NativeScopeKL2Render::Projection(native)||!NativeScopeKL2Render::Projection(tracked))return false;
    pending.entry=entry;std::memcpy(pending.nativeProjection,native,sizeof(pending.nativeProjection));
    std::memcpy(pending.trackedProjection,tracked,sizeof(pending.trackedProjection));pending.built=true;return true;
}
struct Record {
    bool valid=false,occupied=false;
    std::uint64_t epoch=0;
    std::uint32_t tick=0;
    std::uintptr_t packet=0,owner=0,entry=0,source=0,view=0;
    float nativeProjection[16]{},trackedProjection[16]{},queuedView[12]{};
};
struct Producer {
    std::uintptr_t callerRva=0,space=0,packet=0,owner=0,entry=0,source=0,view=0;
    std::uintptr_t bufferBegin=0,bufferEnd=0;
    std::uint32_t kind=0,size=0,now=0;
    std::uint64_t epoch=0;
    float trackedProjection[16]{},queuedView[12]{};
};
inline bool Produce(CpuCopy& pending,const Producer& input,Record& output){
    const auto reject=[&](){pending={};return false;};
    if(!pending.valid||!pending.built||!HeaderOffset(input.callerRva)||input.space!=pending.space||
       input.source!=pending.source||input.entry!=pending.entry||input.epoch!=pending.epoch||
       !Fresh(input.now,pending.tick)||!Address(input.packet,0xB4)||!Address(input.owner,0x18)||!input.view||
       input.kind!=1||input.size!=0x1C||input.bufferBegin>input.packet||input.bufferEnd!=input.packet+0x1C||
       std::memcmp(input.trackedProjection,pending.trackedProjection,sizeof(input.trackedProjection))||
       pending.produced>=MaximumCopyPackets)return reject();
    for(unsigned i=0;i<pending.produced;++i)if(pending.packets[i]==input.packet)return reject();
    for(float x:input.queuedView)if(!std::isfinite(x))return reject();
    Record next;next.valid=true;next.epoch=input.epoch;next.tick=input.now;next.packet=input.packet;next.owner=input.owner;
    next.entry=input.entry;next.source=input.source;next.view=input.view;
    std::memcpy(next.nativeProjection,pending.nativeProjection,sizeof(next.nativeProjection));
    std::memcpy(next.trackedProjection,input.trackedProjection,sizeof(next.trackedProjection));
    std::memcpy(next.queuedView,input.queuedView,sizeof(next.queuedView));output=next;
    pending.packets[pending.produced++]=input.packet;return true;
}
struct Consumer {
    std::uintptr_t packet=0,owner=0,entry=0,source=0,view=0,bufferBegin=0,bufferEnd=0;
    std::uint32_t kind=0,size=0,now=0;
    std::uint64_t epoch=0;
    float trackedProjection[16]{},queuedView[12]{};
};
enum class Pending {Absent,Rejected,Found};
struct Queue {
    std::uint64_t epoch=1;
    std::array<Record,Capacity> records{};
    static unsigned Index(std::uintptr_t packet){return unsigned((packet>>4)^(packet>>12))&(Capacity-1);}
    void Reset(std::uint64_t next){epoch=next?next:1;for(auto& r:records)r={};}
    bool Publish(const Record& record){
        if(record.epoch!=epoch||!Address(record.packet,0xB4))return false;
        auto next=record;next.occupied=true;next.valid=record.valid&&NativeScopeKL2Render::Projection(record.nativeProjection);
        records[Index(record.packet)]=next;return next.valid;
    }
    Pending TakePending(const Consumer& input,float* output){
        auto& slot=records[Index(input.packet)];
        // A collision may have replaced a newer rejection/publication for
        // this packet. Its absence is then unknown, never cache permission.
        // Keep the other packet intact for its own matching consumer.
        if(slot.packet&&slot.epoch==epoch&&slot.packet!=input.packet)return Pending::Rejected;
        if(!slot.occupied)return Pending::Absent;
        const auto record=slot;slot.occupied=false;slot.valid=false;
        if(!record.valid||!output||input.epoch!=epoch||record.epoch!=epoch||!Fresh(input.now,record.tick)||
           input.kind!=1||input.size!=0xB4||input.owner!=record.owner||input.entry!=record.entry||
           input.source!=record.source||input.view!=record.view||!Address(input.packet,0xB4)||
           input.bufferBegin>input.packet||input.bufferEnd<input.packet+0xB4||
           std::memcmp(input.trackedProjection,record.trackedProjection,sizeof(input.trackedProjection))||
           std::memcmp(input.queuedView,record.queuedView,sizeof(input.queuedView)))return Pending::Rejected;
        std::memcpy(output,record.nativeProjection,sizeof(record.nativeProjection));return Pending::Found;
    }
    bool Take(const Consumer& input,float* output){return TakePending(input,output)==Pending::Found;}
};
// GPU tracking may be reused for several native Kind1 states in a Present.
// Its original zoom P belongs to the exact packet, not to the tracking frame.
struct GpuCacheEntry {
    bool keyed=false,projectionValid=false;
    std::uint64_t generation=0;
    Consumer identity{};float projection[16]{};
    bool Matches(const Consumer& in,std::uint64_t current)const{
        return keyed&&generation==current&&Fresh(in.now,identity.now)&&in.packet==identity.packet&&in.owner==identity.owner&&
            in.entry==identity.entry&&in.source==identity.source&&in.view==identity.view&&in.epoch==identity.epoch&&
            in.kind==1&&in.size==0xB4&&in.bufferBegin==identity.bufferBegin&&in.bufferBegin<=in.packet&&
            Address(in.packet,0xB4)&&in.bufferEnd>=in.packet+0xB4&&
            !std::memcmp(in.trackedProjection,identity.trackedProjection,sizeof(in.trackedProjection))&&
            !std::memcmp(in.queuedView,identity.queuedView,sizeof(in.queuedView));
    }
    void Remember(const Consumer& in,std::uint64_t current,const float* original){
        keyed=true;identity=in;generation=current;projectionValid=NativeScopeKL2Render::Projection(original);
        if(projectionValid)std::memcpy(projection,original,sizeof(projection));
    }
    bool Copy(float* output)const{
        if(!projectionValid||!output)return false;std::memcpy(output,projection,sizeof(projection));return true;
    }
};
struct GpuCache {
    std::array<GpuCacheEntry,GpuCacheCapacity> entries{};unsigned next=0;
    std::uint64_t generation=0,epoch=0;
    void Reset(){*this={};}
    void Scope(std::uint64_t current,std::uint64_t currentEpoch){
        if(generation!=current||epoch!=currentEpoch){Reset();generation=current;epoch=currentEpoch;}
    }
    const GpuCacheEntry* Find(const Consumer& in,std::uint64_t current)const{
        for(const auto& entry:entries)if(entry.Matches(in,current))return &entry;return nullptr;
    }
    void Remember(const Consumer& in,std::uint64_t current,const float* original){
        for(auto& entry:entries)if(entry.keyed&&entry.identity.packet==in.packet){entry.Remember(in,current,original);return;}
        entries[next].Remember(in,current,original);next=(next+1)%GpuCacheCapacity;
    }
};
template<class Lookup> bool Resolve(GpuCache& cache,const Consumer& input,std::uint64_t generation,
                                   float* output,Lookup lookup,bool* reused=nullptr){
    if(reused)*reused=false;cache.Scope(generation,input.epoch);
    // New publication wins even if packet/source/VIEW/P match a cached key.
    // A failed new record is a veto, not permission to use the older result.
    const auto pending=lookup();
    if(pending!=Pending::Absent){const bool found=pending==Pending::Found;
        cache.Remember(input,generation,found?output:nullptr);return found;}
    if(const auto* entry=cache.Find(input,generation)){
        const bool found=entry->Copy(output);if(reused)*reused=found;return found;}
    cache.Remember(input,generation,nullptr);return false;
}
}
