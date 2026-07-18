// ============================================================================================
// faces.hpp — geometric BC plumbing ported from src/engine/plate/voxelize.ts.
//
// classifyVoids + collectBoundaryFaces (+ wettedVoid) + findLoadedCells, verbatim-semantics
// transliteration of the TS (same names, same constants, same traversal order). The mesh→solid
// VOXELIZER itself is N4.1 and lives elsewhere; this file starts from a solid mask and produces
// the boundary conditions the FDM assembly needs.
//
// Void classes (mirror voxelize.ts):
//   CELL_SOLID = 0, VOID_OUTSIDE = 1, VOID_INTERNAL = 2.
// ============================================================================================
#pragma once

#include <cstdint>
#include <vector>

namespace cryo::conduction {

inline constexpr uint8_t CELL_SOLID = 0;
inline constexpr uint8_t VOID_OUTSIDE = 1;
inline constexpr uint8_t VOID_INTERNAL = 2;

enum class WettedMode { InternalChannels, AllExceptBase };

/// Minimal grid view for the face ports (mirrors voxelize.ts VoxelGrid's used fields).
struct GridView {
  int64_t nx{0};
  int64_t ny{0};
  int64_t nz{0};
  double dx{0.0};
  const std::vector<uint8_t>* solid{nullptr};  ///< length nx·ny·nz, x-fastest.
};

/// Rectangle heat source in plate-local coordinates (mirrors HeatSourceRect's geometry).
struct LoadRect {
  double x{0.0};
  double y{0.0};
  double w{0.0};
  double d{0.0};
};

/// Boundary faces (mirror voxelize.ts BoundaryFaces).
struct BoundaryFaces {
  std::vector<int64_t> wetted;            ///< owning solid cell per wetted face.
  std::vector<int64_t> wettedVoid;        ///< void neighbor per wetted face (-1 = outside grid).
  /// Parallel to `wetted`: the outward FACE-NORMAL index (dir 0:-x 1:+x 2:-y 3:+y 4:-z 5:+z) of
  /// that wetted face (E7α, D-E7-19). The bath natural-convection closure keys orientation off
  /// it (0–3 ⇒ vertical, 4 ⇒ hot-face-down, 5 ⇒ hot-face-up); it cannot be recovered from
  /// wettedVoid − wetted because wettedVoid = −1 on domain-boundary faces. Additive: consumers
  /// that ignore it are unaffected.
  std::vector<int64_t> dir;
  std::vector<int64_t> exteriorUnwetted;  ///< ambient-candidate exterior faces.
};

/// classifyVoids: CELL_SOLID for solids; voids 6-connected to a domain-boundary void are
/// VOID_OUTSIDE; the rest (enclosed cavities) are VOID_INTERNAL.
std::vector<uint8_t> classifyVoids(const GridView& grid);

/// collectBoundaryFaces: enumerate solid boundary faces per WettedMode (dir order 0:-x 1:+x
/// 2:-y 3:+y 4:-z 5:+z). E8/γ (D-E8γ-1): `baseLayers` (default 0) marks the meshed-IHS
/// load-face REGION — a face is LOAD-FACE-EXCLUDED (never wetted, never ambient, every mode)
/// iff (a) k < baseLayers (a slab layer, all six dirs) or (b) it is a −z face at k == baseLayers
/// (the original bottom plane). baseLayers = 0 ⇒ byte-identically the old isBottomPlane rule.
BoundaryFaces collectBoundaryFaces(const GridView& grid, const std::vector<uint8_t>& cls,
                                   WettedMode mode, int64_t baseLayers = 0);

/// findLoadedCells: for each (i,j) column whose center lies inside the rect, the LOWEST solid
/// voxel of that column.
std::vector<int64_t> findLoadedCells(const GridView& grid, const LoadRect& rect);

}  // namespace cryo::conduction
