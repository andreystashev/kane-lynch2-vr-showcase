#pragma once
#include <atomic>
#include <cstdint>

// The renderer and the obstacle scanner call the same native root getter.
// There may be only one detour. The scanner supplies a scoped callback on
// its simulation thread, leaving render threads and other actors untouched.
namespace NativeRootPoseKL2 {
inline constexpr std::uintptr_t Getter = 0x457110;
using Filter = void(*)(std::uintptr_t node, std::uintptr_t caller, float* position);
inline std::atomic<std::uintptr_t> producerImage{0};
inline thread_local Filter filter = nullptr;
}
