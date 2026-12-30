#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "MinHook.h"
#include "native_character_lod_kl2.hpp"
#include "native_market_probe_kl2.hpp"
#include "profile.hpp"
#include "native_producer_kl2.hpp"
#include <atomic>
#include <array>
#include <cstring>

namespace NativeCharacterLodKL2 {
namespace {
namespace M=NativeCharacterLodKL2Math;
using Vec3=NativeCameraMath::Vec3;
struct Options {
    float scale;Vec3 camera;
    std::uint8_t flags[4];float distance;std::uint32_t mask,reference;
};
static_assert(offsetof(Options,distance)==0x14&&offsetof(Options,mask)==0x18&&sizeof(Options)==0x20,"native LOD options ABI");
using Batch=std::uintptr_t(__cdecl*)(void*,const std::uint32_t*,unsigned,const Vec3*,float,unsigned,unsigned,void*);
using Entry=std::uintptr_t(__thiscall*)(void*,void*,Options*);
using Prepare=void(__thiscall*)(void*,Options*);
Batch originalBatch=nullptr;Entry originalEntry=nullptr;
Prepare originalPrepare=nullptr;
std::uintptr_t image=0;
std::atomic<bool> installed{false},enabled{false};
std::atomic<bool> environmentEnabled{false};
std::atomic<std::uint64_t> armed{0},armRejected{0},batches{0},batchRejected{0};
std::atomic<std::uint64_t> typedEntries{0},ownershipRejected{0},adjustedEntries{0},primitiveCount{0};
std::atomic<std::uint64_t> environmentTypedEntries{0},environmentRejected{0},environmentAdjustedEntries{0};
std::atomic<std::uint64_t> environmentPrimitiveCount{0},environmentSamples{0};
std::atomic<std::uint64_t> environmentMissingLodFallbacks{0};
std::atomic<std::uint64_t> environmentEmptyPrepared{0},environmentResidentScans{0};
std::atomic<std::uint64_t> cameraDetailAdjusted{0},cameraDetailRejected{0};
thread_local M::Token pending;
thread_local M::Scope scope;
SRWLOCK sampleLock=SRWLOCK_INIT;Sample latest,environmentLatest,cameraDetailLatest;
bool ReadBytes(std::uintptr_t at,void* out,std::size_t bytes) {
    if(!M::Address(at,bytes))return false;
    return NativeProducerKL2::Read(at,out,bytes,[&]{
        SIZE_T got=0;return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(at),out,bytes,&got)&&got==bytes;
    });
}
template<class T>bool Read(std::uintptr_t at,T& out){return ReadBytes(at,&out,sizeof(out));}
struct PreparedObservation {void* entry=nullptr;Options* options=nullptr;unsigned requested=0;bool prepared=false;};
thread_local PreparedObservation* observingPrepare=nullptr;
struct MissingResident {void* entry=nullptr;std::uintptr_t source=0;unsigned requested=0;DWORD tick=0;bool missing=false;};
thread_local std::array<MissingResident,128> missingResidents{};
MissingResident& ResidentCandidate(void* entry){return missingResidents[(reinterpret_cast<std::uintptr_t>(entry)>>5)&127];}
bool SingleLod(unsigned mask){return mask&&mask<=128&&!(mask&(mask-1));}
// Native 4A0462..4A04D9 enumerates these exact child masks/exclusions. +A is
// merely prepared/request bookkeeping; it does NOT prove a resident child.
bool ResidentMask(void* pointer,unsigned& mask){
    ++environmentResidentScans;const auto entry=reinterpret_cast<std::uintptr_t>(pointer);
    std::uint16_t flags=0,count=0;std::uint32_t children=0,excluded=0;std::uint8_t prepared=0;
    unsigned char header[20]{};
    if(!ReadBytes(entry+4,header,sizeof(header)))return false;
    std::memcpy(&flags,header,2);std::memcpy(&count,header+2,2);std::memcpy(&prepared,header+6,1);std::memcpy(&children,header+16,4);
    // Bound rare gap work; large/alternate room enumerators remain native.
    if((flags&0x200)||!count||count>64||!children||!Read(entry+0x144,excluded))return false;
    std::uint32_t childPointers[64]{};
    if(!ReadBytes(children,childPointers,count*4))return false;
    unsigned allowed=0;
    for(unsigned i=0;i<count;++i){std::uint32_t child=0,reject=0;std::uint8_t lod=0;
        child=childPointers[i];unsigned char fields[8]{};
        if(!child||!ReadBytes(std::uintptr_t(child)+0xC,fields,sizeof(fields)))return false;
        std::memcpy(&reject,fields,4);std::memcpy(&lod,fields+4,1);
        if(!(reject&excluded))allowed|=lod;
    }
    // The native post-prepare gate also requires its bookkeeping bit. Keep
    // that gate, but intersect it with genuinely present, allowed children.
    mask=allowed&prepared;return true;
}
bool Matching(std::uintptr_t rva,const unsigned char* expected,std::size_t size) {
    unsigned char actual[80]{};
    return size<=sizeof(actual)&&ReadBytes(image+rva,actual,size)&&!std::memcmp(actual,expected,size);
}
bool BatchSource(const M::Token& token,std::uintptr_t geometry) {
    std::uint32_t vt=0,root=0,owner=0,source=0;
    return token.valid&&Read(token.space+0x14C,source)&&source==token.source&&
        Read(token.source,vt)&&vt==image+M::kCameraVtableRva&&
        Read(token.source+4,root)&&root==geometry&&Read(geometry+0x60,owner)&&owner==token.source;
}
void __fastcall EnvironmentPrepareHook(void* entry,void*,Options* options){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    // First let the engine request/prepare its exact original LOD. Changing
    // the request beforehand would starve streaming of that missing level.
    originalPrepare(entry,options);
    if(!options||!scope.active||!scope.environmentEnabled||caller!=image+0x4A0420)return;
    std::uint32_t vt=0,override=0;
    std::memcpy(&vt,entry,4);std::memcpy(&override,static_cast<const unsigned char*>(entry)+0x1C,4);
    if(!M::EnvironmentType(image,vt)||!M::EnvironmentSelector(override))return;
    if(observingPrepare&&observingPrepare->entry==entry&&observingPrepare->options==options){
        observingPrepare->prepared=true;observingPrepare->requested=options->mask;
    }
    auto& candidate=ResidentCandidate(entry);
    if(!candidate.missing||candidate.entry!=entry||candidate.source!=scope.token.source||candidate.requested!=options->mask||
       !SingleLod(options->mask)||DWORD(GetTickCount()-candidate.tick)>2000)return;
    unsigned resident=0;
    if(!ResidentMask(entry,resident)){candidate={};return;}
    if(resident&options->mask){candidate={};return;}
    const auto selected=M::AvailableEnvironmentMask(options->mask,resident);
    if(selected!=options->mask){options->mask=selected;candidate.tick=GetTickCount();++environmentMissingLodFallbacks;}
}
std::uintptr_t __cdecl BatchHook(void* output,const std::uint32_t* entries,unsigned count,
                                const Vec3* camera,float scale,unsigned flag0,unsigned flag1,void* geometry) {
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    const auto source=pending.source;
    M::BatchRequest request;
    const bool character=enabled.load(std::memory_order_relaxed);
    const bool environment=environmentEnabled.load(std::memory_order_relaxed);
    request.enabled=character||environment;
    request.callerRva=caller-image;request.cameraPosition=reinterpret_cast<std::uintptr_t>(camera);
    request.source=source;request.now=GetTickCount();request.scale=scale;
    request.sourceQualified=request.enabled&&request.callerRva==M::kBatchCallerRva&&
        BatchSource(pending,reinterpret_cast<std::uintptr_t>(geometry));
    M::Token token;const bool qualified=M::Consume(pending,request,token);
    if(qualified)++batches;else if(request.enabled)++batchRejected;
    const M::Scope next{qualified,scale,token.nativeScale,token,character,environment};
    M::ScopedBatch restore(scope,next);
    return originalBatch(output,entries,count,camera,scale,flag0,flag1,geometry);
}
std::uintptr_t __fastcall EntryHook(void* entry,void*,void* output,Options* options) {
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    const auto invoke=[&](){const auto result=originalEntry(entry,output,options);
        NativeMarketProbeKL2::CPU(reinterpret_cast<std::uintptr_t>(entry),options,result,caller-image,scope.active,scope.token.source);
        return result;};
    if(!options||!M::EntryEligible(scope,caller-image,options->scale))return invoke();
    // The original immediately reads this same entry vtable. This cheap typed
    // prefilter avoids process-memory calls for every prop in the batch.
    std::uint32_t vt=0;std::memcpy(&vt,entry,sizeof(vt));
    const auto environmentInvoke=[&](bool bones){
        // Only this stack-local scalar changes. The complete native method
        // still performs directional rejection, LUT selection, requested-mask
        // streaming prepare and child enumeration with one coherent input.
        M::ScopedScale restore(options->scale,scope.correctedScale);
        PreparedObservation observation{entry,options};
        struct ObserveScope {PreparedObservation* prior;ObserveScope(PreparedObservation* value):prior(observingPrepare){observingPrepare=value;}~ObserveScope(){observingPrepare=prior;}} observe(&observation);
        const auto result=invoke();
        if(!result&&observation.prepared&&SingleLod(observation.requested)){
            ++environmentEmptyPrepared;
            auto& candidate=ResidentCandidate(entry);const auto now=GetTickCount();
            if(candidate.entry!=entry||candidate.source!=scope.token.source||candidate.requested!=observation.requested||DWORD(now-candidate.tick)>=250){
                unsigned resident=0;
                const bool missing=ResidentMask(entry,resident)&&!(resident&observation.requested)&&
                    M::AvailableEnvironmentMask(observation.requested,resident)!=observation.requested;
                candidate={entry,scope.token.source,observation.requested,now,missing};
            }
        }
        const auto count=environmentAdjustedEntries.fetch_add(1,std::memory_order_relaxed);
        environmentPrimitiveCount.fetch_add(result,std::memory_order_relaxed);
        // One diagnostic in256entries; no extra query, RPM, allocation or I/O.
        // Direct LUT reads use the already pinned image/global byte tables.
        if((count&255)==0){
            Sample sample;sample.tick=GetTickCount();sample.entry=reinterpret_cast<std::uintptr_t>(entry);
            sample.entryVtable=vt;sample.source=scope.token.source;sample.nativeFov=scope.token.nativeFov;
            sample.trackedFov=scope.token.trackedFov;sample.originalScale=scope.originalScale;
            sample.correctedScale=scope.correctedScale;sample.distance=std::isfinite(options->distance)?options->distance:0;
            sample.selectedMask=options->mask;sample.primitives=static_cast<unsigned>(result);
            std::uint8_t available=0;std::memcpy(&available,static_cast<const unsigned char*>(entry)+0xA,1);
            sample.availableMask=available;
            if(sample.distance>0&&sample.selectedMask&&sample.selectedMask!=255&&
               M::EnvironmentIndex(sample.distance,scope.originalScale,sample.trackedIndex)&&
               M::EnvironmentIndex(sample.distance,scope.correctedScale,sample.correctedIndex)){
                const auto* lut=reinterpret_cast<const std::uint8_t*>(image+(bones?0xAAC180:0xAAC280));
                const auto oldLevel=lut[sample.trackedIndex],newLevel=lut[sample.correctedIndex];
                if(oldLevel<8&&newLevel<8){
                    const auto* masks=reinterpret_cast<const std::uint8_t*>(image+0x790BB8);
                    sample.trackedMask=masks[oldLevel];sample.referenceValid=masks[newLevel]==sample.selectedMask;
                }
            }
            ++environmentSamples;
            AcquireSRWLockExclusive(&sampleLock);environmentLatest=sample;ReleaseSRWLockExclusive(&sampleLock);
        }
        return result;
    };
    if(M::EnvironmentType(image,vt)){
        if(!scope.environmentEnabled)return invoke();
        ++environmentTypedEntries;
        std::uint32_t override=0;std::memcpy(&override,static_cast<const unsigned char*>(entry)+0x1C,sizeof(override));
        if(!M::EnvironmentSelector(override)){++environmentRejected;return invoke();}
        return environmentInvoke(false);
    }
    if((!scope.characterEnabled&&!scope.environmentEnabled)||!M::BonesType(image,vt))return invoke();
    ++typedEntries;M::Body body;std::uint32_t override=0,geometry=0,gpuIndex=0,instances[2]{};
    // Known native Bones layout, whose selector immediately uses these same
    // fields. Static vtable dispatch was pinned once at Install. Only heap
    // ownership links need process-memory reads (two small bounded windows).
    std::memcpy(&override,static_cast<const unsigned char*>(entry)+0x1C,sizeof(override));
    std::memcpy(&geometry,static_cast<const unsigned char*>(entry)+0x198,sizeof(geometry));
    std::memcpy(instances,static_cast<const unsigned char*>(entry)+0x15C,sizeof(instances));
    std::memcpy(&gpuIndex,reinterpret_cast<const void*>(image+0xAF4D7C),sizeof(gpuIndex));
    if(!M::OrdinarySelector(override,gpuIndex,instances)) {++ownershipRejected;return invoke();}
    const auto owner=M::ClassifyBonesOwner(image,geometry,ReadBytes,body);
    if(owner!=M::BonesOwner::Npc){
        std::uint16_t flags=0;std::memcpy(&flags,static_cast<const unsigned char*>(entry)+4,sizeof(flags));
        if(scope.environmentEnabled&&M::BonesProp(owner,flags)){
            ++environmentTypedEntries;return environmentInvoke(true);
        }
        ++ownershipRejected;return invoke();
    }
    if(!scope.characterEnabled)return invoke();
    M::ScopedScale restore(options->scale,scope.correctedScale);
    const auto result=invoke();
    ++adjustedEntries;primitiveCount.fetch_add(result,std::memory_order_relaxed);
    // One small in-memory sample, no render-thread file output or allocations.
    Sample sample;sample.tick=GetTickCount();sample.actor=body.actor;
    sample.entry=reinterpret_cast<std::uintptr_t>(entry);sample.source=scope.token.source;
    sample.nativeFov=scope.token.nativeFov;sample.trackedFov=scope.token.trackedFov;
    sample.originalScale=scope.originalScale;sample.correctedScale=scope.correctedScale;
    sample.distance=std::isfinite(options->distance)?options->distance:0.f;
    sample.selectedMask=options->mask;std::uint8_t available=0;
    std::memcpy(&available,static_cast<const unsigned char*>(entry)+0xA,sizeof(available));
    sample.availableMask=available;sample.primitives=static_cast<unsigned>(result);
    AcquireSRWLockExclusive(&sampleLock);latest=sample;ReleaseSRWLockExclusive(&sampleLock);
    return result;
}
}
void SetEnabled(bool value){enabled.store(value,std::memory_order_relaxed);}
void SetEnvironmentEnabled(bool value){environmentEnabled.store(value,std::memory_order_relaxed);}
void RetireVisibilityCopy(){pending={};}
void ArmVisibilityCopy(std::uintptr_t space,const NativeCameraKL2Math::Space& native,
                       const NativeCameraKL2Math::Space& tracked,std::uint32_t tick) {
    pending={};if(!enabled.load(std::memory_order_relaxed)&&!environmentEnabled.load(std::memory_order_relaxed))return;
    if(M::Arm(space,native,tracked,tick,pending))++armed;else ++armRejected;
}
void CorrectCameraDetail(std::uintptr_t caller,float* projection,const NativeCameraKL2Math::Space* space){
    if(!installed.load(std::memory_order_relaxed)||!environmentEnabled.load(std::memory_order_relaxed)||
       !pending.valid||caller-image!=M::kDetailBuilderCallerRva||
       reinterpret_cast<std::uintptr_t>(space)!=pending.space||!projection)return;
    const auto entry=reinterpret_cast<std::uintptr_t>(projection)-0x1B8;
    std::uint32_t vt=0,geometry=0;float scale=0,spaceScale=0;
    const auto now=GetTickCount();
    if(!M::DetailEligible(pending,caller-image,reinterpret_cast<std::uintptr_t>(space),space->sourceCamera,now,pending.trackedScale)||
       space->orthographic||!M::LodScale(space->horizontalFov,spaceScale)||!M::MatchingScale(spaceScale,pending.trackedScale)||
       !Read(entry,vt)||vt!=image+M::kCameraEntryVtableRva||!Read(entry+0x198,geometry)||
       !BatchSource(pending,geometry)||!Read(entry+0x1B4,scale)||!M::MatchingScale(scale,pending.trackedScale)){
        ++cameraDetailRejected;return;
    }
    // 278EE7 stores this render-only scalar separately from the HMD P at
    // entry+1B8. Auxiliary native traversals later copy it into their own
    // selector/prepare options, bypassing the main96EB0/4A0400 adapter.
    // The next native camera update overwrites it before each builder call.
    std::memcpy(reinterpret_cast<void*>(entry+0x1B4),&pending.nativeScale,sizeof(float));
    ++cameraDetailAdjusted;
    Sample sample;sample.tick=now;sample.entry=entry;sample.entryVtable=vt;sample.source=pending.source;
    sample.nativeFov=pending.nativeFov;sample.trackedFov=pending.trackedFov;
    sample.originalScale=scale;sample.correctedScale=pending.nativeScale;
    AcquireSRWLockExclusive(&sampleLock);cameraDetailLatest=sample;ReleaseSRWLockExclusive(&sampleLock);
}
Stats Snapshot() {
    Stats out;out.installed=installed;out.enabled=enabled;out.armed=armed;out.armRejected=armRejected;
    out.batches=batches;out.batchRejected=batchRejected;out.typedEntries=typedEntries;
    out.ownershipRejected=ownershipRejected;out.adjustedEntries=adjustedEntries;out.primitiveCount=primitiveCount;
    out.environmentEnabled=environmentEnabled;out.environmentTypedEntries=environmentTypedEntries;
    out.environmentRejected=environmentRejected;out.environmentAdjustedEntries=environmentAdjustedEntries;
    out.environmentPrimitiveCount=environmentPrimitiveCount;out.environmentSamples=environmentSamples;
    out.environmentMissingLodFallbacks=environmentMissingLodFallbacks;
    out.environmentEmptyPrepared=environmentEmptyPrepared;out.environmentResidentScans=environmentResidentScans;
    out.cameraDetailAdjusted=cameraDetailAdjusted;out.cameraDetailRejected=cameraDetailRejected;
    AcquireSRWLockShared(&sampleLock);out.latest=latest;out.environmentLatest=environmentLatest;
    out.cameraDetailLatest=cameraDetailLatest;ReleaseSRWLockShared(&sampleLock);return out;
}
bool Install(LogCallback log) {
    if(installed)return true;
    wchar_t path[MAX_PATH]{};char digest[65]{};const auto length=GetModuleFileNameW(nullptr,path,MAX_PATH);
    if(!length||length>=MAX_PATH||!HashSupportedGameFile(path,digest))return false;
    image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const unsigned char batchSig[]={0x83,0xEC,0x20,0x8B,0x44,0x24,0x30,0xD9,0,0x8A,0x4C,0x24,0x3C,0x8B,0x54,0x24,0x40};
    const unsigned char entrySig[]={0x83,0xEC,0x0C,0x53,0x55,0x8B,0x6C,0x24,0x1C,0x56,0x8B,0xF1,0x8B,6,0x8B,0x50,0x2C};
    const unsigned char batchCaller[]={0xE8,0x20,0xD8,0xE1,0xFF};
    const unsigned char entryCaller[]={0xE8,0xEA,0x94,0x40,0};
    const unsigned char scaleSource[]={0xD9,0x84,0x24,0x34,2,0,0,0xDC,0x0D,0x90,0x57,0xB3,0};
    const unsigned char selectorInstance[]={0xA1,0x7C,0x4D,0xEF,0,0x83,0xBC,0x86,0x5C,1,0,0,0};
    if(!Matching(M::kBatchRva,batchSig,sizeof(batchSig))||!Matching(M::kEntryRva,entrySig,sizeof(entrySig))||
       !Matching(M::kBatchCallerRva-5,batchCaller,sizeof(batchCaller))||
       !Matching(M::kEntryCallerRva-5,entryCaller,sizeof(entryCaller))||!Matching(0x278E94,scaleSource,sizeof(scaleSource))||
       !Matching(0x29AA58,selectorInstance,sizeof(selectorInstance)))return false;
    for(const auto table:{0x790C88u,0x790CC4u,0x799FD0u,0x79A00Cu}) {
        std::uint32_t selector=0,prepare=0;
        if(!Read(image+table+0x2C,selector)||selector!=image+0x29AA20||
           !Read(image+table+4,prepare)||prepare!=image+0xB460)return false;
    }
    for(const auto table:{0x790C4Cu,0x799ED4u,0x790DB8u}) {
        std::uint32_t selector=0,prepare=0;
        if(!Read(image+table+0x2C,selector)||selector!=image+0x120E20||
           !Read(image+table+4,prepare)||prepare!=image+0x17ED50)return false;
    }
    const unsigned char environmentSelector[]={0x83,0xEC,0x1C,0x56,0x8B,0xF1,0x83,0x7E,0x1C,0};
    const unsigned char environmentDistance[]={0xD9,3,0xD9,0x44,0x24,0x30,0xD9,0xC0,0xDE,0xCA};
    const unsigned char environmentLut[]={0x0F,0xB6,0x90,0x80,0xC2,0xEA,0,0x0F,0xB6,0x82,0xB8,0x0B,0xB9,0};
    const unsigned char prepareSignature[]={0xB8,0x18,0x40,0,0};
    const unsigned char prepareCaller[]={0x8B,0x06,0x8B,0x50,4,0x55,0x8B,0xCE,0xFF,0xD2};
    const unsigned char detailProducer[]={0xD9,0x96,0xB4,1,0,0};
    const unsigned char detailBuilder[]={0x8D,0x94,0x24,0x34,1,0,0,0x8D,0x86,0xB8,1,0,0,0x52,0x50,0xE8,0x50,0x2A,0xFE,0xFF};
    if(!Matching(0x278EE7,detailProducer,sizeof(detailProducer))||!Matching(0x27926C,detailBuilder,sizeof(detailBuilder)))return false;
    if(!Matching(0x17ED50,prepareSignature,sizeof(prepareSignature))||!Matching(0x4A0416,prepareCaller,sizeof(prepareCaller))||
       !Matching(0x120E20,environmentSelector,sizeof(environmentSelector))||
       !Matching(0x120FEC,environmentDistance,sizeof(environmentDistance))||
       !Matching(0x121022,environmentLut,sizeof(environmentLut)))return false;
    const std::uintptr_t rvas[]={M::kBatchRva,M::kEntryRva,0x17ED50};
    void* hooks[]={reinterpret_cast<void*>(&BatchHook),reinterpret_cast<void*>(&EntryHook),reinterpret_cast<void*>(&EnvironmentPrepareHook)};
    void** originals[]={reinterpret_cast<void**>(&originalBatch),reinterpret_cast<void**>(&originalEntry),reinterpret_cast<void**>(&originalPrepare)};
    unsigned created=0;for(;created<3;++created)if(MH_CreateHook(reinterpret_cast<void*>(image+rvas[created]),hooks[created],originals[created])!=MH_OK)break;
    bool okay=created==3;
    if(okay)for(unsigned i=0;i<3;++i)if(MH_QueueEnableHook(reinterpret_cast<void*>(image+rvas[i]))!=MH_OK){okay=false;break;}
    if(okay)okay=MH_ApplyQueued()==MH_OK;
    if(!okay){for(unsigned i=0;i<created;++i){MH_DisableHook(reinterpret_cast<void*>(image+rvas[i]));MH_RemoveHook(reinterpret_cast<void*>(image+rvas[i]));}return false;}
    installed=true;if(log)log("KL2 asset LOD: qualified CPU batch restores native FOV scale for NPC bodies and optional ordinary static/skeletal environment entries; HMD projection/frustum and native streaming preserved.");return true;
}
}
