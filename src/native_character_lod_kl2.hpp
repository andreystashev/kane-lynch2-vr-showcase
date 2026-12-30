#pragma once
#include "native_character_lod_kl2_math.hpp"
#include <cstdint>

namespace NativeCharacterLodKL2 {
using LogCallback=void(*)(const char*);
struct Sample {
    std::uint32_t tick=0;
    std::uintptr_t actor=0,entry=0,source=0;
    float nativeFov=0,trackedFov=0,originalScale=0,correctedScale=0,distance=0;
    // Legacy availableMask is entry+A: native prepared/request bookkeeping.
    // Actual resident child masks must be read separately; +A is not proof.
    unsigned selectedMask=0,availableMask=0,primitives=0;
    // Environment-only sampled reference; actual native mask stays selectedMask.
    std::uintptr_t entryVtable=0;
    unsigned trackedIndex=0,correctedIndex=0,trackedMask=0;
    bool referenceValid=false;
};
struct Stats {
    bool installed=false,enabled=false;
    std::uint64_t armed=0,armRejected=0,batches=0,batchRejected=0;
    std::uint64_t typedEntries=0,ownershipRejected=0,adjustedEntries=0,primitiveCount=0;
    Sample latest{};
    bool environmentEnabled=false;
    std::uint64_t environmentTypedEntries=0,environmentRejected=0,environmentAdjustedEntries=0;
    std::uint64_t environmentPrimitiveCount=0,environmentSamples=0;
    std::uint64_t environmentMissingLodFallbacks=0;
    std::uint64_t environmentEmptyPrepared=0,environmentResidentScans=0;
    std::uint64_t cameraDetailAdjusted=0,cameraDetailRejected=0;
    Sample cameraDetailLatest{};
    Sample environmentLatest{};
};
bool Install(LogCallback log);
void SetEnabled(bool enabled);
// Independent of the legacy NPC-only switch. The caller chooses its default.
// Keeps GPU projection/culling unchanged; the prepare hook can select a
// resident authored LOD after the native streaming request has run.
void SetEnvironmentEnabled(bool enabled);
// The exact CPU CopyHook must retire its token before every new native copy,
// including copies later rejected as stale/foreign. Arm only after a fresh,
// owned first-person Apply succeeded. Both calls stay on the native CPU thread.
void RetireVisibilityCopy();
void ArmVisibilityCopy(std::uintptr_t space,const NativeCameraKL2Math::Space& native,
                       const NativeCameraKL2Math::Space& tracked,std::uint32_t tick);
// After the real HMD projection builder, before auxiliary entry traversals.
// Correct only the exact camera render entry's independent detail scalar.
void CorrectCameraDetail(std::uintptr_t caller,float* projection,const NativeCameraKL2Math::Space* space);
Stats Snapshot();
}
