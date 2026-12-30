#pragma once
#include <windows.h>
#include <d3d9.h>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include "native_camera_kl2.hpp"

// Bounded metadata-only observations: no texture pixels, readback, shader
// changes or per-draw file writes. Re-armed at the native device Reset.
namespace NativeResolutionProbeKL2 {
struct Surface {unsigned width=0,height=0,format=0;};
struct Texture : Surface {unsigned levels=0,lod=0,minFilter=0,magFilter=0,mipFilter=0,maxMipLevel=0;};
struct Sample {
    DWORD tick=0;unsigned eye=0,depth=0,viewportWidth=0,viewportHeight=0;
    std::uint64_t pair=0;
    float projectionError=0;
    Surface targets[4]{};Texture textures[8]{};
};
struct Data {unsigned sceneSamples=0,censorSamples=0;Sample scene{},censor{};};
inline SRWLOCK gate=SRWLOCK_INIT;
inline Data data;
inline std::atomic<DWORD> lastSceneAttempt{0},lastCensorAttempt{0};
inline std::atomic<unsigned> epoch{1},sceneAttempts{0};
inline std::atomic<unsigned> sceneCount{0},censorCount{0};
inline Sample Read(IDirect3DDevice9* device){
    Sample s;s.tick=GetTickCount();DWORD depth=0;
    if(SUCCEEDED(device->GetRenderState(D3DRS_ZENABLE,&depth)))s.depth=depth;
    D3DVIEWPORT9 viewport{};if(SUCCEEDED(device->GetViewport(&viewport))){s.viewportWidth=viewport.Width;s.viewportHeight=viewport.Height;}
    for(unsigned i=0;i<4;++i){IDirect3DSurface9* target=nullptr;
        if(SUCCEEDED(device->GetRenderTarget(i,&target))&&target){D3DSURFACE_DESC d{};
            if(SUCCEEDED(target->GetDesc(&d)))s.targets[i]={d.Width,d.Height,unsigned(d.Format)};}
        if(target)target->Release();}
    for(unsigned i=0;i<8;++i){IDirect3DBaseTexture9* base=nullptr;
        if(SUCCEEDED(device->GetTexture(i,&base))&&base&&base->GetType()==D3DRTYPE_TEXTURE){
            auto* texture=static_cast<IDirect3DTexture9*>(base);D3DSURFACE_DESC d{};
            if(SUCCEEDED(texture->GetLevelDesc(0,&d))){auto& t=s.textures[i];t.width=d.Width;t.height=d.Height;t.format=d.Format;
                t.levels=texture->GetLevelCount();t.lod=texture->GetLOD();DWORD v=0;
                if(SUCCEEDED(device->GetSamplerState(i,D3DSAMP_MINFILTER,&v)))t.minFilter=v;
                if(SUCCEEDED(device->GetSamplerState(i,D3DSAMP_MAGFILTER,&v)))t.magFilter=v;
                if(SUCCEEDED(device->GetSamplerState(i,D3DSAMP_MIPFILTER,&v)))t.mipFilter=v;
                if(SUCCEEDED(device->GetSamplerState(i,D3DSAMP_MAXMIPLEVEL,&v)))t.maxMipLevel=v;}}
        if(base)base->Release();}
    return s;
}
inline bool WantScene(bool (*authorize)()=nullptr){
    if(sceneCount.load(std::memory_order_relaxed)>=8||sceneAttempts.load(std::memory_order_relaxed)>=64)return false;
    const auto now=GetTickCount(),last=lastSceneAttempt.load(std::memory_order_relaxed);
    if(last&&now-last<200)return false;
    lastSceneAttempt=now;
    if(authorize&&!authorize())return false;
    ++sceneAttempts;return true;
}
inline void Scene(IDirect3DDevice9* device){
    const auto generation=epoch.load();
    NativeCameraKL2::DrawProbe native;
    if(!NativeCameraKL2::ReadDrawProbe(native)||native.special)return;
    float error=0;for(unsigned i=0;i<16;++i){const float a=native.projection[i],b=native.expectedProjection[i];
        if(!std::isfinite(a)||!std::isfinite(b))return;error=std::fmax(error,std::fabs(a-b));}
    if(error>1e-5f)return;
    auto s=Read(device);if(!s.depth||!s.targets[0].width||!s.viewportWidth)return;
    s.eye=native.frame.eye;s.pair=native.frame.pairId;s.projectionError=error;
    AcquireSRWLockExclusive(&gate);if(epoch.load()==generation){data.scene=s;data.sceneSamples=++sceneCount;}ReleaseSRWLockExclusive(&gate);
}
inline void Censor(IDirect3DDevice9* device){
    if(censorCount.load(std::memory_order_relaxed)>=8)return;const auto now=GetTickCount(),last=lastCensorAttempt.load();
    if(last&&now-last<500)return;lastCensorAttempt=now;const auto generation=epoch.load();
    const auto s=Read(device);AcquireSRWLockExclusive(&gate);if(epoch.load()==generation){data.censor=s;data.censorSamples=++censorCount;}ReleaseSRWLockExclusive(&gate);
}
inline void Reset(){AcquireSRWLockExclusive(&gate);++epoch;data={};sceneCount=0;censorCount=0;sceneAttempts=0;lastSceneAttempt=0;lastCensorAttempt=0;ReleaseSRWLockExclusive(&gate);}
inline Data Snapshot(){AcquireSRWLockShared(&gate);const auto result=data;ReleaseSRWLockShared(&gate);return result;}
inline void WriteSample(FILE* f,const Sample& s){
    std::fprintf(f,"{\"tick\":%lu,\"eye\":%u,\"pair\":%llu,\"depth\":%u,\"projectionError\":%.8g,\"viewport\":[%u,%u],\"targets\":[",
        s.tick,s.eye,static_cast<unsigned long long>(s.pair),s.depth,s.projectionError,s.viewportWidth,s.viewportHeight);
    for(unsigned i=0;i<4;++i){if(i)std::fputc(',',f);const auto& t=s.targets[i];std::fprintf(f,"[%u,%u,%u]",t.width,t.height,t.format);}
    std::fputs("],\"textures\":[",f);
    for(unsigned i=0;i<8;++i){if(i)std::fputc(',',f);const auto& t=s.textures[i];
        std::fprintf(f,"{\"slot\":%u,\"width\":%u,\"height\":%u,\"format\":%u,\"levels\":%u,\"lod\":%u,\"min\":%u,\"mag\":%u,\"mip\":%u,\"maxMip\":%u}",
            i,t.width,t.height,t.format,t.levels,t.lod,t.minFilter,t.magFilter,t.mipFilter,t.maxMipLevel);}
    std::fputs("]}",f);
}
inline void WriteJSON(FILE* f){const auto d=Snapshot();
    std::fprintf(f,"\"resolutionProbe\":{\"sceneSamples\":%u,\"censorSamples\":%u,\"scene\":",d.sceneSamples,d.censorSamples);
    WriteSample(f,d.scene);std::fputs(",\"censor\":",f);WriteSample(f,d.censor);std::fputs("},",f);
}
}
