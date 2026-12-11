// ============================================================================================
// cryo/plate/voxelize.hpp — surface-mesh voxelizer (port of src/engine/plate/voxelize.ts).
//
// Signed-winding ray-crossing rasterizer over a uniform grid. Verbatim-carry (module golden
// gates bit-exact on the integer grid + solidCount): gridDim ceil-with-epsilon, JITTERS list +
// JITTER_Y_FACTOR 0.7548776662466927, signed-winding crossing intervals, zEps collapse. The
// default caps are NOT carried: since the E19 cap amendment (docs/PLAN-v2.md, 2026-12-08) the
// native defaults are MAX_TOTAL_CELLS and MAX_SOLID_CELLS below; the frozen web keeps 2.5M / 600k.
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

inline constexpr int64_t MAX_TOTAL_CELLS = 10'000'000;
/// D-V4-2 STRUCTURAL ceiling on total cells — the largest maxTotalCells override the engine honors
/// (both engines, identically). Correctness (not memory) limit: the linear cell index must stay a
/// signed 32-bit int (the web fdm.ts Int32Array workspaces + the native int index paths), so a cap
/// above 2^31−1 is REFUSED (GRID_CAP_UNSUPPORTED). Mirror of src/engine/plate/voxelize.ts.
inline constexpr int64_t MAX_STRUCTURAL_CELLS = 2'147'483'647;
inline constexpr int64_t MAX_SOLID_CELLS = 5'000'000;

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

/// E14/M3 (D-E14-13): what one rasterizeMeshInto pass contributed. `solidCount` counts cells this
/// pass turned from 0 to 1 (so N passes into one mask sum to the union's population); `parity
/// Columns` counts columns whose jitter ladder never produced a balanced crossing set (the
/// MESH_PARITY signal). Neither is a cap decision — the caps stay with voxelize().
struct RasterizeStats {
  int64_t solidCount{0};
  int64_t parityColumns{0};
};

/// E14/M3 (D-E14-13) — the mesh → solid inner loop of voxelize(), with the grid GIVEN.
///
/// Rasterizes `mesh` into the EXISTING mask `solid` (length nx·ny·nz, x-fastest, cells already
/// set stay set) over the grid whose origin is (ox, oy, oz) and whose edge length is dx. This is
/// a pure EXTRACTION: the JITTERS ladder, the signed-winding intervals, the zEps collapse, the
/// bucket-order-dependent stable_sort tie-break and the ascending-block counter reduction are
/// carried verbatim, so voxelize() — now a thin wrapper that still derives the grid from its one
/// mesh and still enforces both caps — is byte-identical to the pre-extraction code.
///
/// TRAP, recorded because it decides byte identity (D-E14-13): the `xyScale` / `denomEps`
/// vertical-wall threshold is derived from the MESH bbox, NOT from the grid extent. Those are the
/// same thing in voxelize() only because origin == bbox min there. It stays mesh-derived here, so
/// a mesh rasterized into a LARGER given grid (M4's component bodies) keeps the exact threshold it
/// would have had on its own.
///
/// Preconditions (the caller owns them; voxelize() checks them before calling): dx finite and > 0,
/// nx/ny/nz ≥ 1, solid.size() == nx·ny·nz, and a finite mesh bbox. An empty mesh contributes
/// nothing and returns {0, 0}.
RasterizeStats rasterizeMeshInto(std::vector<uint8_t>& solid, const cryo::TriangleMesh& mesh,
                                 double ox, double oy, double oz, int64_t nx, int64_t ny,
                                 int64_t nz, double dx);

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
  bool capExceeded{false};
  /// E19 no-cap: the augmented grid total when it is above the caller's admissionTotalCells; set
  /// before any allocation, with an empty grid. Absent when admitted or when no total was given.
  std::optional<int64_t> memoryRefusedTotal{};
};

/// D-E8-1 voxel-level IHS augmentation: extend the grid DOWNWARD by ceil(t/dx) layers (origin.z
/// shifts), lift the existing solid mask up, and fill the new bottom layers solid under the slab
/// footprint (center STRICTLY inside — reproduces the fused-slab ray-cast). Same rule as the web.
/// admissionTotalCells (E19 no-cap): the largest augmented grid total the caller's memory
/// admission allows; above it memoryRefusedTotal is set and nothing is allocated. nullopt: none.
AugmentedGrid augmentGridForIhs(const VoxelGrid& grid, const cryo::IhsBlockSpec& ihs,
                               std::optional<int64_t> maxTotalCells = std::nullopt,
                               std::optional<int64_t> maxSolidCells = std::nullopt,
                               std::optional<int64_t> admissionTotalCells = std::nullopt);

/// E13/P0 (D-E13-1/2/3): per-body placement outcome from augmentGridForBodies. `cells` are the
/// body's voxels (all layers); `matingCells` has one entry per plate contact face (the top layer
/// for a legacy box). Both use AUGMENTED-grid indices and fixed (k, j, i) scan order, with
/// -x,+x,-y,+y,-z,+z direction order when a component cell owns several contacts.
/// Only `Placed` bodies have cells.
struct BodyPlacement {
  enum Status : uint8_t {
    Unplaced,   ///< not processed
    Placed,     ///< filled; cells/matingCells valid
    NoColumns,  ///< footprint selects no grid column
    NoMating,   ///< a footprint column has no plate solid above it
    NonPlanar,  ///< a footprint column's plate underside is not the bottom bbox plane (P0 limit)
    Overlap,    ///< collides with an earlier body
    ComponentUnresolved,  ///< missing/hidden runtime component mesh
    ComponentNotAdjacent, ///< a voxel island with no six-neighbour connection to the plate
    ComponentOutsideGrid, ///< extends outside the plate's XY lattice (never silently clipped)
    ComponentEmpty,       ///< rasterizes to no voxel (no centre lies strictly inside it at this dx)
    ComponentIntersectsPlate  ///< claims plate voxels (CAD interference)
  };
  Status status{Unplaced};
  /// ceil(h/dx) for a box; the realized k-extent of the rasterized mask for a component. ≥ 1.
  int64_t layers{0};
  /// Component bodies: columns whose jitter ladder never balanced (the MESH_PARITY signal).
  int64_t parityColumns{0};
  std::vector<int64_t> cells;
  std::vector<int64_t> matingCells;
  /// One entry per derived face, in body-cell then -x,+x,-y,+y,-z,+z order.
  /// A stepped cell may appear more than once in matingCells; mates are parallel to it.
  std::vector<int64_t> matingNeighbours{};
  /// Component region datum: CAD bbox x/y minimum and z maximum, in GRID-local metres.
  std::optional<std::array<double, 3>> regionDatum{};
};

struct BodyAugmentation {
  VoxelGrid grid;
  int64_t addedLayers{0};
  std::vector<BodyPlacement> placements;  ///< parallel to the input bodies
  bool capExceeded{false};
  /// E19 no-cap: as AugmentedGrid::memoryRefusedTotal.
  std::optional<int64_t> memoryRefusedTotal{};
};

/// E13/P0: hang N source bodies from the plate's underside — extend the grid DOWNWARD by the
/// tallest body (the IHS augment mechanism, origin.z shifts), then fill each body's footprint
/// columns (center STRICTLY inside, the slab-fill rule) over the layers directly under the mating
/// plane. Bodies that cannot be placed are reported via BodyPlacement::status, never silently
/// dropped. Pointers must outlive the call; the cell lists index the RETURNED grid.
/// E14/M4: component meshes are resolved by their persisted index, rasterized on the same
/// lattice and joined by derived six-neighbour contact faces. Whole z layers may be added
/// above/below; lateral overhang is explicitly refused rather than shifting the plate XY datum.
/// Every augmentation enforces total/solid caps; capExceeded is set before unsafe casts or allocation.
/// admissionTotalCells (E19 no-cap): as for augmentGridForIhs, checked after the caps.
BodyAugmentation augmentGridForBodies(const VoxelGrid& grid,
                                      const std::vector<const cryo::SourceBodySpec*>& bodies,
                                      const std::vector<std::optional<cryo::TriangleMesh>>& components = {},
                                      std::optional<int64_t> maxTotalCells = std::nullopt,
                                      std::optional<int64_t> maxSolidCells = std::nullopt,
                                      std::optional<int64_t> admissionTotalCells = std::nullopt);

}  // namespace cryo::plate
