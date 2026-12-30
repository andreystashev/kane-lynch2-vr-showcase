#include "gpu_buffer_profile.hpp"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d9.h>
#include <atomic>
#include <algorithm>
#include <cstring>
#include <cwchar>
#include <vector>
#include "MinHook.h"
#include "d3d9_capture.hpp"
#include "frame_copy.hpp"
#include "vr_ipc.hpp"
#include "cpu_timer.hpp"
#include "d3d9_resource_error_hooks.hpp"
#include "d3d9_on12_api.hpp"

namespace {
static_assert(sizeof(void*)==4,"The game capture DLL must be x86");
// IDirect3DDevice9 vtable slots counted from the mingw-w64 d3d9.h this tree
// compiles against: Reset=16, Present=17, SetTransform=44,
// SetVertexShaderConstantF=94. IDirect3DSwapChain9::Present=3.
constexpr unsigned kResetSlot=16,kPresentSlot=17,kEndSceneSlot=42,kSetTransformSlot=44,kSetConstantSlot=94;
constexpr unsigned kSwapPresentSlot=3;
// CPU fallback keeps the fixed IPC arena. GPU textures have separate limits.
constexpr UINT kMaxWidth=VRIPC::kMaxWidth,kMaxHeight=VRIPC::kMaxHeight;
constexpr UINT kMaxGPUWidth=VRIPC::kMaxGPUWidth,kMaxGPUHeight=VRIPC::kMaxGPUHeight;
std::atomic<IDirect3DDevice9*> presentationDevice{nullptr};
std::atomic<UINT> presentationInterval{0},presentationBackbuffers{0};
std::atomic<bool> presentationKnown{false},presentationWindowed{false};

using DevicePresent=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*,const RECT*,const RECT*,HWND,const RGNDATA*);
using SwapPresent=HRESULT(STDMETHODCALLTYPE*)(IDirect3DSwapChain9*,const RECT*,const RECT*,HWND,const RGNDATA*,DWORD);
using DeviceReset=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*,D3DPRESENT_PARAMETERS*);
using CreateDevice=HRESULT(STDMETHODCALLTYPE*)(IDirect3D9*,UINT,D3DDEVTYPE,HWND,DWORD,D3DPRESENT_PARAMETERS*,IDirect3DDevice9**);
CreateDevice originalCreateDevice=nullptr;
std::atomic<bool> forceImmediate{false},createDeviceHook{false};
std::atomic<std::uint64_t> immediateApplied{0},immediateFallbacks{0};
std::atomic<std::uint64_t> resetCalls{0},resetFailures{0};
std::atomic<HRESULT> lastResetResult{S_OK};
std::atomic<UINT> resetWidth{0},resetHeight{0};
std::atomic<IDirect3DDevice9*> resetPendingDevice{nullptr};
using DeviceEndScene=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*);
using DeviceSetTransform=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*,D3DTRANSFORMSTATETYPE,const D3DMATRIX*);

D3D9Capture::FrameCallback callback=nullptr;
D3D9Capture::FrameBoundaryCallback boundaryCallback=nullptr;
D3D9Capture::OverlayCallback overlayCallback=nullptr;
void* callbackUser=nullptr;
D3D9Capture::TransformCallback transformCallback=nullptr;
void* transformUser=nullptr;
D3D9Capture::ConstantCallback constantCallback=nullptr;
D3D9Capture::BeforeResetCallback beforeResetCallback=nullptr;
void* constantUser=nullptr;
SwapPresent originalSwapPresent=nullptr;
DevicePresent originalDevicePresent=nullptr;
DeviceReset originalReset=nullptr;
DeviceEndScene originalEndScene=nullptr;
DeviceSetTransform originalSetTransform=nullptr;
D3D9Capture::SetConstants originalSetConstant=nullptr;
std::atomic<bool> installed{false},enabled{false};
std::atomic<bool> endSceneTrigger{false},discoveringSwapchain{false};
std::atomic<void*> pendingSwapPresent{nullptr},pendingDevicePresent{nullptr};
std::atomic<std::int32_t> halCreateResult{E_FAIL},nullrefCreateResult{E_FAIL},
    swapchainResult{E_FAIL},promotionResult{S_FALSE};
std::atomic<std::uint64_t> endScenes{0};
DWORD lastPromotionTick=0; // worker-owned
std::atomic<bool> hasSwapHook{false},hasDeviceHook{false},hasResetHook{false},
                  hasTransformHook{false},hasConstantHook{false};
std::atomic<std::uint64_t> presents{0},swapPresents{0},devicePresents{0},resets{0};
std::atomic<std::uint64_t> captured{0},callbackDrops{0},failures{0};
std::atomic<std::uint32_t> lastWidth{0},lastHeight{0},lastFormatCode{0};
std::atomic<std::uint32_t> lastBackbufferWidth{0},lastBackbufferHeight{0};
std::atomic<std::int32_t> lastCaptureResult{S_OK},lastPresentResult{S_OK},installResult{S_OK};
SRWLOCK resourceLock=SRWLOCK_INIT;
SRWLOCK pacingLock=SRWLOCK_INIT;
FramePacing::Window pacing;
std::uint64_t ThreadCPU(){FILETIME created{},exited{},kernel{},user{};
    if(!GetThreadTimes(GetCurrentThread(),&created,&exited,&kernel,&user))return UINT64_MAX;
    const auto ticks=[](FILETIME t){return (std::uint64_t(t.dwHighDateTime)<<32)|t.dwLowDateTime;};
    return (ticks(kernel)+ticks(user))/10;}
void RecordPacing(std::uint64_t start,std::uint64_t nativeStart,std::uint64_t cpu){
    const auto end=FrameMetrics::Microseconds(0);
    AcquireSRWLockExclusive(&pacingLock);pacing.Observe(start,nativeStart,end,cpu);ReleaseSRWLockExclusive(&pacingLock);
}
thread_local bool insidePresent=false;
thread_local bool drawingOverlay=false;
IDirect3DDevice9* resourceDevice=nullptr; // owned indirectly by the surfaces
IDirect3DSurface9* resolveSurface=nullptr;
IDirect3DSurface9* multisampleResolveSurface=nullptr;
IDirect3DSurface9* lockableResolveSurface=nullptr;
IDirect3DSurface9* systemSurface=nullptr;
UINT resourceWidth=0,resourceHeight=0;
UINT resourceSourceWidth=0,resourceSourceHeight=0;
D3DFORMAT resourceFormat=D3DFMT_UNKNOWN;
D3DMULTISAMPLE_TYPE resourceSamples=D3DMULTISAMPLE_NONE;
DWORD resourceSampleQuality=0;
std::atomic<bool> nativeD3D9{false};
bool directReadbackDisabled=false;
bool lockableResolveDisabled=false;
bool pointScale=false;
std::vector<std::uint8_t> pixels; // non-BGRA8 format conversion scratch
D3D9Capture::GPUCallback gpuCallback=nullptr;
std::atomic<D3D9Capture::PairCallback> pairCallback{nullptr};
std::atomic<void(*)()> retirePair{nullptr};
IDirect3DSwapChain9* pairSwapchain=nullptr;
IDirect3DDevice9* pairDevice=nullptr;
DWORD pairThread=0;
D3D9Capture::RenderProgressCallback renderProgressCallback=nullptr;

// Render/CreateDevice callers publish addresses only. Installation stays on
// the existing capture worker, separately from the required capture hooks.
std::array<void*,119> pendingResourceTable{};
std::atomic<bool> resourceTableReady{false},observingResourceTable{false};
std::atomic<IDirect3DDevice9*> observedResourceDevice{nullptr};
std::atomic<std::uint32_t> resourceDeviceEpoch{0},observedResourceEpoch{0};
void ObserveResourceDevice(IDirect3DDevice9* device,bool newlyCreated=false){
    if(!D3D9ResourceError::requested.load(std::memory_order_relaxed)||!device)return;
    const auto epoch=newlyCreated?resourceDeviceEpoch.fetch_add(1,std::memory_order_relaxed)+1:resourceDeviceEpoch.load(std::memory_order_relaxed);
    if((observedResourceDevice.load(std::memory_order_relaxed)==device&&observedResourceEpoch.load(std::memory_order_relaxed)==epoch)||resourceTableReady.load(std::memory_order_acquire)||
       observingResourceTable.exchange(true,std::memory_order_acquire))return;
    if(!resourceTableReady.load(std::memory_order_acquire)){
        auto** table=*reinterpret_cast<void***>(device);
        for(const auto slot:D3D9ResourceError::Slots)pendingResourceTable[slot]=table[slot];
        observedResourceDevice.store(device,std::memory_order_relaxed);observedResourceEpoch.store(epoch,std::memory_order_relaxed);
        resourceTableReady.store(true,std::memory_order_release);
    }
    observingResourceTable.store(false,std::memory_order_release);
}
void PollResourceDiagnostics(const D3D9ResourceError::HookAPI& api=D3D9ResourceError::HookAPI{}){
    if(!D3D9ResourceError::requested.load(std::memory_order_relaxed)||!resourceTableReady.load(std::memory_order_acquire))return;
    if(D3D9ResourceError::active.load(std::memory_order_acquire))D3D9ResourceError::MatchTable(pendingResourceTable.data());
    else if(!D3D9ResourceError::attempted.load())D3D9ResourceError::InstallTable(pendingResourceTable.data(),api);
    resourceTableReady.store(false,std::memory_order_release);
}

void ObserveDevice(IDirect3DDevice9* device) {
    if(!device||!endSceneTrigger.load()||pendingSwapPresent.load()||
       discoveringSwapchain.exchange(true))return;
    IDirect3DSwapChain9* swapchain=nullptr;
    const HRESULT result=device->GetSwapChain(0,&swapchain);
    swapchainResult=static_cast<std::int32_t>(result);
    if(SUCCEEDED(result)&&swapchain) {
        auto** swapTable=*reinterpret_cast<void***>(swapchain);
        auto** deviceTable=*reinterpret_cast<void***>(device);
        pendingDevicePresent.store(deviceTable[kPresentSlot]);
        pendingSwapPresent.store(swapTable[kSwapPresentSlot]);
    }
    if(swapchain)swapchain->Release();
    discoveringSwapchain=false;
}

template<class T> void Release(T*& resource) {
    if(resource){resource->Release();resource=nullptr;}
}
void ReleaseCaptureResources() {
    Release(systemSurface);
    Release(resolveSurface);
    Release(multisampleResolveSurface);
    Release(lockableResolveSurface);
    resourceDevice=nullptr;
    resourceWidth=resourceHeight=0;
    resourceSourceWidth=resourceSourceHeight=0;
    resourceFormat=D3DFMT_UNKNOWN;
    resourceSamples=D3DMULTISAMPLE_NONE;
    resourceSampleQuality=0;
    directReadbackDisabled=false;
    lockableResolveDisabled=false;
    pointScale=false;
}
void ReleaseResources() {
    if(const auto retire=retirePair.load(std::memory_order_acquire))retire();
    Release(pairSwapchain);Release(pairDevice);pairThread=0;
    presentationDevice=nullptr;presentationKnown=false;
    ReleaseCaptureResources();
}
bool IsSystemD3D9(HMODULE module) {
    wchar_t path[MAX_PATH]{},directory[MAX_PATH]{};
    const DWORD length=GetModuleFileNameW(module,path,MAX_PATH);
    if(!length||length>=MAX_PATH)return false;
    const wchar_t* name=std::wcsrchr(path,L'\\');
    if(!name||_wcsicmp(name+1,L"d3d9.dll"))return false;
    const int prefix=static_cast<int>(name-path);
    const auto matches=[&](UINT size) {
        return size==static_cast<UINT>(prefix)&&
            CompareStringOrdinal(path,prefix,directory,prefix,TRUE)==CSTR_EQUAL;
    };
    return matches(GetSystemDirectoryW(directory,MAX_PATH))||
        matches(GetSystemWow64DirectoryW(directory,MAX_PATH));
}
unsigned BytesPerPixel(D3DFORMAT format) {
    switch(format) {
    case D3DFMT_A8R8G8B8: case D3DFMT_X8R8G8B8:
    case D3DFMT_A8B8G8R8: case D3DFMT_X8B8G8R8: case D3DFMT_A2R10G10B10: return 4;
    case D3DFMT_R5G6B5: case D3DFMT_A1R5G5B5: case D3DFMT_X1R5G5B5: return 2;
    case D3DFMT_R8G8B8: return 3;
    default: return 0;
    }
}
// Normalize every supported backbuffer to opaque BGRA8. Alpha in X8 formats is
// undefined and cannot safely be forwarded to a compositor that blends layers.
void ConvertRow(std::uint8_t* output,const std::uint8_t* input,UINT width,D3DFORMAT format) {
    for(UINT x=0;x<width;++x,output+=4) {
        switch(format) {
        case D3DFMT_A8R8G8B8: case D3DFMT_X8R8G8B8:
            output[0]=input[0];output[1]=input[1];output[2]=input[2];input+=4;break;
        case D3DFMT_A8B8G8R8: case D3DFMT_X8B8G8R8:
            output[0]=input[2];output[1]=input[1];output[2]=input[0];input+=4;break;
        case D3DFMT_R8G8B8:
            output[0]=input[0];output[1]=input[1];output[2]=input[2];input+=3;break;
        case D3DFMT_R5G6B5: {
            std::uint16_t value;std::memcpy(&value,input,sizeof(value));input+=2;
            output[0]=static_cast<std::uint8_t>(((value&31)*255+15)/31);
            output[1]=static_cast<std::uint8_t>((((value>>5)&63)*255+31)/63);
            output[2]=static_cast<std::uint8_t>((((value>>11)&31)*255+15)/31);
            break;
        }
        case D3DFMT_A1R5G5B5: case D3DFMT_X1R5G5B5: {
            std::uint16_t value;std::memcpy(&value,input,sizeof(value));input+=2;
            output[0]=static_cast<std::uint8_t>(((value&31)*255+15)/31);
            output[1]=static_cast<std::uint8_t>((((value>>5)&31)*255+15)/31);
            output[2]=static_cast<std::uint8_t>((((value>>10)&31)*255+15)/31);
            break;
        }
        case D3DFMT_A2R10G10B10: {
            std::uint32_t value;std::memcpy(&value,input,sizeof(value));input+=4;
            output[0]=static_cast<std::uint8_t>(((value&1023)*255+511)/1023);
            output[1]=static_cast<std::uint8_t>((((value>>10)&1023)*255+511)/1023);
            output[2]=static_cast<std::uint8_t>((((value>>20)&1023)*255+511)/1023);
            break;
        }
        default: output[0]=output[1]=output[2]=0;break;
        }
        output[3]=255;
    }
}
bool UnsupportedReadback(HRESULT result) {
    return result==D3DERR_INVALIDCALL||result==D3DERR_NOTAVAILABLE||result==E_NOTIMPL;
}
HRESULT EnsureResolveTarget(IDirect3DDevice9* device,UINT width,UINT height,D3DFORMAT format,
                            BOOL lockable,IDirect3DSurface9*& surface) {
    if(surface)return S_OK;
    const HRESULT created=device->CreateRenderTarget(width,height,format,D3DMULTISAMPLE_NONE,0,lockable,&surface,nullptr);
    if(FAILED(created)||!surface) {
        Release(surface);
        return FAILED(created)?created:D3DERR_INVALIDCALL;
    }
    return S_OK;
}
HRESULT MapSurface(IDirect3DSurface9* surface,UINT width,D3DFORMAT format,D3DLOCKED_RECT& lock) {
    const HRESULT result=GPUBufferProfile::Timed(GPUBufferProfile::PixelMap,[&](){
        return surface->LockRect(&lock,nullptr,D3DLOCK_READONLY);
    });
    if(FAILED(result))return result;
    if(lock.pBits&&lock.Pitch>=static_cast<INT>(width*BytesPerPixel(format)))return result;
    const HRESULT unlocked=surface->UnlockRect();
    return FAILED(unlocked)?unlocked:D3DERR_INVALIDCALL;
}
HRESULT PublishMapped(IDirect3DSurface9* surface,const D3DLOCKED_RECT& lock,
                      UINT width,UINT height,D3DFORMAT format,DWORD captureTick) {
    if(format==D3DFMT_A8R8G8B8||format==D3DFMT_X8R8G8B8) {
        // The callback finishes copying the borrowed pixels before UnlockRect.
        lastWidth=width;lastHeight=height;
        const auto frameId=captured.fetch_add(1)+1;
        if(!callback(static_cast<const std::uint8_t*>(lock.pBits),true,width,height,
                     static_cast<std::uint32_t>(lock.Pitch),frameId,captureTick,callbackUser))++callbackDrops;
        return surface->UnlockRect();
    }
    try { pixels.resize(static_cast<std::size_t>(width)*height*4); }
    catch(...) { surface->UnlockRect();return E_OUTOFMEMORY; }
    for(UINT y=0;y<height;++y) {
        auto* output=pixels.data()+static_cast<std::size_t>(y)*width*4;
        auto* input=static_cast<const std::uint8_t*>(lock.pBits)+static_cast<std::size_t>(y)*lock.Pitch;
        ConvertRow(output,input,width,format);
    }
    const HRESULT result=surface->UnlockRect();
    if(FAILED(result))return result;
    lastWidth=width;lastHeight=height;
    const auto frameId=captured.fetch_add(1)+1;
    if(!callback(pixels.data(),false,width,height,width*4,frameId,captureTick,callbackUser))++callbackDrops;
    return S_OK;
}
HRESULT MapLockableResolve(IDirect3DDevice9* device,IDirect3DSurface9* backbuffer,
                           const D3DSURFACE_DESC& description,D3DLOCKED_RECT& lock) {
    if(!lockableResolveSurface) {
        // The system D3D9 DLL can itself select the D3D9On12 driver.
        Device9On12* on12=nullptr;
        device->QueryInterface(iid9on12,reinterpret_cast<void**>(&on12));
        if(on12){on12->Release();return D3DERR_NOTAVAILABLE;}
        const HRESULT created=EnsureResolveTarget(device,description.Width,description.Height,description.Format,
                                                  TRUE,lockableResolveSurface);
        if(FAILED(created))return created;
    }
    const HRESULT resolved=device->StretchRect(backbuffer,nullptr,lockableResolveSurface,nullptr,D3DTEXF_NONE);
    return FAILED(resolved)?resolved:MapSurface(lockableResolveSurface,description.Width,description.Format,lock);
}
HRESULT ResolveForReadback(IDirect3DDevice9* device,IDirect3DSurface9* backbuffer,
                           const D3DSURFACE_DESC& description,UINT width,UINT height) {
    const bool scaled=width!=description.Width||height!=description.Height;
    auto* source=backbuffer;
    // MSAA resolve preserves the source extent. Scaling uses its single-sample copy.
    if(scaled&&description.MultiSampleType!=D3DMULTISAMPLE_NONE) {
        const HRESULT created=EnsureResolveTarget(device,description.Width,description.Height,description.Format,
                                                  FALSE,multisampleResolveSurface);
        if(FAILED(created))return created;
        const HRESULT resolved=device->StretchRect(source,nullptr,multisampleResolveSurface,nullptr,D3DTEXF_NONE);
        if(FAILED(resolved))return resolved;
        source=multisampleResolveSurface;
    }
    const HRESULT created=EnsureResolveTarget(device,width,height,description.Format,FALSE,resolveSurface);
    if(FAILED(created))return created;
    HRESULT result=device->StretchRect(source,nullptr,resolveSurface,nullptr,
        scaled?(pointScale?D3DTEXF_POINT:D3DTEXF_LINEAR):D3DTEXF_NONE);
    if(scaled&&!pointScale&&UnsupportedReadback(result)) {
        result=device->StretchRect(source,nullptr,resolveSurface,nullptr,D3DTEXF_POINT);
        if(SUCCEEDED(result))pointScale=true;
    }
    return result;
}

// GPU gets native pixels first; only CPU fallback uses the fixed pixel arena.
HRESULT Capture(IDirect3DDevice9* device,IDirect3DSurface9* backbuffer) {
    const DWORD captureTick=GetTickCount();
    if(presentationDevice.load()!=device){
        IDirect3DSwapChain9* swap=nullptr;D3DPRESENT_PARAMETERS parameters{};
        if(SUCCEEDED(device->GetSwapChain(0,&swap))&&swap){
            if(SUCCEEDED(swap->GetPresentParameters(&parameters))){presentationInterval=parameters.PresentationInterval;
                presentationBackbuffers=parameters.BackBufferCount;presentationWindowed=parameters.Windowed!=FALSE;presentationKnown=true;presentationDevice=device;}
            swap->Release();
        }
    }
    D3DSURFACE_DESC description{};
    HRESULT result=backbuffer->GetDesc(&description);
    if(FAILED(result))return result;
    if(!description.Width||!description.Height||!BytesPerPixel(description.Format))return D3DERR_NOTAVAILABLE;
    lastBackbufferWidth=description.Width;lastBackbufferHeight=description.Height;
    lastFormatCode=static_cast<std::uint32_t>(description.Format);
    if(gpuCallback) {
        const auto extent=FrameCopy::Fit(description.Width,description.Height,kMaxGPUWidth,kMaxGPUHeight);
        const int published=gpuCallback(device,backbuffer,extent.width,extent.height,captured.load()+1,captureTick,callbackUser);
        if(published>=0) {
            if(published&&(resourceDevice||!pixels.empty())){
                // CPU fallback may have preceded native GPU availability.
                // Once GPU publication succeeds, its cached readback surfaces
                // and conversion scratch must not occupy the x86 heap/VA.
                ReleaseCaptureResources();
                std::vector<std::uint8_t>().swap(pixels);
            }
            lastWidth=extent.width;lastHeight=extent.height;
            if(published)++captured;else ++callbackDrops;
            return published?S_OK:S_FALSE;
        }
    }
    const auto extent=FrameCopy::Fit(description.Width,description.Height,kMaxWidth,kMaxHeight);
    const UINT width=std::max<UINT>(1,extent.width),height=std::max<UINT>(1,extent.height);
    if(resourceDevice!=device||resourceWidth!=width||resourceHeight!=height||
       resourceFormat!=description.Format||resourceSourceWidth!=description.Width||
       resourceSourceHeight!=description.Height||resourceSamples!=description.MultiSampleType||
       resourceSampleQuality!=description.MultiSampleQuality) {
        ReleaseCaptureResources();
        resourceDevice=device;resourceWidth=width;resourceHeight=height;resourceFormat=description.Format;
        resourceSourceWidth=description.Width;resourceSourceHeight=description.Height;
        resourceSamples=description.MultiSampleType;resourceSampleQuality=description.MultiSampleQuality;
    }
    const bool scaled=width!=description.Width||height!=description.Height;
    D3DLOCKED_RECT lock{};
    if(!scaled&&!lockableResolveDisabled&&
       (description.Format==D3DFMT_A8R8G8B8||description.Format==D3DFMT_X8R8G8B8)&&nativeD3D9.load()) {
        result=MapLockableResolve(device,backbuffer,description,lock);
        if(SUCCEEDED(result))return PublishMapped(lockableResolveSurface,lock,width,height,description.Format,captureTick);
        if(!UnsupportedReadback(result))return result;
        lockableResolveDisabled=true;
        Release(lockableResolveSurface);
        lock={};
    }
    if(!systemSurface) {
        result=device->CreateOffscreenPlainSurface(width,height,description.Format,
                                                   D3DPOOL_SYSTEMMEM,&systemSurface,nullptr);
        if(FAILED(result)||!systemSurface) {
            Release(systemSurface);
            return FAILED(result)?result:D3DERR_INVALIDCALL;
        }
    }
    const bool direct=!directReadbackDisabled&&
        description.MultiSampleType==D3DMULTISAMPLE_NONE&&!scaled;
    result=direct?GPUBufferProfile::Timed(GPUBufferProfile::Readback,[&](){return device->GetRenderTargetData(backbuffer,systemSurface);}):D3DERR_NOTAVAILABLE;
    if(FAILED(result)) {
        if(direct)directReadbackDisabled=true;
        result=ResolveForReadback(device,backbuffer,description,width,height);
        if(SUCCEEDED(result))result=GPUBufferProfile::Timed(GPUBufferProfile::Readback,[&](){return device->GetRenderTargetData(resolveSurface,systemSurface);});
    }
    if(FAILED(result))return result;
    result=MapSurface(systemSurface,width,description.Format,lock);
    return FAILED(result)?result:PublishMapped(systemSurface,lock,width,height,description.Format,captureTick);
}
HRESULT CaptureWithOverlay(IDirect3DDevice9* device,IDirect3DSurface9* surface){
    if(overlayCallback){
        drawingOverlay=true;
        overlayCallback(device,surface,callbackUser);
        drawingOverlay=false;
    }
    return Capture(device,surface);
}
void CaptureDevice(IDirect3DDevice9* device,IDirect3DSwapChain9* swapchain) {
    GPUBufferProfile::DeviceFrame<9,IDirect3DDevice9,IDirect3DVertexBuffer9,IDirect3DIndexBuffer9>(device,D3DPOOL_DEFAULT,D3DFMT_INDEX16);
    GPUBufferProfile::Scope bufferCapture(GPUBufferProfile::Capture);
    ObserveResourceDevice(device);
    if(!enabled.load()||!callback)return;
    // Failed Reset leaves a lost device. Only the game's successful Reset
    // (or a genuinely new device) can resume capture, never more readbacks.
    AcquireSRWLockExclusive(&resourceLock);
    if(!enabled.load()){ReleaseSRWLockExclusive(&resourceLock);return;}
    if(resetPendingDevice.load()==device){lastCaptureResult=lastResetResult.load();ReleaseSRWLockExclusive(&resourceLock);return;}
    IDirect3DSurface9* backbuffer=nullptr;
    HRESULT result=swapchain?swapchain->GetBackBuffer(0,D3DBACKBUFFER_TYPE_MONO,&backbuffer)
                            :device->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,&backbuffer);
    if(SUCCEEDED(result)&&backbuffer) {
        result=E_NOTIMPL;
        if(const auto paired=pairCallback.load(std::memory_order_acquire)){
            IDirect3DSwapChain9* presented=swapchain;
            if(!presented&&FAILED(device->GetSwapChain(0,&presented)))presented=nullptr;
            if(pairDevice!=device||pairSwapchain!=presented){
                if(presented)presented->AddRef();
                device->AddRef();
                Release(pairSwapchain);Release(pairDevice);
                pairDevice=device;pairSwapchain=presented;
            }
            if(!swapchain)Release(presented);
            pairThread=GetCurrentThreadId();
            result=paired(device,backbuffer,CaptureWithOverlay);
        }else if(pairDevice){Release(pairSwapchain);Release(pairDevice);pairThread=0;}
        if(result==E_NOTIMPL)result=CaptureWithOverlay(device,backbuffer);
    }
    else if(SUCCEEDED(result))result=D3DERR_INVALIDCALL;
    Release(backbuffer);
    lastCaptureResult=result;
    if(FAILED(result))++failures;
    ReleaseSRWLockExclusive(&resourceLock);
}
void AfterPresent(HRESULT result) {
    lastPresentResult=result;
    if(result==D3DERR_DEVICELOST||result==D3DERR_DEVICENOTRESET) {
        AcquireSRWLockExclusive(&resourceLock);
        ReleaseResources();
        ReleaseSRWLockExclusive(&resourceLock);
    }
}
}

namespace D3D9Capture {
void SetGPUCallback(GPUCallback callback){gpuCallback=callback;}
void SetPairCallback(PairCallback callback,void(*retire)()){
    retirePair.store(retire,std::memory_order_release);pairCallback.store(callback,std::memory_order_release);
}
bool WithPresentedBackbuffer(ViewCapture callback,void* user){
    if(!callback||!pairCallback.load(std::memory_order_acquire))return false;
    AcquireSRWLockExclusive(&resourceLock);
    bool captured=false;
    if(enabled.load()&&pairDevice&&pairSwapchain&&pairThread==GetCurrentThreadId()&&resetPendingDevice.load()!=pairDevice){
        IDirect3DSurface9* back=nullptr;
        if(SUCCEEDED(pairSwapchain->GetBackBuffer(0,D3DBACKBUFFER_TYPE_MONO,&back))&&back)
            captured=callback(pairDevice,back,user);
        Release(back);
    }
    ReleaseSRWLockExclusive(&resourceLock);
    return captured;
}
void SetRenderProgressCallback(RenderProgressCallback callback){renderProgressCallback=callback;}

HRESULT STDMETHODCALLTYPE SetTransformHook(IDirect3DDevice9* device,D3DTRANSFORMSTATETYPE state,
                                           const D3DMATRIX* matrix) {
    ObserveDevice(device);
    // K&L's Glacier may drive the camera either through D3DTS_VIEW or through
    // per-object WORLD matrices (as Contracts does); forward VIEW, PROJECTION
    // and WORLD so the module can steer whichever carries the camera.
    if(!drawingOverlay&&transformCallback&&matrix&&(state==D3DTS_VIEW||state==D3DTS_PROJECTION||state==D3DTS_WORLD)) {
        const int kind=state==D3DTS_VIEW?0:state==D3DTS_PROJECTION?1:2;
        D3DMATRIX modified=*matrix;
        if(transformCallback(kind,reinterpret_cast<float*>(&modified),transformUser))
            return originalSetTransform(device,state,&modified);
    }
    return originalSetTransform(device,state,matrix);
}

HRESULT STDMETHODCALLTYPE SetConstantHook(IDirect3DDevice9* device,UINT startRegister,
                                          const float* data,UINT count) {
    ObserveDevice(device);
    if(!drawingOverlay&&renderProgressCallback){
        // Shader uploads run on the same thread as the real render work.
        // Sample a handful per frame, never poll on every constant upload.
        thread_local unsigned calls=0;
        if((calls++&63u)==0)renderProgressCallback(device);
    }
    if(!drawingOverlay&&constantCallback&&data&&count>=4&&count<=MaxShaderConstants)
        return constantCallback(device,startRegister,data,count,originalSetConstant,constantUser);
    return originalSetConstant(device,startRegister,data,count);
}

HRESULT STDMETHODCALLTYPE EndSceneHook(IDirect3DDevice9* device) {
    ++endScenes;
    ObserveResourceDevice(device);
    ObserveDevice(device);
    // Discovery only. EndScene may occur several times per final game frame;
    // capturing here would advance an eye twice when Poll promotes Present.
    return originalEndScene(device);
}

HRESULT STDMETHODCALLTYPE DevicePresentHook(IDirect3DDevice9* device,const RECT* source,const RECT* dest,
                                            HWND window,const RGNDATA* dirty) {
    ObserveResourceDevice(device);
    ++devicePresents;
    if(insidePresent)return GPUBufferProfile::Timed(GPUBufferProfile::NativePresent,[&](){return originalDevicePresent(device,source,dest,window,dirty);});
    insidePresent=true;++presents;
    const auto start=FrameMetrics::Microseconds(0);
    const auto cpu=ThreadCPU();
    CaptureDevice(device,nullptr);
    const auto nativeStart=FrameMetrics::Microseconds(0);
    const HRESULT result=GPUBufferProfile::Timed(GPUBufferProfile::NativePresent,[&](){return originalDevicePresent(device,source,dest,window,dirty);});
    RecordPacing(start,nativeStart,cpu);
    if(boundaryCallback)boundaryCallback(callbackUser);
    AfterPresent(result);insidePresent=false;
    return result;
}

HRESULT STDMETHODCALLTYPE SwapPresentHook(IDirect3DSwapChain9* swapchain,const RECT* source,const RECT* dest,
                                         HWND window,const RGNDATA* dirty,DWORD flags) {
    ++swapPresents;
    if(insidePresent)return GPUBufferProfile::Timed(GPUBufferProfile::NativePresent,[&](){return originalSwapPresent(swapchain,source,dest,window,dirty,flags);});
    insidePresent=true;++presents;
    const auto start=FrameMetrics::Microseconds(0);
    const auto cpu=ThreadCPU();
    if(enabled.load()) {
        IDirect3DDevice9* device=nullptr;
        const HRESULT getDevice=swapchain->GetDevice(&device);
        if(SUCCEEDED(getDevice)&&device)CaptureDevice(device,swapchain);
        else {lastCaptureResult=FAILED(getDevice)?getDevice:D3DERR_INVALIDCALL;++failures;}
        Release(device);
    }
    const auto nativeStart=FrameMetrics::Microseconds(0);
    const HRESULT result=GPUBufferProfile::Timed(GPUBufferProfile::NativePresent,[&](){return originalSwapPresent(swapchain,source,dest,window,dirty,flags);});
    RecordPacing(start,nativeStart,cpu);
    if(boundaryCallback)boundaryCallback(callbackUser);
    AfterPresent(result);insidePresent=false;
    return result;
}

HRESULT STDMETHODCALLTYPE CreateDeviceHook(IDirect3D9* api,UINT adapter,D3DDEVTYPE type,HWND window,
                                           DWORD flags,D3DPRESENT_PARAMETERS* parameters,IDirect3DDevice9** output) {
    const auto observe=[&](HRESULT result){
        if(SUCCEEDED(result)&&D3D9ResourceError::requested.load(std::memory_order_relaxed)&&output&&*output)ObserveResourceDevice(*output,true);
        return result;
    };
    if(!forceImmediate||type!=D3DDEVTYPE_HAL||!parameters||parameters->PresentationInterval==D3DPRESENT_INTERVAL_IMMEDIATE)
        return observe(originalCreateDevice(api,adapter,type,window,flags,parameters,output));
    auto requested=*parameters;requested.PresentationInterval=D3DPRESENT_INTERVAL_IMMEDIATE;
    const auto result=originalCreateDevice(api,adapter,type,window,flags,&requested,output);
    if(SUCCEEDED(result)){*parameters=requested;++immediateApplied;return observe(result);}
    ++immediateFallbacks;return observe(originalCreateDevice(api,adapter,type,window,flags,parameters,output));
}
HRESULT STDMETHODCALLTYPE ResetHook(IDirect3DDevice9* device,D3DPRESENT_PARAMETERS* parameters) {
    GPUBufferProfile::ResetDevices();
    ++resets;
    resetPendingDevice=device;
    resetWidth=parameters?parameters->BackBufferWidth:0;resetHeight=parameters?parameters->BackBufferHeight:0;
    AcquireSRWLockExclusive(&resourceLock);
    // Wait for the ENTIRE in-flight capture before retiring its GPU source.
    // Keep the same resource->GPU lock order as CaptureDevice. Otherwise a
    // late capture can recreate a generation after the reset callback.
    if(beforeResetCallback)beforeResetCallback(device);
    // Default-pool surfaces must be released before Reset or Reset fails.
    ReleaseResources();
    ReleaseSRWLockExclusive(&resourceLock);
    presentationDevice=nullptr;presentationKnown=false;
    HRESULT result;
    if(forceImmediate&&parameters&&parameters->PresentationInterval!=D3DPRESENT_INTERVAL_IMMEDIATE) {
        auto requested=*parameters;requested.PresentationInterval=D3DPRESENT_INTERVAL_IMMEDIATE;
        ++resetCalls;result=originalReset(device,&requested);
        if(SUCCEEDED(result)){*parameters=requested;++immediateApplied;}
        // Only an unsupported interval warrants retry. Do not perform a
        // second Reset after OOM/device removal or hide its first HRESULT.
        else if(result==D3DERR_INVALIDCALL){++immediateFallbacks;++resetCalls;result=originalReset(device,parameters);}
    }else{++resetCalls;result=originalReset(device,parameters);}
    lastResetResult=result;
    if(SUCCEEDED(result))resetPendingDevice=nullptr;else ++resetFailures;
    return result;
}

bool Install(FrameCallback onFrame,void* user,FrameBoundaryCallback onBoundary,
             TransformCallback onTransform,void* onTransformUser,
             ConstantCallback onConstants,void* onConstantUser,OverlayCallback onOverlay,BeforeResetCallback beforeReset) {
    if(installed.load())return true;
    if(!onFrame){installResult=E_INVALIDARG;return false;}
    installResult=S_OK;
    // The game imports d3d9.dll directly, so it is already loaded; resolve
    // Direct3DCreate9 dynamically to avoid an import-library dependency.
    HMODULE module=GetModuleHandleW(L"d3d9.dll");
    if(!module)module=LoadLibraryW(L"d3d9.dll");
    if(!module){installResult=HRESULT_FROM_WIN32(GetLastError());return false;}
    nativeD3D9=IsSystemD3D9(module);
    const auto create9=reinterpret_cast<IDirect3D9*(WINAPI*)(UINT)>(GetProcAddress(module,"Direct3DCreate9"));
    if(!create9){installResult=E_FAIL;return false;}
    const wchar_t* className=L"KaneLynch2VRD3D9Probe";
    HINSTANCE instance=GetModuleHandleW(nullptr);
    WNDCLASSW wc{};wc.lpfnWndProc=DefWindowProcW;wc.hInstance=instance;wc.lpszClassName=className;
    const bool registered=RegisterClassW(&wc)!=0;
    if(!registered&&GetLastError()!=ERROR_CLASS_ALREADY_EXISTS){installResult=HRESULT_FROM_WIN32(GetLastError());return false;}
    HWND window=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,className,L"",WS_OVERLAPPED,0,0,16,16,nullptr,nullptr,instance,nullptr);
    IDirect3D9* d3d=nullptr;
    IDirect3DDevice9* device=nullptr;
    IDirect3DSwapChain9* swapchain=nullptr;
    bool bootstrapHAL=false;
    HRESULT result=window?S_OK:HRESULT_FROM_WIN32(GetLastError());
    bool privateLive=false;
    if(SUCCEEDED(result)&&!privateLive)d3d=create9(D3D_SDK_VERSION);
    if(d3d) {
        D3DDISPLAYMODE mode{};
        result=d3d->GetAdapterDisplayMode(D3DADAPTER_DEFAULT,&mode);
        if(FAILED(result))mode.Format=D3DFMT_X8R8G8B8; // early-startup fallback
        if(!privateLive){
            D3DPRESENT_PARAMETERS pp{};
            pp.Windowed=TRUE;pp.SwapEffect=D3DSWAPEFFECT_DISCARD;
            pp.hDeviceWindow=window;pp.BackBufferWidth=pp.BackBufferHeight=16;
            pp.BackBufferFormat=mode.Format;pp.PresentationInterval=D3DPRESENT_INTERVAL_IMMEDIATE;
            result=d3d->CreateDevice(D3DADAPTER_DEFAULT,D3DDEVTYPE_HAL,window,
                                     D3DCREATE_SOFTWARE_VERTEXPROCESSING|D3DCREATE_MULTITHREADED|D3DCREATE_NOWINDOWCHANGES,
                                     &pp,&device);
            halCreateResult=static_cast<std::int32_t>(result);
            bootstrapHAL=SUCCEEDED(result)&&device;
            if(FAILED(result)) {
                // A NULLREF device does not use the adapter/display format.
                // Reusing the fullscreen desktop format fails INVALIDCALL
                // on the user's live KL2 session; UNKNOWN permits bootstrap.
                pp.BackBufferFormat=D3DFMT_UNKNOWN;
                result=d3d->CreateDevice(D3DADAPTER_DEFAULT,D3DDEVTYPE_NULLREF,window,
                                         D3DCREATE_SOFTWARE_VERTEXPROCESSING|D3DCREATE_MULTITHREADED|D3DCREATE_NOWINDOWCHANGES,
                                         &pp,&device);
                nullrefCreateResult=static_cast<std::int32_t>(result);
            }
        }
        if(SUCCEEDED(result)&&device) {
            const HRESULT swapResult=device->GetSwapChain(0,&swapchain);
            swapchainResult=static_cast<std::int32_t>(swapResult);
            // NULLREF intentionally has no swapchain. Its device methods
            // bootstrap discovery of the real game's HAL Present methods.
            if(FAILED(swapResult))Release(swapchain);
        }
    } else if(SUCCEEDED(result))result=E_FAIL;
    void* targets[6]{};
    void* detours[6]{};
    void** originals[6]{};
    unsigned hookCount=0;
    bool created[6]{},queued[6]{};
    if(SUCCEEDED(result)&&device&&swapchain) {
        auto** deviceTable=*reinterpret_cast<void***>(device);
        auto** swapTable=*reinterpret_cast<void***>(swapchain);
        targets[0]=swapTable[kSwapPresentSlot];detours[0]=reinterpret_cast<void*>(&SwapPresentHook);
        originals[0]=reinterpret_cast<void**>(&originalSwapPresent);
        targets[1]=deviceTable[kPresentSlot];detours[1]=reinterpret_cast<void*>(&DevicePresentHook);
        originals[1]=reinterpret_cast<void**>(&originalDevicePresent);
        targets[2]=deviceTable[kResetSlot];detours[2]=reinterpret_cast<void*>(&ResetHook);
        originals[2]=reinterpret_cast<void**>(&originalReset);
        targets[3]=deviceTable[kSetTransformSlot];detours[3]=reinterpret_cast<void*>(&SetTransformHook);
        originals[3]=reinterpret_cast<void**>(&originalSetTransform);
        targets[4]=deviceTable[kSetConstantSlot];detours[4]=reinterpret_cast<void*>(&SetConstantHook);
        originals[4]=reinterpret_cast<void**>(&originalSetConstant);
        hookCount=5;endSceneTrigger=false;
    } else if(SUCCEEDED(result)&&device) {
        auto** deviceTable=*reinterpret_cast<void***>(device);
        targets[0]=deviceTable[kEndSceneSlot];detours[0]=reinterpret_cast<void*>(&EndSceneHook);
        originals[0]=reinterpret_cast<void**>(&originalEndScene);
        targets[1]=deviceTable[kResetSlot];detours[1]=reinterpret_cast<void*>(&ResetHook);
        originals[1]=reinterpret_cast<void**>(&originalReset);
        targets[2]=deviceTable[kSetTransformSlot];detours[2]=reinterpret_cast<void*>(&SetTransformHook);
        originals[2]=reinterpret_cast<void**>(&originalSetTransform);
        targets[3]=deviceTable[kSetConstantSlot];detours[3]=reinterpret_cast<void*>(&SetConstantHook);
        originals[3]=reinterpret_cast<void**>(&originalSetConstant);
        hookCount=4;endSceneTrigger=true;
    } else if(SUCCEEDED(result))result=E_FAIL;
    if(SUCCEEDED(result)&&hookCount&&forceImmediate) {
        targets[hookCount]=(*reinterpret_cast<void***>(d3d))[16];
        detours[hookCount]=reinterpret_cast<void*>(&CreateDeviceHook);
        originals[hookCount]=reinterpret_cast<void**>(&originalCreateDevice);++hookCount;
    }
    if(SUCCEEDED(result)&&hookCount) {
        for(unsigned i=0;i<hookCount;++i) {
            MH_STATUS status=MH_CreateHook(targets[i],detours[i],originals[i]);
            if(status!=MH_OK){result=E_FAIL;installResult=static_cast<std::int32_t>(status);break;}
            created[i]=true;
        }
        if(SUCCEEDED(result)) {
            callback=onFrame;callbackUser=user;boundaryCallback=onBoundary;
            overlayCallback=onOverlay;
            transformCallback=onTransform;transformUser=onTransformUser;
            constantCallback=onConstants;constantUser=onConstantUser;beforeResetCallback=beforeReset;
            for(unsigned i=0;i<hookCount;++i) {
                MH_STATUS status=MH_QueueEnableHook(targets[i]);
                if(status!=MH_OK){result=E_FAIL;installResult=static_cast<std::int32_t>(status);break;}
                queued[i]=true;
            }
            if(SUCCEEDED(result)) {
                MH_STATUS status=MH_ApplyQueued();
                if(status!=MH_OK){result=E_FAIL;installResult=static_cast<std::int32_t>(status);}
            }
        }
        if(FAILED(result)) {
            for(unsigned i=0;i<hookCount;++i) {
                if(created[i]){if(queued[i])MH_DisableHook(targets[i]);MH_RemoveHook(targets[i]);}
                if(originals[i])*originals[i]=nullptr;
            }
            callback=nullptr;callbackUser=nullptr;boundaryCallback=nullptr;
            overlayCallback=nullptr;
            transformCallback=nullptr;transformUser=nullptr;
            constantCallback=nullptr;constantUser=nullptr;beforeResetCallback=nullptr;
        }
    }
    if(SUCCEEDED(result)&&bootstrapHAL&&D3D9ResourceError::requested.load(std::memory_order_relaxed)){
        // Optional transaction failure is diagnostic only. A NULLREF table
        // can have stub/aliased methods, so it waits for a real game device.
        D3D9ResourceError::InstallTable(*reinterpret_cast<void***>(device));
    }
    Release(swapchain);Release(device);Release(d3d);
    if(window)DestroyWindow(window);
    if(registered)UnregisterClassW(className,instance);
    if(FAILED(result)){if(installResult.load()==S_OK)installResult=result;return false;}
    hasSwapHook=hasDeviceHook=!endSceneTrigger.load();hasResetHook=true;
    hasTransformHook=hasConstantHook=true;
    createDeviceHook=originalCreateDevice!=nullptr;
    installResult=S_OK;installed=true;
    return true;
}

void SetEnabled(bool value) {
    const bool next=value&&installed.load();
    if(enabled.exchange(next)&&!next&&pairCallback.load()){
        AcquireSRWLockExclusive(&resourceLock);
        if(const auto retire=retirePair.load())retire();
        Release(pairSwapchain);Release(pairDevice);pairThread=0;
        ReleaseSRWLockExclusive(&resourceLock);
    }
}
void SetForceImmediate(bool value) {forceImmediate=value;}
void SetResourceErrorDiagnostics(bool value){D3D9ResourceError::requested.store(value,std::memory_order_release);}
void SetResourceErrorNativeImage(std::uintptr_t base,std::uint32_t bytes){
    if(D3D9ResourceError::attempted.load())return;
    if(base<0x10000||!bytes||base>UINTPTR_MAX-bytes){base=0;bytes=0;}
    D3D9ResourceError::nativeImage=base;D3D9ResourceError::nativeImageBytes=bytes;
}
ResourceErrorSnapshot SnapshotResourceErrors(){return D3D9ResourceError::CurrentSnapshot();}

void Poll() {
    if(!installed.load())return;
    PollResourceDiagnostics();
    if(!endSceneTrigger.load())return;
    void* swap=pendingSwapPresent.load();
    void* present=pendingDevicePresent.load();
    if(!swap||!present)return;
    const DWORD now=GetTickCount();
    if(lastPromotionTick&&now-lastPromotionTick<500)return;
    lastPromotionTick=now;
    MH_STATUS status=MH_CreateHook(swap,reinterpret_cast<void*>(&SwapPresentHook),
        reinterpret_cast<void**>(&originalSwapPresent));
    if(status!=MH_OK){promotionResult=static_cast<std::int32_t>(status);return;}
    status=MH_CreateHook(present,reinterpret_cast<void*>(&DevicePresentHook),
        reinterpret_cast<void**>(&originalDevicePresent));
    if(status!=MH_OK) {
        MH_RemoveHook(swap);originalSwapPresent=nullptr;
        promotionResult=static_cast<std::int32_t>(status);return;
    }
    status=MH_QueueEnableHook(swap);
    if(status==MH_OK)status=MH_QueueEnableHook(present);
    if(status==MH_OK)status=MH_ApplyQueued();
    if(status!=MH_OK) {
        MH_DisableHook(swap);MH_DisableHook(present);
        MH_RemoveHook(swap);MH_RemoveHook(present);
        originalSwapPresent=nullptr;originalDevicePresent=nullptr;
        promotionResult=static_cast<std::int32_t>(status);return;
    }
    hasSwapHook=hasDeviceHook=true;promotionResult=S_OK;
    endSceneTrigger=false;
}

Dimensions BackbufferDimensions(){return {lastBackbufferWidth.load(),lastBackbufferHeight.load()};}

Stats Snapshot(bool includePacing) {
    Stats stats{};
    stats.installed=installed.load();
    stats.enabled=enabled.load();
    stats.presentHook=hasDeviceHook.load()||hasSwapHook.load();
    stats.resetHook=hasResetHook.load();
    stats.transformHook=hasTransformHook.load();
    stats.constantHook=hasConstantHook.load();
    stats.endSceneTrigger=endSceneTrigger.load();
    stats.halCreateResult=halCreateResult.load();stats.nullrefCreateResult=nullrefCreateResult.load();
    stats.swapchainResult=swapchainResult.load();stats.promotionResult=promotionResult.load();
    stats.endScenes=endScenes.load();
    stats.presents=presents.load();
    stats.swapPresents=swapPresents.load();
    stats.devicePresents=devicePresents.load();
    stats.resets=resets.load();
    stats.resetCalls=resetCalls.load();stats.resetFailures=resetFailures.load();stats.lastResetResult=lastResetResult.load();
    stats.resetWidth=resetWidth.load();stats.resetHeight=resetHeight.load();stats.resetPending=resetPendingDevice.load()!=nullptr;
    stats.captured=captured.load();
    stats.callbackDrops=callbackDrops.load();
    stats.failures=failures.load();
    stats.width=lastWidth.load();
    stats.height=lastHeight.load();
    stats.formatCode=lastFormatCode.load();
    stats.backbufferWidth=lastBackbufferWidth.load();stats.backbufferHeight=lastBackbufferHeight.load();
    stats.forceImmediate=forceImmediate;stats.createDeviceHook=createDeviceHook;
    stats.immediateApplied=immediateApplied;stats.immediateFallbacks=immediateFallbacks;
    stats.presentationKnown=presentationKnown;stats.presentationInterval=presentationInterval;
    stats.backbufferCount=presentationBackbuffers;stats.windowed=presentationWindowed;
    stats.lastCaptureResult=lastCaptureResult.load();
    stats.lastPresentResult=lastPresentResult.load();
    stats.installResult=installResult.load();
    if(includePacing){
        AcquireSRWLockShared(&pacingLock);const auto window=pacing;ReleaseSRWLockShared(&pacingLock);
        stats.pacing=window.Snapshot();
    }
    return stats;
}
}
