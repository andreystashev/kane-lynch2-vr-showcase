#pragma once

#include "native_camera_math.hpp"
#include <cstdint>

namespace NativeBodyKL2 {
// Only called by the actual GPU camera consumer. ClearFrame retires context
// after a scene/UI switch, retaining smoothing history for the next pair.
void SetFrame(const NativeCameraMath::CameraPose& trackedEye,std::uint64_t pairId,float units,bool faceView=true,
              std::uint32_t recenterAck=UINT32_MAX,NativeCameraMath::Vec3 lean={});
void ClearFrame();
NativeCameraMath::Vec3 Lean(std::uintptr_t player);
// Called only for the exact local-player GPU palette binder. rawRoot and the
// reconstructed original head/shoulders remain read-only; output is draw-local.
// Shoulder lines are right-minus-left positions in model space, before IK;
// bindShoulderLine uses the same bones in their immutable bind pose.
bool Adjust(std::uintptr_t player,const NativeCameraMath::CameraPose& rawRoot,
            NativeCameraMath::Vec3 rawHeadLocal,NativeCameraMath::Vec3 rawShoulderLine,
            NativeCameraMath::Vec3 bindShoulderLine,NativeCameraMath::CameraPose& correctedRoot,
            const NativeCameraMath::Vec3* headCentre=nullptr);
// Same render thread/player/stereo pair only, after Adjust freshly proved the
// ordinary NPC pair. Never reuse the worker's HUD/input context as ownership.
bool HumanShieldFrame(std::uintptr_t player,std::uint64_t pairId);

struct Stats {
    std::uint64_t frames=0,adjusted=0,rotated=0,rejected=0;
    std::uint64_t headAligned=0,headAlignRejected=0;
    std::uint64_t shoulderMeasured=0,shoulderFallback=0;
    std::uintptr_t player=0;
    std::uint64_t pairId=0;
    std::uint32_t threadId=0;
    float yawDegrees=0.f,correctionDegrees=0.f;
    float rawTorsoYawDegrees=0.f,animationYawDegrees=0.f,bindYawOffsetDegrees=0.f;
    // Draw-local X/Z shift; final head minus optical centre in X/Y/Z. Y may
    // differ intentionally under physical lean because native feet stay put.
    float headShiftMetres[2]{},headErrorMetres[3]{};
    std::uint64_t shieldFramePreserved=0;
    std::uintptr_t shieldVictim=0;
};
Stats Snapshot();
}
