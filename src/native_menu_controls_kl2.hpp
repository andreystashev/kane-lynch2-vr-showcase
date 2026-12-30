#pragma once
#include <cstdint>
namespace NativeMenuControlsKL2 {
struct Stats {
    bool installed=false,ready=false;
    std::uint64_t calls=0,readyFrames=0,queued=0,full=0,rejected=0;
    std::uintptr_t input=0,receiver=0;
};
bool Install(void(*log)(const char*));
Stats Snapshot();
}
