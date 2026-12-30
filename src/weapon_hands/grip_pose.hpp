#pragma once
#include "hands_math.hpp"
#include "native_hands_kl2.hpp"
#include "native_hands_math.hpp"
#include "native_weapon_kl2_math.hpp"

namespace GripPose {
using namespace NativeCameraMath;

inline bool Captured(const HandsIPC::Frame& input, unsigned h, const HandsIPC::ReleaseSample& edge) {
    return h < 2 && input.grip[h] <= ThrowMotion::Release && edge.tick &&
           input.tick - edge.tick <= ThrowMotion::WindowMs &&
           HandsMath::ValidHeadReference(edge.head) && HandsMath::ValidPose(edge.hand);
}

struct Target {
    CameraPose controller{}, wrist{};
    Vec3 velocity{};
    bool captured = false;
};

// Project the press or opening sample through the same camera and axes as
// the render solve. Transfer only its controller-to-wrist offset, preserving
// the authored socket and left-hand mirror without smoothing the origin.
inline Target Resolve(const NativeHandsKL2::VisualFrame& frame, unsigned h,
                      const HandsIPC::Frame& input, const HandsIPC::ReleaseSample& edge = {}) {
    if (h > 1 || !frame.controllerValid[h] || frame.recenterAck != input.recenterAck) return {};
    Target out{frame.controllerWrist[h], frame.finalWrist[h]};
    if (!HandsMath::ValidPose(input.hands[h]) || !HandsMath::ValidHeadReference(input.head)) return out;
    const bool captured = Captured(input, h, edge);
    const auto& hand = captured ? edge.hand : input.hands[h];
    const auto& head = captured ? edge.head : input.head;
    CameraPose current;
    if (!NativeHandsMath::TrackedController(frame.centre, frame.trackingOrientation,
            hand.orientation, hand.position, head.position, h, frame.unitsPerMetre, current)) return out;
    const auto shift = Subtract(current.position, out.controller.position);
    const float limit = .65f * frame.unitsPerMetre;
    if (Dot(shift, shift) > limit * limit) return out; // discontinuous tracking
    const auto local = NativeWeaponKL2Math::ToLocal(out.controller, out.wrist);
    out.wrist = NativeWeaponKL2Math::ToWorld(current, local);
    out.controller = current;
    if (captured) {
        out.captured = true;
        out.velocity = ThrowMotion::Launch(MapTracking(frame.centre.basis,
            Rotate(Conjugate(frame.trackingOrientation), edge.velocity)));
    }
    return out;
}
} // namespace GripPose
