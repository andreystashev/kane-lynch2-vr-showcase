#include "profile_timing.hpp"
#include "render_counters_kl2.hpp"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "render_read_kl2.hpp"
#include <d3d9.h>
#include "smg_bolt_draw_kl2.hpp"
#include "MinHook.h"
#include "native_postprocess_kl2.hpp"
#include "native_stereo_outputs_kl2.hpp"
#include "native_postprocess_kl2_math.hpp"
#include "native_renderer_kl2_profile.hpp"
#include "native_render_probe_kl2.hpp"
#include "native_resolution_probe_kl2.hpp"
#include "native_market_probe_kl2.hpp"
#include "native_flare_kl2_math.hpp"
#include "native_smear_kl2_math.hpp"
#include "native_refraction_kl2_math.hpp"
#include "native_hud_trace_kl2.hpp"
#include "profile.hpp"
#include <atomic>
#include <cmath>
#include <cstring>
#include <type_traits>

namespace NativePostprocessKL2 {
namespace {
static_assert(sizeof(void*)==4,"KL2 post-processing is x86 only");
// Native fullscreen helper: backend, screen rectangle, colour, UV rectangle.
// It is cdecl (plain RET, caller adds 0x28), unlike the renderer binders.
using Fullscreen=void(__cdecl*)(void*,float,float,float,float,std::uint32_t,float,float,float,float);
using DrawPrimitive=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*,D3DPRIMITIVETYPE,UINT,UINT);
using DrawIndexed=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*,D3DPRIMITIVETYPE,INT,UINT,UINT,UINT,UINT);
using DrawPrimitiveUP=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*,D3DPRIMITIVETYPE,UINT,const void*,UINT);
using DrawIndexedUP=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*,D3DPRIMITIVETYPE,UINT,UINT,UINT,const void*,D3DFORMAT,const void*,UINT);
using StretchRect=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*,IDirect3DSurface9*,const RECT*,IDirect3DSurface9*,const RECT*,D3DTEXTUREFILTERTYPE);
template<class> struct ComMethod;
template<class C,class Result,class... Args> struct ComMethod<Result(STDMETHODCALLTYPE C::*)(Args...)> {
    using Free=Result(STDMETHODCALLTYPE*)(C*,Args...);
};
template<class C,class Result,class... Args> struct ComMethod<Result(STDMETHODCALLTYPE C::*)(Args...) noexcept>:
    ComMethod<Result(STDMETHODCALLTYPE C::*)(Args...)> {};
static_assert(std::is_same<DrawPrimitive,ComMethod<decltype(&IDirect3DDevice9::DrawPrimitive)>::Free>::value,"native DrawPrimitive ABI");
static_assert(std::is_same<DrawIndexed,ComMethod<decltype(&IDirect3DDevice9::DrawIndexedPrimitive)>::Free>::value,"native DrawIndexedPrimitive ABI");
static_assert(std::is_same<DrawPrimitiveUP,ComMethod<decltype(&IDirect3DDevice9::DrawPrimitiveUP)>::Free>::value,"native DrawPrimitiveUP ABI");
static_assert(std::is_same<DrawIndexedUP,ComMethod<decltype(&IDirect3DDevice9::DrawIndexedPrimitiveUP)>::Free>::value,"native DrawIndexedPrimitiveUP ABI");
Fullscreen originalFullscreen=nullptr;
DrawPrimitive originalDrawPrimitive=nullptr;
DrawIndexed originalDrawIndexed=nullptr;
DrawPrimitiveUP originalDrawPrimitiveUP=nullptr;
DrawIndexedUP originalDrawIndexedUP=nullptr;
StretchRect originalStretchRect=nullptr;
std::atomic<void*> stretchOutputTarget{nullptr};
std::atomic<OutputCallback> outputCallback{nullptr};
std::atomic<std::uint64_t> outputHookFailures{0},outputObserved{0},outputAccepted{0},outputRejected{0};
std::atomic<std::uint32_t> outputWidth{0},outputHeight{0};
std::atomic<std::int32_t> outputRectangle[4]{};
IsStereoScene stereoScene=nullptr;
IsStereoScene stereoCandidate=nullptr;
LogCallback logger=nullptr;
std::uintptr_t image=0;
std::atomic<bool> installed{false};
std::atomic<ProvideEffectEye> effectEye{nullptr};
std::atomic<bool> levelLightStreaks{false};
std::atomic<ProvideEffectProjection> effectProjection{nullptr};
std::array<std::atomic<std::uint64_t>,3> flareFamilies{};std::atomic<std::uint64_t> flareGeometryLevelled{0};
struct FlareUP {const void** data=nullptr;UINT vertices=0,stride=0,api=0,primitives=0;std::uintptr_t caller=0;};
thread_local FlareUP flareUP;
constexpr unsigned kColourUnlockReturn=0x500535,kColourDrawReturn=0x500592;
constexpr unsigned kStreakUnlockReturn=0x1705BE,kStreakDrawReturn=0x170607,kStockDrawWrapperReturn=0x1C560D;
using FlareUnlock=HRESULT(__thiscall*)(void*);
FlareUnlock originalFlareUnlock=nullptr;
bool streakWriterQualified=false;
thread_local NativePostprocessKL2Math::Pass bufferedFlareLevelled=NativePostprocessKL2Math::Pass::Other;
std::atomic<std::uint64_t> flareMatched{0},flareLevelled{0},flareRejected{0};
std::atomic<std::uint64_t> refractionMatched{0},refractionFixed{0},refractionRejected{0};
IDirect3DPixelShader9* refractionShader=nullptr;std::uintptr_t refractionDevice=0;bool refractionAttempted=false;
std::array<IDirect3DPixelShader9*,2> smearShaders{};
bool smearShadersAttempted=false;
std::atomic<std::uint32_t> smearGeneration{0};
std::atomic<std::uint64_t> smearGatherLevelled{0},smearFinalLevelled{0},smearLevelRejected{0};
struct SmearScan {
    IDirect3DDevice9* device=nullptr;
    std::uintptr_t texture=0;
    unsigned width=0,budget=0;
    std::uint32_t tick=0,generation=0;
    NativeSmearKL2Math::Coordinates coordinates{};
    std::array<std::uintptr_t,2> filtered{};
};
thread_local SmearScan smearScan;
std::array<IDirect3DPixelShader9*,3> flareShaders{};std::uintptr_t flareDevice=0;std::array<bool,3> flareAttempts{};
std::atomic<std::uint64_t> calls{0},historySkipped{0},rejected{0},restoreFailures{0};
std::atomic<std::uint64_t> inactive{0},backendRejected{0},shaderRejected{0},textureRejected{0},constantRejected{0},setupRejected{0};
std::atomic<std::uint32_t> lastShaderBytes{0};
std::atomic<std::uint64_t> lensCalls{0},finalLensNeutralized{0},smearLensNeutralized{0},lensIdentity{0};
std::atomic<std::uint64_t> lensInactive{0},lensRejected{0},lensBackendRejected{0},lensShaderRejected{0};
std::atomic<std::uint64_t> lensConstantRejected{0},lensSetupRejected{0},lensRestoreFailures{0};
std::atomic<std::uint32_t> lastLensShaderBytes{0};
std::atomic<float> finalLensOriginalZW[2]{},smearLensOriginalZW[2]{};
std::atomic<bool> deviceHooksInstalled{false};
std::atomic<std::uintptr_t> observedDevice{0};
std::atomic<std::uint64_t> deviceHookAttempts{0},deviceHookFailures{0},deviceObserveRejected{0};
std::atomic<std::uint64_t> deviceNestedDraws{0},deviceInactive{0},deviceBackendRejected{0};
std::atomic<std::uint64_t> deviceNoShader{0},deviceShaderErrors{0};
std::atomic<bool> fastPath{true};
std::atomic<std::uint64_t> backendChecks{0};
std::atomic<std::uint64_t> deviceFinalMatched{0},deviceSmearMatched{0},deviceHistoryMatched{0};
std::atomic<std::uint64_t> deviceCensorMatched{0},deviceCensorNeutralized{0};
std::atomic<float> censorOriginalYZ[2]{};
std::atomic<std::uint64_t> deviceFinalNeutralized{0},deviceSmearNeutralized{0},deviceHistorySkipped{0},deviceLensIdentity{0};
std::atomic<std::uint64_t> deviceConstantRejected{0},deviceTextureRejected{0},deviceSetupRejected{0},deviceRestoreFailures{0};
std::atomic<std::uint64_t> shaderCacheMisses{0},shaderCacheEvictions{0},shaderCacheClears{0};
std::atomic<std::uint32_t> lastDeviceShaderBytes{0};
std::atomic<std::uint64_t> lastDeviceShaderFingerprint{0};
std::atomic_flag deviceInstallBusy=ATOMIC_FLAG_INIT;
DWORD lastHookAttempt=0; // protected by deviceInstallBusy
void* deviceTargets[4]{};
constexpr std::uintptr_t kFullscreenRva=0x486C10;
using namespace NativePostprocessKL2Math;
thread_local bool insideDraw=false;
struct ShaderRefs {
    using Identity=IDirect3DPixelShader9*;
    void Retain(Identity shader){shader->AddRef();}
    void Release(Identity shader){shader->Release();}
} shaderRefs;
// The road scene uses more than 64 live shaders: the old LRU reclassified
// ~146 shaders per source frame. Keep a bounded working set, with the same
// retained COM identities and device/reset epoch checks.
ShaderCache<ShaderRefs,512> shaderCache(shaderRefs);
// Fullscreen draws run inside the correction scope, bypassing DeviceShader.
// Retain only shaders that passed the exact caller-specific bytecode check.
ShaderCache<ShaderRefs,8> fullscreenShaders(shaderRefs);
std::atomic<bool> fullscreenMismatch{false};
SRWLOCK shaderCacheLock=SRWLOCK_INIT;
std::uint32_t unknownShaderSizes[16]{};
std::uint64_t unknownShaderSizeCounts[16]{},unknownShaderSizeOverflow=0;

template<class T> bool Read(std::uintptr_t at,T& value) {
    return RenderReadKL2::Read(RenderReadKL2::Scene,at,&value,sizeof(value));
}
bool Match(std::uintptr_t rva,const unsigned char* expected,std::size_t size) {
    unsigned char actual[64]{};SIZE_T got=0;
    return size<=sizeof(actual)&&ReadProcessMemory(GetCurrentProcess(),
        reinterpret_cast<const void*>(image+rva),actual,size,&got)&&got==size&&
        !std::memcmp(actual,expected,size);
}
bool ExactShader(IDirect3DDevice9* device,Pass pass) {
    IDirect3DPixelShader9* shader=nullptr;
    if(FAILED(device->GetPixelShader(&shader))||!shader)return false;
    struct Release {IDirect3DPixelShader9* shader;~Release(){shader->Release();}} release{shader};
    auto& queue=RenderReadKL2::window;
    const auto address=reinterpret_cast<std::uintptr_t>(device);
    const bool use=RenderReadKL2::Consumer::depth==1&&(queue.queue&RenderReadKL2::Lens)&&
        !fullscreenMismatch.load(std::memory_order_relaxed)&&!NativeRenderProbeKL2::WantPixel();
    std::uint64_t epoch=0;
    ShaderClass cached{};
    bool hit=false;
    if(use){
        AcquireSRWLockExclusive(&shaderCacheLock);
        epoch=fullscreenShaders.Epoch();
        hit=fullscreenShaders.Find(address,shader,cached)&&cached.pass==pass;
        ReleaseSRWLockExclusive(&shaderCacheLock);
        if(hit){
            ++queue.counts.lenses;
            if(!(queue.queue&RenderReadKL2::QueueVerify)){
                if(pass==Pass::MovementHistory)lastShaderBytes=cached.bytes;else lastLensShaderBytes=cached.bytes;
                return true;
            }
        }
    }
    UINT size=0;
    const auto result=shader->GetFunction(nullptr,&size);
    if(pass==Pass::MovementHistory)lastShaderBytes=size;else lastLensShaderBytes=size;
    const auto expected=ShaderBytes(pass);
    if(FAILED(result)||!expected||size<8||size>kMaximumShaderBytes||size%4)return false;
    const auto originalSize=size;unsigned char code[kMaximumShaderBytes];
    if(FAILED(shader->GetFunction(code,&size))||size!=originalSize)return false;
    NativeRenderProbeKL2::CapturePixel(device,code,size,static_cast<unsigned>(pass));
    const bool exact=ClassifyBytes(code,size,reinterpret_cast<const void*>(image+ShaderRva(pass)),pass)==pass;
    if(hit){
        ++queue.counts.lensChecked;
        if(!exact||size!=cached.bytes){
            ++queue.counts.lensMismatch;
            fullscreenMismatch.store(true,std::memory_order_relaxed);
        }
    }else if(use&&exact){
        bool evicted=false;
        AcquireSRWLockExclusive(&shaderCacheLock);
        fullscreenShaders.Put(address,epoch,shader,{pass,size,0},evicted);
        ReleaseSRWLockExclusive(&shaderCacheLock);
    }
    return exact;
}

bool BackendDevice(IDirect3DDevice9* device) {
    ++backendChecks;
    std::uint32_t backend=0,nativeDevice=0;
    return device&&image&&Read(image+NativeRendererKL2Profile::BackendRva,backend)&&backend&&
        Read(backend+4,nativeDevice)&&nativeDevice==reinterpret_cast<std::uintptr_t>(device);
}
bool PublishOutput(IDirect3DDevice9* device,IDirect3DSurface9* source,const RECT* sourceRect,
                   IDirect3DSurface9* destination,const RECT* destinationRect,HRESULT result){
    const auto callback=outputCallback.load(std::memory_order_acquire);if(!callback)return false;
    ++outputObserved;
    const auto reject=[](){++outputRejected;return false;};
    if(result!=D3D_OK||!device||!source||!destination||!stereoScene||!stereoScene()||
       observedDevice.load()!=reinterpret_cast<std::uintptr_t>(device)||!BackendDevice(device))return reject();
    D3DSURFACE_DESC sourceDesc{},destinationDesc{};
    if(FAILED(source->GetDesc(&sourceDesc))||FAILED(destination->GetDesc(&destinationDesc))||
       !sourceDesc.Width||!sourceDesc.Height||!destinationDesc.Width||!destinationDesc.Height||
       sourceDesc.Width>INT32_MAX||sourceDesc.Height>INT32_MAX||destinationDesc.Width>INT32_MAX||destinationDesc.Height>INT32_MAX)return reject();
    RECT from{0,0,LONG(sourceDesc.Width),LONG(sourceDesc.Height)},to{0,0,LONG(destinationDesc.Width),LONG(destinationDesc.Height)};
    SIZE_T got=0;
    if(sourceRect&&(!ReadProcessMemory(GetCurrentProcess(),sourceRect,&from,sizeof(from),&got)||got!=sizeof(from)))return reject();
    if(destinationRect&&(!ReadProcessMemory(GetCurrentProcess(),destinationRect,&to,sizeof(to),&got)||got!=sizeof(to)))return reject();
    if(from.left||from.top||from.right!=LONG(sourceDesc.Width)||from.bottom!=LONG(sourceDesc.Height)||
       to.left<0||to.top<0||to.right<=to.left||to.bottom<=to.top||to.right>LONG(destinationDesc.Width)||to.bottom>LONG(destinationDesc.Height))return reject();
    IDirect3DSurface9* backbuffer=nullptr;
    if(FAILED(device->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,&backbuffer))||!backbuffer){if(backbuffer)backbuffer->Release();return reject();}
    bool same=backbuffer==destination;
    if(!same){
        const IID unknownIdentity{0,0,0,{0xc0,0,0,0,0,0,0,0x46}};
        IUnknown* actualIdentity=nullptr;IUnknown* destinationIdentity=nullptr;
        const auto actualResult=backbuffer->QueryInterface(unknownIdentity,reinterpret_cast<void**>(&actualIdentity));
        const auto destinationResult=destination->QueryInterface(unknownIdentity,reinterpret_cast<void**>(&destinationIdentity));
        same=SUCCEEDED(actualResult)&&SUCCEEDED(destinationResult)&&actualIdentity&&actualIdentity==destinationIdentity;
        if(actualIdentity)actualIdentity->Release();if(destinationIdentity)destinationIdentity->Release();
    }
    backbuffer->Release();if(!same)return reject();
    Output output{destinationDesc.Width,destinationDesc.Height,{to.left,to.top,to.right,to.bottom}};
    outputWidth=output.width;outputHeight=output.height;
    outputRectangle[0]=to.left;outputRectangle[1]=to.top;outputRectangle[2]=to.right;outputRectangle[3]=to.bottom;
    ++outputAccepted;callback(output);return true;
}
HRESULT STDMETHODCALLTYPE StretchOutputHook(IDirect3DDevice9* device,IDirect3DSurface9* source,const RECT* sourceRect,
        IDirect3DSurface9* destination,const RECT* destinationRect,D3DTEXTUREFILTERTYPE filter){
    const auto result=originalStretchRect(device,source,sourceRect,destination,destinationRect,filter);
    if(reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))!=image+0x30AD87)return result;
    const DWORD error=GetLastError();
    if((outputCallback.load(std::memory_order_acquire)||NativeRenderProbeKL2::enabled.load(std::memory_order_relaxed))&&
       observedDevice.load()==reinterpret_cast<std::uintptr_t>(device)){
        // The separately qualified native wrapper has no frame/local storage:
        // six D3D arguments lie between its return and this hook's return.
        // Read the outer caller safely; a different wrapper/caller is ignored.
        std::uint32_t caller=0;
        if(Read(reinterpret_cast<std::uintptr_t>(__builtin_frame_address(0))+32,caller)&&caller==image+0x11084&&BackendDevice(device)){
            PublishOutput(device,source,sourceRect,destination,destinationRect,result);
            NativeRenderProbeKL2::CaptureBlit(source,sourceRect,destination,destinationRect,filter,result,0x11084);
        }
    }
    SetLastError(error);return result;
}
void ObserveStretchOutput(std::uint32_t table){
    if(!outputCallback.load(std::memory_order_acquire)&&!NativeRenderProbeKL2::enabled.load(std::memory_order_relaxed))return;
    const unsigned char wrapper[]={0x8b,0x54,0x24,0x14,0x8b,0x41,0x04,0x8b,0x08,0x52,0x8b,0x54,0x24,0x14,0x52,
        0x8b,0x54,0x24,0x14,0x52,0x8b,0x54,0x24,0x14,0x52,0x8b,0x54,0x24,0x14,0x52,0x50,0x8b,0x81,0x88,0,0,0,0xff,0xd0,0xc2,0x14,0};
    std::uint32_t address=0;
    if(!Match(0x30AD60,wrapper,sizeof(wrapper))||!Read(table+34*4,address)||!address)return;
    auto* target=reinterpret_cast<void*>(address);
    if(stretchOutputTarget)return; // Different backend implementations need another process.
    if(MH_CreateHook(target,reinterpret_cast<void*>(&StretchOutputHook),reinterpret_cast<void**>(&originalStretchRect))!=MH_OK){++outputHookFailures;return;}
    if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);originalStretchRect=nullptr;++outputHookFailures;return;}
    stretchOutputTarget=target;
    if(logger)logger("KL2 native final output observer armed: qualified backbuffer rectangle callback; optional bounded RenderProbe evidence.");
}

// Keep the bytecode workspaces off the stack on ordinary cache hits.
__declspec(noinline) void ProbeCachedPixel(IDirect3DDevice9* device,IDirect3DPixelShader9* shader,ShaderClass value){
    if(!NativeRenderProbeKL2::WantPixel()||value.bytes<8||value.bytes>NativeRenderProbeKL2::PixelMaximumBytes||
       NativeRenderProbeKL2::HavePixel(value.fingerprint,value.bytes))return;
    unsigned char code[NativeRenderProbeKL2::PixelMaximumBytes];UINT bytes=sizeof code;
    if(SUCCEEDED(shader->GetFunction(code,&bytes)))NativeRenderProbeKL2::CapturePixel(device,code,bytes);
}

__declspec(noinline) bool ClassifyDeviceShader(IDirect3DDevice9* device,IDirect3DPixelShader9* shader,std::uint64_t epoch,ShaderClass& value){
    const auto address=reinterpret_cast<std::uintptr_t>(device);
    ++shaderCacheMisses;
    UINT size=0;
    if(FAILED(shader->GetFunction(nullptr,&size))){++deviceShaderErrors;return false;}
    value.bytes=size;
    if(size>=8&&size<=kMaximumShaderBytes&&size%4==0) {
        unsigned char code[kMaximumShaderBytes];
        if(FAILED(shader->GetFunction(code,&size))||size!=value.bytes){++deviceShaderErrors;return false;}
        NativeRenderProbeKL2::CapturePixel(device,code,size);
        value.fingerprint=Fingerprint(code,size);
        for(const auto candidate:{Pass::MovementHistory,Pass::FinalLens,Pass::SmearLens,Pass::CensorLens,Pass::Flare,Pass::FlareAlpha,Pass::FlareColour})
            if(ClassifyBytes(code,size,reinterpret_cast<const void*>(image+ShaderRva(candidate)),candidate)==candidate){
                value.pass=candidate;break;
            }
        if(value.pass==Pass::Other&&NativeRefractionKL2Math::Known(code,size))value.pass=Pass::WindowRefraction;
    }
    AcquireSRWLockExclusive(&shaderCacheLock);
    bool evicted=false;
    const bool stored=shaderCache.Put(address,epoch,shader,value,evicted);
    if(stored) {
        if(evicted)++shaderCacheEvictions;
        if(value.pass==Pass::Other) {
            unsigned slot=16;
            for(unsigned n=0;n<16;++n)if(unknownShaderSizeCounts[n]&&unknownShaderSizes[n]==value.bytes){slot=n;break;}
            if(slot==16)for(unsigned n=0;n<16;++n)if(!unknownShaderSizeCounts[n]){slot=n;break;}
            if(slot<16){unknownShaderSizes[slot]=value.bytes;++unknownShaderSizeCounts[slot];}
            else ++unknownShaderSizeOverflow;
        }
    }
    ReleaseSRWLockExclusive(&shaderCacheLock);
    return stored;
}

// GetPixelShader returns a temporary reference. The bounded cache retains its
// own reference only after complete bytecode classification; no pointer reuse.
ShaderClass DeviceShader(IDirect3DDevice9* device,std::uint64_t& classifiedEpoch) {
    ProfileTiming::Scope measure(ProfileTiming::ShaderLookup);
    IDirect3DPixelShader9* shader=nullptr;
    const HRESULT get=device->GetPixelShader(&shader);
    struct Release {IDirect3DPixelShader9* shader;~Release(){if(shader)shader->Release();}} release{shader};
    if(FAILED(get)){++deviceShaderErrors;return {};}
    if(!shader){++deviceNoShader;return {};}
    const auto address=reinterpret_cast<std::uintptr_t>(device);
    const auto key=reinterpret_cast<std::uintptr_t>(shader);
    thread_local OrdinaryShaders ordinary;
    ShaderClass value;
    bool found=ordinary.Find(address,key,shaderCache.Revision(),value);
    if(!found){
        AcquireSRWLockExclusive(&shaderCacheLock);
        found=shaderCache.Find(address,shader,value);
        classifiedEpoch=shaderCache.Epoch();
        if(found)ordinary.Remember(address,key,shaderCache.Revision(),value);
        ReleaseSRWLockExclusive(&shaderCacheLock);
    }
    if(found){
        RenderCountersKL2::Increment(RenderCountersKL2::ShaderHit);
        if(NativeRenderProbeKL2::windowPixels.load(std::memory_order_relaxed))ProbeCachedPixel(device,shader,value);
    }else if(!ClassifyDeviceShader(device,shader,classifiedEpoch,value))return {};
    lastDeviceShaderBytes.store(value.bytes,std::memory_order_relaxed);
    lastDeviceShaderFingerprint.store(value.fingerprint,std::memory_order_relaxed);
    return value;
}

struct LensAccess {
    IDirect3DDevice9* device;
    bool actualDevice=false;
    bool censor=false;
    bool Read(float (&value)[4]){
        float raw[4];if(FAILED(device->GetPixelShaderConstantF(censor?1:0,raw,1)))return false;
        // LensConstants clears abstract zw. The actual live texCensor pass
        // uses c1.yz; preserve c1.x saturation and c1.w bit for bit.
        if(censor){value[0]=raw[0];value[1]=raw[3];value[2]=raw[1];value[3]=raw[2];}
        else std::memcpy(value,raw,sizeof(raw));return true;
    }
    bool Write(const float (&value)[4]){
        float raw[4];if(censor){raw[0]=value[0];raw[1]=value[2];raw[2]=value[3];raw[3]=value[1];}
        else std::memcpy(raw,value,sizeof(raw));
        return SUCCEEDED(device->SetPixelShaderConstantF(censor?1:0,raw,1));
    }
    void RestoreFailed(){if(actualDevice)++deviceRestoreFailures;else ++lensRestoreFailures;}
};

struct HistoryAccess {
    using Texture=IDirect3DBaseTexture9*;
    IDirect3DDevice9* device;bool actualDevice=false;
    bool ReadTexture(unsigned slot,Texture& value){return SUCCEEDED(device->GetTexture(slot,&value));}
    bool ValidTexture(Texture value){return value->GetType()==D3DRTYPE_TEXTURE;}
    bool ReadConstants(float (&value)[4]){return SUCCEEDED(device->GetPixelShaderConstantF(1,value,1));}
    bool WriteConstants(const float (&value)[4]){return SUCCEEDED(device->SetPixelShaderConstantF(1,value,1));}
    bool WriteTexture(unsigned slot,Texture value){return SUCCEEDED(device->SetTexture(slot,value));}
    void Release(Texture value){value->Release();}
    void RestoreFailed(){if(actualDevice)++deviceRestoreFailures;else ++restoreFailures;}
};

IDirect3DPixelShader9* LevelFlareShader(IDirect3DDevice9* device,Pass pass=Pass::Flare){
    const unsigned index=pass==Pass::FlareAlpha?1:pass==Pass::FlareColour?2:0;
    AcquireSRWLockExclusive(&shaderCacheLock);
    if(flareDevice==reinterpret_cast<std::uintptr_t>(device)&&flareShaders[index]){flareShaders[index]->AddRef();auto* result=flareShaders[index];ReleaseSRWLockExclusive(&shaderCacheLock);return result;}
    if(flareAttempts[index]){ReleaseSRWLockExclusive(&shaderCacheLock);return nullptr;}
    flareAttempts[index]=true;flareDevice=reinterpret_cast<std::uintptr_t>(device);const auto epoch=shaderCache.Epoch();ReleaseSRWLockExclusive(&shaderCacheLock);
    std::vector<std::uint32_t> words;IDirect3DPixelShader9* created=nullptr;
    const auto* code=reinterpret_cast<const void*>(image+ShaderRva(pass));const auto bytes=ShaderBytes(pass);
    const bool patched=pass==Pass::Flare?NativeFlareKL2Math::Patch(code,bytes,words):NativeFlareKL2Math::PatchAtlas(code,bytes,pass==Pass::FlareAlpha?1:0,words);
    if(!patched||FAILED(device->CreatePixelShader(reinterpret_cast<const DWORD*>(words.data()),&created)))return nullptr;
    AcquireSRWLockExclusive(&shaderCacheLock);
    if(shaderCache.Epoch()!=epoch||shaderCache.Device()!=reinterpret_cast<std::uintptr_t>(device)){ReleaseSRWLockExclusive(&shaderCacheLock);created->Release();return nullptr;}
    flareShaders[index]=created;created->AddRef();ReleaseSRWLockExclusive(&shaderCacheLock);return created;
}
bool RotateFlareQuad(IDirect3DDevice9* device,const NativeCameraMath::CameraPose& eye,const float* rotation,unsigned char* data,UINT vertices,UINT stride){
    D3DVIEWPORT9 viewport{};if(FAILED(device->GetViewport(&viewport))||!viewport.Width||!viewport.Height)return false;
    float px=1,py=1,p[16]{};if(const auto provider=effectProjection.load(std::memory_order_relaxed)){
        if(!provider(p)||!std::isfinite(p[0])||!std::isfinite(p[5])||p[0]<=.01f||p[5]<=.01f)return false;px=p[0];py=p[5];}
    float cx=0,cy=0;
    for(unsigned i=0;i<vertices;++i){float v[4];std::memcpy(v,data+i*stride,sizeof v);
        for(float value:v)if(!std::isfinite(value))return false;if(v[3]<=0||v[2]<0||v[2]>1||std::fabs(v[0])>viewport.Width*8||std::fabs(v[1])>viewport.Height*8)return false;cx+=v[0];cy+=v[1];}
    cx/=vertices;cy/=vertices;
    const float ratio=float(viewport.Width)*px/(viewport.Height*py);
    float cosine=rotation[0],sine=rotation[1];
    const float nx=2*(cx+.5f-viewport.X)/viewport.Width-1,ny=1-2*(cy+.5f-viewport.Y)/viewport.Height;
    NativeFlareKL2Math::ProjectedUp(eye,p,nx,ny,cosine,sine);
    for(unsigned i=0;i<vertices;++i){float xy[2];std::memcpy(xy,data+i*stride,sizeof xy);const float x=xy[0]-cx,y=xy[1]-cy;
        xy[0]=cx+cosine*x-sine*y*ratio;xy[1]=cy+sine*x/ratio+cosine*y;std::memcpy(data+i*stride,xy,sizeof xy);}
    return true;
}
bool LevelFlareQuad(IDirect3DDevice9* device,const NativeCameraMath::CameraPose& eye,const float* rotation,std::array<unsigned char,1536>& copy){
    if(!flareUP.data||!*flareUP.data||flareUP.primitives!=2||(flareUP.vertices!=4&&flareUP.vertices!=6)||flareUP.stride<16||flareUP.stride>256)return false;
    DWORD fvf=0;IDirect3DVertexShader9* vs=nullptr;
    if(FAILED(device->GetVertexShader(&vs)))return false;if(vs){vs->Release();return false;}
    if(FAILED(device->GetFVF(&fvf))||(fvf&D3DFVF_POSITION_MASK)!=D3DFVF_XYZRHW)return false;
    std::memcpy(copy.data(),*flareUP.data,flareUP.vertices*flareUP.stride);
    return RotateFlareQuad(device,eye,rotation,copy.data(),flareUP.vertices,flareUP.stride);
}
HRESULT __fastcall FlareUnlockHook(void* buffer,void*){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    const bool colour=caller==image+kColourUnlockReturn;
    const bool streak=streakWriterQualified&&caller==image+kStreakUnlockReturn;
    if(colour||streak){
        bufferedFlareLevelled=Pass::Other;
        const auto provide=effectEye.load(std::memory_order_relaxed);
        auto* device=reinterpret_cast<IDirect3DDevice9*>(observedDevice.load());
        NativeCameraMath::CameraPose eye;float rotation[8]{};
        std::uint32_t owner=0;
        if(levelLightStreaks.load(std::memory_order_relaxed)&&device&&provide&&stereoScene&&stereoScene()&&BackendDevice(device)&&
           Read(image+(colour?0xB645C8:0xB645CC),owner)&&owner==reinterpret_cast<std::uintptr_t>(buffer)&&provide(eye)&&
           NativeFlareKL2Math::Constants(eye,rotation)&&(std::fabs(rotation[1])>=.0001f||std::fabs(eye.basis.forward.y)>=.0001f||rotation[0]<0)){
            // Both pinned writers keep the mapped pointer in the first stack
            // local. Modify just the XY of their four newly generated vertices.
            const UINT stride=colour?36:44;
            std::uint32_t mapped=0;std::array<unsigned char,4*44> quad{};SIZE_T copied=0;
            if(Read(reinterpret_cast<std::uintptr_t>(__builtin_frame_address(0))+8,mapped)&&mapped&&
               ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(mapped),quad.data(),4*stride,&copied)&&copied==4*stride&&
               RotateFlareQuad(device,eye,rotation,quad.data(),4,stride)){
                for(unsigned i=0;i<4;++i)std::memcpy(reinterpret_cast<void*>(mapped+i*stride),quad.data()+i*stride,2*sizeof(float));
                bufferedFlareLevelled=colour?Pass::FlareColour:Pass::Flare;
            }
        }
    }
    const auto result=originalFlareUnlock(buffer);if(FAILED(result)&&(colour||streak))bufferedFlareLevelled=Pass::Other;return result;
}
template<class Draw> HRESULT LevelFlare(IDirect3DDevice9* device,Draw draw,Pass pass=Pass::Flare){
    ++flareMatched;NativeCameraMath::CameraPose eye;float values[8]{},saved[8]{};IDirect3DPixelShader9* original=nullptr;
    ++flareFamilies[pass==Pass::FlareAlpha?1:pass==Pass::FlareColour?2:0];
    if(pass==bufferedFlareLevelled&&
       ((pass==Pass::FlareColour&&flareUP.caller==image+kColourDrawReturn)||(pass==Pass::Flare&&flareUP.caller==image+kStreakDrawReturn))){
        bufferedFlareLevelled=Pass::Other;++flareGeometryLevelled;++flareLevelled;return draw();
    }
    if(NativeHudTraceKL2::enabled.load(std::memory_order_relaxed)){
        static std::atomic<unsigned> sampled{0};const unsigned family=pass==Pass::FlareAlpha?1:pass==Pass::FlareColour?2:0,bit=1u<<family;
        if(!(sampled.fetch_or(bit)&bit)){DWORD fvf=0;device->GetFVF(&fvf);NativeHudTraceKL2::Record(6,family,fvf,flareUP.api,flareUP.vertices,flareUP.primitives,unsigned(flareUP.caller-image));}
    }
    const auto provider=effectEye.load(std::memory_order_relaxed);
    if(!provider||!provider(eye)||!NativeFlareKL2Math::Constants(eye,values)){++flareRejected;return draw();}
    const bool roll=std::fabs(values[1])>=.0001f||values[0]<.9999f;
    if(!roll&&std::fabs(eye.basis.forward.y)<.0001f)return draw();
    // Private shader diagnosis: retain the actual vertex program of each
    // flare family once, alongside the bounded pixel-program evidence.
    if(NativeRenderProbeKL2::windowPixels.load(std::memory_order_relaxed)){
        static std::atomic<unsigned> captured{0};const unsigned family=pass==Pass::FlareAlpha?1:pass==Pass::FlareColour?2:0,bit=1u<<family;
        if(!(captured.fetch_or(bit)&bit)){IDirect3DVertexShader9* vs=nullptr;
            if(SUCCEEDED(device->GetVertexShader(&vs))&&vs){DWORD code[1024];UINT bytes=0;
                if(SUCCEEDED(vs->GetFunction(nullptr,&bytes))&&bytes>=8&&bytes<=sizeof code&&SUCCEEDED(vs->GetFunction(code,&bytes)))NativeRenderProbeKL2::CapturePixel(device,code,bytes,0xF100+family);vs->Release();}}
    }
    std::array<unsigned char,1536> geometry;
    if(pass!=Pass::Flare&&LevelFlareQuad(device,eye,values,geometry)){
        struct RestoreData{const void** target;const void* old;~RestoreData(){*target=old;}} restore{flareUP.data,*flareUP.data};
        *flareUP.data=geometry.data();++flareGeometryLevelled;++flareLevelled;return draw();
    }
    if(!roll)return draw();
    if(FAILED(device->GetPixelShader(&original))||!original||FAILED(device->GetPixelShaderConstantF(6,saved,2))){if(original)original->Release();++flareRejected;return draw();}
    auto* replacement=LevelFlareShader(device,pass);if(!replacement){original->Release();++flareRejected;return draw();}
    struct Restore{IDirect3DDevice9* device;IDirect3DPixelShader9* original;IDirect3DPixelShader9* replacement;float* saved;
        ~Restore(){if(FAILED(device->SetPixelShader(original)))++deviceRestoreFailures;if(FAILED(device->SetPixelShaderConstantF(6,saved,2)))++deviceRestoreFailures;original->Release();replacement->Release();}} restore{device,original,replacement,saved};
    if(FAILED(device->SetPixelShaderConstantF(6,values,2))||FAILED(device->SetPixelShader(replacement))){++flareRejected;
        device->SetPixelShader(original);device->SetPixelShaderConstantF(6,saved,2);return draw();}
    ++flareLevelled;return draw();
}
IDirect3DPixelShader9* RefractionShader(IDirect3DDevice9* device,IDirect3DPixelShader9* original){
    AcquireSRWLockExclusive(&shaderCacheLock);
    if(refractionDevice==reinterpret_cast<std::uintptr_t>(device)&&refractionShader){refractionShader->AddRef();auto* result=refractionShader;ReleaseSRWLockExclusive(&shaderCacheLock);return result;}
    if(refractionAttempted){ReleaseSRWLockExclusive(&shaderCacheLock);return nullptr;}
    refractionAttempted=true;refractionDevice=reinterpret_cast<std::uintptr_t>(device);const auto epoch=shaderCache.Epoch();ReleaseSRWLockExclusive(&shaderCacheLock);
    DWORD code[1024];UINT bytes=sizeof code;std::vector<std::uint32_t> words;IDirect3DPixelShader9* created=nullptr;
    if(FAILED(original->GetFunction(code,&bytes))||!NativeRefractionKL2Math::Patch(code,bytes,words)||FAILED(device->CreatePixelShader(reinterpret_cast<const DWORD*>(words.data()),&created)))return nullptr;
    AcquireSRWLockExclusive(&shaderCacheLock);
    if(shaderCache.Epoch()!=epoch||shaderCache.Device()!=reinterpret_cast<std::uintptr_t>(device)){ReleaseSRWLockExclusive(&shaderCacheLock);created->Release();return nullptr;}
    refractionShader=created;created->AddRef();ReleaseSRWLockExclusive(&shaderCacheLock);return created;
}
template<class Draw> HRESULT CorrectRefraction(IDirect3DDevice9* device,Draw draw){
    ++refractionMatched;D3DVIEWPORT9 viewport{};float saved[4]{};IDirect3DPixelShader9* original=nullptr;
    if(FAILED(device->GetViewport(&viewport))||!viewport.Width||!viewport.Height||FAILED(device->GetPixelShader(&original))||!original||FAILED(device->GetPixelShaderConstantF(8,saved,1))){if(original)original->Release();++refractionRejected;return draw();}
    auto* replacement=RefractionShader(device,original);if(!replacement){original->Release();++refractionRejected;return draw();}
    struct Restore{IDirect3DDevice9* d;IDirect3DPixelShader9* ps;IDirect3DPixelShader9* replacement;float* c;
        ~Restore(){if(FAILED(d->SetPixelShader(ps)))++deviceRestoreFailures;if(FAILED(d->SetPixelShaderConstantF(8,c,1)))++deviceRestoreFailures;ps->Release();replacement->Release();}} restore{device,original,replacement,saved};
    const float values[]={1.f/viewport.Width,1.f/viewport.Height,(.5f-float(viewport.X))/viewport.Width,(.5f-float(viewport.Y))/viewport.Height};
    if(FAILED(device->SetPixelShaderConstantF(8,values,1))||FAILED(device->SetPixelShader(replacement))){++refractionRejected;device->SetPixelShader(original);device->SetPixelShaderConstantF(8,saved,1);return draw();}
    ++refractionFixed;return draw();
}
void ResetSmearShadersLocked(){
    ++smearGeneration;
    for(auto*& shader:smearShaders){if(shader)shader->Release();shader=nullptr;}
    smearShadersAttempted=false;
}
IDirect3DPixelShader9* SmearShader(IDirect3DDevice9* device,bool gather){
    AcquireSRWLockExclusive(&shaderCacheLock);
    if(shaderCache.Device()==reinterpret_cast<std::uintptr_t>(device)){
        if(!smearShadersAttempted){
            smearShadersAttempted=true;
            for(unsigned i=0;i<smearShaders.size();++i){
                const auto pass=i==0?Pass::SmearLens:Pass::FinalLens;
                std::vector<std::uint32_t> words;
                if(!NativeSmearKL2Math::Patch(reinterpret_cast<const void*>(image+ShaderRva(pass)),ShaderBytes(pass),i==0,words)||
                   FAILED(device->CreatePixelShader(reinterpret_cast<const DWORD*>(words.data()),&smearShaders[i])))break;
            }
        }
        if(smearShaders[0]&&smearShaders[1]){
            auto* shader=smearShaders[gather?0:1];
            shader->AddRef();ReleaseSRWLockExclusive(&shaderCacheLock);return shader;
        }
    }
    ReleaseSRWLockExclusive(&shaderCacheLock);return nullptr;
}
struct SmearTarget {std::uintptr_t texture=0;unsigned width=0;};
SmearTarget SmearRenderTarget(IDirect3DDevice9* device){
    IDirect3DSurface9* target=nullptr;
    if(FAILED(device->GetRenderTarget(0,&target))||!target)return {};
    D3DSURFACE_DESC desc{};IDirect3DBaseTexture9* texture=nullptr;
    if(SUCCEEDED(target->GetDesc(&desc))&&desc.Height==1&&desc.Width>=64)
        target->GetContainer(__uuidof(IDirect3DBaseTexture9),reinterpret_cast<void**>(&texture));
    target->Release();
    SmearTarget result{reinterpret_cast<std::uintptr_t>(texture),desc.Width};
    if(texture)texture->Release();
    return result;
}
std::uintptr_t SmearSampler(IDirect3DDevice9* device,unsigned slot){
    IDirect3DBaseTexture9* texture=nullptr;
    if(FAILED(device->GetTexture(slot,&texture))||!texture)return 0;
    const auto identity=reinterpret_cast<std::uintptr_t>(texture);
    texture->Release();return identity;
}
bool FreshSmear(IDirect3DDevice9* device,std::uint32_t now){
    return smearScan.device==device&&smearScan.texture&&now-smearScan.tick<=100&&
        smearScan.generation==smearGeneration.load(std::memory_order_relaxed);
}
bool SmearSource(std::uintptr_t texture){
    return texture&&(texture==smearScan.texture||texture==smearScan.filtered[0]||texture==smearScan.filtered[1]);
}
std::uintptr_t SmearRowFilter(IDirect3DDevice9* device,IsStereoScene authorize){
    // The native film pass filters the scan row into two one-row textures.
    // Carry its coordinate proof through the actual s0 -> RT0 draw edges.
    if(!smearScan.budget)return 0;
    if(!FreshSmear(device,GetTickCount())){smearScan.budget=0;return 0;}
    if(authorize&&!authorize())return 0;
    --smearScan.budget;
    const auto source=SmearSampler(device,0);
    if(!SmearSource(source))return 0;
    D3DVIEWPORT9 viewport{};
    if(FAILED(device->GetViewport(&viewport))||viewport.Y||viewport.X||viewport.Height!=1||viewport.Width!=smearScan.width)return 0;
    const auto dest=SmearRenderTarget(device);
    if(dest.width!=smearScan.width||dest.texture==source||SmearSource(dest.texture))return 0;
    return dest.texture;
}
template<class Draw> HRESULT LevelSmear(IDirect3DDevice9* device,bool gather,Draw draw){
    NativeSmearKL2Math::Coordinates coordinates;
    const auto generation=smearGeneration.load(std::memory_order_relaxed);
    const auto now=std::uint32_t(GetTickCount());
    SmearTarget target;
    if(gather){
        smearScan={};
        NativeCameraMath::CameraPose eye;float projection[16]{};
        const auto pose=effectEye.load(std::memory_order_relaxed);
        const auto project=effectProjection.load(std::memory_order_relaxed);
        if(!pose||!project||!pose(eye)||!project(projection)||!NativeSmearKL2Math::LevelCoordinates(eye,projection,coordinates))return draw();
        target=SmearRenderTarget(device);
        if(!target.texture){++smearLevelRejected;return draw();}
    }else{
        if(!FreshSmear(device,now))return draw();
        if(!SmearSource(SmearSampler(device,5))){++smearLevelRejected;return draw();}
        coordinates=smearScan.coordinates;
        smearScan.budget=0;
    }

    IDirect3DPixelShader9* original=nullptr;
    float saved[8]{};
    if(FAILED(device->GetPixelShaderConstantF(13,saved,2))||FAILED(device->GetPixelShader(&original))||!original){
        if(original)original->Release();++smearLevelRejected;return draw();
    }
    auto* replacement=SmearShader(device,gather);
    if(!replacement){original->Release();++smearLevelRejected;return draw();}
    const auto& rows=gather?coordinates.gather:coordinates.composite;
    const bool bound=SUCCEEDED(device->SetPixelShaderConstantF(13,rows.data(),2))&&SUCCEEDED(device->SetPixelShader(replacement));
    const auto restore=[&](){
        if(FAILED(device->SetPixelShader(original)))++deviceRestoreFailures;
        if(FAILED(device->SetPixelShaderConstantF(13,saved,2)))++deviceRestoreFailures;
        original->Release();replacement->Release();
    };
    if(!bound){restore();++smearLevelRejected;return draw();}
    const auto result=draw();
    restore();
    if(SUCCEEDED(result)){
        if(gather){smearScan={device,target.texture,target.width,4,now,generation,coordinates,{}};++smearGatherLevelled;}
        else ++smearFinalLevelled;
    }
    return result;
}

template<class Draw> HRESULT CorrectDraw(IDirect3DDevice9* device,Pass pass,bool actualDevice,Draw draw) {
    // Establish the scope before any transaction/fallback. A CPU helper that
    // reaches a real device draw must not apply the correction a second time.
    DrawScope scope(insideDraw);
    if(!scope.Entered())return draw();
    const bool levelLights=levelLightStreaks.load(std::memory_order_relaxed);
    if(pass==Pass::Flare||pass==Pass::FlareAlpha||pass==Pass::FlareColour)return levelLights?LevelFlare(device,draw,pass):draw();
    if(pass==Pass::WindowRefraction)return CorrectRefraction(device,draw);
    if(pass!=Pass::MovementHistory) {
        LensAccess access{device,actualDevice,pass==Pass::CensorLens};LensConstants<LensAccess> constants(access);
        if(!constants.Begin()) {
            if(actualDevice){if(constants.Captured())++deviceSetupRejected;else ++deviceConstantRejected;}
            else {++lensRejected;if(constants.Captured())++lensSetupRejected;else ++lensConstantRejected;}
            constants.Finish();return draw();
        }
        auto* observed=pass==Pass::CensorLens?censorOriginalYZ:pass==Pass::FinalLens?finalLensOriginalZW:smearLensOriginalZW;
        observed[0]=constants.Original()[2];observed[1]=constants.Original()[3];
        const auto lensDraw=[&](){
            if(levelLights&&(pass==Pass::SmearLens||pass==Pass::FinalLens))return LevelSmear(device,pass==Pass::SmearLens,draw);
            return draw();
        };
        if(constants.Identity()){
            if(actualDevice)++deviceLensIdentity;else ++lensIdentity;return lensDraw();
        }
        if(actualDevice){if(pass==Pass::CensorLens)++deviceCensorNeutralized;else if(pass==Pass::FinalLens)++deviceFinalNeutralized;else ++deviceSmearNeutralized;}
        else {if(pass==Pass::FinalLens)++finalLensNeutralized;else ++smearLensNeutralized;}
        return lensDraw();
    }
    HistoryAccess access{device,actualDevice};HistoryState<HistoryAccess> history(access);
    if(!history.Begin()) {
        if(actualDevice) {
            if(history.Failure()==HistoryFailure::Texture)++deviceTextureRejected;
            else if(history.Failure()==HistoryFailure::Constant)++deviceConstantRejected;
            else ++deviceSetupRejected;
        } else {
            ++rejected;
            if(history.Failure()==HistoryFailure::Texture)++textureRejected;
            else if(history.Failure()==HistoryFailure::Constant)++constantRejected;
            else ++setupRejected;
        }
        history.Finish();return draw();
    }
    if(actualDevice)++deviceHistorySkipped;else ++historySkipped;
    return draw();
}

template<class Draw> HRESULT ActualDraw(IDirect3DDevice9* device,unsigned kind,Draw nativeDraw) {
    const auto draw=[&](){
        const auto result=NativeStereoOutputsKL2::Pair::DrawHud(device,nativeDraw);
        if(SUCCEEDED(result)&&NativeMarketProbeKL2::enabled.load(std::memory_order_relaxed)&&observedDevice.load()==reinterpret_cast<std::uintptr_t>(device))
            NativeMarketProbeKL2::Draw(device,kind);
        return result;};
    ProfileTiming::Scope profile(ProfileTiming::PostprocessDraw);
    RenderCountersKL2::Increment(RenderCountersKL2::Draw0+kind);
    if(insideDraw){++deviceNestedDraws;return draw();}
    if(NativeRenderProbeKL2::WantDraw()&&BackendDevice(device))NativeRenderProbeKL2::Capture(device,kind);
    const bool fast=fastPath.load(std::memory_order_relaxed);
    const bool deferScene=fast&&stereoCandidate;
    if(!stereoScene||!(deferScene?stereoCandidate():stereoScene())){++deviceInactive;return draw();}
    if(observedDevice.load()!=reinterpret_cast<std::uintptr_t>(device)||(!fast&&!BackendDevice(device))) {
        ++deviceBackendRejected;return draw();
    }
    std::uint64_t classifiedEpoch=0;const auto shader=DeviceShader(device,classifiedEpoch);
    if(shader.pass==Pass::Other){
        if(fast)RenderCountersKL2::Increment(RenderCountersKL2::Avoided);
        // An unrelated draw can go straight through without taking the full
        // menu/video/host gate. Any auxiliary work still needs the live gate.
        const auto authorize=deferScene?stereoScene:nullptr;
        if(NativeResolutionProbeKL2::WantScene(authorize)&&BackendDevice(device))NativeResolutionProbeKL2::Scene(device);
        const auto filtered=SmearRowFilter(device,authorize);
        RenderCountersKL2::Increment(RenderCountersKL2::OtherShader);
        const auto result=draw();
        if(filtered&&SUCCEEDED(result)){
            auto& destination=smearScan.filtered[smearScan.filtered[0]?1:0];
            destination=filtered;
            if(smearScan.filtered[1])smearScan.budget=0;
        }
        return result;
    }
    // Classification runs outside the cache lock. Reset/device replacement
    // may invalidate that epoch; it must not grant an old-device draw scope.
    AcquireSRWLockShared(&shaderCacheLock);
    const bool current=shaderCache.Epoch()==classifiedEpoch&&shaderCache.Device()==reinterpret_cast<std::uintptr_t>(device);
    ReleaseSRWLockShared(&shaderCacheLock);
    if(!current||observedDevice.load()!=reinterpret_cast<std::uintptr_t>(device)||!BackendDevice(device)) {
        ++deviceBackendRejected;return draw();
    }
    if(!stereoScene()){++deviceInactive;return draw();}
    if(shader.pass==Pass::CensorLens)NativeResolutionProbeKL2::Censor(device);
    if(shader.pass==Pass::FinalLens)++deviceFinalMatched;
    else if(shader.pass==Pass::SmearLens)++deviceSmearMatched;
    else if(shader.pass==Pass::CensorLens)++deviceCensorMatched;else if(shader.pass==Pass::MovementHistory)++deviceHistoryMatched;
    return CorrectDraw(device,shader.pass,true,draw);
}

HRESULT STDMETHODCALLTYPE DrawPrimitiveHook(IDirect3DDevice9* device,D3DPRIMITIVETYPE type,UINT start,UINT count) {
    auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    if(bufferedFlareLevelled==Pass::Flare&&caller==image+kStockDrawWrapperReturn){
        std::uint32_t outer=0;
        if(Read(reinterpret_cast<std::uintptr_t>(__builtin_frame_address(0))+24,outer)&&outer==image+kStreakDrawReturn)caller=outer;
    }
    const auto prior=flareUP;flareUP={nullptr,0,0,0,count,caller};struct Restore{FlareUP old;~Restore(){flareUP=old;}} restore{prior};
    return ActualDraw(device,0,[&](){return originalDrawPrimitive(device,type,start,count);});
}
HRESULT STDMETHODCALLTYPE DrawIndexedHook(IDirect3DDevice9* device,D3DPRIMITIVETYPE type,INT base,UINT min,UINT vertices,UINT start,UINT count) {
    const auto prior=flareUP;flareUP={nullptr,vertices,0,1,count};struct Restore{FlareUP old;~Restore(){flareUP=old;}} restore{prior};
    return ActualDraw(device,1,[&](){
        if(SmgBoltKL2::next.vertices){
            const auto n=SmgBoltKL2::next.vertices;
            SmgBoltKL2::next.vertices=0;
            const auto handle=ChargingHandleKL2::pending;
            if(handle.part&&n==handle.part->frameVertices){
                ChargingHandleKL2::pending={};
                return SmgBoltKL2::DrawReceiver(device,type,base,min,vertices,start,count,handle,originalDrawIndexed);
            }
            if(type==D3DPT_TRIANGLELIST&&vertices==n&&count==SmgBoltKL2::next.triangles){
                SmgBoltKL2::Positions pose(device);
                pose.Bind(base,min,vertices);
                return originalDrawIndexed(device,type,base,min,vertices,start,count);
            }
        }
        return originalDrawIndexed(device,type,base,min,vertices,start,count);
    });
}
HRESULT STDMETHODCALLTYPE DrawPrimitiveUPHook(IDirect3DDevice9* device,D3DPRIMITIVETYPE type,UINT count,const void* vertices,UINT stride) {
    const auto prior=flareUP;flareUP={&vertices,type==D3DPT_TRIANGLESTRIP?count+2:type==D3DPT_TRIANGLELIST?count*3:0u,stride,2,count};
    struct Restore{FlareUP old;~Restore(){flareUP=old;}} restore{prior};
    return ActualDraw(device,2,[&](){return originalDrawPrimitiveUP(device,type,count,vertices,stride);});
}
HRESULT STDMETHODCALLTYPE DrawIndexedUPHook(IDirect3DDevice9* device,D3DPRIMITIVETYPE type,UINT min,UINT vertices,UINT count,const void* indices,D3DFORMAT format,const void* data,UINT stride) {
    const auto prior=flareUP;flareUP={&data,min==0&&(type==D3DPT_TRIANGLELIST||type==D3DPT_TRIANGLESTRIP)?vertices:0u,stride,3,count};
    struct Restore{FlareUP old;~Restore(){flareUP=old;}} restore{prior};
    return ActualDraw(device,3,[&](){return originalDrawIndexedUP(device,type,min,vertices,count,indices,format,data,stride);});
}

void __cdecl FullscreenHook(void* backend,float x,float y,float width,float height,
                            std::uint32_t colour,float u,float v,float uvWidth,float uvHeight) {
    const auto draw=[&](){originalFullscreen(backend,x,y,width,height,colour,u,v,uvWidth,uvHeight);};
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    const auto pass=AtCaller(caller-image);
    if(pass==Pass::Other||insideDraw)return draw();
    const bool lens=pass!=Pass::MovementHistory;
    if(lens)++lensCalls;else ++calls;
    if(!stereoScene||!stereoScene()){
        if(lens)++lensInactive;else ++inactive;return draw();
    }
    std::uint32_t nativeBackend=0,deviceAddress=0;
    if(!backend||!Read(image+NativeRendererKL2Profile::BackendRva,nativeBackend)||nativeBackend!=reinterpret_cast<std::uintptr_t>(backend)||
       !Read(reinterpret_cast<std::uintptr_t>(backend)+4,deviceAddress)||!deviceAddress) {
        if(lens){++lensRejected;++lensBackendRejected;}
        else {++rejected;++backendRejected;}return draw();
    }
    auto* device=reinterpret_cast<IDirect3DDevice9*>(deviceAddress);
    if(!ExactShader(device,pass)){
        if(lens){++lensRejected;++lensShaderRejected;}
        else {++rejected;++shaderRejected;}return draw();
    }
    CorrectDraw(device,pass,false,[&](){draw();return S_OK;});
}
}

bool Install(IsStereoScene isStereoScene,LogCallback log,IsStereoScene mayBeStereoScene) {
    if(installed.load())return true;
    if(!isStereoScene)return false;
    wchar_t path[MAX_PATH]{};char digest[65]{};
    const DWORD length=GetModuleFileNameW(nullptr,path,MAX_PATH);
    if(!length||length>=MAX_PATH||!HashSupportedGameFile(path,digest))return false;
    image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const unsigned char helper[]={0x83,0xEC,0x14,0x8B,0x0D,0xC0,0x45,0xF6,0x00,0x68,0x00,0x20,0x00,0x00};
    const unsigned char movementCall[]={0xE8,0xF2,0x5C,0x47,0x00};
    const unsigned char callerCleanup[]={0x8B,0x8E,0xD0,0x17,0x00,0x00,0x83,0xC4,0x28};
    const unsigned char helperReturn[]={0x83,0xC4,0x14,0xC3};
    const unsigned char shaderHeader[]={0x00,0x03,0xFF,0xFF,0xFE,0xFF,0x59,0x00,0x43,0x54,0x41,0x42};
    const unsigned char selectShader[]={0x8B,0x15,0xB8,0x44,0xF1,0x00,0x8B,0x92,0x94,0x00,0x00,0x00};
    const unsigned char movementBackend[]={0xA1,0xA0,0x44,0xF1,0x00};
    const unsigned char finalCall[]={0xE8,0x19,0x60,0x47,0x00};
    const unsigned char smearCall[]={0xE8,0x54,0x34,0x0C,0x00};
    const unsigned char finalHeader[]={0x00,0x03,0xFF,0xFF,0xFE,0xFF,0x07,0x01,0x43,0x54,0x41,0x42};
    const unsigned char smearHeader[]={0x00,0x03,0xFF,0xFF,0xFE,0xFF,0x2E,0x00,0x43,0x54,0x41,0x42};
    const unsigned char selectFinal[]={0x8B,0x15,0xB8,0x44,0xF1,0x00,0x8B,0x92,0x8C,0x00,0x00,0x00};
    const unsigned char selectSmear[]={0x8B,0x15,0xB8,0x44,0xF1,0x00,0x8B,0x92,0xA0,0x00,0x00,0x00};
    const unsigned char smearSharedTail[]={0xE9,0x5E,0xEF,0xFF,0xFF};
    if(!Match(kFullscreenRva,helper,sizeof(helper))||!Match(0x10F19,movementCall,sizeof(movementCall))||
       !Match(kMovementCallerRva,callerCleanup,sizeof(callerCleanup))||
       !Match(0x486E32,helperReturn,sizeof(helperReturn))||
       !Match(kMovementShaderRva,shaderHeader,sizeof(shaderHeader))||
       !Match(0x10DCB,selectShader,sizeof(selectShader))||
       !Match(0x10F08,movementBackend,sizeof(movementBackend))||
       !Match(kFinalCallerRva-5,finalCall,sizeof(finalCall))||
       !Match(kSmearCallerRva-5,smearCall,sizeof(smearCall))||
       !Match(kFinalShaderRva,finalHeader,sizeof(finalHeader))||
       !Match(kSmearShaderRva,smearHeader,sizeof(smearHeader))||
       !Match(0x2119C2,selectFinal,sizeof(selectFinal))||
       !Match(0x3C47C2,selectSmear,sizeof(selectSmear))||
       !Match(0x3C4839,smearSharedTail,sizeof(smearSharedTail))) {
        if(log)log("KL2 native stereo post-processing signatures differ; native draws retained.");return false;
    }
    void* target=reinterpret_cast<void*>(image+kFullscreenRva);
    stereoScene=isStereoScene;stereoCandidate=mayBeStereoScene;logger=log;
    if(MH_CreateHook(target,reinterpret_cast<void*>(&FullscreenHook),
                     reinterpret_cast<void**>(&originalFullscreen))!=MH_OK) {
        stereoScene=nullptr;stereoCandidate=nullptr;return false;
    }
    if(MH_EnableHook(target)!=MH_OK) {
        MH_RemoveHook(target);stereoScene=nullptr;stereoCandidate=nullptr;return false;
    }
    installed=true;
    const unsigned char flareWriter[]={0x83,0xEC,0x14,0x8B,0x0D,0xC8,0x45,0xF6,0,0x68,0,0x20,0,0,0x8D,0x44,0x24,4,0x50,0x6A,0,0x6A,0};
    const unsigned char flareUnlock[]={0x8B,0x0D,0xC8,0x45,0xF6,0,0xE8,0x6B,1,0xCA,0xFF};
    const unsigned char flareUnlockBody[]={0x8B,0x41,0x18,0x8B,0x08,0x8B,0x51,0x30,0x50,0xFF,0xD2,0xC3};
    const unsigned char flareDraw[]={0x8B,0x08,0x8B,0x91,0x44,1,0,0,0x6A,2,0x6A,0,0x6A,5,0x50,0xFF,0xD2};
    const unsigned char streakUnlock[]={0x8B,0x0D,0xCC,0x45,0xF6,0,0xE8,0xE2,0,3,0};
    const unsigned char streakDraw[]={0x68,0x44,3,0,0,0x50,0xFF,0xD2,0x8B,0x4C,0x24,8,0x6A,2,0x6A,0,0x6A,5,0xE8,0xE9,0x4F,5,0};
    const unsigned char wrapperEnd[]={0x8B,0x81,0x44,1,0,0,0xFF,0xD0,0xC2,0x0C,0};
    streakWriterQualified=Match(0x1705B3,streakUnlock,sizeof streakUnlock)&&Match(0x1705F0,streakDraw,sizeof streakDraw)&&Match(0x1C5605,wrapperEnd,sizeof wrapperEnd);
    if(Match(0x500300,flareWriter,sizeof flareWriter)&&Match(0x50052A,flareUnlock,sizeof flareUnlock)&&
       Match(0x1A06A0,flareUnlockBody,sizeof flareUnlockBody)&&Match(0x500581,flareDraw,sizeof flareDraw)){
        auto* unlock=reinterpret_cast<void*>(image+0x1A06A0);
        if(MH_CreateHook(unlock,reinterpret_cast<void*>(&FlareUnlockHook),reinterpret_cast<void**>(&originalFlareUnlock))==MH_OK){
            if(MH_EnableHook(unlock)!=MH_OK)MH_RemoveHook(unlock);
            else if(log)log("KL2 flare: exact stock colour quad rotates before its native buffer unlock.");
        }
    }
    NativeRenderProbeKL2::Initialize(reinterpret_cast<const void*>(&Install));
    if(log)log("KL2 native stereo post-processing: exact texSmear/smearBuffer lens c0.zw neutralized only in tracked stereo draws; movement history remains current-eye; original constants/sampler restored after each draw.");
    return true;
}
void ForgetDevice(IDirect3DDevice9* device) {
    AcquireSRWLockExclusive(&shaderCacheLock);
    if(!device||shaderCache.Device()==reinterpret_cast<std::uintptr_t>(device)) {
        observedDevice=0;shaderCache.Clear();fullscreenShaders.Clear();++shaderCacheClears;ResetSmearShadersLocked();
        if(refractionShader)refractionShader->Release();refractionShader=nullptr;refractionDevice=0;refractionAttempted=false;
        for(auto*& shader:flareShaders){if(shader)shader->Release();shader=nullptr;}flareDevice=0;flareAttempts={};
    }
    ReleaseSRWLockExclusive(&shaderCacheLock);
    NativeResolutionProbeKL2::Reset();
}
void SetEffectEyeProvider(ProvideEffectEye provider){effectEye=provider;}
void SetEffectProjectionProvider(ProvideEffectProjection provider){effectProjection=provider;}

void ObserveDevice(IDirect3DDevice9* device) {
    if(!installed.load()||!device||observedDevice.load()==reinterpret_cast<std::uintptr_t>(device))return;
    if(!BackendDevice(device)){++deviceObserveRejected;return;}
    if(deviceInstallBusy.test_and_set())return;
    struct Leave {~Leave(){deviceInstallBusy.clear();}} leave;
    if(observedDevice.load()==reinterpret_cast<std::uintptr_t>(device))return;
    // Slots follow the actual d3d9.h ABI: DrawPrimitive, DrawIndexedPrimitive,
    // DrawPrimitiveUP, DrawIndexedPrimitiveUP = 81..84, all stdcall.
    std::uint32_t table=0,targets[4]{};
    if(!Read(reinterpret_cast<std::uintptr_t>(device),table)||!table){++deviceObserveRejected;return;}
    for(unsigned n=0;n<4;++n)if(!Read(table+kDrawSlots[n]*4,targets[n])||!targets[n]){++deviceObserveRejected;return;}
    for(unsigned n=0;n<4;++n)for(unsigned m=0;m<n;++m)if(targets[n]==targets[m]){++deviceObserveRejected;return;}
    if(deviceHooksInstalled.load()) {
        for(unsigned n=0;n<4;++n)if(deviceTargets[n]!=reinterpret_cast<void*>(targets[n])) {
            // A different backend implementation needs different trampolines.
            // Keep its native draws rather than call an old implementation.
            ForgetDevice();++deviceObserveRejected;return;
        }
    } else {
        const auto now=GetTickCount();
        if(lastHookAttempt&&now-lastHookAttempt<1000)return;
        lastHookAttempt=now;++deviceHookAttempts;
        void* hooks[]={reinterpret_cast<void*>(&DrawPrimitiveHook),reinterpret_cast<void*>(&DrawIndexedHook),
                       reinterpret_cast<void*>(&DrawPrimitiveUPHook),reinterpret_cast<void*>(&DrawIndexedUPHook)};
        void** originals[]={reinterpret_cast<void**>(&originalDrawPrimitive),reinterpret_cast<void**>(&originalDrawIndexed),
                            reinterpret_cast<void**>(&originalDrawPrimitiveUP),reinterpret_cast<void**>(&originalDrawIndexedUP)};
        unsigned created=0;
        for(;created<4;++created)if(MH_CreateHook(reinterpret_cast<void*>(targets[created]),hooks[created],originals[created])!=MH_OK)break;
        bool okay=created==4;
        if(okay)for(unsigned n=0;n<4;++n)if(MH_QueueEnableHook(reinterpret_cast<void*>(targets[n]))!=MH_OK){okay=false;break;}
        if(okay)okay=MH_ApplyQueued()==MH_OK;
        if(!okay) {
            for(unsigned n=0;n<created;++n){MH_DisableHook(reinterpret_cast<void*>(targets[n]));MH_RemoveHook(reinterpret_cast<void*>(targets[n]));}
            ++deviceHookFailures;if(logger)logger("KL2 exact-shader device draw hooks unavailable; native device draws retained.");return;
        }
        for(unsigned n=0;n<4;++n)deviceTargets[n]=reinterpret_cast<void*>(targets[n]);
        deviceHooksInstalled=true;
        if(logger)logger("KL2 exact-shader device draw hooks installed: all four primitive APIs, native backend/tracked scene required, bounded COM shader cache.");
    }
    AcquireSRWLockExclusive(&shaderCacheLock);
    if((flareDevice&&flareDevice!=reinterpret_cast<std::uintptr_t>(device))||
       (refractionDevice&&refractionDevice!=reinterpret_cast<std::uintptr_t>(device))){if(refractionShader)refractionShader->Release();refractionShader=nullptr;refractionDevice=0;refractionAttempted=false;
        for(auto*& shader:flareShaders){if(shader)shader->Release();shader=nullptr;}flareDevice=0;flareAttempts={};}
    if(shaderCache.Device()!=reinterpret_cast<std::uintptr_t>(device))ResetSmearShadersLocked();
    fullscreenShaders.SetDevice(reinterpret_cast<std::uintptr_t>(device));
    shaderCache.SetDevice(reinterpret_cast<std::uintptr_t>(device));++shaderCacheClears;
    observedDevice=reinterpret_cast<std::uintptr_t>(device);
    ReleaseSRWLockExclusive(&shaderCacheLock);
    ObserveStretchOutput(table);
}
void SetOutputCallback(OutputCallback callback){outputCallback.store(callback,std::memory_order_release);}
void SetFastPath(bool enabled){fastPath.store(enabled,std::memory_order_relaxed);}
void SetLevelLightStreaks(bool enabled){levelLightStreaks.store(enabled,std::memory_order_relaxed);}
Stats Snapshot() {
    Stats result;result.refractionMatched=refractionMatched;result.refractionFixed=refractionFixed;result.refractionRejected=refractionRejected;result.flareMatched=flareMatched;result.flareLevelled=flareLevelled;result.flareRejected=flareRejected;
    for(unsigned i=0;i<3;++i)result.flareFamilies[i]=flareFamilies[i];result.flareGeometryLevelled=flareGeometryLevelled;
    result.smearGatherLevelled=smearGatherLevelled;result.smearFinalLevelled=smearFinalLevelled;result.smearLevelRejected=smearLevelRejected;
    result.installed=installed;result.calls=calls;result.historySkipped=historySkipped;
    result.rejected=rejected;result.restoreFailures=restoreFailures;
    result.inactive=inactive;result.backendRejected=backendRejected;result.shaderRejected=shaderRejected;
    result.textureRejected=textureRejected;result.constantRejected=constantRejected;result.setupRejected=setupRejected;
    result.lastShaderBytes=lastShaderBytes;
    result.lensCalls=lensCalls;result.finalLensNeutralized=finalLensNeutralized;
    result.smearLensNeutralized=smearLensNeutralized;result.lensIdentity=lensIdentity;
    result.lensInactive=lensInactive;result.lensRejected=lensRejected;
    result.lensBackendRejected=lensBackendRejected;result.lensShaderRejected=lensShaderRejected;
    result.lensConstantRejected=lensConstantRejected;result.lensSetupRejected=lensSetupRejected;
    result.lensRestoreFailures=lensRestoreFailures;result.lastLensShaderBytes=lastLensShaderBytes;
    for(unsigned i=0;i<2;++i){result.finalLensOriginalZW[i]=finalLensOriginalZW[i];result.smearLensOriginalZW[i]=smearLensOriginalZW[i];}
    result.deviceHooksInstalled=deviceHooksInstalled;
    result.deviceHookAttempts=deviceHookAttempts;result.deviceHookFailures=deviceHookFailures;result.deviceObserveRejected=deviceObserveRejected;
    for(unsigned n=0;n<4;++n)result.deviceDraws[n]=RenderCountersKL2::Total(RenderCountersKL2::Draw0+n);
    result.deviceNestedDraws=deviceNestedDraws;result.deviceInactive=deviceInactive;result.deviceBackendRejected=deviceBackendRejected;
    result.deviceNoShader=deviceNoShader;result.deviceShaderErrors=deviceShaderErrors;result.deviceUnknownShaderDraws=RenderCountersKL2::Total(RenderCountersKL2::OtherShader);
    result.fastPath=fastPath;result.backendChecks=backendChecks;result.backendChecksAvoided=RenderCountersKL2::Total(RenderCountersKL2::Avoided);
    result.deviceFinalMatched=deviceFinalMatched;result.deviceSmearMatched=deviceSmearMatched;result.deviceHistoryMatched=deviceHistoryMatched;
    result.deviceCensorMatched=deviceCensorMatched;result.deviceCensorNeutralized=deviceCensorNeutralized;
    for(unsigned n=0;n<2;++n)result.censorOriginalYZ[n]=censorOriginalYZ[n];
    result.deviceFinalNeutralized=deviceFinalNeutralized;result.deviceSmearNeutralized=deviceSmearNeutralized;
    result.deviceHistorySkipped=deviceHistorySkipped;result.deviceLensIdentity=deviceLensIdentity;
    result.deviceConstantRejected=deviceConstantRejected;result.deviceTextureRejected=deviceTextureRejected;
    result.deviceSetupRejected=deviceSetupRejected;result.deviceRestoreFailures=deviceRestoreFailures;
    result.shaderCacheHits=RenderCountersKL2::Total(RenderCountersKL2::ShaderHit);result.shaderCacheMisses=shaderCacheMisses;
    result.shaderCacheEvictions=shaderCacheEvictions;result.shaderCacheClears=shaderCacheClears;
    result.lastDeviceShaderBytes=lastDeviceShaderBytes;result.lastDeviceShaderFingerprint=lastDeviceShaderFingerprint;
    result.outputHookInstalled=stretchOutputTarget!=nullptr;result.outputHookFailures=outputHookFailures;
    result.outputObserved=outputObserved;result.outputAccepted=outputAccepted;result.outputRejected=outputRejected;
    result.lastOutput.width=outputWidth;result.lastOutput.height=outputHeight;
    result.lastOutput.destination={outputRectangle[0].load(),outputRectangle[1].load(),outputRectangle[2].load(),outputRectangle[3].load()};
    AcquireSRWLockShared(&shaderCacheLock);result.shaderCacheCount=static_cast<std::uint32_t>(shaderCache.Count());
    for(unsigned n=0;n<16;++n){result.unknownShaderSizes[n]=unknownShaderSizes[n];result.unknownShaderSizeCounts[n]=unknownShaderSizeCounts[n];}
    result.unknownShaderSizeOverflow=unknownShaderSizeOverflow;ReleaseSRWLockShared(&shaderCacheLock);
    return result;
}
}
