#pragma once
#include <cstdint>

namespace NativeRendererKL2Profile {
// RVA derived from the actual A1 F144A0 movement-draw caller, verified
// against the pinned executable. A virtual renderer pointer is not an RVA.
constexpr std::uintptr_t BackendRva=0xB144A0;
}
