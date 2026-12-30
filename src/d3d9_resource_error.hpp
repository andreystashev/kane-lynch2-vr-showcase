#pragma once
#include <array>
#include <cstdint>

namespace D3D9Capture {
enum class ResourceErrorKind : std::uint32_t {
    AdditionalSwapChain,Texture,VolumeTexture,CubeTexture,VertexBuffer,IndexBuffer,
    RenderTarget,DepthStencilSurface,OffscreenPlainSurface,VertexDeclaration,VertexShader,PixelShader,Query
};
inline const char* ResourceErrorKindName(ResourceErrorKind kind){
    switch(kind){
    case ResourceErrorKind::AdditionalSwapChain:return "CreateAdditionalSwapChain";
    case ResourceErrorKind::Texture:return "CreateTexture";
    case ResourceErrorKind::VolumeTexture:return "CreateVolumeTexture";
    case ResourceErrorKind::CubeTexture:return "CreateCubeTexture";
    case ResourceErrorKind::VertexBuffer:return "CreateVertexBuffer";
    case ResourceErrorKind::IndexBuffer:return "CreateIndexBuffer";
    case ResourceErrorKind::RenderTarget:return "CreateRenderTarget";
    case ResourceErrorKind::DepthStencilSurface:return "CreateDepthStencilSurface";
    case ResourceErrorKind::OffscreenPlainSurface:return "CreateOffscreenPlainSurface";
    case ResourceErrorKind::VertexDeclaration:return "CreateVertexDeclaration";
    case ResourceErrorKind::VertexShader:return "CreateVertexShader";
    case ResourceErrorKind::PixelShader:return "CreatePixelShader";
    case ResourceErrorKind::Query:return "CreateQuery";
    }return "unknown";
}
struct ResourceErrorRecord {
    std::uint64_t serial=0,nativeSerial=0;
    ResourceErrorKind kind=ResourceErrorKind::AdditionalSwapChain;
    std::int32_t result=0;
    std::uintptr_t caller=0,device=0;
    std::uint32_t thread=0,tick=0,argumentCount=0;
    std::array<std::uint64_t,10> arguments{};
};
struct ResourceErrorSnapshot {
    bool enabled=false,installed=false,waitingDevice=false,targetMismatch=false,rollbackFailed=false,nativeRangeConfigured=false;
    std::int32_t installStatus=0;
    std::uint32_t retainedHookCount=0,count=0;
    std::uintptr_t nativeImageBase=0;
    std::uint32_t nativeImageBytes=0;
    std::uint64_t totalFailures=0,nativeFailures=0,foreignFailures=0,nativeOverflow=0,dropped=0;
    // The first32 native failures never overwrite each other. Concurrent publishers
    // may become visible out of serial order: consumers track a32-bit seen
    // mask indexed by nativeSerial-1, not a greatest-serial watermark.
    std::array<ResourceErrorRecord,32> records{};
    ResourceErrorRecord latest{};
    ResourceErrorRecord latestNative{};
};
// Configure before Install. Default false; the caller owns release/logging
// policy. Failed API calls alone publish metadata; no retries or allocations.
void SetResourceErrorDiagnostics(bool enabled);
void SetResourceErrorNativeImage(std::uintptr_t base,std::uint32_t bytes);
// Worker-only fixed-size copy. A failed API does not prove a fatal error or
// OOM (for example CreateQuery with a null output is a capability probe).
ResourceErrorSnapshot SnapshotResourceErrors();
}
