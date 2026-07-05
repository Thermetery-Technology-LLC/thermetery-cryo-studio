// ============================================================================================
// cryo/plate/sample.hpp — sample-plate mesh generator (1:1 port of src/engine/plate/sample.ts).
//
// generateSamplePlate(): the 5-bore reference cold plate the validation ledger and the module
// goldens are built on. makeBoxMesh(): an axis-aligned box as 12 triangles (36 f32) — the
// primitive generateSamplePlate composes. Vertex/triangle emission order is load-bearing for
// voxel parity (the winding and vertex order feed the signed-crossing rasterizer verbatim).
// ============================================================================================
#pragma once

#include <array>

#include "cryo/types.hpp"  // TriangleMesh

namespace cryo::plate {

using V3 = std::array<double, 3>;

/// The reference sample plate (meters). Deterministic, argument-free.
cryo::TriangleMesh generateSamplePlate();

/// Axis-aligned box [min,max] as a closed triangle soup (12 triangles), meters.
cryo::TriangleMesh makeBoxMesh(const V3& min, const V3& max);

}  // namespace cryo::plate
