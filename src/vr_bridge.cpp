#include "profile_timing.hpp"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "vr_bridge.hpp"
#include "vr_inventory_kl2.hpp"
#include "native_reload_kl2.hpp"
#include "frame_copy.hpp"
#include "cpu_frame_ipc.hpp"
#include "gpu_frame_producer.hpp"
#include "gpu_shared9_producer.hpp"
#include "kl2_launch_connection.hpp"
#include "vr_host_selection.hpp"
#include "kl2_startup_status.hpp"
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <cstring>

namespace VRBridge {
namespace {
std::wstring packageDirectory;
Kl2LaunchConnection::Plan launchedPlan;
std::atomic<bool> autoFallbackUsed{false};
LogCallback logCallback=nullptr;
std::atomic<bool> requested{false},hostRunning{false};
std::atomic<LONG> bridgeError{0};
std::atomic<VRIPC::SharedFrames*> mapping{nullptr};
HANDLE mapHandle=nullptr,hostProcess=nullptr;
CPUFrame::Writer cpuPixels;
SRWLOCK publishLock=SRWLOCK_INIT;
bool closing=false;
std::atomic<bool> gpuEnabled{true};
std::atomic<GPUFrame::Producer*> gpu{nullptr};
std::atomic<bool> shared9Enabled{false};
std::atomic<bool> shared9EarlyPoll{false};
std::atomic<unsigned> shared9PollUs{1000},pairLimit{0};
std::atomic<std::uint64_t> pacedPairs{0},pacedUs{0};
thread_local unsigned pairTarget=0,panelTarget=0;
std::atomic<DWORD> shared9RenderThread{0};
std::atomic<bool> shared9CommandsPending{false};
std::unique_ptr<SharedD3D9::Producer> shared9;
SRWLOCK gpuLock=SRWLOCK_INIT;
unsigned transport=VRIPC::kCPU,transportEpoch=1;
IDirect3DSurface9* gpuResolve=nullptr;
IDirect3DTexture9* gpuResolveTexture=nullptr;
IDirect3DDevice9* gpuResolveDevice=nullptr;
GPUFrame::Object<IDirect3DSurface9> gpuMsaaResolve;
IDirect3DDevice9* gpuMsaaDevice=nullptr;
D3DSURFACE_DESC gpuMsaaDesc{};
void SetTransport(unsigned kind){if(transport!=kind){transport=kind;++transportEpoch;}}
void Log(const char* text) {if(logCallback)logCallback(text);}
LONG Read(volatile LONG& value) {return InterlockedCompareExchange(&value,0,0);}
bool OpenMapping() {
    if(mapping.load())return true;
    wchar_t name[100];VRIPC::MappingName(name,100,GetCurrentProcessId());
    mapHandle=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(VRIPC::SharedFrames),name);
    if(!mapHandle){bridgeError=static_cast<LONG>(GetLastError());Log("VR IPC allocation failed.");return false;}
    if(GetLastError()==ERROR_ALREADY_EXISTS) {
        CloseHandle(mapHandle);mapHandle=nullptr;bridgeError=ERROR_ALREADY_EXISTS;
        Log("VR IPC name already exists; refusing to overwrite another host session.");return false;
    }
    auto* frames=static_cast<VRIPC::SharedFrames*>(MapViewOfFile(mapHandle,FILE_MAP_ALL_ACCESS,0,0,sizeof(VRIPC::SharedFrames)));
    if(!frames) {
        bridgeError=static_cast<LONG>(GetLastError());CloseHandle(mapHandle);mapHandle=nullptr;
        Log("VR IPC mapping failed.");return false;
    }
    std::memset(frames,0,sizeof(*frames));
    frames->magic=VRIPC::kMagic;frames->version=VRIPC::kVersion;
    frames->bytes=sizeof(*frames);frames->gamePid=GetCurrentProcessId();
    mapping=frames;return true;
}
bool StartupFailed(LONG code,const char* message){
    if(!code)code=ERROR_GEN_FAILURE;
    if(!mapping.load()&&!OpenMapping())code=bridgeError.load();
    bridgeError=code;
    if(auto* frames=mapping.load()){
        InterlockedExchange(&frames->hostReady,0);InterlockedExchange(&frames->captureEnabled,0);
        InterlockedExchange(&frames->shutdown,0);InterlockedExchange(&frames->hostError,code);
    }
    char detail[2048]{};std::snprintf(detail,sizeof(detail),"VR host startup failed (%ld): %s",code,message);
    Log(detail);return false;
}
bool Start(bool fallback=false) {
    Kl2LaunchConnection::Plan plan;std::wstring error;
    const bool prepared=fallback?Kl2LaunchConnection::Prepare(packageDirectory,VrModConnection::Mode::Auto,launchedPlan.customRuntime,false,plan,error):
        Kl2LaunchConnection::Prepare(packageDirectory,plan,error);
    if(!prepared){const auto text=MetaRuntime::Utf8(error);return StartupFailed(Kl2StartupStatus::ProfileUnavailable,text.c_str());}
    const auto backend=VrModConnection::IsOpenXR(plan.connection.mode)?VRHostSelection::Backend::OpenXR:VRHostSelection::Backend::Meta;
    std::vector<wchar_t> environment;
    if(!VRHostSelection::ChildEnvironment(backend,plan.connection.runtimeJson,environment)){
        return StartupFailed(Kl2StartupStatus::ChildEnvironmentFailed,"Cannot prepare the selected compositor's private runtime environment.");
    }
    if(!OpenMapping())return false;
    if(shared9Enabled.load()){AcquireSRWLockExclusive(&gpuLock);if(!shared9){shared9=std::make_unique<SharedD3D9::Producer>();shared9->Open();}ReleaseSRWLockExclusive(&gpuLock);}
    if(gpuEnabled.load()&&!gpu.load()) {
        AcquireSRWLockExclusive(&gpuLock);
        if(!gpu.load()){auto* created=new GPUFrame::Producer;created->Open(GetCurrentProcessId());gpu=created;}
        ReleaseSRWLockExclusive(&gpuLock);
    }
    auto* frames=mapping.load();
    AcquireSRWLockExclusive(&publishLock);
    InterlockedExchange(&frames->hostReady,0);InterlockedExchange(&frames->shutdown,0);
    InterlockedExchange(&frames->captureEnabled,1);InterlockedExchange(&frames->hostError,0);
    InterlockedExchange(&frames->hostSubmittedFrames,0);
    InterlockedExchange(&frames->menuCommandSequence,0);InterlockedExchange(&frames->menuCommandAck,0);
    InterlockedExchange(&frames->menuCommand,0);InterlockedExchange(&frames->menuCommandTick,0);
    InterlockedExchange(&frames->hudSequence,0);InterlockedExchange(&frames->hudTick,0);InterlockedExchange(&frames->hudFlags,0);
    InterlockedExchange(&frames->eyes[0].sequence,0);InterlockedExchange(&frames->eyes[1].sequence,0);
    ReleaseSRWLockExclusive(&publishLock);
    FILETIME created{},ended{},kernel{},user{};
    if(!GetProcessTimes(GetCurrentProcess(),&created,&ended,&kernel,&user))
        return StartupFailed(static_cast<LONG>(GetLastError()),"Cannot qualify the game process creation identity for the VR host.");
    const auto identity=(std::uint64_t(created.dwHighDateTime)<<32)|created.dwLowDateTime;
    wchar_t creation[32]{};std::swprintf(creation,32,L"%llx",static_cast<unsigned long long>(identity));
    const auto text=L"\""+plan.host+L"\" --pid "+std::to_wstring(GetCurrentProcessId())+L" --game-creation "+creation;
    std::vector<wchar_t> command(text.begin(),text.end());command.push_back(0);
    STARTUPINFOW startup{};startup.cb=sizeof(startup);startup.dwFlags=STARTF_USESHOWWINDOW;startup.wShowWindow=SW_HIDE;
    PROCESS_INFORMATION process{};
    if(!CreateProcessW(plan.host.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW|CREATE_UNICODE_ENVIRONMENT,
        environment.data(),packageDirectory.c_str(),&startup,&process)) {
        const auto failure=static_cast<LONG>(GetLastError());
        return StartupFailed(failure,"Cannot start the selected x64 VR host; keep the complete package beside KaneLynch2VR.dll.");
    }
    CloseHandle(process.hThread);hostProcess=process.hProcess;hostRunning=true;closing=false;bridgeError=0;launchedPlan=std::move(plan);
    Log("Kane & Lynch 2 VR host started; awaiting D3D11 swapchains and headset focus.");return true;
}
}
void Initialize(const wchar_t* folder,LogCallback callback) {
    logCallback=callback;packageDirectory=folder?folder:L"";
}
bool Requested() {return requested.load();}
void Request(bool enable) {if(enable&&!requested.exchange(true))autoFallbackUsed=false;else requested=enable;}
void Tick() {
    auto* frames=mapping.load();
    if(hostProcess&&WaitForSingleObject(hostProcess,0)==WAIT_OBJECT_0) {
        DWORD exitCode=0;const bool exitKnown=GetExitCodeProcess(hostProcess,&exitCode)!=FALSE;
        FILETIME created{},ended{},kernel{},user{};
        const bool creationKnown=GetProcessTimes(hostProcess,&created,&ended,&kernel,&user)!=FALSE;
        const auto identity=(std::uint64_t(created.dwHighDateTime)<<32)|created.dwLowDateTime;
        const bool abnormal=!exitKnown||exitCode!=0||(!closing&&requested.load());
        char message[256]{};std::snprintf(message,sizeof(message),
            "%sVR host exited: pid=%lu creationKnown=%s creationFileTime=%llu exitCodeKnown=%s exitCode=%lu (0x%08lX).",
            abnormal?"Failure: ":"",GetProcessId(hostProcess),creationKnown?"true":"false",static_cast<unsigned long long>(identity),
            exitKnown?"true":"false",exitCode,exitCode);
        Log(message); // Record the retained child's identity before any fallback/new host.
        CloseHandle(hostProcess);hostProcess=nullptr;
        hostRunning=false;
        if(frames){InterlockedExchange(&frames->hostReady,0);InterlockedExchange(&frames->captureEnabled,0);}
        if(!closing&&requested.load()) {
            bridgeError=frames&&Read(frames->hostError)?Read(frames->hostError):Kl2StartupStatus::HostExitedWithoutStatus;
            if(frames)InterlockedExchange(&frames->hostError,bridgeError.load());
            if(VRHostSelection::AutoMetaFallback(launchedPlan.requested==VrModConnection::Mode::Auto,
                launchedPlan.connection.mode==VrModConnection::Mode::Meta,autoFallbackUsed.load(),bridgeError.load())){
                autoFallbackUsed=true;Log("Automatic connection: Meta has no HMD/runtime; trying the active OpenXR runtime once.");
                // The first Meta failure is not a final startup result while
                // Auto is resolving/starting its one OpenXR fallback.
                if(frames)InterlockedExchange(&frames->hostError,0);
                if(Start(true))return;
            }
            requested=false;Log("Kane & Lynch 2 VR host exited. See KaneLynch2VRHost.log, then press F9 to retry.");
        } else Log("Kane & Lynch 2 VR host stopped.");
        closing=false;
    }
    if(hostProcess&&!requested.load()&&!closing) {
        closing=true;InterlockedExchange(&frames->captureEnabled,0);InterlockedExchange(&frames->shutdown,1);
        Log("Headset output stopping.");
    }
    if(!hostProcess&&requested.load()&&!Start())requested=false;
}
bool Ready() {
    auto* frames=mapping.load();
    // Thousands of readiness tests per eye. These aligned IPC status words
    // need acquire loads, not exclusive ownership of the host's cache line.
    // Sequence counters outside this check keep their full barriers.
    const auto status=[](volatile LONG& word) {
#if defined(__clang__) || defined(__GNUC__)
        static_assert(__atomic_always_lock_free(sizeof(LONG),nullptr));
        return __atomic_load_n(&word,__ATOMIC_ACQUIRE);
#else
        return Read(word);
#endif
    };
    return frames&&requested.load()&&status(frames->captureEnabled)&&!status(frames->shutdown)&&status(frames->hostReady)&&
        GetTickCount()-static_cast<DWORD>(status(frames->hostHeartbeatTick))<3000;
}
bool EyeConfig(int eye,float* offset,float* fov) {
    if(eye<0||eye>1||!Ready())return false;
    auto* frames=mapping.load();
    std::memcpy(offset,frames->eyeOffset[eye],3*sizeof(float));std::memcpy(fov,frames->eyeFov[eye],4*sizeof(float));
    for(int i=0;i<3;++i)if(!std::isfinite(offset[i])||std::fabs(offset[i])>0.2f)return false;
    for(int i=0;i<4;++i)if(!std::isfinite(fov[i])||fov[i]<=0.01f||fov[i]>10.0f)return false;
    return Ready();
}
Tracking HeadPose() {
    Tracking sample{};sample.valid=false;
    auto* frames=mapping.load();
    if(!frames||!Ready())return sample;
    const LONG sequence=Read(frames->trackingSequence);
    if(sequence&1)return sample;
    const DWORD tick=static_cast<DWORD>(Read(frames->trackingTick));
    if(!tick||GetTickCount()-tick>250)return sample;
    sample.tick=tick;
    std::memcpy(sample.orientation,frames->trackingOrientation,4*sizeof(float));
    std::memcpy(sample.position,frames->trackingPosition,3*sizeof(float));
    sample.sensorTime=frames->trackingSensorTime;
    sample.turnYaw=frames->trackingTurnYaw;
    sample.recenterAck=Read(frames->recenterAck);
    MemoryBarrier();
    if(Read(frames->trackingSequence)!=sequence)return sample;
    double squared=0;for(float v:sample.orientation)squared+=double(v)*v;
    if(!std::isfinite(squared)||squared<0.9||squared>1.1)return sample;
    for(float v:sample.position)if(!std::isfinite(v)){sample.valid=false;return sample;}
    if(!std::isfinite(sample.sensorTime)||sample.sensorTime<=0)return sample;
    if(!std::isfinite(sample.turnYaw)||std::fabs(sample.turnYaw)>3.142f)return sample;
    sample.valid=true;return sample;
}
void RequestRecenter() {
    if(auto* frames=mapping.load())InterlockedExchange(&frames->recenterRequest,1);
}
long RecenterAck() {
    auto* frames=mapping.load();
    return frames?Read(frames->recenterAck):0;
}
void SetNativeMenuReady(bool ready) {
    if(auto* frames=mapping.load())InterlockedExchange(&frames->nativeMenuReadyTick,ready?static_cast<LONG>(GetTickCount()):0);
}
bool GameplayHudVisible(){const auto* frames=mapping.load();return frames&&Ready()&&VRIPC::ReadHudIntent(*frames,GetTickCount());}
SecondaryFireInput ReadSecondaryFire(){
    const auto* frames=mapping.load();const auto pid=GetCurrentProcessId();
    if(!frames||frames->gamePid!=pid||!Ready())return {};
    const auto input=VRIPC::ReadSecondaryFireIntent(*frames,GetTickCount());
    if(!input.valid||mapping.load()!=frames||frames->gamePid!=pid||!Ready())return {};
    return {true,input.pressed,input.tick};
}
SecondaryFireInput ReadVault(){
    const auto* frames=mapping.load();const auto pid=GetCurrentProcessId();
    if(!frames||frames->gamePid!=pid||!Ready())return {};
    const auto input=VRIPC::ReadVaultIntent(*frames,GetTickCount());
    if(!input.valid||mapping.load()!=frames||frames->gamePid!=pid||!Ready())return {};
    return {true,input.pressed,input.tick};
}
bool ReadRecovery(){
    const auto* frames=mapping.load();
    return frames&&frames->gamePid==GetCurrentProcessId()&&Ready()&&
        VRIPC::ReadRecoveryIntent(*frames,GetTickCount())&&mapping.load()==frames&&Ready();
}
PickupInput ReadPickup(){
    const auto* frames=mapping.load();const auto pid=GetCurrentProcessId();
    if(!frames||frames->gamePid!=pid||!Ready())return {};
    const auto input=VRIPC::ReadPickupIntent(*frames,GetTickCount());
    if(!input.valid||mapping.load()!=frames||frames->gamePid!=pid||!Ready())return {};
    return {true,input.hand,input.tick,input.eject};
}
unsigned ReadEscapeActions(){
    const auto* frames=mapping.load();const auto pid=GetCurrentProcessId();
    if(!frames||frames->gamePid!=pid||!Ready())return 0;
    const auto actions=VRIPC::ReadEscapeIntent(*frames,GetTickCount());
    return mapping.load()==frames&&frames->gamePid==pid&&Ready()?actions:0;
}
void SetGameplayState(bool known,bool covered,bool left,bool humanShield,bool sniperAim,bool stanceKnown,bool crouched,unsigned pickupMask,unsigned recoveryKey,bool vaultAction,bool nativeTraversal,unsigned escapePrompts,bool weaponPrompt,bool propUse){
    if(auto* frames=mapping.load()){
        const LONG sequence=Read(frames->gameplaySequence);
        const auto inventory=VrInventoryKL2::Snapshot();
        const bool physical=VrInventoryKL2::Enabled();
        if(physical){
            left=inventory.primary==0;
            const auto gun=inventory.primary<2?inventory.slots.hand[inventory.primary]:VrInventoryKL2::Item{};
            const bool manual=gun&&(inventory.held&(1u<<inventory.primary))&&
                ((inventory.held==3&&NativeReloadKL2::IndependentEject())||
                 NativeReloadKL2::ManualEjectAvailable(inventory.player,gun.address,gun.reference));
            pickupMask=0;
            if(inventory.portableHand<2)pickupMask|=VRIPC::kCarryingProp>>7;
            if(manual)pickupMask|=VRIPC::kManualEject>>7;
        }
        const LONG state=physical?VRIPC::kPhysicalInventory|((inventory.held&3)<<VRIPC::kHeldShift)|
            (weaponPrompt?VRIPC::kWeaponPrompt:0)|(propUse?VRIPC::kPropUse:0)|static_cast<LONG>(inventory.feedback.bits):0;
        InterlockedExchange(&frames->gameplaySequence,sequence+1);
        InterlockedExchange(&frames->gameplayFlags,state|(known?1:0)|(covered?2:0)|(left?4:0)|(humanShield?8:0)|(sniperAim?16:0)|
            (stanceKnown?32:0)|(crouched?64:0)|((pickupMask&3)<<7)|(recoveryKey=='C'?512:recoveryKey=='E'?1024:0)|(vaultAction?2048:0)|(nativeTraversal?4096:0)|
            ((escapePrompts&3)<<VRIPC::kEscapePromptShift));
        InterlockedExchange(&frames->gameplayTick,static_cast<LONG>(GetTickCount()));
        MemoryBarrier();InterlockedExchange(&frames->gameplaySequence,sequence+2);
    }
}
unsigned ConsumeMenuCommand() {
    auto* frames=mapping.load();if(!frames)return 0;
    const auto before=Read(frames->menuCommandSequence);
    if(!before||(before&1)||before==Read(frames->menuCommandAck))return 0;
    const auto command=Read(frames->menuCommand),tick=Read(frames->menuCommandTick);
    MemoryBarrier();if(before!=Read(frames->menuCommandSequence))return 0;
    InterlockedExchange(&frames->menuCommandAck,before);
    if(!tick||GetTickCount()-static_cast<DWORD>(tick)>250)return 0;
    switch(command){case 0x7B:case 0x7C:case 0x7D:case 0x7E:case 0x7F:case 0x81:case 0x86:break;default:return 0;}
    return static_cast<unsigned>(command);
}
bool Publish(unsigned eye,const VRIPC::EyeMetadata& metadata,const std::uint8_t* pixels,
             std::uint32_t sourceStride,bool forceOpaque) {
    if(!sourceStride)sourceStride=metadata.stride;
    if(eye>1||!Ready()||!pixels||!metadata.width||!metadata.height||
       metadata.width>VRIPC::kMaxWidth||metadata.height>VRIPC::kMaxHeight||metadata.stride!=metadata.width*4||
       !FrameCopy::ValidLayout(metadata.width,metadata.height,sourceStride)||
       (metadata.poseValid!=VRIPC::kUiFrame&&metadata.poseValid!=VRIPC::kContextFrame&&
        metadata.poseValid!=VRIPC::kSceneFrame&&metadata.poseValid!=VRIPC::kScopeFrame))return false;
    auto& frame=mapping.load()->eyes[eye];
    AcquireSRWLockExclusive(&publishLock);
    if(!Ready()){ReleaseSRWLockExclusive(&publishLock);return false;}
    SetTransport(VRIPC::kCPU);
    if(!cpuPixels.Open(GetCurrentProcessId(),transportEpoch)){bridgeError=static_cast<LONG>(GetLastError());ReleaseSRWLockExclusive(&publishLock);return false;}
    InterlockedIncrement(&frame.sequence);
    frame.transport=VRIPC::kCPU;frame.transportEpoch=transportEpoch;frame.gpuSlot=0;
    frame.metadata=metadata;
    FrameCopy::BGRA(cpuPixels.shared->pixels[eye],pixels,metadata.width,metadata.height,sourceStride,forceOpaque);
    InterlockedIncrement(&frame.sequence);ReleaseSRWLockExclusive(&publishLock);return true;
}
void SetGPUTransport(bool enable){gpuEnabled=enable;}
void SetSharedD3D9Transport(bool enable){shared9Enabled.store(enable,std::memory_order_release);}
void SetSharedD3D9EarlyPoll(bool enable,unsigned intervalUs){
    shared9PollUs.store(intervalUs>=500&&intervalUs<=4000?intervalUs:1000,std::memory_order_relaxed);
    shared9EarlyPoll.store(enable,std::memory_order_relaxed);
}
// Both probes stay on the presenting thread. Neither path flushes or
// waits on a GPU query, and Reset owns the same lock as the slot array.
static bool PendingCopies(){
    return shared9EarlyPoll.load(std::memory_order_relaxed)&&shared9CommandsPending.load(std::memory_order_relaxed)&&
           shared9RenderThread.load(std::memory_order_relaxed)==GetCurrentThreadId();
}
static bool PollCopies(IDirect3DDevice9* device){
    if(!TryAcquireSRWLockExclusive(&gpuLock))return true;
    bool pending=false;
    if(shared9Enabled.load(std::memory_order_relaxed)&&shared9&&shared9->active&&!shared9->lost&&
       (!device||shared9->source==device)){
        shared9->Poll();
        for(bool writing:shared9->active->pending)pending|=writing;
        shared9CommandsPending=pending&&!shared9->lost;
    }
    ReleaseSRWLockExclusive(&gpuLock);
    return pending;
}
void RenderProgress(IDirect3DDevice9* device){
    if(!PendingCopies())return;
    thread_local std::uint64_t lastProbe=0;
    const auto now=FrameMetrics::Counter();
    if(FrameMetrics::ElapsedMicroseconds(lastProbe,now)<shared9PollUs.load(std::memory_order_relaxed))return;
    lastProbe=now;
    if(device)PollCopies(device);
}
bool RenderIdle(bool poll){
    return PendingCopies()&&(!poll||PollCopies(nullptr));
}
void SetShared9PairLimit(unsigned hz){
    pairLimit=hz>=60&&hz<=144?hz:0;
}
void PaceShared9(bool gameplay,bool loading){
    // The game can be launched by an already running Steam client, outside
    // the launcher's DXVK_CONFIG environment. Rate-limit on the actual
    // presenting thread only, once per native pair, after Present.
    thread_local SharedD3D9::PairClock clock;
    const unsigned target=loading?0:(panelTarget?panelTarget:(gameplay?pairTarget:0));
    pairTarget=panelTarget=0;
    if(loading)RenderIdle(true);
    if(!target){clock={};return;}
    const auto start=FrameMetrics::Microseconds(0);
    const auto us=clock.Delay(start,target);
    bool pending=RenderIdle(true);
    if(!us)return;
    thread_local GPUFrame::Handle timer;
    if(!timer.p)timer.p=CreateWaitableTimerExW(nullptr,nullptr,0x2,TIMER_MODIFY_STATE|SYNCHRONIZE);
    if(!timer.p){clock={};return;}
    // No GPU/IPC locks across waits. When the CPU finishes early a copy
    // can become ready well before our deadline. Publish that result during
    // the spare time, then sleep until the same absolute deadline.
    for(unsigned wake=0;wake<6;++wake){
        const auto elapsed=FrameMetrics::Microseconds(0)-start;
        if(elapsed+150>=us)break;
        auto slice=us-unsigned(elapsed);
        if(pending&&slice>2200&&wake<5)slice=1800;
        LARGE_INTEGER due{};due.QuadPart=-10LL*slice;
        if(!SetWaitableTimer(timer.p,&due,0,nullptr,nullptr,FALSE)||
           WaitForSingleObject(timer.p,(slice+999)/1000+1)!=WAIT_OBJECT_0){
            clock={};break;
        }
        pending=RenderIdle(true);
    }
    const auto end=FrameMetrics::Microseconds(0);
    ++pacedPairs;pacedUs+=end-start;
}
void InvalidateGPU() {
    pairTarget=panelTarget=0;
    AcquireSRWLockExclusive(&gpuLock);
    if(auto* producer=gpu.load())producer->Invalidate();
    if(shared9)shared9->Invalidate();
    shared9CommandsPending=false;
    if(gpuResolve){gpuResolve->Release();gpuResolve=nullptr;}
    if(gpuResolveTexture){gpuResolveTexture->Release();gpuResolveTexture=nullptr;}gpuResolveDevice=nullptr;
    gpuMsaaResolve.Reset();gpuMsaaDevice=nullptr;gpuMsaaDesc={};
    AcquireSRWLockExclusive(&publishLock);SetTransport(VRIPC::kCPU);ReleaseSRWLockExclusive(&publishLock);
    ReleaseSRWLockExclusive(&gpuLock);
}
int PublishGPU(IDirect3DDevice9* device,IDirect3DSurface9* back,unsigned mask,const VRIPC::EyeMetadata& metadata,bool nativePair) {
    ProfileTiming::Scope profile(ProfileTiming::GPUBridge);
    if(!gpuEnabled.load()||!Ready()||!device||!back||mask<1||mask>3)return -1;
    AcquireSRWLockExclusive(&gpuLock);auto* producer=gpu.load();
    struct Unlock{~Unlock(){ReleaseSRWLockExclusive(&gpuLock);}} unlock;
    const auto announce=[&](unsigned epoch,unsigned slot){
        AcquireSRWLockExclusive(&publishLock);if(!Ready()){ReleaseSRWLockExclusive(&publishLock);return 0;}
        SetTransport(VRIPC::kGPU);cpuPixels.Close();
        for(unsigned eye=0;eye<2;++eye)if(mask&(1u<<eye)){
            auto& frame=mapping.load()->eyes[eye];InterlockedIncrement(&frame.sequence);
            frame.transport=VRIPC::kGPU;frame.transportEpoch=epoch;frame.gpuSlot=slot;frame.metadata=metadata;
            MemoryBarrier();InterlockedIncrement(&frame.sequence);
        }
        ReleaseSRWLockExclusive(&publishLock);return 1;
    };
    if(shared9){
        if(shared9Enabled.load()){
            const bool earlyPoll=shared9EarlyPoll.load(std::memory_order_relaxed);
            if(shared9->section)InterlockedExchange(&shared9->section->shared->source.earlyPoll,earlyPoll);
            const unsigned epoch=transportEpoch+(transport!=VRIPC::kGPU?1u:0u);unsigned slot=0;
            if(!nativePair||mask!=2)pairTarget=nativePair&&mask==1?pairLimit.load():0;
            const int accepted=shared9->Try(device,back,mask,metadata,epoch,slot,pairTarget!=0);
            // A flat movie is one complete presentation, no second eye
            // callback will pace it. Poll its fence before the next Present.
            // Never feed a mono target into the stereo reservation path.
            panelTarget=accepted>=0&&mask==3&&metadata.poseValid==VRIPC::kUiFrame?pairLimit.load():0;
            if(accepted<0)pairTarget=0;
            if(earlyPoll&&accepted==1){
                shared9RenderThread=GetCurrentThreadId();
                shared9CommandsPending=true;
            }
            if(accepted>=0)return accepted?announce(epoch,slot):0;
        }else if(shared9->source){shared9CommandsPending=false;shared9->Invalidate();}
    }
    if(!producer)return -1;
    // CPU readback allocates more resources on this same removed device. It
    // cannot recover it; do not turn device loss into more OOM allocations.
    if(producer->unavailable==device)return 0;
    if(!producer->CanAttempt(device))return -1;
    if(!producer->HostReady()){
        producer->busyPending[0]=producer->busyPending[1]=false;
        producer->reason="cpu_requested_or_gpu_consumer_unavailable";
        return -1;
    }
    D3DSURFACE_DESC source{};if(FAILED(back->GetDesc(&source)))return -1;
    IDirect3DSurface9* normalized=back;
    IDirect3DResource9* interop=back;
    bool createdResolve=false;
    if(source.Format!=D3DFMT_A8R8G8B8||source.MultiSampleType!=D3DMULTISAMPLE_NONE||
       source.Width!=metadata.width||source.Height!=metadata.height) {
        const bool scale=source.Width!=metadata.width||source.Height!=metadata.height;
        IDirect3DSurface9* copySource=back;
        if(source.MultiSampleType!=D3DMULTISAMPLE_NONE&&scale){
            // Multisample resolve keeps the original format and dimensions.
            // A second GPU copy performs the normalization for the compositor.
            if(!gpuMsaaResolve.p||gpuMsaaDevice!=device||gpuMsaaDesc.Width!=source.Width||
               gpuMsaaDesc.Height!=source.Height||gpuMsaaDesc.Format!=source.Format){
                producer->reason="gpu_msaa_resolve_create";
                if(FAILED(device->CreateRenderTarget(source.Width,source.Height,source.Format,
                    D3DMULTISAMPLE_NONE,0,FALSE,gpuMsaaResolve.Put(),nullptr)))return -1;
                gpuMsaaDevice=device;gpuMsaaDesc=source;
            }
            producer->reason="gpu_msaa_resolve_copy";
            if(FAILED(device->StretchRect(back,nullptr,gpuMsaaResolve.p,nullptr,D3DTEXF_NONE)))return -1;
            copySource=gpuMsaaResolve.p;
        }
        D3DSURFACE_DESC current{};
        if(!gpuResolve||gpuResolveDevice!=device||FAILED(gpuResolve->GetDesc(&current))||
           current.Width!=metadata.width||current.Height!=metadata.height) {
            if(gpuResolve){gpuResolve->Release();gpuResolve=nullptr;}
            if(gpuResolveTexture){gpuResolveTexture->Release();gpuResolveTexture=nullptr;}
            producer->reason="gpu_normalization_create";
            if(FAILED(device->CreateTexture(metadata.width,metadata.height,1,D3DUSAGE_RENDERTARGET,D3DFMT_A8R8G8B8,
                D3DPOOL_DEFAULT,&gpuResolveTexture,nullptr))||FAILED(gpuResolveTexture->GetSurfaceLevel(0,&gpuResolve))){producer->reason="gpu_normalization_unavailable";return -1;}
            gpuResolveDevice=device;
            createdResolve=true;
        }
        producer->reason="gpu_normalization_copy";
        if(FAILED(device->StretchRect(copySource,nullptr,gpuResolve,nullptr,scale?D3DTEXF_LINEAR:D3DTEXF_NONE))) {
            producer->reason="gpu_normalization_failed";return -1;
        }
        if(createdResolve) {
            IDirect3DQuery9* event=nullptr;
            if(FAILED(device->CreateQuery(D3DQUERYTYPE_EVENT,&event))){producer->reason="gpu_resource_flush_unavailable";return -1;}
            const HRESULT issued=event->Issue(D3DISSUE_END);
            const HRESULT flushed=SUCCEEDED(issued)?event->GetData(nullptr,0,D3DGETDATA_FLUSH):issued;
            event->Release();if(FAILED(flushed)){producer->reason="gpu_resource_flush_failed";return -1;}
        }
        normalized=gpuResolve;
        interop=gpuResolveTexture;
    }
    const unsigned epoch=transportEpoch+(transport!=VRIPC::kGPU?1u:0u);unsigned slot=0;
    const auto result=producer->Try(device,normalized,mask,metadata,epoch,slot,interop);
    if(result==GPUFrame::PublishResult::Unavailable)return 0;
    if(result==GPUFrame::PublishResult::Fallback)return -1;
    if(result==GPUFrame::PublishResult::Busy)return 0;
    AcquireSRWLockExclusive(&publishLock);
    if(!Ready()){ReleaseSRWLockExclusive(&publishLock);return 0;}
    SetTransport(VRIPC::kGPU);
    // Host readers hold their own section reference through any in-flight
    // copy, then reject the old transport epoch. The x86 arena is disposable.
    cpuPixels.Close();
    for(unsigned eye=0;eye<2;++eye)if(mask&(1u<<eye)) {
        auto& frame=mapping.load()->eyes[eye];InterlockedIncrement(&frame.sequence);
        frame.transport=VRIPC::kGPU;frame.transportEpoch=epoch;frame.gpuSlot=slot;frame.metadata=metadata;
        MemoryBarrier();InterlockedIncrement(&frame.sequence);
    }
    ReleaseSRWLockExclusive(&publishLock);return 1;
}
void SetPanelSize(unsigned widthMm,unsigned distanceMm) {
    if(auto* shared=mapping.load()){InterlockedExchange(&shared->panelWidthMm,static_cast<LONG>(widthMm));InterlockedExchange(&shared->panelDistanceMm,static_cast<LONG>(distanceMm));}
}
void SetInputContext(LONG context) {
    if(auto* shared=mapping.load())InterlockedExchange(&shared->inputContext,context);
}
void SetMovementYaw(float radians,bool goalValid,float goalYaw) {
    if(!std::isfinite(radians))return;
    if(auto* shared=mapping.load()) {
        InterlockedIncrement(&shared->movementSequence);
        shared->movementYaw=radians;
        std::uint32_t bits=0;if(goalValid&&std::isfinite(goalYaw))std::memcpy(&bits,&goalYaw,sizeof bits);
        shared->reservedV13[0]=bits;shared->reservedV13[1]=goalValid&&std::isfinite(goalYaw)?GetTickCount():0;
        InterlockedExchange(&shared->movementTick,static_cast<LONG>(GetTickCount()));
        InterlockedIncrement(&shared->movementSequence);
    }
}
Stats Snapshot() {
    Stats result{};result.requested=requested.load();result.running=hostRunning.load();result.ready=Ready();result.error=bridgeError.load();
    auto* frames=mapping.load();if(!frames)return result;
    if(Read(frames->hostError))result.error=Read(frames->hostError);
    result.submitted=Read(frames->hostSubmittedFrames);result.visible=Read(frames->hostVisible);result.hmdPresent=Read(frames->hostHmdPresent);
    result.leftSequence=Read(frames->eyes[0].sequence);result.rightSequence=Read(frames->eyes[1].sequence);
    result.gpuRequested=gpuEnabled;
    AcquireSRWLockShared(&gpuLock);
    if(shared9Enabled.load()&&shared9&&shared9->supported){
        if(shared9EarlyPoll.load(std::memory_order_relaxed))result.shared9PollUs=shared9PollUs.load(std::memory_order_relaxed);
        const auto& misses=shared9->reservation.rejected;
        result.reservationLeft=misses.left;result.reservationRight=misses.right;
        result.guardedReady=misses.fresh;result.slotContention=misses.contended;
        result.allWriting=misses.writing;result.allReading=misses.reading;
        result.mixedOccupancy=misses.mixed;result.otherOccupancy=misses.other;
        result.shared9PairLimit=pairLimit;result.shared9Paced=pacedPairs;result.shared9WaitUs=pacedUs;
        result.gpuReason=shared9->reason;result.gpuCopies=shared9->copies;result.gpuBusy=shared9->busy;result.gpuFailures=shared9->failures;
        result.gpuCreateResult=shared9->result;
        if(shared9->active){result.gpuPhysicalTextures=SharedD3D9::Slots;result.gpuSharedTextureBytes=std::uint64_t(shared9->width)*shared9->height*4*SharedD3D9::Slots;}
    }
    else if(auto* producer=gpu.load()) {
        result.gpuReason=producer->reason;result.gpuCopies=producer->copies;result.gpuBusy=producer->busy;result.gpuFailures=producer->failures;
        result.gpuCreateResult=producer->createResult;
        result.gpuRetiredGenerations=static_cast<unsigned>(producer->retired.size());
        if(producer->active){result.gpuPhysicalTextures=producer->active->physicalTextures;
            result.gpuSharedTextureBytes=producer->active->textureBytes;}
    }
    AcquireSRWLockShared(&publishLock);result.gpuActive=transport==VRIPC::kGPU&&result.ready;
    result.cpuPixelMappingBytes=cpuPixels.shared?sizeof(CPUFrame::Shared):0;ReleaseSRWLockShared(&publishLock);
    ReleaseSRWLockShared(&gpuLock);
    return result;
}
}
