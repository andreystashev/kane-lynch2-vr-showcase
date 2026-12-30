#pragma once
#include <windows.h>
#include <d3d9.h>
#include "MinHook.h"
#include "d3d9_resource_error.hpp"
#include <algorithm>
#include <atomic>
#include <array>

// Fixed, optional diagnostics for external D3D9 methods. No native game code
// is patched. Success performs only the exact original call and FAILED test.
namespace D3D9ResourceError {
using Record=D3D9Capture::ResourceErrorRecord;
using Snapshot=D3D9Capture::ResourceErrorSnapshot;
using Kind=D3D9Capture::ResourceErrorKind;
constexpr std::array<unsigned,13> Slots{{13,23,24,25,26,27,28,29,36,86,91,106,118}};
class Recorder {
    struct Slot {Record record{};std::atomic<bool> ready{false};};
    std::array<Slot,32> first_{};
    std::atomic<std::uint64_t> total_{0},native_{0},foreign_{0},dropped_{0};
    SRWLOCK latestLock_=SRWLOCK_INIT;
    Record latest_{},latestNative_{};
public:
    void Write(Record value,bool native){
        value.serial=total_.fetch_add(1,std::memory_order_relaxed)+1;
        if(native){
            value.nativeSerial=native_.fetch_add(1,std::memory_order_relaxed)+1;
            if(value.nativeSerial<=first_.size()){
                auto& slot=first_[std::size_t(value.nativeSerial-1)];slot.record=value;
                slot.ready.store(true,std::memory_order_release);
            }
        }else{value.nativeSerial=0;foreign_.fetch_add(1,std::memory_order_relaxed);}
        // First native records above have unique immutable slots and cannot
        // be dropped by a simultaneous worker snapshot or another failure.
        if(TryAcquireSRWLockExclusive(&latestLock_)){
            if(value.serial>latest_.serial)latest_=value;
            if(native&&value.nativeSerial>latestNative_.nativeSerial)latestNative_=value;
            ReleaseSRWLockExclusive(&latestLock_);
        }else dropped_.fetch_add(1,std::memory_order_relaxed);
    }
    Snapshot Read(){
        Snapshot result;
        for(auto& slot:first_)if(slot.ready.load(std::memory_order_acquire))result.records[result.count++]=slot.record;
        AcquireSRWLockShared(&latestLock_);result.latest=latest_;result.latestNative=latestNative_;ReleaseSRWLockShared(&latestLock_);
        // Read totals after their published records: a concurrent snapshot
        // must not contain serialN while claiming fewer thanN observations.
        result.totalFailures=total_.load(std::memory_order_relaxed);
        result.nativeFailures=native_.load(std::memory_order_relaxed);result.foreignFailures=foreign_.load(std::memory_order_relaxed);
        result.nativeOverflow=result.nativeFailures>first_.size()?result.nativeFailures-first_.size():0;
        result.dropped=dropped_.load(std::memory_order_relaxed);
        return result;
    }
};
struct HookAPI {
    MH_STATUS(WINAPI* create)(LPVOID,LPVOID,LPVOID*)=MH_CreateHook;
    MH_STATUS(WINAPI* enable)(LPVOID)=MH_EnableHook;
    MH_STATUS(WINAPI* disable)(LPVOID)=MH_DisableHook;
    MH_STATUS(WINAPI* remove)(LPVOID)=MH_RemoveHook;
};
struct Entry {void* target=nullptr;void* detour=nullptr;void** original=nullptr;};
struct Outcome {bool success=false,rollbackFailed=false;MH_STATUS status=MH_UNKNOWN;unsigned retained=0;};
inline Outcome InstallEntries(const std::array<Entry,13>& entries,const HookAPI& api){
    Outcome result;unsigned created=0;
    for(unsigned i=0;i<entries.size();++i){
        const auto& entry=entries[i];
        if(!entry.target||!entry.detour||!entry.original){result.status=MH_ERROR_NOT_EXECUTABLE;return result;}
        for(unsigned j=0;j<i;++j)if(entries[j].target==entry.target){result.status=MH_ERROR_ALREADY_CREATED;return result;}
    }
    for(unsigned i=0;i<entries.size();++i){
        const auto& entry=entries[i];
        result.status=api.create(entry.target,entry.detour,entry.original);
        if(result.status!=MH_OK)break;
        ++created;
        if(!*entry.original){result.status=MH_ERROR_MEMORY_ALLOC;break;}
    }
    if(created!=entries.size()||result.status!=MH_OK){
        // No target was ever enabled, so its trampoline cannot be executing.
        for(unsigned i=0;i<created;++i){
            const auto removed=api.remove(entries[i].target);
            if(removed==MH_OK)*entries[i].original=nullptr;
            else{result.rollbackFailed=true;++result.retained;}
        }
        return result;
    }
    // Publish every original before the first target can run. Per-target
    // enable avoids applying a different installer's global queued changes.
    std::atomic_thread_fence(std::memory_order_release);
    for(unsigned i=0;i<entries.size();++i){
        result.status=api.enable(entries[i].target);
        if(result.status!=MH_OK){
            for(const auto& entry:entries){const auto status=api.disable(entry.target);
                if(status!=MH_OK&&status!=MH_ERROR_DISABLED)result.rollbackFailed=true;}
            // A thread could already be inside a wrapper, about to call its
            // original. Keep all13 trampolines/originals until process exit.
            result.retained=created;return result;
        }
    }
    result.success=true;result.status=MH_OK;result.retained=created;return result;
}
inline Recorder recorder;
inline std::atomic<bool> requested{false},active{false},attempted{false},targetMismatch{false},rollbackFailed{false};
inline std::atomic<std::int32_t> installStatus{MH_UNKNOWN};
inline std::atomic<unsigned> retained{0};
inline std::atomic<std::uintptr_t> nativeImage{0};
inline std::atomic<std::uint32_t> nativeImageBytes{0};
inline std::array<void*,13> installedTargets{}; // Published before active.
template<std::size_t N> inline void Failed(Kind kind,HRESULT hr,std::uintptr_t caller,IDirect3DDevice9* device,const std::array<std::uint64_t,N>& arguments){
    static_assert(N<=10,"bounded scalar diagnostics only");
    if(!requested.load(std::memory_order_relaxed)||!active.load(std::memory_order_acquire))return;
    const DWORD error=GetLastError();Record value;value.kind=kind;value.result=hr;value.caller=caller;
    value.device=reinterpret_cast<std::uintptr_t>(device);value.thread=GetCurrentThreadId();value.tick=GetTickCount();
    value.argumentCount=N;std::copy(arguments.begin(),arguments.end(),value.arguments.begin());
    const auto base=nativeImage.load(std::memory_order_relaxed);const auto bytes=nativeImageBytes.load(std::memory_order_relaxed);
    recorder.Write(value,bytes&&caller>=base&&caller-base<bytes);SetLastError(error);
}
template<class T> inline std::uint64_t Pointer(T* pointer){return reinterpret_cast<std::uintptr_t>(pointer);}
using AdditionalSwapChain=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*,D3DPRESENT_PARAMETERS*,IDirect3DSwapChain9**);
using Texture=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*,UINT,UINT,UINT,DWORD,D3DFORMAT,D3DPOOL,IDirect3DTexture9**,HANDLE*);
using VolumeTexture=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*,UINT,UINT,UINT,UINT,DWORD,D3DFORMAT,D3DPOOL,IDirect3DVolumeTexture9**,HANDLE*);
using CubeTexture=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*,UINT,UINT,DWORD,D3DFORMAT,D3DPOOL,IDirect3DCubeTexture9**,HANDLE*);
using VertexBuffer=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*,UINT,DWORD,DWORD,D3DPOOL,IDirect3DVertexBuffer9**,HANDLE*);
using IndexBuffer=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*,UINT,DWORD,D3DFORMAT,D3DPOOL,IDirect3DIndexBuffer9**,HANDLE*);
using RenderTarget=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*,UINT,UINT,D3DFORMAT,D3DMULTISAMPLE_TYPE,DWORD,BOOL,IDirect3DSurface9**,HANDLE*);
using DepthStencilSurface=RenderTarget;
using OffscreenPlainSurface=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*,UINT,UINT,D3DFORMAT,D3DPOOL,IDirect3DSurface9**,HANDLE*);
using VertexDeclaration=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*,const D3DVERTEXELEMENT9*,IDirect3DVertexDeclaration9**);
using VertexShader=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*,const DWORD*,IDirect3DVertexShader9**);
using PixelShader=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*,const DWORD*,IDirect3DPixelShader9**);
using Query=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*,D3DQUERYTYPE,IDirect3DQuery9**);
inline AdditionalSwapChain originalAdditionalSwapChain=nullptr;
inline Texture originalTexture=nullptr;inline VolumeTexture originalVolumeTexture=nullptr;inline CubeTexture originalCubeTexture=nullptr;
inline VertexBuffer originalVertexBuffer=nullptr;inline IndexBuffer originalIndexBuffer=nullptr;
inline RenderTarget originalRenderTarget=nullptr;inline DepthStencilSurface originalDepthStencilSurface=nullptr;
inline OffscreenPlainSurface originalOffscreenPlainSurface=nullptr;inline VertexDeclaration originalVertexDeclaration=nullptr;
inline VertexShader originalVertexShader=nullptr;inline PixelShader originalPixelShader=nullptr;inline Query originalQuery=nullptr;
inline HRESULT STDMETHODCALLTYPE AdditionalSwapChainHook(IDirect3DDevice9* device,D3DPRESENT_PARAMETERS* parameters,IDirect3DSwapChain9** output){
    const auto hr=originalAdditionalSwapChain(device,parameters,output);
    if(FAILED(hr))Failed(Kind::AdditionalSwapChain,hr,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)),device,std::array<std::uint64_t,2>{{Pointer(parameters),Pointer(output)}});return hr;
}
inline HRESULT STDMETHODCALLTYPE TextureHook(IDirect3DDevice9* device,UINT w,UINT h,UINT levels,DWORD usage,D3DFORMAT format,D3DPOOL pool,IDirect3DTexture9** output,HANDLE* shared){
    const auto hr=originalTexture(device,w,h,levels,usage,format,pool,output,shared);
    if(FAILED(hr))Failed(Kind::Texture,hr,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)),device,std::array<std::uint64_t,8>{{w,h,levels,usage,std::uint32_t(format),std::uint32_t(pool),Pointer(output),Pointer(shared)}});return hr;
}
inline HRESULT STDMETHODCALLTYPE VolumeTextureHook(IDirect3DDevice9* device,UINT w,UINT h,UINT depth,UINT levels,DWORD usage,D3DFORMAT format,D3DPOOL pool,IDirect3DVolumeTexture9** output,HANDLE* shared){
    const auto hr=originalVolumeTexture(device,w,h,depth,levels,usage,format,pool,output,shared);
    if(FAILED(hr))Failed(Kind::VolumeTexture,hr,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)),device,std::array<std::uint64_t,9>{{w,h,depth,levels,usage,std::uint32_t(format),std::uint32_t(pool),Pointer(output),Pointer(shared)}});return hr;
}
inline HRESULT STDMETHODCALLTYPE CubeTextureHook(IDirect3DDevice9* device,UINT edge,UINT levels,DWORD usage,D3DFORMAT format,D3DPOOL pool,IDirect3DCubeTexture9** output,HANDLE* shared){
    const auto hr=originalCubeTexture(device,edge,levels,usage,format,pool,output,shared);
    if(FAILED(hr))Failed(Kind::CubeTexture,hr,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)),device,std::array<std::uint64_t,7>{{edge,levels,usage,std::uint32_t(format),std::uint32_t(pool),Pointer(output),Pointer(shared)}});return hr;
}
inline HRESULT STDMETHODCALLTYPE VertexBufferHook(IDirect3DDevice9* device,UINT bytes,DWORD usage,DWORD fvf,D3DPOOL pool,IDirect3DVertexBuffer9** output,HANDLE* shared){
    const auto hr=originalVertexBuffer(device,bytes,usage,fvf,pool,output,shared);
    if(FAILED(hr))Failed(Kind::VertexBuffer,hr,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)),device,std::array<std::uint64_t,6>{{bytes,usage,fvf,std::uint32_t(pool),Pointer(output),Pointer(shared)}});return hr;
}
inline HRESULT STDMETHODCALLTYPE IndexBufferHook(IDirect3DDevice9* device,UINT bytes,DWORD usage,D3DFORMAT format,D3DPOOL pool,IDirect3DIndexBuffer9** output,HANDLE* shared){
    const auto hr=originalIndexBuffer(device,bytes,usage,format,pool,output,shared);
    if(FAILED(hr))Failed(Kind::IndexBuffer,hr,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)),device,std::array<std::uint64_t,6>{{bytes,usage,std::uint32_t(format),std::uint32_t(pool),Pointer(output),Pointer(shared)}});return hr;
}
inline HRESULT STDMETHODCALLTYPE RenderTargetHook(IDirect3DDevice9* device,UINT w,UINT h,D3DFORMAT format,D3DMULTISAMPLE_TYPE samples,DWORD quality,BOOL lockable,IDirect3DSurface9** output,HANDLE* shared){
    const auto hr=originalRenderTarget(device,w,h,format,samples,quality,lockable,output,shared);
    if(FAILED(hr))Failed(Kind::RenderTarget,hr,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)),device,std::array<std::uint64_t,8>{{w,h,std::uint32_t(format),std::uint32_t(samples),quality,std::uint32_t(lockable),Pointer(output),Pointer(shared)}});return hr;
}
inline HRESULT STDMETHODCALLTYPE DepthStencilSurfaceHook(IDirect3DDevice9* device,UINT w,UINT h,D3DFORMAT format,D3DMULTISAMPLE_TYPE samples,DWORD quality,BOOL discard,IDirect3DSurface9** output,HANDLE* shared){
    const auto hr=originalDepthStencilSurface(device,w,h,format,samples,quality,discard,output,shared);
    if(FAILED(hr))Failed(Kind::DepthStencilSurface,hr,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)),device,std::array<std::uint64_t,8>{{w,h,std::uint32_t(format),std::uint32_t(samples),quality,std::uint32_t(discard),Pointer(output),Pointer(shared)}});return hr;
}
inline HRESULT STDMETHODCALLTYPE OffscreenPlainSurfaceHook(IDirect3DDevice9* device,UINT w,UINT h,D3DFORMAT format,D3DPOOL pool,IDirect3DSurface9** output,HANDLE* shared){
    const auto hr=originalOffscreenPlainSurface(device,w,h,format,pool,output,shared);
    if(FAILED(hr))Failed(Kind::OffscreenPlainSurface,hr,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)),device,std::array<std::uint64_t,6>{{w,h,std::uint32_t(format),std::uint32_t(pool),Pointer(output),Pointer(shared)}});return hr;
}
inline HRESULT STDMETHODCALLTYPE VertexDeclarationHook(IDirect3DDevice9* device,const D3DVERTEXELEMENT9* elements,IDirect3DVertexDeclaration9** output){
    const auto hr=originalVertexDeclaration(device,elements,output);
    if(FAILED(hr))Failed(Kind::VertexDeclaration,hr,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)),device,std::array<std::uint64_t,2>{{Pointer(elements),Pointer(output)}});return hr;
}
inline HRESULT STDMETHODCALLTYPE VertexShaderHook(IDirect3DDevice9* device,const DWORD* code,IDirect3DVertexShader9** output){
    const auto hr=originalVertexShader(device,code,output);
    if(FAILED(hr))Failed(Kind::VertexShader,hr,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)),device,std::array<std::uint64_t,2>{{Pointer(code),Pointer(output)}});return hr;
}
inline HRESULT STDMETHODCALLTYPE PixelShaderHook(IDirect3DDevice9* device,const DWORD* code,IDirect3DPixelShader9** output){
    const auto hr=originalPixelShader(device,code,output);
    if(FAILED(hr))Failed(Kind::PixelShader,hr,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)),device,std::array<std::uint64_t,2>{{Pointer(code),Pointer(output)}});return hr;
}
inline HRESULT STDMETHODCALLTYPE QueryHook(IDirect3DDevice9* device,D3DQUERYTYPE type,IDirect3DQuery9** output){
    const auto hr=originalQuery(device,type,output);
    if(FAILED(hr))Failed(Kind::Query,hr,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)),device,std::array<std::uint64_t,2>{{std::uint32_t(type),Pointer(output)}});return hr;
}
inline std::array<Entry,13> Entries(void* const* table){
    std::array<Entry,13> result{{
        {nullptr,reinterpret_cast<void*>(&AdditionalSwapChainHook),reinterpret_cast<void**>(&originalAdditionalSwapChain)},
        {nullptr,reinterpret_cast<void*>(&TextureHook),reinterpret_cast<void**>(&originalTexture)},
        {nullptr,reinterpret_cast<void*>(&VolumeTextureHook),reinterpret_cast<void**>(&originalVolumeTexture)},
        {nullptr,reinterpret_cast<void*>(&CubeTextureHook),reinterpret_cast<void**>(&originalCubeTexture)},
        {nullptr,reinterpret_cast<void*>(&VertexBufferHook),reinterpret_cast<void**>(&originalVertexBuffer)},
        {nullptr,reinterpret_cast<void*>(&IndexBufferHook),reinterpret_cast<void**>(&originalIndexBuffer)},
        {nullptr,reinterpret_cast<void*>(&RenderTargetHook),reinterpret_cast<void**>(&originalRenderTarget)},
        {nullptr,reinterpret_cast<void*>(&DepthStencilSurfaceHook),reinterpret_cast<void**>(&originalDepthStencilSurface)},
        {nullptr,reinterpret_cast<void*>(&OffscreenPlainSurfaceHook),reinterpret_cast<void**>(&originalOffscreenPlainSurface)},
        {nullptr,reinterpret_cast<void*>(&VertexDeclarationHook),reinterpret_cast<void**>(&originalVertexDeclaration)},
        {nullptr,reinterpret_cast<void*>(&VertexShaderHook),reinterpret_cast<void**>(&originalVertexShader)},
        {nullptr,reinterpret_cast<void*>(&PixelShaderHook),reinterpret_cast<void**>(&originalPixelShader)},
        {nullptr,reinterpret_cast<void*>(&QueryHook),reinterpret_cast<void**>(&originalQuery)}
    }};
    if(table)for(unsigned i=0;i<result.size();++i)result[i].target=table[Slots[i]];
    return result;
}
inline bool InstallTable(void* const* table,const HookAPI& api=HookAPI{}){
    if(!requested.load(std::memory_order_relaxed)||attempted.exchange(true))return active.load(std::memory_order_acquire);
    const auto entries=Entries(table);
    const auto base=nativeImage.load();const auto bytes=nativeImageBytes.load();
    for(const auto& entry:entries){const auto at=reinterpret_cast<std::uintptr_t>(entry.target);
        if(bytes&&at>=base&&at-base<bytes){installStatus=MH_ERROR_NOT_EXECUTABLE;return false;}}
    const auto result=InstallEntries(entries,api);
    installStatus=result.status;retained=result.retained;rollbackFailed=result.rollbackFailed;
    if(result.success){for(unsigned i=0;i<entries.size();++i)installedTargets[i]=entries[i].target;active.store(true,std::memory_order_release);}
    return result.success;
}
inline bool MatchTable(void* const* table){
    if(!active.load(std::memory_order_acquire))return false;
    for(unsigned i=0;i<Slots.size();++i)if(table[Slots[i]]!=installedTargets[i]){targetMismatch=true;return false;}
    return true;
}
inline Snapshot CurrentSnapshot(){
    auto result=recorder.Read();result.enabled=requested.load();result.installed=active.load();
    result.waitingDevice=result.enabled&&!attempted.load();result.targetMismatch=targetMismatch.load();result.rollbackFailed=rollbackFailed.load();
    result.installStatus=installStatus.load();result.retainedHookCount=retained.load();
    result.nativeImageBase=nativeImage.load();result.nativeImageBytes=nativeImageBytes.load();result.nativeRangeConfigured=result.nativeImageBase&&result.nativeImageBytes;
    return result;
}
}
