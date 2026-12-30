#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d9.h>
#include <cstdint>
#include "frame_pacing.hpp"
#include "d3d9_resource_error.hpp"

// D3D9 capture + stereo steering hooks for Kane & Lynch 2: Dog Days (Glacier,
// Direct3D 9). The capture path follows the proven Blood Money module
// (swapchain/device Present, Reset, GetRenderTargetData readback with a
// StretchRect fallback) and the transform hooks follow the proven Contracts
// module (SetTransform + SetVertexShaderConstantF steering).
namespace D3D9Capture {
using FrameCallback=bool(*)(const std::uint8_t* bgra,bool forceOpaque,std::uint32_t width,
    std::uint32_t height,std::uint32_t stride,std::uint64_t frameId,std::uint32_t tick,void* user);
using FrameBoundaryCallback=void(*)(void* user);
// Called on the render thread before readback, with the actual backbuffer.
using OverlayCallback=void(*)(IDirect3DDevice9*,IDirect3DSurface9*,void* user);
// kind: 0=D3DTS_VIEW, 1=D3DTS_PROJECTION, 2=D3DTS_WORLD. Return true and the
// (possibly modified) matrix is forwarded to the device.
using TransformCallback=bool(*)(int kind,float matrix[16],void* user);
using SetConstants=HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice9*,UINT,const float*,UINT);
constexpr unsigned MaxShaderConstants=256;
// The callback forwards the original data or its patched copy to submit once.
using ConstantCallback=HRESULT(*)(IDirect3DDevice9*,unsigned startRegister,const float* rows,
    unsigned registerCount,SetConstants submit,void* user);
using BeforeResetCallback=void(*)(IDirect3DDevice9*);
// -1 requests CPU compatibility capture, 0 drops a busy GPU frame, 1 publishes.
using GPUCallback=int(*)(IDirect3DDevice9*,IDirect3DSurface9*,unsigned,unsigned,std::uint64_t,std::uint32_t,void*);
void SetGPUCallback(GPUCallback callback);
using CaptureSurface=HRESULT(*)(IDirect3DDevice9*,IDirect3DSurface9*);
// S_FALSE holds the previous pair. E_NOTIMPL selects the ordinary Present.
using PairCallback=HRESULT(*)(IDirect3DDevice9*,IDirect3DSurface9*,CaptureSurface);
void SetPairCallback(PairCallback callback,void(*retire)());
using ViewCapture=bool(*)(IDirect3DDevice9*,IDirect3DSurface9*,void*);
bool WithPresentedBackbuffer(ViewCapture callback,void* user);
using RenderProgressCallback=void(*)(IDirect3DDevice9*);
void SetRenderProgressCallback(RenderProgressCallback callback);
// Before Install: request IMMEDIATE on native HAL creation/reset, with retry
// using the game's original parameters if the override is rejected.
void SetForceImmediate(bool enabled);
struct Stats {
    bool installed,enabled,presentHook,resetHook,transformHook,constantHook;
    // EndScene is a discovery bootstrap until Poll binds the real Present.
    bool endSceneTrigger;
    std::int32_t halCreateResult,nullrefCreateResult,swapchainResult,promotionResult;
    std::uint64_t presents,swapPresents,devicePresents,resets,captured,callbackDrops,failures;
    std::uint64_t endScenes;
    std::uint32_t width,height,formatCode;
    // Actual main backbuffer before transport downscaling; native HUD viewport gate.
    std::uint32_t backbufferWidth,backbufferHeight;
    std::uint32_t presentationInterval,backbufferCount;
    bool presentationKnown,windowed;
    bool forceImmediate,createDeviceHook;
    std::uint64_t immediateApplied,immediateFallbacks;
    std::int32_t lastCaptureResult,lastPresentResult,installResult;
    std::uint64_t resetCalls,resetFailures;
    std::int32_t lastResetResult;
    std::uint32_t resetWidth,resetHeight;
    bool resetPending;
    FramePacing::Summary pacing;
};
bool Install(FrameCallback onFrame,void* user,FrameBoundaryCallback onBoundary,
             TransformCallback onTransform,void* onTransformUser,
             ConstantCallback onConstants,void* onConstantUser,
             OverlayCallback onOverlay=nullptr,BeforeResetCallback beforeReset=nullptr);
void SetEnabled(bool value);
// Worker thread only: promote NULLREF bootstrap to the game's real Present.
void Poll();
// Render/HUD callers need counters only. Sorting the diagnostic distributions
// is explicit and reserved for the once-per-second status worker.
Stats Snapshot(bool includePacing=false);
// HUD needs only the current physical backbuffer extent. Same fresh atomic
// loads as Snapshot, without collecting diagnostic counters or distributions.
struct Dimensions {std::uint32_t width=0,height=0;};
Dimensions BackbufferDimensions();
}
