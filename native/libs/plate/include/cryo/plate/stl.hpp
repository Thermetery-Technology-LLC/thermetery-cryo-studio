// ============================================================================================
// cryo/plate/stl.hpp — STL parser (1:1 port of src/engine/plate/stl.ts).
//
// Binary detection FIRST (byteLength == 84 + 50·n, LE u32 triangle count at offset 80 — some
// binary exporters begin with "solid"), ASCII fallback. Degenerate triangles dropped with the
// NEGATED predicate `!(|e1×e2|² > 0)` (so NaN cross products are also dropped). Positions are
// f32 (identical double→float single-rounding to JS Float32Array store). Exact semantics are
// load-bearing for voxel parity — the module golden bit-compares f32 positions.
// ============================================================================================
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "cryo/types.hpp"  // TriangleMesh

namespace cryo::plate {

/// Parse an STL blob (binary-detect-first, ASCII fallback). Returns a TriangleMesh with 9
/// f32 per surviving triangle. Malformed/empty input yields an empty mesh (mirrors the TS
/// which returns { positions: new Float32Array(0) } rather than throwing).
cryo::TriangleMesh parseSTL(const std::vector<uint8_t>& bytes);

/// Uniformly scale every vertex position by `factor` (fresh mesh; f32 store).
cryo::TriangleMesh scaleMesh(const cryo::TriangleMesh& mesh, double factor);

struct MeshBounds {
  std::array<double, 3> min{};
  std::array<double, 3> max{};
};

/// Axis-aligned bounding box over all vertices (empty mesh ⇒ zeros, mirroring the TS).
MeshBounds meshBounds(const cryo::TriangleMesh& mesh);

}  // namespace cryo::plate
