#pragma once
#include <cstdint>
#include "vr_ipc.hpp"
#include "native_camera_math.hpp"
#include "physical_reload_kl2.hpp"
struct IDirect3DDevice9;
struct IDirect3DSurface9;
namespace HandsRenderer {
struct Stats {
    bool enabled=false,connected=false;
    std::uint32_t validHands=0,ageMs=0;
    std::uint64_t frames=0,hands=0,failures=0;
};
void Initialize(const wchar_t* folder);
// Render thread only, immediately before readback. Uses physical metres and
// the actual rendered asymmetric eye FOV. Native depth is intentionally not
// used until the game's postprocess depth surface is reliably identified.
bool Draw(IDirect3DDevice9* device,IDirect3DSurface9* backbuffer,
          const VRIPC::EyeMetadata& metadata,const float eyeOffset[3]);
bool DrawAimRays(IDirect3DDevice9* device,IDirect3DSurface9* backbuffer,const NativeCameraMath::CameraPose& eye,
    const float* projection,NativeCameraMath::Vec3 muzzle,NativeCameraMath::Vec3 shot,NativeCameraMath::Vec3 wrist,float units,
    const NativeCameraMath::Vec3* freshNativeHit=nullptr,float muzzlePreviewMetres=0);
Stats Snapshot();
// Final opaque-black comfort fade over the current eye, preserving D3D state.
bool DrawHeadFade(IDirect3DDevice9*,IDirect3DSurface9*,float alpha);
bool DrawReload(IDirect3DDevice9*,IDirect3DSurface9*,const NativeCameraMath::CameraPose& eye,const float* projection,
                const PhysicalReloadKL2::Visual& visual,std::uint32_t now);
} // namespace HandsRenderer
