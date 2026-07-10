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

enum class RotAxis : uint8_t { X, Y, Z };

/// Returns a NEW mesh with every vertex rotated by `turns` × 90° right-handed about `axis`,
/// through the origin. PINNED: implemented as exact coordinate permutation + negation — no
/// trig, no matrix multiply — so f32 values pass through bit-identically (the web golden bit-
/// compares). One +90° turn:
///   x: (x, y, z) → (x, −z, y)
///   y: (x, y, z) → (z, y, −x)
///   z: (x, y, z) → (−y, x, z)
/// `turns` may be any integer (negative included); normalized ((turns % 4) + 4) % 4. Triangle
/// order and winding are whatever the permutation yields. Always returns a fresh mesh, even
/// for 0 turns (matches scaleMesh's fresh-mesh convention).
cryo::TriangleMesh rotateMesh90(const cryo::TriangleMesh& mesh, RotAxis axis, int turns);

/// Returns a NEW mesh with (dx, dy, dz) meters added per-axis. PINNED: a single f64 add
/// followed by one f32 store rounding — `static_cast<float>(double(p[i]) + d)` per axis — the
/// same single rounding as the web Float32Array store.
cryo::TriangleMesh translateMesh(const cryo::TriangleMesh& mesh, double dx, double dy,
                                 double dz);

/// Splits a mesh into connected components. PINNED semantics:
///  - Weld key: the EXACT f32 coordinate triple (the stored bit pattern, no epsilon) — STL
///    files repeat shared vertices byte-identically so exact welding is sufficient and
///    intentional. −0.0f is normalized to +0.0f before keying (matches the web string key,
///    where JS template-literal coercion `${-0}` === "0" welds −0.0 with +0.0).
///  - Triangles sharing >= 1 welded vertex are connected.
///  - Component order: ascending by each component's smallest triangle index in the input
///    mesh; triangle order WITHIN a component is preserved (input order). This makes the
///    persisted `hiddenBodies` indices deterministic across re-imports.
///  - Empty mesh ⇒ {}. Single component ⇒ one entry (a fresh mesh, not the input identity).
std::vector<cryo::TriangleMesh> splitComponents(const cryo::TriangleMesh& mesh);

}  // namespace cryo::plate
