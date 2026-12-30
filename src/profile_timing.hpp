#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <atomic>
#include <cstdint>
// Optional sampled inclusive CPU timings. No per-draw logging or pixels.
namespace ProfileTiming {
enum Region {GPUBridge,RigPrepare,WeaponMesh,CameraParameter,PostprocessDraw,HudDraw,HudOverlay,ShadowPalette,DualControl,AimPreview,PaletteBind,HeadBind,ModelSpace,BuildViews,EmitLeft,EmitRight,ShaderLookup,Constants,Material,Count};
inline const char* Names[Count]={"gpuBridge","rigPrepare","weaponMesh","cameraParameter","postprocessDrawInclusive","hudDrawInclusive","handHudOverlay","trackedShadowPalette","dualControlInclusive","aimPreview","paletteBindInclusive","headPostBind","modelMetadata","buildViews","emitLeft","emitRight","shaderLookup","constantSetup","materialDraw"};
struct Counter {std::atomic<std::uint64_t> ticks{0},samples{0};};
inline Counter counters[Count];inline std::atomic<bool> enabled{false};
inline unsigned Stride(Region region){return region==BuildViews||region==EmitLeft||region==EmitRight?1:region==GPUBridge||region==HudOverlay||region==ShadowPalette||region==DualControl||region==AimPreview||region==PaletteBind||region==ModelSpace?1:61;}
struct Scope {
    Region region;LARGE_INTEGER start{};
    explicit Scope(Region r):region(r){
        if(!enabled.load(std::memory_order_relaxed))return;
        thread_local unsigned sequence[Count]{};
        if(sequence[r]++%Stride(r))return;QueryPerformanceCounter(&start);
    }
    ~Scope(){if(!start.QuadPart)return;LARGE_INTEGER end;QueryPerformanceCounter(&end);
        counters[region].ticks.fetch_add(static_cast<std::uint64_t>(end.QuadPart-start.QuadPart),std::memory_order_relaxed);
        counters[region].samples.fetch_add(1,std::memory_order_relaxed);}
};
inline double EstimatedMs(Region region){LARGE_INTEGER frequency;QueryPerformanceFrequency(&frequency);
    return double(counters[region].ticks.load(std::memory_order_relaxed))*Stride(region)*1000.0/double(frequency.QuadPart);}
}
