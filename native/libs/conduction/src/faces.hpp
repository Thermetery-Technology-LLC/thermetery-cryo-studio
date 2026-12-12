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
#include <functional>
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
/// `cancelled` (E19 run window, P9) is called on the calling thread only: once per k-layer of
/// the serial seed loop (before layer k) and once per 65,536 pops of the serial flood fill (just
/// before pops 1, 65,537, ...), never in the parallel sweep. When it returns true, it throws
/// cryo::conduction::SolveCancelled. Empty, or never true: the same bytes as without it.
std::vector<uint8_t> classifyVoids(const GridView& grid,
                                   const std::function<bool()>& cancelled = {});

/// collectBoundaryFaces: enumerate solid boundary faces per WettedMode (dir order 0:-x 1:+x
/// 2:-y 3:+y 4:-z 5:+z). E8/γ (D-E8γ-1): `baseLayers` (default 0) marks the meshed-IHS
/// load-face REGION — a face is LOAD-FACE-EXCLUDED (never wetted, never ambient, every mode)
/// iff (a) k < baseLayers (a slab layer, all six dirs) or (b) it is a −z face at k == baseLayers
/// (the original bottom plane). baseLayers = 0 ⇒ byte-identically the old isBottomPlane rule.
///
/// E14 (D-E14-8): `loadFaceMask` is an ADDITIVE per-(cell, dir) exclusion bitmask — a die pressed
/// against a face blocks coolant there, so a loaded face may not also be a wetted face. Length
/// nx·ny·nz, bit `dir` of entry `idx` set ⇒ that ONE face of that ONE cell is load-face-excluded.
/// Per (cell, dir) and never per cell: unwetting a whole cell would un-cool the +z face of a bar
/// that is loaded on ±x, which is precisely the owner's RAM case. `nullptr` (the default) ⇒ the
/// third predicate term short-circuits and the loop is byte-identical to the shipped one,
/// including its ascending-block emission order (the E9γ per-face regime index space and the
/// Robin Σh·A accumulation order both depend on it).
BoundaryFaces collectBoundaryFaces(const GridView& grid, const std::vector<uint8_t>& cls,
                                   WettedMode mode, int64_t baseLayers = 0,
                                   const std::vector<uint8_t>* loadFaceMask = nullptr);

/// findLoadedCells: for each (i,j) column whose center lies inside the rect, the LOWEST solid
/// voxel of that column.
std::vector<int64_t> findLoadedCells(const GridView& grid, const LoadRect& rect);

/// E14 (D-E14-5): findLoadedCells generalized to any of the six axis-aligned faces — a SIBLING,
/// never an edit (`findLoadedCells` is pinned by four `modules/voxelize` fixtures, jet_seam and
/// the 48-case golden ledger). `dir` names the OUTWARD face normal in the BoundaryFaces::dir
/// convention (0:−x 1:+x 2:−y 3:+y 4:−z 5:+z); out-of-range returns empty.
///
/// Sweep axis = dir/2. EVEN dir walks that index from 0 upward and takes the first solid; ODD dir
/// walks from the high end downward. The rect's in-plane parameterisation is ASCENDING WORLD-AXIS
/// ORDER (D-E14-7): `(x,w)` is the lower-numbered remaining world axis and `(y,d)` the higher, so
/// axis x ⇒ (y,z), axis y ⇒ (x,z), axis z ⇒ (x,y) — the shipped meaning. Coordinates are
/// GRID-LOCAL (relative to grid.origin), exactly like findLoadedCells; a caller holding
/// PLATE-local side-face coordinates must add its augmentation shift first (D-E14-7 —
/// `augmentGridForBodies`/`augmentGridForIhs` move origin[2] down by addedLayers·dx and leave
/// origin x/y alone, so an uncompensated side rect would slide the moment a body is added).
/// The eps-INCLUSIVE column rule (eps = 1e-9·dx, D-E14-16) and the clamp carry over unchanged, so
/// at `dir = 4` this reproduces findLoadedCells ELEMENT FOR ELEMENT, not merely as a set.
std::vector<int64_t> findLoadedCellsOnFace(const GridView& grid, const LoadRect& rect,
                                           int64_t dir);

}  // namespace cryo::conduction
