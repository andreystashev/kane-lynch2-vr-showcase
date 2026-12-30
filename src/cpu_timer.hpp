#pragma once
#include <windows.h>
#include <cstdint>

namespace FrameMetrics {
inline std::uint64_t Counter() {LARGE_INTEGER tick{};QueryPerformanceCounter(&tick);return tick.QuadPart;}
inline std::uint64_t ElapsedMicroseconds(std::uint64_t start,std::uint64_t end) {
    static const double frequency=[] {LARGE_INTEGER f{};QueryPerformanceFrequency(&f);return double(f.QuadPart);}();
    return frequency>0&&end>=start?static_cast<std::uint64_t>((end-start)*1000000.0/frequency):0;
}
inline std::uint64_t Microseconds(std::uint64_t start) {
    return ElapsedMicroseconds(start,Counter());
}
}
