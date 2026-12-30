#pragma once
#include <cstdint>
#include "native_output_mapping_kl2_math.hpp"
#include "native_camera_math.hpp"
struct IDirect3DDevice9;

namespace NativePostprocessKL2 {
using IsStereoScene=bool(*)();
using LogCallback=void(*)(const char*);
struct Output {
    std::uint32_t width=0,height=0;
    NativeOutputMappingKL2Math::Rect destination{};
};
using OutputCallback=void(*)(const Output&);
struct Stats {
    std::uint64_t refractionMatched=0,refractionFixed=0,refractionRejected=0;
    std::uint64_t flareMatched=0,flareLevelled=0,flareRejected=0;
    std::uint64_t flareFamilies[3]{},flareGeometryLevelled=0;
    std::uint64_t smearGatherLevelled=0,smearFinalLevelled=0,smearLevelRejected=0;
    bool installed=false;
    std::uint64_t calls=0,historySkipped=0,rejected=0,restoreFailures=0;
    std::uint64_t inactive=0,backendRejected=0,shaderRejected=0,textureRejected=0,constantRejected=0,setupRejected=0;
    std::uint32_t lastShaderBytes=0;
    std::uint64_t lensCalls=0,finalLensNeutralized=0,smearLensNeutralized=0,lensIdentity=0;
    std::uint64_t lensInactive=0,lensRejected=0,lensBackendRejected=0,lensShaderRejected=0;
    std::uint64_t lensConstantRejected=0,lensSetupRejected=0,lensRestoreFailures=0;
    std::uint32_t lastLensShaderBytes=0;
    float finalLensOriginalZW[2]{},smearLensOriginalZW[2]{};
    bool deviceHooksInstalled=false;
    std::uint64_t deviceHookAttempts=0,deviceHookFailures=0,deviceObserveRejected=0;
    std::uint64_t deviceDraws[4]{},deviceNestedDraws=0,deviceInactive=0,deviceBackendRejected=0;
    std::uint64_t deviceNoShader=0,deviceShaderErrors=0,deviceUnknownShaderDraws=0;
    bool fastPath=true;
    std::uint64_t backendChecks=0,backendChecksAvoided=0;
    std::uint64_t deviceFinalMatched=0,deviceSmearMatched=0,deviceHistoryMatched=0;
    std::uint64_t deviceCensorMatched=0,deviceCensorNeutralized=0;
    float censorOriginalYZ[2]{};
    std::uint64_t deviceFinalNeutralized=0,deviceSmearNeutralized=0,deviceHistorySkipped=0,deviceLensIdentity=0;
    std::uint64_t deviceConstantRejected=0,deviceTextureRejected=0,deviceSetupRejected=0,deviceRestoreFailures=0;
    std::uint64_t shaderCacheHits=0,shaderCacheMisses=0,shaderCacheEvictions=0,shaderCacheClears=0;
    std::uint32_t shaderCacheCount=0,lastDeviceShaderBytes=0;
    // FNV-1a fingerprint is diagnostic, never authorizes a correction. Zero
    // means bytecode was not fetched (its size did not match any known pass).
    std::uint64_t lastDeviceShaderFingerprint=0;
    std::uint32_t unknownShaderSizes[16]{};
    std::uint64_t unknownShaderSizeCounts[16]{},unknownShaderSizeOverflow=0;
    bool outputHookInstalled=false;
    std::uint64_t outputHookFailures=0,outputObserved=0,outputAccepted=0,outputRejected=0;
    Output lastOutput{};
};
// Only verified native movement-history, nonlinear lens and flare-atlas draws
// are changed. Legacy lens draws retain c0.xy; censor retains c1.xw.
// Other native input/state is preserved and the entire register restored.
// The provider must describe the currently rendered, tracked stereo frame.
// The optional cheap predicate may reject impossible frames. It cannot
// authorize a correction, a smear continuation, or a resolution sample.
bool Install(IsStereoScene isStereoScene,LogCallback log,IsStereoScene mayBeStereoScene=nullptr);
// Register during startup, before the first ObserveDevice. Receives only a
// successfully written native final image on the current actual backbuffer.
// The caller owns per-frame/TLS lifetime; no surface references are retained.
void SetOutputCallback(OutputCallback callback);
using ProvideEffectEye=bool(*)(NativeCameraMath::CameraPose&);
void SetEffectEyeProvider(ProvideEffectEye provider);
using ProvideEffectProjection=bool(*)(float*);
void SetEffectProjectionProvider(ProvideEffectProjection provider);
// Render-thread device discovery. Installs four real draw hooks only after
// the pinned profile and the native backend/device relation are verified.
void ObserveDevice(IDirect3DDevice9* device);
// Call BEFORE Reset or device teardown; drops every cached COM shader ref.
// A null argument drops any observed device. Hooks themselves remain installed.
void ForgetDevice(IDirect3DDevice9* device=nullptr);
void SetFastPath(bool enabled);
void SetLevelLightStreaks(bool enabled);
Stats Snapshot();
}
