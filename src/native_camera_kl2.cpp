#include "profile_timing.hpp"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "render_read_kl2.hpp"
#include "MinHook.h"
#include "native_camera_kl2.hpp"
#include "kl2_native_start_layout.hpp"
#include "native_stereo_views_kl2.hpp"
#include "native_camera_kl2_math.hpp"
#include "native_camera_kl2_anchor.hpp"
#include "native_helicopter_kl2.hpp"
#include "native_locomotion_kl2.hpp"
#include "native_weapon_kl2.hpp"
#include "native_first_person_kl2_math.hpp"
#include "native_draw_pass_kl2.hpp"
#include "native_shadow_pass_kl2.hpp"
#include "native_shadow_border_kl2.hpp"
#include "native_renderer_kl2_profile.hpp"
#include "native_scope_kl2_render.hpp"
#include "native_scope_kl2_projection.hpp"
#include "native_scope_kl2_projection_thunk.hpp"
#include "native_character_lod_kl2.hpp"
#include "native_market_probe_kl2.hpp"
#include "stereo_submission_probe.hpp"
#include "profile.hpp"
#include <atomic>
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace NativeCameraKL2 {
namespace {
struct BorderMaterial {
    std::uintptr_t state;BorderMaterial* prior;NativeShadowBorderKL2::Guard guard;bool tried=false,ok=false;
    explicit BorderMaterial(std::uintptr_t actual);
    ~BorderMaterial();
};
thread_local BorderMaterial* borderMaterial=nullptr;
BorderMaterial::BorderMaterial(std::uintptr_t actual):state(actual),prior(borderMaterial){if(prior)prior->guard.Pause();borderMaterial=this;}
BorderMaterial::~BorderMaterial(){guard.End();borderMaterial=prior;if(prior)prior->guard.Resume();}
std::atomic<std::uint64_t> borderApplied{0},borderRejected{0};
using namespace NativeCameraMath;
using Space=NativeCameraKL2Math::Space;
using Copy=void*(__thiscall*)(Space*,const void*);
using GpuSetter=void(__thiscall*)(void*,const float*);
using CachedWorldView=void(__thiscall*)(void*,const CameraPose*,const CameraPose*);
using BindWorld=void(__thiscall*)(void*,const CameraPose*);
using Parameter=void(__thiscall*)(void*,void*);
using MaterialDraw=std::uintptr_t(__thiscall*)(void*,const void*,unsigned,void*);
Copy originalCopy=nullptr;
GpuSetter originalGpu=nullptr;
CachedWorldView originalCachedWorldView=nullptr;
BindWorld bindWorld=nullptr;
Parameter originalParameter=nullptr;
MaterialDraw originalMaterialDraw=nullptr;
using ProjectionBuilder=std::uintptr_t(__stdcall*)(float*,Space*,const void*,unsigned,unsigned);
ProjectionBuilder originalProjectionBuilder=nullptr;
namespace OriginalP=NativeScopeKL2Projection;
std::atomic<bool> originalProjectionInstalled{false};
std::atomic<bool> originalProjectionEnabled{false};
std::atomic<std::uint64_t> originalProjectionBuilt{0},originalProjectionQueued{0},originalProjectionConsumed{0};
std::atomic<std::uint64_t> originalProjectionRejected{0},originalProjectionMisses{0},originalProjectionRetired{0};
std::atomic<std::uint64_t> originalProjectionPrimaryQueued{0},originalProjectionSecondaryQueued{0};
std::atomic<std::uint64_t> originalProjectionUnknownQueued{0},originalProjectionCacheHits{0};
std::atomic<std::uint64_t> originalProjectionEpoch{1};
thread_local OriginalP::CpuCopy originalCpuProjection;
SRWLOCK originalProjectionLock=SRWLOCK_INIT;
OriginalP::Queue originalProjectionQueue;
std::atomic<bool> shadowScopeInstalled{false};
std::atomic<std::uint64_t> qualifyingCasterScopes{0},ownEyeCasterRejected{0},shadowScopeRejects{0};
thread_local NativeShadowPassKL2::Context shadowContext;
ProvideFrame provide=nullptr;
AppliedCallback applied=nullptr;
RetiredCallback retired=nullptr;
HeadAnchorCallback headAnchor=nullptr;
OpticCallback optic=nullptr;
std::atomic<bool> lastOpticActive{false};
std::atomic<std::uint64_t> opticViews{0},opticRejected{0};
void* callbackUser=nullptr;
LogCallback logger=nullptr;
std::uintptr_t image=0;
std::atomic<bool> installed{false};
std::atomic<std::uint64_t> copies{0},visibilityCopies{0},gpuCalls{0},gpuViews{0},rejected{0};
std::atomic<std::uint64_t> binocularCopies{0};
std::atomic<std::uint64_t> anchoredViews{0},anchorRejected{0};
using AnchorFailure=NativeCameraKL2Anchor::Failure;
std::atomic<std::uint64_t> sharedCentres{0},centreHeightFallbacks{0},centreOffsetFallbacks{0};
std::atomic<std::uint64_t> anchorReasons[unsigned(AnchorFailure::Count)]{};
void RejectAnchor(AnchorFailure cause){++anchorReasons[unsigned(cause)];++anchorRejected;}
std::atomic<std::uintptr_t> anchorPlayer{0};
std::atomic<bool> lastFirstPerson{false};
std::atomic<bool> lastHeadBone{false};
std::atomic<std::uint64_t> cachedViewFixes{0},cachedViewRejected{0},headAnchoredViews{0};
std::atomic<std::uint64_t> stableViews{0};
std::atomic<bool> stableCrouched{false};
std::atomic<float> stableHeightMetres{0.f};
thread_local NativeFirstPersonKL2Math::State stableBase;
std::atomic<std::uintptr_t> lastRenderState{0},lastRenderView{0};
std::atomic<float> rawX{0},rawY{0},rawZ{0},anchorX{0},anchorY{0},anchorZ{0};
bool anchorProfile=false;
std::atomic<std::uint64_t> frameGeneration{1};
std::atomic<DWORD> visibilityThread{0},gpuThread{0};
std::atomic<std::uintptr_t> lastSource{0};
std::atomic<float> lastFar{0},lastX{0},lastY{0},lastZ{0};
std::atomic<unsigned> lastEye{0};
std::atomic<std::uint64_t> lastPair{0};
const Kl2NativeStartLayout::Layout* nativeLayout=&Kl2NativeStartLayout::Standard;
constexpr std::size_t kStateView=0xCC,kStateProjection=0x414,kStateEyePlane=0x3BC;
SRWLOCK visibilityLock=SRWLOCK_INIT;
struct Visibility {bool valid=false;Frame frame{};CameraPose eye{};DWORD tick=0;std::uintptr_t player=0;CameraPose nativeCamera{};bool directed=false;std::uint32_t scene=0;} visibility,producerVisibility;
std::atomic<std::uint64_t> frozenCopies{0};
NativeStereoFenceKL2::VisibilityHistory history;
NativeStereoFenceKL2::VisibilityHistory::Key PublicationKey(const Visibility& v,std::uint64_t present){
    return {present,v.player,v.frame.sourceCamera,v.scene,static_cast<long>(v.frame.recenterAck)};
}
// A producer always reads the same binocular volume, even if another
// render state for the right eye is bound before Present.
Visibility ForProducer(bool cameraCopy=false){
    const auto ticket=NativeStereoFenceKL2::ProducerTicket();
    AcquireSRWLockShared(&visibilityLock);
    const bool pinned=ticket&&producerVisibility.valid&&producerVisibility.frame.nativeViewGeneration==ticket;
    const auto snapshot=pinned?producerVisibility:visibility;
    ReleaseSRWLockShared(&visibilityLock);
    if(pinned&&cameraCopy)++frozenCopies;
    return snapshot;
}
SRWLOCK visibilityDiagnosticLock=SRWLOCK_INIT;
VisibilityProbe visibilityDiagnostic;
VisibilityProbe visibilityApplied;
struct Pair {NativeCameraKL2Math::PairIdentity key{};CameraPose centre{};bool headBone=false;Vec3 root{};NativeHelicopterKL2::Cabin cabin{};Vec3 roomOffset{};float roomFade=0;NativeCameraKL2Math::CentreStamp stamp{};};
thread_local std::uintptr_t stableCabin=0;
std::atomic<std::uint64_t> cabinViews{0},cabinPairFollows{0},cabinPairRejected{0},directedPairFollows{0},directedVisibilityFollows{0};
thread_local Pair pair;
thread_local NativeCameraKL2Math::CharacterStabilizer characterView;
thread_local CameraPose gpuNativeWorld{};
thread_local bool frameValid=false;
thread_local std::uint64_t generation=0;
thread_local Frame gpuFrame;
thread_local CameraPose gpuEye;
thread_local CameraPose gpuRenderEye;
thread_local CameraPose gpuEyeView;
thread_local float gpuProjection[16]{};
thread_local float gpuSceneProjection[16]{},gpuNativeProjection[16]{};
thread_local bool gpuNativeProjectionValid=false;
thread_local OriginalP::GpuCache originalGpuProjection;
thread_local bool gpuAnchored=false;
thread_local bool gpuDirected=false;
thread_local std::uintptr_t gpuPlayer=0;
thread_local std::uintptr_t drawState=0;
thread_local bool drawActive=false,gpuHeadBone=false;
thread_local bool drawOptic=false;
std::atomic<std::uint64_t> shaderProjectionChecks{0},shaderProjectionMatches{0},shaderProjectionMismatches{0};
SRWLOCK projectionDiagnosticLock=SRWLOCK_INIT;
float lastShaderProjectionError=0.f,lastShaderRows[16]{},lastExpectedShaderRows[16]{};
bool lastShaderSpecial=false;
float lastShaderSpecialScale=0.f,lastShaderDistanceBias=0.f;
thread_local std::uint64_t observedProjectionGeneration=0;
thread_local std::uintptr_t projectionParameterState=0;
std::atomic<bool> projectionDiagnosticInstalled{false};
std::atomic<bool> projectionDiagnosticRequested{false},projectionDiagnosticQualified{false};
SRWLOCK optionalHookLock=SRWLOCK_INIT;
bool projectionDiagnosticCreated=false;
std::atomic<std::uint64_t> projectionSpecialSkipped{0};
SRWLOCK submissionProbeLock=SRWLOCK_INIT;
StereoSubmissionProbe::Store submissionProbe;
std::atomic<bool> submissionProbeEnabled{false};
std::atomic<bool> submissionProbeCapturing{false};
std::atomic<std::uint64_t> observedPresents{0};
std::uint32_t imageBytes=0;
char submissionProbeGameHash[65]{};
struct ActualDrawSample {
    bool valid=false,returned=false,identityStable=false;
    std::uint64_t arm=0,generation=0,pair=0,present=0;
    unsigned eye=0,thread=0,caller=0;std::uintptr_t state=0;
    NativeDrawCensusKL2::Body body;
};
std::array<ActualDrawSample,32> actualDrawSamples{};
unsigned actualDrawAttempts=0;std::uint64_t actualDrawRevision=0;
std::atomic<bool> actualDrawCapturing{false};

void RetireDraw() {
    drawActive=false;drawState=0;drawOptic=false;
    lastOpticActive=false;
    if(retired)retired(callbackUser);
}

void Log(const char* message){if(logger)logger(message);}
bool ReadBytes(std::uintptr_t address,void* destination,std::size_t size) {
    if(address<0x10000||size>UINT32_MAX||address>UINT32_MAX-size)return false;
    return RenderReadKL2::Read(RenderReadKL2::Scene,address,destination,size);
}
template<class T> bool Read(std::uintptr_t address,T& value) {return ReadBytes(address,&value,sizeof(value));}
class ActualDrawObservation {
    unsigned slot=32;std::uintptr_t entries_=0;ActualDrawSample sample;
public:
    ActualDrawObservation(void* instance,const void* entries,unsigned count,void* state,std::uintptr_t caller,bool caster){
        if(!actualDrawCapturing.load(std::memory_order_relaxed)||caster||!count||count>4096||!gpuAnchored||
           !OwnEyeDraw(reinterpret_cast<std::uintptr_t>(state))||(caller!=image+0x1b572a&&caller!=image+0x1b5774)||
           !TryAcquireSRWLockExclusive(&submissionProbeLock))return;
        const auto probe=submissionProbe.Read();
        if(!probe.enabled||actualDrawAttempts==actualDrawSamples.size()){ReleaseSRWLockExclusive(&submissionProbeLock);return;}
        slot=actualDrawAttempts++;sample.arm=probe.arm;++actualDrawRevision;
        actualDrawCapturing.store(actualDrawAttempts<actualDrawSamples.size(),std::memory_order_relaxed);
        ReleaseSRWLockExclusive(&submissionProbeLock);
        sample.generation=frameGeneration.load();sample.pair=gpuFrame.pairId;sample.eye=gpuFrame.eye;sample.present=observedPresents.load();
        sample.thread=GetCurrentThreadId();sample.caller=unsigned(caller-image);sample.state=reinterpret_cast<std::uintptr_t>(state);entries_=reinterpret_cast<std::uintptr_t>(entries);
        sample.body=NativeDrawCensusKL2::CaptureBody(ReadBytes,image,reinterpret_cast<std::uintptr_t>(instance),entries_,count);sample.valid=true;
    }
    ~ActualDrawObservation(){
        if(slot>=actualDrawSamples.size())return;
        const auto after=NativeDrawCensusKL2::CaptureBody(ReadBytes,image,sample.body.instance,entries_,sample.body.count);
        sample.returned=true;sample.identityStable=NativeDrawCensusKL2::SameIdentity(sample.body,after);
        if(!TryAcquireSRWLockExclusive(&submissionProbeLock))return;
        if(submissionProbe.Read().arm==sample.arm&&submissionProbeEnabled.load()){actualDrawSamples[slot]=sample;++actualDrawRevision;}
        ReleaseSRWLockExclusive(&submissionProbeLock);
    }
};
// Runs only after the existing exact native packet and owned eye gates. A
// reservation bounds expensive stack unwinding before calling any OS probe.
// Try-locks keep observation from blocking a render/reset thread.
void ObserveSubmission(std::uint64_t current,std::uintptr_t packet,std::uintptr_t owner,
                       std::uintptr_t begin,std::uintptr_t end,std::uintptr_t view,
                       std::uintptr_t entry,std::uintptr_t source,std::uintptr_t state,std::uintptr_t nativeHookFrame) {
    if(!submissionProbeCapturing.load(std::memory_order_relaxed)||!gpuFrame.firstPerson||
       !gpuAnchored||!frameValid||generation!=current||!TryAcquireSRWLockExclusive(&submissionProbeLock))return;
    const auto ticket=submissionProbe.Reserve(current,packet);
    submissionProbeCapturing.store(submissionProbe.HasBudget(),std::memory_order_relaxed);
    ReleaseSRWLockExclusive(&submissionProbeLock);
    if(!ticket.Valid())return;
    StereoSubmissionProbe::Sample sample;
    sample.tick=GetTickCount();sample.thread=GetCurrentThreadId();sample.frameGeneration=current;
    sample.presentKnown=true;sample.presentSerial=observedPresents.load(std::memory_order_relaxed);
    sample.packet=packet;sample.owner=owner;sample.begin=begin;sample.end=end;sample.view=view;
    sample.entry=entry;sample.source=source;sample.state=state;sample.queueKnown=true;
    sample.eyeKnown=gpuFrame.valid&&gpuFrame.eye<2;sample.eye=gpuFrame.eye;sample.pair=gpuFrame.pairId;
    sample.trackingKnown=gpuFrame.valid;sample.trackingTick=gpuFrame.trackingTick;sample.recenterAck=gpuFrame.recenterAck;
    sample.sensorTimeKnown=std::isfinite(gpuFrame.sensorTime)&&gpuFrame.sensorTime>0;
    if(sample.sensorTimeKnown)sample.sensorTime=gpuFrame.sensorTime;
    std::uint32_t cpu=0,gpu=0;
    sample.cpuBufferKnown=Read(image+nativeLayout->camera.cpuIndex,cpu)&&cpu<=1;
    sample.gpuBufferKnown=Read(image+nativeLayout->camera.gpuIndex,gpu)&&gpu<=1;
    if(sample.cpuBufferKnown)sample.cpuBuffer=cpu;
    if(sample.gpuBufferKnown)sample.gpuBuffer=gpu;
    sample.consumer=NativeConsumerKL2Probe::Observe(ReadBytes,image,nativeHookFrame,packet,owner,begin,end);
    void* frames[StereoSubmissionProbe::StackCapacity]{};
    const auto count=CaptureStackBackTrace(1,StereoSubmissionProbe::StackCapacity,frames,nullptr);
    sample.stackKnown=count>0;sample.stackCount=count;
    for(unsigned i=0;i<count;++i)sample.stack[i]=StereoSubmissionProbe::ModuleFrame(
        reinterpret_cast<std::uintptr_t>(frames[i]),image,imageBytes);
    // Contention after capture spends the reservation without publishing it.
    // Export calls this pendingOrAbandoned; no render-thread retry or wait.
    if(!TryAcquireSRWLockExclusive(&submissionProbeLock))return;
    if(frameGeneration.load(std::memory_order_relaxed)==current)submissionProbe.Commit(ticket,sample);
    ReleaseSRWLockExclusive(&submissionProbeLock);
}
bool Matching(std::uintptr_t rva,const unsigned char* bytes,std::size_t count) {
    unsigned char actual[64]{};SIZE_T got=0;
    return count<=sizeof(actual)&&ReadProcessMemory(GetCurrentProcess(),
        reinterpret_cast<const void*>(image+rva),actual,count,&got)&&
        got==count&&!std::memcmp(actual,bytes,count);
}
bool WorldCamera(std::uintptr_t source,float& farUnits,std::uint32_t* sourceFlags=nullptr) {
    std::uint32_t vt=0,flags=0;
    // Orthographic, short-depth UI cameras and non-ZCAMERA objects retain the
    // original view. This is a world-camera classification, not a claim that
    // the local-player ownership chain has already been reverse engineered.
    if(!Read(source,vt)||vt!=image+nativeLayout->camera.cameraType||!Read(source+0x64,flags)||(flags&1)||
       !Read(source+0x80,farUnits)||!std::isfinite(farUnits)||farUnits<10000.f)return false;
    if(sourceFlags)*sourceFlags=flags;return true;
}
bool OriginalProjectionSource(std::uintptr_t entry,std::uintptr_t expectedSource){
    std::uint32_t vt=0,geometry=0,source=0,root=0;float farUnits=0;
    return Read(entry,vt)&&vt==image+nativeLayout->camera.entryType&&Read(entry+0x198,geometry)&&
        Read(geometry+0x60,source)&&source==expectedSource&&Read(source+4,root)&&root==geometry&&WorldCamera(source,farUnits);
}
std::uintptr_t __stdcall ProjectionBuilderHook(float* output,Space* space,const void* viewport,unsigned infinite,unsigned alternate){
    const auto result=originalProjectionBuilder(output,space,viewport,infinite,alternate);
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    NativeCharacterLodKL2::CorrectCameraDetail(caller,output,space);
    if(!originalProjectionEnabled.load(std::memory_order_relaxed))return result;
    const auto entry=reinterpret_cast<std::uintptr_t>(output)-0x1B8;
    const auto epoch=originalProjectionEpoch.load(std::memory_order_relaxed);
    if(!originalProjectionInstalled)return result;
    if(!OriginalP::BuilderEligible(originalCpuProjection,caller-image,
        reinterpret_cast<std::uintptr_t>(space),entry,space?space->sourceCamera:0,GetTickCount(),epoch)){
        if(originalCpuProjection.valid&&originalCpuProjection.space==reinterpret_cast<std::uintptr_t>(space))originalCpuProjection={};
        return result;
    }
    if(!OriginalProjectionSource(entry,originalCpuProjection.source)){
        originalCpuProjection={};++originalProjectionRejected;return result;
    }
    // Native builder may write Space+148 under a debug global. Execute the
    // unmodified function on an ordinary local copy, never the actual camera.
    Space native=originalCpuProjection.native;float nativeP[16]{};
    originalProjectionBuilder(nativeP,&native,viewport,infinite,alternate);
    if(originalProjectionEpoch.load(std::memory_order_relaxed)!=epoch||
       !OriginalP::Built(originalCpuProjection,entry,nativeP,output)){
        originalCpuProjection={};++originalProjectionRejected;
    }else ++originalProjectionBuilt;
    return result;
}
void ObserveOriginalProjection(std::uintptr_t caller,void* output,const void* source){
    if(!originalProjectionEnabled.load(std::memory_order_relaxed))return;
    const auto headerOffset=OriginalP::HeaderOffset(caller-image);
    if(!headerOffset||!originalProjectionInstalled)return;
    const auto out=reinterpret_cast<std::uintptr_t>(output);
    OriginalP::Producer p;p.callerRva=caller-image;p.space=reinterpret_cast<std::uintptr_t>(source);
    p.now=GetTickCount();p.epoch=originalProjectionEpoch.load(std::memory_order_relaxed);
    std::uint32_t packet=0,owner=0,entry=0,view=0,begin=0,end=0,sourceCamera=0;
    if(!Read(p.space+0x14C,sourceCamera))return;
    // No older positive GPU cache can belong to an unrelated auxiliary
    // source. Avoid full header/RPM work for those foreign producers.
    if((!originalCpuProjection.valid||!originalCpuProjection.built)&&sourceCamera!=lastSource.load())return;
    const bool read=out>=0x10000+headerOffset&&Read(out-headerOffset,packet)&&Read(packet,p.kind)&&Read(packet+0x18,p.size)&&
        Read(packet+8,owner)&&Read(packet+4,entry)&&Read(packet+0xC,view)&&Read(owner+0x14,begin)&&Read(owner+0xC,end)&&
        Read(out-0x88,p.queuedView)&&Read(out-0x58,p.trackedProjection);
    p.packet=packet;p.owner=owner;p.entry=entry;p.view=view;p.bufferBegin=begin;p.bufferEnd=end;p.source=sourceCamera;
    OriginalP::Record record;
    if(!read||p.kind!=1||p.size!=0x1C||!view||begin>packet||end!=std::uintptr_t(packet)+0x1C||
       !OriginalProjectionSource(entry,sourceCamera)){
        originalCpuProjection={};++originalProjectionRejected;return;
    }
    const bool produced=OriginalP::Produce(originalCpuProjection,p,record);
    if(!produced){
        // A known new native packet with unknown original P invalidates an
        // older cached result, even when its tracked fingerprint is identical.
        record={};record.packet=packet;record.epoch=p.epoch;record.tick=p.now;
    }
    // Diagnostic/optic fallback must never stall rendering behind a worker or
    // another native queue. Contention drops this optional projection record.
    if(!TryAcquireSRWLockExclusive(&originalProjectionLock)){++originalProjectionRejected;return;}
    const auto epoch=originalProjectionEpoch.load(std::memory_order_relaxed);
    if(originalProjectionQueue.epoch!=epoch)originalProjectionQueue.Reset(epoch);
    const bool stored=record.epoch==originalProjectionQueue.epoch&&OriginalP::Address(record.packet,0xB4);
    const bool published=originalProjectionQueue.Publish(record);
    ReleaseSRWLockExclusive(&originalProjectionLock);
    if(published){++originalProjectionQueued;
        if(p.callerRva==OriginalP::ProducerCaller)++originalProjectionPrimaryQueued;else ++originalProjectionSecondaryQueued;
    }else if(stored&&!produced)++originalProjectionUnknownQueued;else ++originalProjectionRejected;
}
bool TakeOriginalProjection(std::uintptr_t packet,std::uintptr_t owner,std::uintptr_t entry,
                            std::uintptr_t source,std::uintptr_t view,std::uintptr_t begin,std::uintptr_t end,
                            const CameraPose& queuedView,const float* tracked,std::uint64_t generation,float* output){
    if(!originalProjectionEnabled.load(std::memory_order_relaxed))return false;
    OriginalP::Consumer input;input.packet=packet;input.owner=owner;input.entry=entry;input.source=source;input.view=view;
    input.bufferBegin=begin;input.bufferEnd=end;input.kind=1;input.size=0xB4;input.now=GetTickCount();
    input.epoch=originalProjectionEpoch.load(std::memory_order_relaxed);
    std::memcpy(input.queuedView,&queuedView,sizeof(input.queuedView));std::memcpy(input.trackedProjection,tracked,sizeof(input.trackedProjection));
    bool reused=false;
    const bool found=OriginalP::Resolve(originalGpuProjection,input,generation,output,[&](){
        if(!originalProjectionEnabled.load(std::memory_order_relaxed)||!originalProjectionInstalled||
           !TryAcquireSRWLockExclusive(&originalProjectionLock))return OriginalP::Pending::Rejected;
        const auto epoch=originalProjectionEpoch.load(std::memory_order_relaxed);
        if(originalProjectionQueue.epoch!=epoch)originalProjectionQueue.Reset(epoch);
        const auto pending=originalProjectionQueue.TakePending(input,output);
        ReleaseSRWLockExclusive(&originalProjectionLock);
        if(pending==OriginalP::Pending::Found)++originalProjectionConsumed;return pending;
    },&reused);
    if(reused)++originalProjectionCacheHits;if(!found)++originalProjectionMisses;return found;
}
void ObserveVisibility(const Space& original,const Visibility& last,std::uint32_t flags,bool appliedNow) {
    VisibilityProbe next;
    next.tick=GetTickCount();next.source=original.sourceCamera;next.resource=original.resource;next.sourceFlags=flags;
    next.planeCount=original.planeCount;next.nativePose={original.basis,original.position};
    next.nativePoseValid=ValidatePose(next.nativePose);next.confirmedEye=last.valid;
    const auto layout=NativeCameraKL2Math::DescribeClipLayout(original);
    next.finitePlanes=layout.finite;next.canonicalPlaneOrder=layout.canonical;next.applied=appliedNow;
    // Never export the constructor's unused stack-backed plane slots.
    std::memcpy(next.nativePlanes,original.planes,std::min(original.planeCount,12u)*sizeof(original.planes[0]));
    if(last.valid) {
        next.eyePose=last.eye;next.eyeSource=last.frame.sourceCamera;
        next.sourceMatches=next.source==next.eyeSource;next.cameraAgeMs=next.tick-last.tick;
        next.eye=last.frame.eye;next.pairId=last.frame.pairId;next.unitsPerMetre=last.frame.worldUnitsPerMetre;
        std::memcpy(next.cullingFov,last.frame.cullingFov,sizeof(next.cullingFov));
        if(next.nativePoseValid&&ValidatePose(last.eye)) {
            const auto delta=Subtract(last.eye.position,original.position);
            next.originDistanceUnits=std::sqrt(Dot(delta,delta));
            next.forwardAngleDegrees=std::acos(std::clamp(Dot(original.basis.forward,last.eye.basis.forward),-1.f,1.f))*57.295779513f;
        }
    }
    AcquireSRWLockExclusive(&visibilityDiagnosticLock);
    next.samples=visibilityDiagnostic.samples+1;
    next.maxPlaneCount=std::max(visibilityDiagnostic.maxPlaneCount,next.planeCount);
    next.extraPlaneSamples=visibilityDiagnostic.extraPlaneSamples+(next.planeCount>6);
    next.changedOriginSamples=visibilityDiagnostic.changedOriginSamples+(next.confirmedEye&&next.originDistanceUnits>.01f);
    next.olderThan50Ms=visibilityDiagnostic.olderThan50Ms+(next.confirmedEye&&next.cameraAgeMs>50);
    next.expiredSamples=visibilityDiagnostic.expiredSamples+(next.confirmedEye&&next.cameraAgeMs>=250);
    next.sourceMismatchSamples=visibilityDiagnostic.sourceMismatchSamples+(next.confirmedEye&&!next.sourceMatches);
    next.unconfirmedSamples=visibilityDiagnostic.unconfirmedSamples+!next.confirmedEye;
    next.planeLayoutMismatchSamples=visibilityDiagnostic.planeLayoutMismatchSamples+!next.canonicalPlaneOrder;
    next.nonfinitePlaneSamples=visibilityDiagnostic.nonfinitePlaneSamples+
        (next.planeCount>=6&&next.planeCount<=12&&!next.finitePlanes);
    visibilityDiagnostic=next;
    if(appliedNow)visibilityApplied=next;
    ReleaseSRWLockExclusive(&visibilityDiagnosticLock);
}

// CPU visibility producer: use the previous confirmed GPU eye. Never resample
// tracking, choose an eye or edit geometry. Before the first tracked GPU view,
// leave the native camera intact (a host-free launch must retain its FOV).
void* __fastcall CopyHook(Space* space,void*,const void* camera) {
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    if(caller==image+nativeLayout->camera.copyReturn){NativeCharacterLodKL2::RetireVisibilityCopy();originalCpuProjection={};}
    void* result=originalCopy(space,camera);++copies;
    const auto source=reinterpret_cast<std::uintptr_t>(camera);
    float farUnits=0;std::uint32_t flags=0;
    if(caller!=image+nativeLayout->camera.copyReturn||!space||space->sourceCamera!=source||
       !WorldCamera(source,farUnits,&flags))return result;
    visibilityThread=GetCurrentThreadId();
    const auto last=ForProducer(true);
    const Space original=*space;
    if(!last.valid||last.frame.sourceCamera!=source||GetTickCount()-last.tick>=250) {
        ObserveVisibility(original,last,flags,false);return result;
    }
    Space candidate=original;
    float fov[4];
    CameraPose cullingEye=last.eye;
    if(last.directed&&!last.frame.characterScene&&!NativeCameraKL2Math::FollowNativeCamera(last.nativeCamera,last.eye,{original.basis,original.position},cullingEye)){
        ObserveVisibility(original,last,flags,false);return result;
    }
    candidate.basis=cullingEye.basis;candidate.position=cullingEye.position;
    std::memcpy(fov,last.frame.cullingFov,sizeof(fov));
    const bool binocular=NativeCameraKL2Math::PositionBinocularVisibility(candidate,last.frame.binocularVisibility,last.frame.nearUnits);
    const float identity[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    const bool appliedNow=NativeCameraKL2Math::Apply(candidate,identity,fov,fov,std::max(.1f,candidate.nearUnits));
    if(appliedNow) {
        *space=candidate;++visibilityCopies;
        if(binocular)++binocularCopies;
        if(last.directed)++directedVisibilityFollows;
        if(last.frame.firstPerson&&originalProjectionInstalled&&originalProjectionEnabled.load(std::memory_order_relaxed))
            OriginalP::Arm(originalCpuProjection,reinterpret_cast<std::uintptr_t>(space),original,GetTickCount(),originalProjectionEpoch.load(std::memory_order_relaxed));
        if(last.frame.firstPerson&&nativeLayout==&Kl2NativeStartLayout::Standard)NativeCharacterLodKL2::ArmVisibilityCopy(
            reinterpret_cast<std::uintptr_t>(space),original,candidate,GetTickCount());
    }
    ObserveVisibility(original,last,flags,appliedNow);
    return result;
}

void __fastcall CachedWorldViewHook(void* state,void*,const CameraPose* world,const CameraPose* cachedView) {
    if(drawActive&&drawState==reinterpret_cast<std::uintptr_t>(state)) {
        CameraPose model{},view{},tracked{};
        if(Read(reinterpret_cast<std::uintptr_t>(world),model)&&
           Read(reinterpret_cast<std::uintptr_t>(state)+kStateView,view)&&
           NativeCameraKL2Math::ComposeWorldView(model,view,tracked)) {
            // Use the actual ordinary binder: its world/WV and derived
            // position update are the engine's verified current-VIEW path.
            // Preserve the original entry pointer so a held-mesh hook on the
            // ordinary binder can prove ownership and adjust it exactly once.
            bindWorld(state,world);++cachedViewFixes;return;
        }
        ++cachedViewRejected;
    }
    originalCachedWorldView(state,world,cachedView);
}

void __fastcall ParameterHook(void* parameter,void*,void* state) {
    ProfileTiming::Scope profile(ProfileTiming::CameraParameter);
    // Inclusive timing still includes the native parameter function whenever
    // this opt-in detour is active. A completed probe needs no further TLS or
    // semantic bookkeeping; native calculation/upload always runs unchanged.
    if(!projectionDiagnosticInstalled.load(std::memory_order_relaxed)||observedProjectionGeneration==generation){
        originalParameter(parameter,state);return;
    }
    // c0 is reused by WORLD, VIEW, bones and many unrelated parameters. Only
    // the pinned semantic ID1 dispatcher branch computes WV * projection.
    std::uint32_t semantic=0;
    const auto previous=projectionParameterState;
    const bool owned=drawActive&&drawState==reinterpret_cast<std::uintptr_t>(state)&&parameter;
    // The immediately following native prologue reads this same live field.
    // Avoid a process-memory syscall on every shader parameter in a draw.
    if(owned)std::memcpy(&semantic,static_cast<unsigned char*>(parameter)+0xC,sizeof(semantic));
    projectionParameterState=owned&&semantic==1?drawState:0;
    struct Restore {std::uintptr_t previous;~Restore(){projectionParameterState=previous;}} restore{previous};
    originalParameter(parameter,state);
}

void ConfigureProjectionCallers() {
    const bool active=originalProjectionInstalled.load()&&originalProjectionEnabled.load(std::memory_order_relaxed);
    // The naked x86 leaf reads aligned DWORDs. An in-flight call may take the
    // old branch during a config transition, but its observer checks enabled
    // again and cannot publish a disabled/old-epoch projection.
    InterlockedExchange(reinterpret_cast<volatile LONG*>(&KL2CameraProjectionNegateCaller),
        active?static_cast<LONG>(image+OriginalP::ProducerCaller):0);
    InterlockedExchange(reinterpret_cast<volatile LONG*>(&KL2CameraProjectionNegateCaller2),
        active?static_cast<LONG>(image+OriginalP::SecondaryProducerCaller):0);
}
void ConfigureShaderProjectionDiagnostic() {
    AcquireSRWLockExclusive(&optionalHookLock);
    const bool requested=projectionDiagnosticRequested.load(std::memory_order_relaxed);
    void* target=reinterpret_cast<void*>(image+0x3D3DD0);
    if(requested&&projectionDiagnosticQualified.load()&&!projectionDiagnosticCreated){
        projectionDiagnosticCreated=MH_CreateHook(target,reinterpret_cast<void*>(&ParameterHook),
            reinterpret_cast<void**>(&originalParameter))==MH_OK;
    }
    if(requested&&projectionDiagnosticCreated&&!projectionDiagnosticInstalled.load()){
        const auto status=MH_EnableHook(target);
        projectionDiagnosticInstalled=status==MH_OK||status==MH_ERROR_ENABLED;
    }else if(!requested&&projectionDiagnosticInstalled.load()){
        const auto status=MH_DisableHook(target);
        if(status==MH_OK||status==MH_ERROR_DISABLED)projectionDiagnosticInstalled=false;
    }
    ReleaseSRWLockExclusive(&optionalHookLock);
}

std::uintptr_t __fastcall MaterialDrawHook(void* instance,void*,const void* entries,unsigned count,void* state) {
    ProfileTiming::Scope measure(ProfileTiming::Material);
    BorderMaterial border(reinterpret_cast<std::uintptr_t>(state));
    NativeShadowPassKL2::Selection selected;
    const auto actualState=reinterpret_cast<std::uintptr_t>(state);
    const auto current=frameGeneration.load(std::memory_order_relaxed);
    if(drawActive&&frameValid&&gpuFrame.firstPerson&&actualState==drawState&&generation&&generation==current){
        // These are the live this/subclass/layer fields the pinned wrapper
        // and its immediately invoked native draw already dereference. Exact
        // class/dispatch checks precede any class-specific field access.
        // No RPM/VirtualQuery, cache scan or per-draw allocation is added.
        const auto nativeField=[](std::uintptr_t at,void* output,std::size_t size){
            std::memcpy(output,reinterpret_cast<const void*>(at),size);return true;};
        selected=NativeShadowPassKL2::Inspect(image,reinterpret_cast<std::uintptr_t>(instance),actualState,nativeField);
        if(selected.valid)++qualifyingCasterScopes;
        else if(selected.reason!=NativeShadowPassKL2::Reason::NotCaster)++shadowScopeRejects;
    }
    // Empty/foreign nested draws suspend a previous caster too. Neither the
    // actual native state+14 nor any geometry/palette is changed by this scope.
    NativeShadowPassKL2::Scope scope(shadowContext,selected,current);
    NativeMarketProbeKL2::Source marketSource;
    if(NativeMarketProbeKL2::enabled.load(std::memory_order_relaxed)&&!selected.valid&&OwnEyeDraw(actualState))
        marketSource={gpuFrame.sourceCamera,actualState,gpuEye.position,gpuFrame.pairId,gpuFrame.eye};
    NativeMarketProbeKL2::MaterialScope market(reinterpret_cast<std::uintptr_t>(instance),marketSource);
    if(actualDrawCapturing.load(std::memory_order_relaxed)){
        ActualDrawObservation actual(instance,entries,count,state,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)),selected.valid);
        return originalMaterialDraw(instance,entries,count,state);
    }
    return originalMaterialDraw(instance,entries,count,state);
}

// The exact kind1 decoder has already installed the queued inverse VIEW and
// P before invoking this eye-plane setter. Replace all three coherently here,
// on the GPU consumer, before subsequent native WV/shader calculations.
void __fastcall GpuHook(void* state,void*,const float* vector) {
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    if(caller==image+nativeLayout->camera.gpuReturn)RetireDraw();
    originalGpu(state,vector);
    if(caller!=image+nativeLayout->camera.gpuReturn||!state||!vector||!provide)return;
    ++gpuCalls;gpuThread=GetCurrentThreadId();
    const auto packet=reinterpret_cast<std::uintptr_t>(vector)-0xA4;
    std::uint32_t kind=0,size=0,owner=0,begin=0,end=0,entry=0,entryVt=0,geometry=0,source=0,view=0;
    float farUnits=0;
    // KL2 headers store the total BYTE size at +18, unlike KL1's wordCount.
    if(!Read(packet,kind)||kind!=1||!Read(packet+0x18,size)||size!=0xB4||
       !Read(packet+8,owner)||!Read(owner+0x14,begin)||!Read(owner+0xC,end)||
       packet<begin||end<packet||end-packet<size||
       !Read(packet+0xC,view)||!view||
       !Read(packet+4,entry)||!Read(entry,entryVt)||entryVt!=image+nativeLayout->camera.entryType||
       !Read(entry+0x198,geometry)||!Read(geometry+0x60,source)||!WorldCamera(source,farUnits)) {
        ++rejected;return;
    }
    const auto currentGeneration=frameGeneration.load();
    if(generation!=currentGeneration){generation=currentGeneration;frameValid=false;}
    NativeStereoViewsKL2::EyeView stereoView{};
    const bool paired=NativeStereoViewsKL2::Resolve(view,owner,stereoView);
    if(paired&&stereoView.source!=source){++rejected;return;}
    if(frameValid&&gpuFrame.nativeViewGeneration){
        if(!paired)return;
        if(gpuFrame.nativeViewGeneration!=stereoView.generation||gpuFrame.eye!=stereoView.eye)frameValid=false;
    }else if(frameValid&&paired)frameValid=false;
    const bool optionalProjection=originalProjectionEnabled.load(std::memory_order_relaxed)&&originalProjectionInstalled.load();
    struct QueuedMatrices {CameraPose view;float projection[16];} queued{};
    static_assert(sizeof(QueuedMatrices)==0x70,"native Kind1 VIEW/P fingerprint ABI");
    // Repeated native states still prove their packet/source above. With
    // optics off, the already-established HMD frame needs no original-P
    // fingerprint. The first state must retain native depth validation.
    if((!frameValid||optionalProjection)&&(!Read(packet+0x1C,queued)||!ValidatePose(queued.view)||
       !std::isfinite(queued.projection[10])||std::fabs(queued.projection[11]-1.f)>1e-4f||
       std::fabs(queued.projection[15])>1e-4f)){++rejected;return;}
    if(!frameValid) {
        Frame requested{};requested.sourceCamera=source;
        if(paired){
            requested.eye=stereoView.eye;
            requested.nativeViewGeneration=stereoView.generation;
            requested.nativeViewTick=stereoView.tick;
        }
        if(!provide(requested,callbackUser)||!requested.valid||requested.eye>1||
           !ValidFov(requested.fov)||!ValidFov(requested.cullingFov))return;
        const bool directed=requested.sourceCamera!=0;
        // A scripted-camera provider authorizes one exact native camera, not
        // whichever world/auxiliary view happens to reach the GPU first.
        if(directed&&requested.sourceCamera!=source){++rejected;return;}
        requested.sourceCamera=source;
        CameraPose rawWorld;
        std::uint32_t gpuIndex=0;
        // CPU CameraSpace may already contain the last culling eye. Read the
        // independent raw world cache for the actual GPU buffer to avoid
        // accumulating tracking or the forward dolly across successive frames.
        if(!Read(image+nativeLayout->camera.gpuIndex,gpuIndex)||gpuIndex>1||
           !Read(entry+0x20+gpuIndex*0x30,rawWorld)||!ValidatePose(rawWorld)) {++rejected;return;}
        AnchorFailure failure=AnchorFailure::Profile;
        NativeCameraKL2Anchor::Anchor anchor;
        // Authorize the scripted source separately from the local rig.
        // Never substitute a partner or a stale actor for an absent player.
        if(requested.characterScene&&directed&&anchorProfile){
            std::uintptr_t actor=0;std::uint32_t localCamera=0;
            requested.characterScene=NativeWeaponKL2Ownership::CurrentPlayer(image,ReadBytes,actor,nativeLayout->player)&&
                Read(actor+0xBD0,localCamera)&&NativeCameraKL2Anchor::Current(image,localCamera,
                    requested.worldUnitsPerMetre,requested.playerEyeHeightMm,ReadBytes,anchor,*nativeLayout)&&anchor.player==actor;
        }else requested.characterScene=false;
        const bool anchored=requested.firstPerson||requested.characterScene;
        requested.firstPerson=anchored;
        if(anchored&&!requested.characterScene&&(!anchorProfile||!NativeCameraKL2Anchor::Current(image,source,
            requested.worldUnitsPerMetre,requested.playerEyeHeightMm,ReadBytes,anchor,*nativeLayout,&failure))) {
            // Do not let an auxiliary/cutscene camera claim this GPU eye and
            // block the later owned player camera in the same generation.
            RejectAnchor(failure);return;
        }
        const std::uintptr_t player=anchored?anchor.player:0;
        const auto decision=NativeCameraKL2Math::ChoosePair(pair.key,requested.eye,
            requested.pairId,source,player,anchored);
        if(decision==NativeCameraKL2Math::PairDecision::Reject){++rejected;return;}
        const bool reuse=decision==NativeCameraKL2Math::PairDecision::Reuse;
        const NativeCameraKL2Math::CentreStamp stamp{requested.nativeViewGeneration,
            requested.trackingTick,requested.recenterAck,requested.sensorTime,requested.worldUnitsPerMetre};
        // Directed and cabin views always follow their own native transforms.
        CameraPose base=reuse&&!directed?pair.centre:rawWorld;
        bool usesHead=reuse&&pair.headBone;
        Vec3 actualHead{},facing{};bool headValid=false;
        if(anchored&&headAnchor&&headAnchor(player,actualHead,requested.characterScene?&facing:nullptr,callbackUser)&&Finite(actualHead)) {
            const Vec3 difference=Subtract(actualHead,anchor.position);
            // Both eyes require the same owned anatomical source. A foreign
            // or stale palette cannot replace the player's root fallback.
            headValid=Dot(difference,difference)<4.f*requested.worldUnitsPerMetre*requested.worldUnitsPerMetre;
        }
        NativeHelicopterKL2::Cabin cabin;
        const bool inCabin=anchored&&!requested.characterScene&&nativeLayout==&Kl2NativeStartLayout::Standard&&
            NativeHelicopterKL2::Capture(image,player,ReadBytes,cabin);
        if(!requested.characterScene)characterView={};
        if(requested.characterScene){
            if(reuse){
                if(!NativeCameraKL2Math::FollowPairCentre(pair.centre,pair.root,anchor.playerWorld.position,
                                                         nullptr,requested.worldUnitsPerMetre,base)){
                    ++rejected;return;
                }
                usesHead=pair.headBone;
            }
            else{
                // Actor root +Z points behind the actor in authored scenes.
                // Prefer the actual animated right-minus-left shoulder line.
                if(!NativeCameraKL2Math::CharacterBase(anchor.playerWorld,headValid?facing:Vec3{},base)){RejectAnchor(AnchorFailure::Yaw);return;}
                base.position=headValid?actualHead:anchor.position;
                characterView.Advance(player,requested.recenterAck,GetTickCount(),anchor.playerWorld.position,
                                      requested.worldUnitsPerMetre,base);
                usesHead=headValid;
            }
        }else if(reuse&&anchored&&(inCabin||pair.cabin.player)){
            if(!inCabin||!NativeHelicopterKL2::FollowPair(pair.centre,pair.cabin,cabin,
                    pair.headBone&&headValid?&actualHead:nullptr,requested.worldUnitsPerMetre,base)){
                ++cabinPairRejected;RejectAnchor(AnchorFailure::Cabin);return;
            }
            ++cabinPairFollows;
        } else if(reuse&&anchored&&!directed&&requested.stableFirstPerson&&
                  pair.stamp.Same(stamp,pair.root,anchor.playerWorld.position)){
            // Left already resolved posture (including the anatomical fallback)
            // for this exact simulation sample. Do not move only the right
            // eye to a second animated height or reject its valid centre.
            ++sharedCentres;
            if(pair.headBone&&headValid){
                const auto local=Subtract(actualHead,pair.root);
                const auto u=requested.worldUnitsPerMetre;
                if(local.y<.5f*u||local.y>2.5f*u)++centreHeightFallbacks;
                else if(local.x*local.x+local.z*local.z>2.25f*u*u)++centreOffsetFallbacks;
            }
        } else if(reuse&&anchored) {
            if(!NativeCameraKL2Math::FollowPairCentre(pair.centre,pair.root,anchor.playerWorld.position,
                    pair.headBone&&headValid?&actualHead:nullptr,requested.worldUnitsPerMetre,base)) {
                RejectAnchor(AnchorFailure::Centre);return;
            }
        }
        if(!reuse&&anchored&&!requested.characterScene) {
            if(stableCabin!=(inCabin?cabin.parent:0)){stableBase={};stableCabin=inCabin?cabin.parent:0;}
            if(!inCabin){
                CameraPose yawBase;
                if(!NativeCameraKL2Math::YawOnlyBase(base,yawBase)){RejectAnchor(AnchorFailure::Yaw);return;}
                base=yawBase;base.position=anchor.position;
                if(headValid){base.position=actualHead;usesHead=true;}
            }
            if(requested.stableFirstPerson&&!inCabin) {
                if(!NativeFirstPersonKL2Math::Base(stableBase,player,source,requested.recenterAck,
                    GetTickCount(),anchor.playerWorld,rawWorld,headValid?&actualHead:nullptr,
                    requested.worldUnitsPerMetre,requested.playerEyeHeightMm*.001f*requested.worldUnitsPerMetre,base,
                    requested.stableHeading)) {
                    RejectAnchor(AnchorFailure::Stable);return;
                }
                usesHead=headValid&&stableBase.calibrated;
                stableCrouched=stableBase.crouched;stableHeightMetres=stableBase.height/requested.worldUnitsPerMetre;
            } else if(!requested.stableFirstPerson)stableBase={};
            if(inCabin){
                // Calibrate and lock heading in the moving seat, not in world
                // space. The scripted bank/translation is applied exactly once.
                const auto localCamera=NativeHelicopterKL2::Local(cabin.frame,rawWorld);
                const auto localRoot=NativeHelicopterKL2::Local(cabin.frame,anchor.playerWorld);
                const Vec3 localHead=NativeHelicopterKL2::LocalVector(cabin.frame.basis,Subtract(actualHead,cabin.frame.position));
                CameraPose localBase;
                if(requested.stableFirstPerson){
                    if(!NativeFirstPersonKL2Math::Base(stableBase,player,source,requested.recenterAck,GetTickCount(),localRoot,localCamera,
                        headValid?&localHead:nullptr,requested.worldUnitsPerMetre,
                        requested.playerEyeHeightMm*.001f*requested.worldUnitsPerMetre,localBase,requested.stableHeading)){RejectAnchor(AnchorFailure::Stable);return;}
                }else {
                    if(!NativeCameraKL2Math::YawOnlyBase(localCamera,localBase)){RejectAnchor(AnchorFailure::Yaw);return;}
                    localBase.position=headValid?localHead:Add(localRoot.position,{0,requested.playerEyeHeightMm*.001f*requested.worldUnitsPerMetre,0});
                }
                base=NativeHelicopterKL2::World(cabin.frame,localBase);usesHead=headValid;
                stableCrouched=stableBase.crouched;stableHeightMetres=stableBase.height/requested.worldUnitsPerMetre;
            }
        }
        const auto nativeBase=base;
        Vec3 roomOffset{};
        if(anchored&&requested.roomScale&&nativeLayout==&Kl2NativeStartLayout::Standard){
            if(reuse){
                roomOffset=inCabin?NativeHelicopterKL2::WorldVector(cabin.frame.basis,NativeHelicopterKL2::LocalVector(pair.cabin.frame.basis,pair.roomOffset)):pair.roomOffset;
                requested.roomFade=pair.roomFade;
            }else{
                NativeLocomotionKL2::RoomRequest r;r.player=player;r.scene=NativeWeaponKL2::RecoilSceneGeneration();
                r.reference=static_cast<std::uint32_t>(requested.recenterAck);r.tick=requested.trackingTick;r.base=base;r.root=anchor.playerWorld.position;
                r.tracking=requested.trackingDisplacement;r.units=requested.worldUnitsPerMetre;
                if(!inCabin&&usesHead&&stableCrouched)
                    r.nativeCrouchMetres=std::clamp(stableBase.standingHeight/requested.worldUnitsPerMetre-stableHeightMetres,0.f,.65f);
                NativeLocomotionKL2::RoomscaleEye(r,roomOffset,&requested.roomFade);
            }
            base.position=Add(base.position,roomOffset);requested.bodyLean=roomOffset;
        }
        if(inCabin)++cabinViews;
        float eyeDelta[16];std::memcpy(eyeDelta,requested.delta,sizeof(eyeDelta));
        if(anchored&&!NativeCameraKL2Math::RemoveForwardDolly(requested.delta,requested.forwardDollyUnits,eyeDelta)) {
            ++rejected;return;
        }
        CameraPose eye;
        if(!NativeCameraKL2Math::ApplyPose(base,eyeDelta,eye)) {++rejected;return;}
        requested.movementYawValid=!directed&&NativeFirstPersonKL2Math::MovementYaw(rawWorld,eye,requested.movementYaw);
        const bool infinite=std::fabs(queued.projection[10]-1.f)<1e-6f;
        if(!ApplyEyeProjection(gpuProjection,requested.fov,requested.nearUnits,farUnits,infinite)) {++rejected;return;}
        std::memcpy(gpuSceneProjection,gpuProjection,sizeof(gpuSceneProjection));
        if(reuse&&directed)++directedPairFollows;
        if(!reuse)pair={{true,source,player,requested.pairId,anchored},nativeBase,usesHead,
                       anchored?anchor.playerWorld.position:Vec3{},cabin,roomOffset,requested.roomFade,
                       !directed&&requested.stableFirstPerson?stamp:NativeCameraKL2Math::CentreStamp{}};
        rawX=rawWorld.position.x;rawY=rawWorld.position.y;rawZ=rawWorld.position.z;
        anchorX=base.position.x;anchorY=base.position.y;anchorZ=base.position.z;
        gpuNativeWorld=rawWorld;gpuFrame=requested;gpuEye=eye;gpuAnchored=anchored;gpuDirected=directed;gpuPlayer=player;gpuHeadBone=usesHead;frameValid=true;
    }
    if(gpuFrame.sourceCamera!=source){++rejected;return;}
    gpuNativeProjectionValid=optionalProjection&&gpuAnchored&&TakeOriginalProjection(packet,owner,entry,source,view,begin,end,
        queued.view,queued.projection,currentGeneration,gpuNativeProjection);
    if(!gpuNativeProjectionValid)std::memset(gpuNativeProjection,0,sizeof(gpuNativeProjection));
    // Re-establish the physical HMD view on every native state invocation.
    // A previous optical draw must not feed back into the hand/aim solver.
    std::memcpy(gpuProjection,gpuSceneProjection,sizeof(gpuProjection));
    gpuRenderEye=gpuEye;
    CameraPose viewPose;
    if(!NativeCameraKL2Math::ViewFromWorld(gpuEye,viewPose)){++rejected;return;}
    float plane[4];NativeCameraKL2Math::EyePlane(gpuEye,plane);
    auto* bytes=static_cast<unsigned char*>(state);
    std::memcpy(bytes+kStateView,&viewPose,sizeof(viewPose));
    gpuEyeView=viewPose;
    std::memcpy(bytes+kStateProjection,gpuProjection,sizeof(gpuProjection));
    std::memcpy(bytes+kStateEyePlane,plane,sizeof(plane));
    drawState=reinterpret_cast<std::uintptr_t>(state);drawActive=true;
    lastRenderState=drawState;lastRenderView=view;
    AcquireSRWLockExclusive(&visibilityLock);
    visibility={true,gpuFrame,gpuEye,GetTickCount(),gpuAnchored?gpuPlayer:0,gpuNativeWorld,gpuDirected,NativeWeaponKL2::RecoilSceneGeneration()};
    ReleaseSRWLockExclusive(&visibilityLock);
    lastSource=source;lastFar=farUnits;lastEye=gpuFrame.eye;lastPair=gpuFrame.pairId;
    lastX=gpuEye.position.x;lastY=gpuEye.position.y;lastZ=gpuEye.position.z;
    if(gpuAnchored)++anchoredViews;
    anchorPlayer=gpuAnchored?gpuPlayer:0;lastFirstPerson=gpuAnchored;lastHeadBone=gpuHeadBone;
    if(gpuHeadBone)++headAnchoredViews;
    if(gpuAnchored&&gpuFrame.stableFirstPerson)++stableViews;
    const auto count=gpuViews.fetch_add(1);
    if(count<8) {
        char message[240];std::snprintf(message,sizeof(message),
            "KL2 GPU camera packet=%08lx source=%08lx eye=%u pair=%llu position=(%.2f,%.2f,%.2f).",
            static_cast<unsigned long>(packet),static_cast<unsigned long>(source),gpuFrame.eye,
            static_cast<unsigned long long>(gpuFrame.pairId),gpuEye.position.x,gpuEye.position.y,gpuEye.position.z);Log(message);
    }
    if(applied)applied(gpuFrame,gpuEye,gpuProjection,callbackUser);
    if(paired)NativeStereoViewsKL2::MarkApplied(stereoView);
    ObserveSubmission(currentGeneration,packet,owner,begin,end,view,entry,source,
                      reinterpret_cast<std::uintptr_t>(state),reinterpret_cast<std::uintptr_t>(__builtin_frame_address(0)));
    if(optionalProjection&&gpuAnchored&&optic){
        CameraPose opticalEye,opticalView;
        if(optic(gpuFrame,gpuPlayer,gpuEye,gpuNativeProjectionValid?gpuNativeProjection:nullptr,opticalEye,callbackUser)){
            if(ValidatePose(opticalEye)&&NativeScopeKL2Render::Projection(gpuNativeProjection)&&
               NativeCameraKL2Math::ViewFromWorld(opticalEye,opticalView)){
                // The game supplies magnification. Preserve its real P and
                // submit this image as a mono optic, never as an HMD frustum.
                gpuRenderEye=opticalEye;gpuEyeView=opticalView;
                std::memcpy(gpuProjection,gpuNativeProjection,sizeof(gpuProjection));
                NativeCameraKL2Math::EyePlane(opticalEye,plane);
                std::memcpy(bytes+kStateView,&opticalView,sizeof(opticalView));
                std::memcpy(bytes+kStateProjection,gpuProjection,sizeof(gpuProjection));
                std::memcpy(bytes+kStateEyePlane,plane,sizeof(plane));
                drawOptic=true;lastOpticActive=true;++opticViews;
            }else ++opticRejected;
        }
    }
    if(paired&&!drawOptic&&gpuAnchored&&!gpuDirected)NativeStereoViewsKL2::ViewReady(stereoView);
}
}

bool Install(ProvideFrame provider,AppliedCallback onApplied,void* user,LogCallback log,
             RetiredCallback onRetired,HeadAnchorCallback onHeadAnchor,OpticCallback onOptic) {
    if(installed.load())return true;
    logger=log;
    wchar_t path[MAX_PATH]{};
    const DWORD length=GetModuleFileNameW(nullptr,path,MAX_PATH);
    ExecutableIdentity identity;
    if(!provider||!onApplied||!length||length>=MAX_PATH||!InspectExecutable(path,identity)){
        Log("KL2 native camera rejected: executable identity unavailable.");return false;
    }
    const auto* profile=Kl2NativeStartLayout::Find(identity);
    if(!profile){Log("KL2 native camera rejected: no native layout for this executable.");return false;}
    image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    std::uint32_t pe=0,size=0;
    if(Read(image+0x3C,pe)&&pe<0x1000&&Read(image+pe+0x50,size)&&
       size>profile->camera.gpuIndex&&size<=0x10000000)imageBytes=size;
    const auto readRva=[](std::uint32_t rva,void* out,std::size_t bytes){return ReadBytes(image+rva,out,bytes);};
    if(!Kl2NativeStartLayout::CameraCore(readRva,static_cast<std::uint32_t>(image),profile->camera)){
        Log("KL2 native camera signature mismatch; no native camera hooks installed.");return false;
    }
    anchorProfile=Kl2NativeStartLayout::CameraAnchors(readRva,profile->camera);
    if(!anchorProfile&&profile!=&Kl2NativeStartLayout::Standard)return false;
    if(!anchorProfile)Log("KL2 player anchor signatures differ; first-person anchors disabled. FirstPerson=0 selects world-camera mode.");
    nativeLayout=profile;
    std::memcpy(submissionProbeGameHash,identity.sha256,sizeof(submissionProbeGameHash));
    provide=provider;applied=onApplied;callbackUser=user;retired=onRetired;
    headAnchor=onHeadAnchor;
    optic=profile==&Kl2NativeStartLayout::Standard?onOptic:nullptr;
    bindWorld=reinterpret_cast<BindWorld>(image+nativeLayout->camera.bindWorld);
    void* targets[]={reinterpret_cast<void*>(image+nativeLayout->camera.copy),reinterpret_cast<void*>(image+nativeLayout->camera.gpuSetter),
                     reinterpret_cast<void*>(image+nativeLayout->camera.cachedWorld)};
    void* hooks[]={reinterpret_cast<void*>(&CopyHook),reinterpret_cast<void*>(&GpuHook),
                   reinterpret_cast<void*>(&CachedWorldViewHook)};
    void** originals[]={reinterpret_cast<void**>(&originalCopy),reinterpret_cast<void**>(&originalGpu),
                        reinterpret_cast<void**>(&originalCachedWorldView)};
    unsigned created=0;
    for(;created<3;++created)if(MH_CreateHook(targets[created],hooks[created],originals[created])!=MH_OK)break;
    bool ok=created==3;
    if(ok)for(unsigned n=0;n<3;++n)if(MH_QueueEnableHook(targets[n])!=MH_OK){ok=false;break;}
    if(ok)ok=MH_ApplyQueued()==MH_OK;
    if(!ok){for(unsigned n=0;n<created;++n){MH_DisableHook(targets[n]);MH_RemoveHook(targets[n]);}return false;}
    installed=true;Log("KL2 native camera installed: GPU VIEW/P/eye-plane, cached WV rebinding and CPU frustum; source geometry unchanged.");
    if(profile!=&Kl2NativeStartLayout::Standard)return true;
    NativeMarketProbeKL2::Initialize(reinterpret_cast<const void*>(&Install),image);
    // Optional native optic P bridge. The ordinary Kind1 P has already used
    // the HMD CPU Space and is not an original native zoom projection.
    const unsigned char builderSig[]={0x83,0xEC,0x10,0x56,0x8B,0x74,0x24,0x1C,0xD9,0x86,4,1,0,0,0xD9,0x5C,0x24,0x1C};
    const unsigned char builderCall[]={0xE8,0x50,0x2A,0xFE,0xFF};
    const unsigned char builderReturn[]={0x5E,0x83,0xC4,0x10,0xC2,0x14,0};
    const unsigned char negateSig[]={0xD9,2,0xD9,0xE0,0xD9,0x19,0xD9,0x42,4,0xD9,0xE0,0xD9,0x59,4,0xD9,0x42,8,0xD9,0xE0,0xD9,0x59,8,0xC3};
    const unsigned char negateCall[]={0xE8,0x94,0x61,9,0};
    const unsigned char secondaryCall[]={0xE8,0xFC,0x4C,9,0};
    const unsigned char producerSource[]={0x8D,0x94,0x24,0x28,1,0,0,0x8D,0x8C,0x24,0x10,3,0,0};
    const unsigned char producerP[]={0xB9,0x10,0,0,0,0x81,0xC6,0xB8,1,0,0,0x8D,0xBC,0x24,0xB8,2,0,0,0xF3,0xA5};
    const unsigned char secondarySource[]={0x8D,0x94,0x24,0x28,1,0,0,0x8D,0x8C,0x24,0xA8,3,0,0};
    const unsigned char secondaryP[]={0xB9,0x10,0,0,0,0x81,0xC6,0xB8,1,0,0,0x8D,0xBC,0x24,0x50,3,0,0,0xF3,0xA5};
    const unsigned char secondaryHeader[]={0x89,0x44,0x24,0x14,0x89,0x70,4};
    bool bridge=Matching(OriginalP::BuilderRva,builderSig,sizeof(builderSig))&&Matching(0x27927B,builderCall,sizeof(builderCall))&&
        Matching(0x25BE22,builderReturn,sizeof(builderReturn))&&Matching(0x25BE83,builderReturn,sizeof(builderReturn))&&
        Matching(0x25BF32,builderReturn,sizeof(builderReturn))&&Matching(OriginalP::NegateRva,negateSig,sizeof(negateSig))&&
        Matching(0x2798D7,negateCall,sizeof(negateCall))&&Matching(0x2798C9,producerSource,sizeof(producerSource))&&
        Matching(0x2798B5,producerP,sizeof(producerP))&&Matching(0x27AD6F,secondaryCall,sizeof(secondaryCall))&&
        Matching(0x27AD61,secondarySource,sizeof(secondarySource))&&Matching(0x27AD4D,secondaryP,sizeof(secondaryP))&&
        Matching(0x27AD1A,secondaryHeader,sizeof(secondaryHeader));
    void* bridgeTargets[]={reinterpret_cast<void*>(image+OriginalP::BuilderRva),reinterpret_cast<void*>(image+OriginalP::NegateRva)};
    void* bridgeHooks[]={reinterpret_cast<void*>(&ProjectionBuilderHook),reinterpret_cast<void*>(&KL2CameraProjectionNegateThunk)};
    void** bridgeOriginals[]={reinterpret_cast<void**>(&originalProjectionBuilder),&KL2CameraOriginalProjectionNegate};
    KL2CameraProjectionNegateCaller=0;
    KL2CameraProjectionNegateCaller2=0;
    unsigned bridgeCreated=0;
    if(bridge)for(;bridgeCreated<2;++bridgeCreated)if(MH_CreateHook(bridgeTargets[bridgeCreated],bridgeHooks[bridgeCreated],bridgeOriginals[bridgeCreated])!=MH_OK)break;
    bridge=bridge&&bridgeCreated==2;
    if(bridge)for(unsigned i=0;i<2;++i)if(MH_QueueEnableHook(bridgeTargets[i])!=MH_OK){bridge=false;break;}
    if(bridge)bridge=MH_ApplyQueued()==MH_OK;
    if(!bridge)for(unsigned i=0;i<bridgeCreated;++i){MH_DisableHook(bridgeTargets[i]);MH_RemoveHook(bridgeTargets[i]);}
    originalProjectionInstalled=bridge;
    ConfigureProjectionCallers();
    Log(bridge?"KL2 native optic projection: original Space copy rebuilt by native stdcall builder and matched to exact queued Kind1 VIEW/P; packet unchanged.":
        "KL2 native optic projection unavailable: original native P is unknown; HMD-wide queued P is never treated as zoom.");
    // Optional, observation-only qualification. Failure must not disable the
    // camera itself or reinstate the unqualified c0 comparison from 0.3.4.
    const unsigned char parameterSig[]={0x81,0xEC,0x28,9,0,0,0x55,0x8B,0xE9,0x8B,0x45,0x0C,0x56};
    const unsigned char parameterReturn[]={0x5B,0x5F,0x5E,0x5D,0x81,0xC4,0x28,9,0,0,0xC2,4,0};
    unsigned char semanticCase=0;std::uint32_t branch=0;
    const bool parameterProfile=Matching(0x3D3DD0,parameterSig,sizeof(parameterSig))&&
        Matching(0x3D622A,parameterReturn,sizeof(parameterReturn))&&
        Read(image+0x3D6340,semanticCase)&&Read(image+0x3D6238+4*semanticCase,branch)&&branch==image+0x3D3E09;
    projectionDiagnosticQualified=parameterProfile;
    ConfigureShaderProjectionDiagnostic();
    Log(!parameterProfile?"KL2 WVP diagnostic unavailable; unqualified c0 uploads are ignored.":
        projectionDiagnosticInstalled?"KL2 WVP diagnostic enabled: qualified native parameter semantic ID1.":
        "KL2 WVP diagnostic qualified but disabled; native parameters run without its detour.");
    const unsigned char materialDraw[]={0x56,0x8B,0x74,0x24,0x10,0x56,0x8B,0x74,0x24,0x10,0x8B,0xC1,
        0x8B,0x48,8,0x8B,0x11,0x56,0x8B,0x74,0x24,0x10,0x56,0x50,0x8B,0x42,0x20,0xFF,0xD0,0x5E,0xC2,0x0C,0};
    const unsigned char commonSelector[]={0x0F,0xB6,0x81,0x82,0,0,0,0x53,0x8B,0x5C,0x81,0x0C};
    const unsigned char customSelector[]={0x0F,0xB6,0x81,0x82,0,0,0,0x8B,0x5C,0x81,0x0C};
    const unsigned char techniqueStore[]={0x8B,0x54,0x24,0x14,0x89,0x44,0x91,0x0C};
    const unsigned char commonBinder[]={0x8B,0x4C,0x24,0x2C,0x89,0xAF,0xD4,3,0,0,0x8B,0x11,0x8B,0x42,0x18,0x56,0x57,0xFF,0xD0};
    const unsigned char mapTechnique[]={0x89,0x5C,0x24,0x14};
    const unsigned char dropTechnique[]={0xC7,0x44,0x24,0x14,3,0,0,0};
    const unsigned char techniqueTwo[]={0x8D,0x5F,2};
    std::uint32_t method=0;
    bool shadowProfile=Matching(NativeShadowPassKL2::DrawWrapper,materialDraw,sizeof(materialDraw))&&
        Matching(0x456A68,commonSelector,sizeof(commonSelector))&&Matching(0xC786,customSelector,sizeof(customSelector))&&
        Matching(0x10C446,techniqueStore,sizeof(techniqueStore))&&Matching(0x456AC0,commonBinder,sizeof(commonBinder))&&
        Matching(0x10BB29,techniqueTwo,sizeof(techniqueTwo))&&Matching(0x10BC28,mapTechnique,sizeof(mapTechnique))&&
        Matching(0x10BC5F,dropTechnique,sizeof(dropTechnique))&&
        Read(image+NativeShadowPassKL2::InstanceVtable+8,method)&&method==image+NativeShadowPassKL2::DrawWrapper;
    for(const auto& type:NativeShadowPassKL2::Subclasses){
        std::uint32_t select=0,draw=0;
        shadowProfile=Read(image+type.vtable+8,select)&&select==image+type.select&&
            Read(image+type.vtable+0x20,draw)&&draw==image+type.draw&&shadowProfile;
    }
    auto* materialTarget=reinterpret_cast<void*>(image+NativeShadowPassKL2::DrawWrapper);
    if(shadowProfile&&MH_CreateHook(materialTarget,reinterpret_cast<void*>(&MaterialDrawHook),reinterpret_cast<void**>(&originalMaterialDraw))==MH_OK){
        if(MH_EnableHook(materialTarget)==MH_OK)shadowScopeInstalled=true;
        else MH_RemoveHook(materialTarget);
    }
    Log(shadowScopeInstalled?"KL2 head mask: exact native ShadowMap/ShadowDrop material scopes preserve original head geometry/palette.":
        "KL2 shadow material scope unavailable; existing own-eye head behavior retained.");
    return true;
}
bool Installed(){return installed.load();}
void SetOriginalProjectionEnabled(bool enabled){
    if(originalProjectionEnabled.load()==enabled)return;
    originalProjectionEnabled=false;
    ConfigureProjectionCallers();
    // Do not touch another thread's TLS or the ordinary HMD frame. Epoch
    // retirement invalidates CPU sources, queue records and GPU caches on
    // their owning thread. Old records cannot revive after OFF -> ON.
    originalProjectionEpoch.fetch_add(1,std::memory_order_relaxed);++originalProjectionRetired;
    if(!enabled)lastOpticActive=false;
    originalProjectionEnabled=enabled;
    ConfigureProjectionCallers();
}
void SetShaderProjectionDiagnosticEnabled(bool enabled){
    if(projectionDiagnosticRequested.exchange(enabled,std::memory_order_relaxed)==enabled)return;
    if(installed.load())ConfigureShaderProjectionDiagnostic();
}
void SetStereoSubmissionProbeEnabled(bool enabled){
    if(nativeLayout!=&Kl2NativeStartLayout::Standard)return;
    enabled=enabled&&installed.load(std::memory_order_relaxed);
    AcquireSRWLockExclusive(&submissionProbeLock);
    if(submissionProbeEnabled.load(std::memory_order_relaxed)!=enabled){actualDrawSamples={};actualDrawAttempts=0;++actualDrawRevision;}
    submissionProbe.Configure(enabled);
    submissionProbeEnabled.store(enabled,std::memory_order_relaxed);
    submissionProbeCapturing.store(enabled&&submissionProbe.HasBudget(),std::memory_order_relaxed);
    actualDrawCapturing.store(enabled&&actualDrawAttempts<actualDrawSamples.size(),std::memory_order_relaxed);
    ReleaseSRWLockExclusive(&submissionProbeLock);
}
void ExportStereoSubmissionProbe(const wchar_t* directory){
    // Called by the existing status worker, independently of StatusLogging.
    // Separate output avoids exceeding the bounded 64KiB status/JSONL input.
    if(!directory||!submissionProbeEnabled.load(std::memory_order_relaxed))return;
    AcquireSRWLockShared(&submissionProbeLock);const auto saved=submissionProbe.Read();const auto draws=actualDrawSamples;const auto drawRevision=actualDrawRevision;const auto drawAttempts=actualDrawAttempts;ReleaseSRWLockShared(&submissionProbeLock);
    static std::uint64_t writtenArm=0,writtenRevision=0,writtenDrawRevision=0;
    if(!saved.enabled||!saved.captured||(writtenArm==saved.arm&&writtenRevision==saved.revision&&writtenDrawRevision==drawRevision))return;
    wchar_t path[MAX_PATH]{},temporary[MAX_PATH]{};
    const int pathLength=std::swprintf(path,MAX_PATH,L"%lsKaneLynch2VR-stereo-submission-%lu.json",directory,GetCurrentProcessId());
    const int tempLength=std::swprintf(temporary,MAX_PATH,L"%lsKaneLynch2VR-stereo-submission-%lu.tmp",directory,GetCurrentProcessId());
    if(pathLength<=0||pathLength>=MAX_PATH||tempLength<=0||tempLength>=MAX_PATH)return;
    FILE* file=_wfopen(temporary,L"w");if(!file)return;
    std::fprintf(file,"{\"formatVersion\":1,\"gamePid\":%lu,\"gameExeSha256\":\"%s\",\"arm\":%llu,\"currentScope\":%llu,\"capacity\":%u,\"attempts\":%u,\"captured\":%u,\"retired\":%u,\"pendingOrAbandoned\":%u,\"exhausted\":%s,",
        GetCurrentProcessId(),submissionProbeGameHash,static_cast<unsigned long long>(saved.arm),static_cast<unsigned long long>(saved.scope),
        StereoSubmissionProbe::Capacity,saved.attempts,saved.captured,saved.retired,saved.attempts-saved.captured-saved.retired,
        saved.attempts==StereoSubmissionProbe::Capacity?"true":"false");
    std::fputs("\"limits\":\"Read-only qualified Kind1 observations, not replay permission. Present serial counts observed boundaries, not simulation ticks. CPU/GPU buffer reads are sequential observations. Unknown stack frames are outside the game image or unavailable.\",\"samples\":[",file);
    const auto boolean=[](bool value){return value?"true":"false";};
    unsigned emitted=0;
    for(const auto& sample:saved.samples)if(sample.valid){
        if(emitted++)std::fputc(',',file);
        std::fprintf(file,"{\"scope\":%llu,\"tick\":{\"known\":true,\"value\":%u},\"thread\":{\"known\":true,\"value\":%u},\"frameGeneration\":{\"known\":true,\"value\":%llu},\"presentSerial\":{\"known\":%s,\"value\":%llu},",
            static_cast<unsigned long long>(sample.scope),sample.tick,sample.thread,static_cast<unsigned long long>(sample.frameGeneration),
            boolean(sample.presentKnown),static_cast<unsigned long long>(sample.presentSerial));
        std::fprintf(file,"\"queue\":{\"known\":%s,\"kind\":1,\"size\":180,\"packet\":%llu,\"owner\":%llu,\"begin\":%llu,\"end\":%llu,\"view\":%llu,\"entry\":%llu,\"source\":%llu,\"state\":%llu},",
            boolean(sample.queueKnown),static_cast<unsigned long long>(sample.packet),static_cast<unsigned long long>(sample.owner),
            static_cast<unsigned long long>(sample.begin),static_cast<unsigned long long>(sample.end),static_cast<unsigned long long>(sample.view),
            static_cast<unsigned long long>(sample.entry),static_cast<unsigned long long>(sample.source),static_cast<unsigned long long>(sample.state));
        std::fprintf(file,"\"eye\":{\"known\":%s,\"index\":%u,\"pair\":%llu},\"tracking\":{\"known\":%s,\"tick\":%u,\"recenterAck\":%d},\"sensorTime\":{\"known\":%s,\"value\":%.9f},",
            boolean(sample.eyeKnown),sample.eye,static_cast<unsigned long long>(sample.pair),boolean(sample.trackingKnown),sample.trackingTick,sample.recenterAck,
            boolean(sample.sensorTimeKnown),sample.sensorTime);
        std::fprintf(file,"\"cpuBufferIndex\":{\"known\":%s,\"value\":%u},\"gpuBufferIndex\":{\"known\":%s,\"value\":%u},",
            boolean(sample.cpuBufferKnown),sample.cpuBuffer,boolean(sample.gpuBufferKnown),sample.gpuBuffer);
        const auto& c=sample.consumer;
        std::fprintf(file,"\"consumer\":{\"known\":%s,\"profileKnown\":%s,\"stackKnown\":%s,\"entryRva\":%u,\"outerCallerRva\":%u,"
            "\"renderer\":%u,\"input\":%u,\"selector\":%u,\"selectedQueue\":%u,\"begin\":%u,\"end\":%u,\"bytes\":%u,\"boundsStable\":%s,"
            "\"commandLimit\":%u,\"byteLimit\":%u,\"commandCount\":%u,\"histogramComplete\":%s,\"unknownKindCount\":%u,"
            "\"byteLimitReached\":%s,\"commandLimitReached\":%s,\"invalidHeader\":%s,"
            "\"byteHash\":{\"known\":%s,\"value\":\"%016llx\"},\"readCalls\":%u,\"readBytes\":%u,\"kindCounts\":[",
            boolean(c.known),boolean(c.profileKnown),boolean(c.stackKnown),NativeConsumerKL2Probe::ConsumerRva,c.callerRva,
            c.renderer,c.input,c.selector,c.queue,c.begin,c.end,c.bytes,boolean(c.stableBounds),NativeConsumerKL2Probe::MaximumCommands,
            NativeConsumerKL2Probe::MaximumQueueBytes,c.commands,boolean(c.histogramComplete),c.unknownKinds,
            boolean(c.byteLimitReached),boolean(c.commandLimitReached),boolean(c.invalidHeader),boolean(c.hashKnown),
            static_cast<unsigned long long>(c.byteHash),c.readCalls,c.readBytes);
        for(unsigned n=0;n<c.kinds.size();++n){if(n)std::fputc(',',file);std::fprintf(file,"%u",c.kinds[n]);}
        std::fprintf(file,"],\"threading\":{\"known\":%s,\"separateProducer\":%u,\"asynchronousBackend\":%u},\"drawCensus\":",boolean(c.threadingKnown),c.separateProducer,c.asynchronousBackend);NativeDrawCensusKL2::Write(file,c.drawCensus,image);
        std::fprintf(file,"},\"stack\":{\"known\":%s,\"frames\":[",boolean(sample.stackKnown));
        for(unsigned i=0;i<sample.stackCount;++i){if(i)std::fputc(',',file);
            std::fprintf(file,"{\"known\":%s,\"rva\":%u}",boolean(sample.stack[i].moduleKnown),sample.stack[i].rva);}
        std::fputs("]}}",file);
    }
    std::fprintf(file,"],\"actualDrawAttempts\":%u,\"actualDrawBatches\":[",drawAttempts);unsigned drawCount=0;
    const auto rva=[&](std::uint32_t at){return at>=image&&at-image<imageBytes?unsigned(at-image):0;};
    for(const auto& sample:draws)if(sample.valid){if(drawCount++)std::fputc(',',file);const auto& b=sample.body;
        std::fprintf(file,"{\"generation\":%llu,\"pair\":%llu,\"present\":%llu,\"eye\":%u,\"thread\":%u,\"callerRva\":%u,\"state\":%u,\"returned\":%s,\"bodyKnown\":%s,\"identityStable\":%s,\"count\":%u,\"first\":%u,\"last\":%u,\"subclassVtableRva\":%u,\"bodyRva\":%u,\"geometryVtableRva\":%u,\"entryVtableRva\":%u,\"layerVtableRva\":%u,\"geometryCallbacks\":[%u,%u],\"entryDrawRva\":%u,\"layerCallbacks\":[%u,%u],\"technique\":%u,\"pass\":%u}",
            static_cast<unsigned long long>(sample.generation),static_cast<unsigned long long>(sample.pair),static_cast<unsigned long long>(sample.present),sample.eye,sample.thread,sample.caller,unsigned(sample.state),sample.returned?"true":"false",b.valid?"true":"false",sample.identityStable?"true":"false",b.count,b.first,b.last,rva(b.subclassVtable),rva(b.draw),rva(b.geometryVtable),rva(b.entryVtable),rva(b.layerVtable),rva(b.geometryPasses),rva(b.geometryBind),rva(b.entryDraw),rva(b.layerBind),rva(b.layerEnd),b.technique,b.pass);
    }
    std::fputs("]}\n",file);const bool complete=std::ferror(file)==0;const int closed=std::fclose(file);
    if(complete&&closed==0&&MoveFileExW(temporary,path,MOVEFILE_REPLACE_EXISTING)){
        writtenArm=saved.arm;writtenRevision=saved.revision;writtenDrawRevision=drawRevision;
    }else DeleteFileW(temporary);
}
std::uint64_t WorldTicket(std::uintptr_t state,unsigned& side){
    if(!drawActive||!frameValid||!gpuFrame.firstPerson||drawOptic||!state||state!=drawState||
       gpuFrame.eye>1||!generation||generation!=frameGeneration.load(std::memory_order_relaxed)||
       NativeShadowPassKL2::Caster(shadowContext,state,generation))return 0;
    side=gpuFrame.eye;return gpuFrame.nativeViewGeneration;
}
bool OwnEyeDraw(std::uintptr_t actualState) {
    NativeDrawPassKL2::Context context{drawActive&&frameValid,gpuFrame.firstPerson,drawState,
        generation,frameGeneration.load(),gpuFrame.eye};
    // No per-scene-mesh read: callers use this only after exact owned player /
    // HEAD attachment proof. Both native matrices remain bounded CPU reads.
    if(!installed||!context.active||!context.firstPerson||!actualState||actualState!=drawState||
       !generation||generation!=context.currentGeneration)return false;
    // RVA456AA0 writes the current native render-object instance to state+14
    // before invoking its geometry binder. Projected StaticShadowMesh can use
    // the eye's camera, so camera equality alone cannot authorize head hiding.
    std::uint32_t instance=0,instanceVtable=0;
    if(!Read(actualState+0x14,instance)||!instance||!Read(instance,instanceVtable))return false;
    context.shadowMaterial=instanceVtable==image+0x79894C;
    if(context.shadowMaterial)return false;
    CameraPose view;float projection[16];
    const bool own=Read(actualState+kStateView,view)&&Read(actualState+kStateProjection,projection)&&
        NativeDrawPassKL2::OwnEye(context,actualState,view,projection,gpuEyeView,gpuProjection);
    if(own&&NativeShadowPassKL2::Caster(shadowContext,actualState,context.currentGeneration)){++ownEyeCasterRejected;return false;}
    return own;
}
bool OwnShadowCasterDraw(std::uintptr_t actualState) {
    const auto current=frameGeneration.load(std::memory_order_relaxed);
    return installed&&drawActive&&frameValid&&gpuFrame.firstPerson&&actualState&&actualState==drawState&&
        generation&&generation==current&&NativeShadowPassKL2::Caster(shadowContext,actualState,current);
}
bool OwnOpticDraw(std::uintptr_t actualState){return drawOptic&&OwnEyeDraw(actualState);}
bool GuardTrackedShadow(std::uintptr_t actualState){
    if(!OwnShadowCasterDraw(actualState)||!borderMaterial||borderMaterial->state!=actualState)return false;
    auto& border=*borderMaterial;if(border.tried)return border.ok;border.tried=true;
    std::uint32_t backend=0,device=0;
    border.ok=Read(image+NativeRendererKL2Profile::BackendRva,backend)&&backend&&Read(backend+4,device)&&device&&
        border.guard.Begin(reinterpret_cast<IDirect3DDevice9*>(device));
    if(border.ok)++borderApplied;else ++borderRejected;return border.ok;
}
ShadowBorderStats ShadowBorders(){return {borderApplied.load(),borderRejected.load()};}
bool ReadDrawProbe(DrawProbe& result) {
    if(!installed||!drawActive||!frameValid||!drawState||generation!=frameGeneration.load())return false;
    DrawProbe next;next.frame=gpuFrame;next.eye=gpuRenderEye;next.state=drawState;
    if(!Read(drawState+0x9C,next.world)||!Read(drawState+kStateView,next.view)||
       !Read(drawState+0xFC,next.worldView)||!Read(drawState+0x3EC,next.special)||
       !ReadBytes(drawState+kStateProjection,next.projection,sizeof(next.projection)))return false;
    std::memcpy(next.expectedProjection,gpuProjection,sizeof(gpuProjection));
    result=next;return true;
}
void ObserveShaderConstants(unsigned start,const float* rows,unsigned count) {
    // One upload per GPU generation is enough to prove the emitted path and
    // avoids sampling every matrix/skin constant in the hot draw loop.
    (void)start;
    if(!projectionDiagnosticInstalled||projectionParameterState!=drawState||!rows||count!=4||!drawActive||!frameValid||!drawState||
       observedProjectionGeneration==generation)return;
    // The native special branch also scales/translates its temporary WV.
    // It is not the ordinary WV*P prediction; report a skip, never a mismatch.
    if(*reinterpret_cast<const unsigned char*>(drawState+0x3EC)) {
        observedProjectionGeneration=generation;++projectionSpecialSkipped;return;
    }
    CameraPose wv{};float currentP[16]{};
    std::memcpy(&wv,reinterpret_cast<const void*>(drawState+0xFC),sizeof(wv));
    std::memcpy(currentP,reinterpret_cast<const void*>(drawState+kStateProjection),sizeof(currentP));
    if(std::memcmp(currentP,gpuProjection,sizeof(currentP)))return;
    const float worldView[4][4]={{wv.basis.right.x,wv.basis.right.y,wv.basis.right.z,0},
        {wv.basis.up.x,wv.basis.up.y,wv.basis.up.z,0},
        {wv.basis.forward.x,wv.basis.forward.y,wv.basis.forward.z,0},
        {wv.position.x,wv.position.y,wv.position.z,1}};
    float expected[16]{};float error=0;
    for(unsigned r=0;r<4;++r)for(unsigned c=0;c<4;++c) {
        float value=0;for(unsigned k=0;k<4;++k)value+=worldView[r][k]*gpuProjection[k*4+c];
        expected[c*4+r]=value;
        if(!std::isfinite(value)||!std::isfinite(rows[c*4+r]))return;
        error=std::max(error,std::fabs(rows[c*4+r]-value)/std::max({1.f,std::fabs(value),std::fabs(rows[c*4+r])}));
    }
    observedProjectionGeneration=generation;++shaderProjectionChecks;
    if(error<.0005f)++shaderProjectionMatches;else ++shaderProjectionMismatches;
    AcquireSRWLockExclusive(&projectionDiagnosticLock);
    lastShaderProjectionError=error;std::memcpy(lastShaderRows,rows,sizeof(lastShaderRows));
    std::memcpy(lastExpectedShaderRows,expected,sizeof(expected));
    lastShaderSpecial=*reinterpret_cast<const unsigned char*>(drawState+0x3EC)!=0;
    std::memcpy(&lastShaderSpecialScale,reinterpret_cast<const void*>(drawState+0x3E4),sizeof(float));
    std::memcpy(&lastShaderDistanceBias,reinterpret_cast<const void*>(drawState+0x3E8),sizeof(float));
    if(!std::isfinite(lastShaderSpecialScale))lastShaderSpecialScale=0.f;
    if(!std::isfinite(lastShaderDistanceBias))lastShaderDistanceBias=0.f;
    ReleaseSRWLockExclusive(&projectionDiagnosticLock);
}
void PublishedVisibility(std::uint64_t ticket,std::uint64_t present){
    AcquireSRWLockExclusive(&visibilityLock);
    const auto& v=visibility;
    if(v.valid&&v.frame.valid&&v.frame.nativeViewGeneration==ticket&&v.frame.eye==1&&
       v.frame.firstPerson&&!v.directed&&v.player&&v.frame.sourceCamera)
        history.Published(PublicationKey(v,present));
    else history={};
    ReleaseSRWLockExclusive(&visibilityLock);
}
bool FreezeVisibility(std::uint64_t ticket,std::uint64_t present){
    AcquireSRWLockExclusive(&visibilityLock);
    const auto& v=visibility;
    const bool valid=ticket&&v.valid&&v.frame.valid&&v.frame.nativeViewGeneration==ticket&&
        v.frame.eye==1&&v.frame.firstPerson&&!v.directed&&v.player&&v.frame.sourceCamera&&
        v.scene==NativeWeaponKL2::RecoilSceneGeneration()&&GetTickCount()-v.tick<100&&
        history.Ready(PublicationKey(v,present));
    if(valid)producerVisibility=v;
    ReleaseSRWLockExclusive(&visibilityLock);
    return valid;
}
bool MatchesFrozenVisibility(std::uint64_t ticket){
    AcquireSRWLockShared(&visibilityLock);
    const auto& v=producerVisibility;
    const auto& now=visibility;
    const bool valid=v.valid&&now.valid&&now.frame.eye==1&&v.frame.nativeViewGeneration==ticket&&
        now.frame.nativeViewGeneration==ticket&&now.frame.sourceCamera==v.frame.sourceCamera&&
        now.player==v.player&&now.scene==v.scene&&now.frame.pairId==v.frame.pairId&&
        now.frame.recenterAck==v.frame.recenterAck&&now.frame.sensorTime==v.frame.sensorTime&&
        !std::memcmp(&v.eye,&now.eye,sizeof(v.eye));
    ReleaseSRWLockShared(&visibilityLock);
    return valid;
}
std::uint64_t FrozenCopies(){return frozenCopies.load();}
void FrameBoundary(){RetireDraw();++frameGeneration;frameValid=false;++observedPresents;}
bool ReadInteractionEye(std::uintptr_t expectedPlayer,CameraPose& eye){
    const auto last=ForProducer();
    const auto now=GetTickCount();
    if(!expectedPlayer||!last.valid||last.player!=expectedPlayer||!last.frame.valid||!last.frame.firstPerson||
       !last.frame.sourceCamera||now-last.tick>=250||now-last.frame.trackingTick>=250||!ValidatePose(last.eye,.05f))return false;
    eye=last.eye;return true;
}
bool ReadInteractionCentre(std::uintptr_t expectedPlayer,std::int32_t recenterAck,CameraPose& centre,float& units){
    const auto last=ForProducer();
    const auto now=GetTickCount();const auto scale=last.frame.worldUnitsPerMetre;
    if(!expectedPlayer||!last.valid||last.player!=expectedPlayer||!last.frame.valid||!last.frame.firstPerson||last.directed||
       !last.frame.sourceCamera||recenterAck!=last.frame.recenterAck||last.scene!=NativeWeaponKL2::RecoilSceneGeneration()||
       !last.tick||now-last.tick>100||!last.frame.trackingTick||now-last.frame.trackingTick>100||
       !std::isfinite(scale)||scale<1||scale>1000||!ValidatePose(last.eye,.05f))return false;
    const auto& offset=last.frame.eyeOffset;
    auto result=last.eye;
    result.position=Subtract(result.position,Scale(MapTracking(result.basis,{offset[0],offset[1],offset[2]}),scale));
    if(!Finite(result.position))return false;
    centre=result;units=scale;
    return true;
}
bool ReadMovementReference(std::uintptr_t expectedPlayer,CameraPose& camera){
    const auto last=ForProducer();
    const auto now=GetTickCount();
    if(!expectedPlayer||!last.valid||last.player!=expectedPlayer||!last.frame.valid||!last.frame.firstPerson||
       now-last.tick>=150||now-last.frame.trackingTick>=150||!ValidatePose(last.nativeCamera,.05f))return false;
    camera=last.nativeCamera;return true;
}
void ResetProjectionQueue(){originalProjectionEpoch.fetch_add(1,std::memory_order_relaxed);++originalProjectionRetired;
    if(submissionProbeEnabled.load(std::memory_order_relaxed)){
        AcquireSRWLockExclusive(&submissionProbeLock);submissionProbe.ResetScope();ReleaseSRWLockExclusive(&submissionProbeLock);}
    AcquireSRWLockExclusive(&visibilityLock);visibility={};producerVisibility={};history={};ReleaseSRWLockExclusive(&visibilityLock);
    originalCpuProjection={};originalGpuProjection.Reset();gpuNativeProjectionValid=false;++frameGeneration;frameValid=false;}
Stats Snapshot(){
    Stats result{};result.installed=installed;result.copies=copies;result.visibilityCopies=visibilityCopies;
    result.binocularCopies=binocularCopies.load();
    result.opticActive=lastOpticActive;result.opticViews=opticViews;result.opticRejected=opticRejected;
    result.originalProjectionInstalled=originalProjectionInstalled;result.originalProjectionBuilt=originalProjectionBuilt;
    result.originalProjectionEnabled=originalProjectionInstalled&&originalProjectionEnabled.load(std::memory_order_relaxed);
    result.originalProjectionQueued=originalProjectionQueued;result.originalProjectionConsumed=originalProjectionConsumed;
    result.originalProjectionRejected=originalProjectionRejected;result.originalProjectionMisses=originalProjectionMisses;
    result.originalProjectionRetired=originalProjectionRetired;
    result.originalProjectionPrimaryQueued=originalProjectionPrimaryQueued;result.originalProjectionSecondaryQueued=originalProjectionSecondaryQueued;
    result.originalProjectionUnknownQueued=originalProjectionUnknownQueued;result.originalProjectionCacheHits=originalProjectionCacheHits;
    result.shadowScopeInstalled=shadowScopeInstalled;result.qualifyingCasterScopes=qualifyingCasterScopes;
    result.ownEyeCasterRejected=ownEyeCasterRejected;result.shadowScopeRejects=shadowScopeRejects;
    result.anchoredViews=anchoredViews;result.anchorRejected=anchorRejected;
    result.sharedCentres=sharedCentres;result.centreHeightFallbacks=centreHeightFallbacks;
    result.centreOffsetFallbacks=centreOffsetFallbacks;
    static_assert(sizeof(result.anchorReasons)/sizeof(result.anchorReasons[0])==unsigned(AnchorFailure::Count));
    for(unsigned i=0;i<unsigned(AnchorFailure::Count);++i)result.anchorReasons[i]=anchorReasons[i].load();
    result.cabinViews=cabinViews;result.cabinPairFollows=cabinPairFollows;result.cabinPairRejected=cabinPairRejected;
    result.directedPairFollows=directedPairFollows;result.directedVisibilityFollows=directedVisibilityFollows;
    result.lastPlayer=anchorPlayer;result.lastFirstPerson=lastFirstPerson;
    result.headBoneAnchor=lastHeadBone;result.headAnchoredViews=headAnchoredViews;
    result.cachedViewFixes=cachedViewFixes;result.cachedViewRejected=cachedViewRejected;
    result.stableViews=stableViews;result.stableCrouched=stableCrouched;result.stableHeightMetres=stableHeightMetres;
    result.renderState=lastRenderState;result.renderViewId=lastRenderView;
    result.lastRawPosition[0]=rawX;result.lastRawPosition[1]=rawY;result.lastRawPosition[2]=rawZ;
    result.lastAnchorPosition[0]=anchorX;result.lastAnchorPosition[1]=anchorY;result.lastAnchorPosition[2]=anchorZ;
    result.gpuCalls=gpuCalls;result.gpuViews=gpuViews;result.rejected=rejected;
    result.lastSource=lastSource;result.visibilityThreadId=visibilityThread;result.gpuThreadId=gpuThread;
    result.lastEye=lastEye;result.lastPair=lastPair;result.lastFarUnits=lastFar;
    result.lastPosition[0]=lastX;result.lastPosition[1]=lastY;result.lastPosition[2]=lastZ;
    result.shaderProjectionChecks=shaderProjectionChecks;result.shaderProjectionMatches=shaderProjectionMatches;
    result.shaderProjectionMismatches=shaderProjectionMismatches;
    result.shaderProjectionQualified=projectionDiagnosticQualified;
    result.shaderProjectionDiagnosticEnabled=projectionDiagnosticInstalled;
    result.shaderProjectionSpecialSkipped=projectionSpecialSkipped;
    AcquireSRWLockShared(&projectionDiagnosticLock);
    result.lastShaderProjectionError=lastShaderProjectionError;
    std::memcpy(result.lastShaderRows,lastShaderRows,sizeof(lastShaderRows));
    std::memcpy(result.lastExpectedShaderRows,lastExpectedShaderRows,sizeof(lastExpectedShaderRows));
    result.lastShaderSpecial=lastShaderSpecial;result.lastShaderSpecialScale=lastShaderSpecialScale;
    result.lastShaderDistanceBias=lastShaderDistanceBias;
    ReleaseSRWLockShared(&projectionDiagnosticLock);
    AcquireSRWLockShared(&visibilityDiagnosticLock);
    result.visibility=visibilityDiagnostic;result.visibilityApplied=visibilityApplied;
    ReleaseSRWLockShared(&visibilityDiagnosticLock);
    return result;
}
}

extern "C" __attribute__((used)) void __cdecl KL2CameraObserveProjection(std::uintptr_t caller,void* output,const void* source){
    NativeCameraKL2::ObserveOriginalProjection(caller,output,source);
}
