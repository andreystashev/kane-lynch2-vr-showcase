#pragma once
#include "physical_reload_kl2.hpp"
#include <vector>

namespace PhysicalReloadGeometryKL2 {
using namespace NativeCameraMath;
struct Vertex {Vec3 point{};std::uint32_t color=0;};
struct Mesh {std::vector<Vertex> vertices;};
// Magazines are native KL2 meshes. A missing or culled native packet must
// never turn one into an untextured procedural box as the camera moves.
// This empty overlay adapter preserves existing DLL consumers, allocates no
// vertices, and leaves public reload/host structures unchanged.
inline Mesh Build(const PhysicalReloadKL2::Visual&,std::uint32_t){return {};}
}
