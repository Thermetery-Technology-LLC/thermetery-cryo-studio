// ============================================================================================
// cryo/plate/voxelize.hpp — surface-mesh voxelizer (1:1 port of src/engine/plate/voxelize.ts).
//
// Signed-winding ray-crossing rasterizer over a uniform grid. Verbatim-carry (module golden
// gates bit-exact on the integer grid + solidCount): MAX_TOTAL_CELLS 2.5M / MAX_SOLID_CELLS
// 600k caps, gridDim ceil-with-epsilon, JITTERS list + JITTER_Y_FACTOR 0.7548776662466927,
// signed-winding crossing intervals, zEps collapse.
//
// The POST-voxelization geometry (classifyVoids / collectBoundaryFaces / findLoadedCells) is
// NOT here — it is reused from cryo_conduction (faces.cpp), already golden-gated against this
// same module's fixtures. This module owns only mesh → VoxelGrid.
// ============================================================================================
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "cryo/types.hpp"  // VoxelGridInfo, TriangleMesh, SimWarning

namespace cryo::plate {

inline constexpr int64_t MAX_TOTAL_CELLS = 2'500'000;
/// D-V4-2 STRUCTURAL ceiling on total cells — the largest maxTotalCells override the engine honors
/// (both engines, identically). Correctness (not memory) limit: the linear cell index must stay a
/// signed 32-bit int (the web fdm.ts Int32Array workspaces + the native int index paths), so a cap
/// above 2^31−1 is REFUSED (GRID_CAP_UNSUPPORTED). Mirror of src/engine/plate/voxelize.ts.
inline constexpr int64_t MAX_STRUCTURAL_CELLS = 2'147'483'647;
inline constexpr int64_t MAX_SOLID_CELLS = 600'000;

struct VoxelGridEstimate {
  int64_t nx{0};
  int64_t ny{0};
  int64_t nz{0};
  int64_t total{0};
};

/// Exact grid shape used by voxelize, exposed so presentation never duplicates its epsilon rule.
/// Dimensions/products beyond MAX_STRUCTURAL_CELLS saturate at MAX_STRUCTURAL_CELLS + 1 so an
/// arbitrarily fine positive voxel size is refused by the normal cap path without integer overflow.
VoxelGridEstimate voxelGridEstimate(const std::array<double, 3>& extents, double voxelSize);

/// VoxelGrid extends VoxelGridInfo (nx,ny,nz,dx,origin) with the occupancy mask.
struct VoxelGrid : cryo::VoxelGridInfo {
  /// 1 = solid, 0 = void; length nx·ny·nz, x-fastest (i + nx*(j + ny*k)).
  std::vector<uint8_t> solid;
};

/// Tagged result: ok ⇒ {grid, solidCount}; !ok ⇒ {error}. warnings always present.
struct VoxelizeOutcome {
  bool ok{false};
  VoxelGrid grid;                       ///< Valid iff ok.
  int64_t solidCount{0};                ///< Valid iff ok.
  std::string error;                    ///< Set iff !ok (mirrors the TS `error` string).
  std::vector<cryo::SimWarning> warnings;
};

/// Voxelize a triangle soup at the given uniform edge length (m). Enforces the cell caps
/// (over-cap ⇒ ok=false with the same error text the TS emits). D-V4-2: `maxTotalCells` overrides
/// the total-cell cap (nullopt ⇒ MAX_TOTAL_CELLS, byte-identical); D-V4-7: `maxSolidCells` overrides
/// the solid-cell (solver-unknown) cap (nullopt ⇒ MAX_SOLID_CELLS, byte-identical). A cap above
/// MAX_STRUCTURAL_CELLS is refused (GRID_CAP_UNSUPPORTED). Mirror of the TS
/// voxelize(mesh, voxelSize, maxTotalCells?, maxSolidCells?).
VoxelizeOutcome voxelize(const cryo::TriangleMesh& mesh, double voxelSize,
                         std::optional<int64_t> maxTotalCells = std::nullopt,
                         std::optional<int64_t> maxSolidCells = std::nullopt);

// ---------------------------------------------------------------------------
// E8/α — meshed IHS-slab augmentation (D-E8-1) + coverage geometry (D-E8-2/4).
// 1:1 port of the src/engine/plate/voxelize.ts helpers (same arithmetic expressions).
// ---------------------------------------------------------------------------

enum class SlabCoverage { Inside, Outside, Partial };

/// D-E8-2 dedicated geometric PRE-PLACEMENT check: classify a source rect footprint against the
/// IHS slab footprint as fully Inside, fully Outside, or Partial. 1e-9 m tolerance; edge-flush ⇒
/// Inside. Same expression as the web.
SlabCoverage rectSlabCoverage(double rx, double ry, double rw, double rd, const cryo::IhsBlockSpec& ihs);

/// D-E8-4 clamped 45°-cone spread ratio (all lengths in METERS). Each side grows toward the slab
/// edge by min(t, distance to that slab edge); t = ihs.thicknessMm * 1e-3. Same expression as web.
double ihsSpreadRatio(double rx, double ry, double rw, double rd, const cryo::IhsBlockSpec& ihs, double t);

/// D-E8-2 voxel-resolution pre-placement check (review engine MINOR-1): does every eps-INCLUSIVE
/// loaded column of a continuously-'inside' source fall on an eps-EXCLUSIVE slab-fill column?
/// Pure column arithmetic (the same expressions findLoadedCells / augmentGridForIhs use);
/// false ⇒ the source is edge-flush at this voxel size and must be refused (IHS_PARTIAL_OVERLAP).
/// 1:1 with the web ihsLandingContained.
bool ihsLandingContained(int64_t nx, int64_t ny, double dx, double rx, double ry, double rw,
                         double rd, const cryo::IhsBlockSpec& ihs);

struct AugmentedGrid {
  VoxelGrid grid;
  int64_t addedLayers{0};
};

/// D-E8-1 voxel-level IHS augmentation: extend the grid DOWNWARD by ceil(t/dx) layers (origin.z
/// shifts), lift the existing solid mask up, and fill the new bottom layers solid under the slab
/// footprint (center STRICTLY inside — reproduces the fused-slab ray-cast). Same rule as the web.
AugmentedGrid augmentGridForIhs(const VoxelGrid& grid, const cryo::IhsBlockSpec& ihs);

/// E13/P0 (D-E13-1/2/3): per-body placement outcome from augmentGridForBodies. `cells` are the
/// body's voxels (all layers) and `matingCells` its top layer, both in AUGMENTED-grid indices and
/// fixed (k, j, i) scan order. Only `Placed` bodies have cells.
struct BodyPlacement {
  enum Status : uint8_t {
    Unplaced,   ///< not processed
    Placed,     ///< filled; cells/matingCells valid
    NoColumns,  ///< footprint selects no grid column
    NoMating,   ///< a footprint column has no plate solid above it
    NonPlanar,  ///< a footprint column's plate underside is not the bottom bbox plane (P0 limit)
    Overlap     ///< collides with an earlier body
  };
  Status status{Unplaced};
  int64_t layers{0};  ///< ceil(h/dx), ≥ 1
  std::vector<int64_t> cells;
  std::vector<int64_t> matingCells;
};

struct BodyAugmentation {
  VoxelGrid grid;
  int64_t addedLayers{0};
  std::vector<BodyPlacement> placements;  ///< parallel to the input bodies
};

/// E13/P0: hang N source bodies from the plate's underside — extend the grid DOWNWARD by the
/// tallest body (the IHS augment mechanism, origin.z shifts), then fill each body's footprint
/// columns (center STRICTLY inside, the slab-fill rule) over the layers directly under the mating
/// plane. Bodies that cannot be placed are reported via BodyPlacement::status, never silently
/// dropped. Pointers must outlive the call; the cell lists index the RETURNED grid.
BodyAugmentation augmentGridForBodies(const VoxelGrid& grid,
                                      const std::vector<const cryo::SourceBodySpec*>& bodies);

}  // namespace cryo::plate
