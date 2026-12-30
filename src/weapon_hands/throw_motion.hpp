#pragma once
#include "native_camera_math.hpp"
#include <algorithm>
#include <cstdint>

namespace ThrowMotion {
using namespace NativeCameraMath;
constexpr float Press = .55f, Release = .4f;
constexpr float SpeedLimit = 16.f; // m/s, below the thrown-weapon sweep cutoff
constexpr std::uint32_t WindowMs = 70;

inline Vec3 Launch(Vec3 velocity) {
    const float speed = std::sqrt(Dot(velocity, velocity));
    if (!std::isfinite(speed) || speed < .3f || speed > 30.f) return {};
    // Deliberate swings get progressively more reach. Leave a light toss alone.
    const float gain = 1.f + .45f * std::clamp((speed - 1.f) / 5.f, 0.f, 1.f);
    return Scale(velocity, (std::min)(gain, SpeedLimit / speed));
}

// One tracker per physical hand. Positions are in metres in the runtime's
// tracking space, so walking with the stick cannot add throw velocity.
struct History {
    Vec3 anchor{}, peak{}, latest{};
    double start = 0, peakTime = 0, last = 0;
    bool valid = false;

    struct Point { double time = 0; Vec3 position{}; };
    static constexpr unsigned capacity = 24;
    Point path[capacity]{};
    unsigned next = 0, count = 0;

    // Compare the opening impulse with the last few centimetres actually
    // traced by this grip. An isolated lateral velocity at finger release
    // must not turn a straight throw. No head or actor forward bias.
    Vec3 Opening(Vec3 velocity, Vec3 position) const {
        const float flat2 = velocity.x*velocity.x + velocity.z*velocity.z;
        if (count < 2 || flat2 < .9f*.9f) return velocity;
        Vec3 stroke{}, tail{};
        double span = 0;
        for (unsigned i = 0; i < count; ++i) {
            const auto& point = path[(next + capacity - 1 - i) % capacity];
            const double dt = last - point.time;
            if (dt > .060) break;
            stroke = Subtract(position, point.position);
            stroke.y = 0;
            if (span < .012) tail = stroke;
            span = dt;
            if (span >= .043) break;
        }
        const float distance2 = Dot(stroke, stroke);
        if (span < .022 || !Finite(stroke) || distance2 < .035f*.035f ||
            distance2 > float(14.*14.*span*span) || Dot(tail,stroke) < 0) return velocity;
        const float alignment = Dot(velocity, stroke) / std::sqrt(flat2 * distance2);
        if (alignment > .94f || alignment < -.65f) return velocity;
        const auto corrected = Scale(stroke, std::sqrt(flat2 / distance2));
        return {corrected.x, velocity.y, corrected.z};
    }

    Vec3 Sample(double time, Vec3 position, Vec3 velocity, bool measured) {
        if (!std::isfinite(time) || !Finite(position)) {
            *this = {};
            return {};
        }
        if (!valid || time < last || time - last > WindowMs * .001) {
            *this = {};
            valid = true;
            start = time;
            anchor = position;
        }
        last = time;
        if (!count || time - path[(next + capacity - 1) % capacity].time >= .003) {
            path[next] = {time, position};
            next = (next + 1) % capacity;
            if (count < capacity) ++count;
        }
        const double dt = time - start;
        // Some runtimes have no grip velocity. Accumulate a useful baseline
        // before differentiating, even if the host polls every two milliseconds.
        if (dt >= .008) {
            const Vec3 estimate = Scale(Subtract(position, anchor), float(1. / dt));
            anchor = position;
            start = time;
            if (!measured) {
                if (!Finite(estimate) || Dot(estimate, estimate) > 14.f * 14.f) {
                    *this = {};
                    return {};
                }
                latest = estimate;
            }
        }
        if (measured) {
            if (!Finite(velocity) || Dot(velocity, velocity) > 900.f) {
                *this = {};
                return {};
            }
            latest = velocity;
        }
        // Fingers often open just after the fastest part of a swing. Retain
        // a short, fading peak, and discard it as soon as the hand reverses.
        const float speed2 = Dot(latest, latest);
        const float age = float(time - peakTime);
        const float weight = std::clamp((.065f - age) / .045f, 0.f, 1.f);
        const Vec3 recent = Scale(peak, weight);
        const float recent2 = Dot(recent, recent);
        if (recent2 <= speed2 || recent2 < 1.f ||
            (speed2 > .09f && Dot(recent, latest) < .6f * std::sqrt(recent2 * speed2))) {
            peak = latest;
            peakTime = time;
            return latest;
        }
        // Preserve the opening direction when still moving purposefully.
        if (speed2 > 1.f) return Scale(latest, std::sqrt(recent2 / speed2));
        return recent;
    }
};
} // namespace ThrowMotion
