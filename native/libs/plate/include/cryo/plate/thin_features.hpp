// ============================================================================================
// cryo/plate/thin_features.hpp — E18 / spec 2C: thin-feature measurement on the plate mesh.
//
// A wall, fin or coolant gap thinner than kMinCellsAcross cells cannot be resolved by the grid,
// and one that holds no voxel centre vanishes from a Uniform solve without trace. This module
// measures feature thickness on the CAD mesh itself, independent of any grid, and classifies the
// thin features against the grid a solve actually used.
//
// MEASURE (grid-independent, once per mesh). measureThinFeatures casts two rays from every
// triangle centroid: one along the inward normal (a WALL probe, through the solid) and one along
// the outward normal (a GAP probe, through the void). The normal comes from the vertex winding,
// (p1 - p0) x (p2 - p0) pointing OUT of the solid: the orientation the voxelizer's signed
// crossings already assume. The nearest hit beyond the distance floor wins (ties go to the
// smaller triangle index); it counts only if its normal opposes the source normal
// (dot <= -kThinFeatureOpposingCos), so chamfers and fillet tips leave no probe. Hits at or within
// 64 FLT_EPSILON of the bbox span are skipped, so coincident assembly faces never measure 0.
// A private BVH (the stable-sort midpoint split of adaptive_geometry.cpp) bounds the work; a
// triangle-test budget stops the pass with `skipped` set and no probes at all.
//
// CLASSIFY (per grid). Uniform classifyThinFeatures keeps the probes with
//     t + tolerance < kMinCellsAcross * h,
// h being the size of the cell that holds the probe midpoint, joins each kept probe's source and
// hit triangles and their edge-adjacent flagged triangles (per kind) by union-find, drops groups
// under h^2 of surface area, and calls a group LOST when over half its probe midpoints sit in a
// cell of the wrong occupancy (void for a wall, solid for a gap), UNRESOLVED otherwise.
// Adaptive selects probes against the leaves crossed by the segment and reuses the grouping.
//
// WARNINGS (registered in warnings_registry.cpp beside IHS_THIN_GRID, once per result like it):
// THIN_FEATURE_LOST {Warning}, THIN_FEATURE_UNRESOLVED {Warning}, THIN_FEATURE_CHECK_SKIPPED
// {Info}. Each message names the thinnest group of its code (kind, t, location in mm, h, the
// recommended cell size, the count of others); that recommendation resolves every thicker group.
// uniformThinFeatureWarnings builds the Uniform text, which also names the total cell cap when
// the recommended voxel size would exceed it and then offers Adaptive only when
// adaptivePlateCapabilityIssue returns null. preparePlate (simulate_prep.hpp) calls it between the
// vox.ok check and the NO_SOLID_VOXELS guard, so that refusal carries the warning too.
//
// THE RESOLUTION RULE. kMinCellsAcross and floorToTwoSigFigs are the one resolution rule shared
// by every spec: a feature of thickness t is resolved by a cell no larger than
// floorToTwoSigFigs((t + tolerance) / kMinCellsAcross). The E14 voxel advisor and 2A's wall hint
// call the same two names.
//
// REPEATED PREPARATIONS (step 2C.5b, spec 2C's risks table). A solve-for runs preparePlate once
// per probe and a cycle-coupled search once per candidate, all on one mesh. A
// ThinFeatureMeasurementCache holds the one measurement they share; preparePlate takes it as a
// trailing parameter (absent: measure in place, as before), and the solve-for orchestration in
// simulate.cpp and the coupled search's RunCache each own one. Only the measurement is cached:
// classification and text run per preparation against that preparation's grid and input, so the
// warnings are the same bytes with or without the cache.
//
// Determinism: double arithmetic only (no long double, D-E17-12), fixed traversal and tie rules,
// no threads, no clocks, no randomness. Same mesh => byte-identical measurement.
// ============================================================================================
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "cryo/plate/voxelize.hpp"  // VoxelGrid
#include "cryo/types.hpp"           // TriangleMesh

namespace cryo::plate {

/// The two-cell rule (D-E18-4): a feature needs at least this many cells across it.
inline constexpr int kMinCellsAcross = 2;

/// Triangle-test budget of one measurement pass: the Adaptive default
/// (GeometryPreparationLimits::maxTriangleQueries, adaptive_geometry.hpp).
inline constexpr std::size_t kThinFeatureTriangleTestBudget = 20'000'000;

/// A hit counts only when dot(source normal, hit normal) <= -kThinFeatureOpposingCos (30 degrees).
inline constexpr double kThinFeatureOpposingCos = 0.866;

/// Warning codes (warnings_registry.cpp). LOST and UNRESOLVED are Warning (D-E18-4); a skipped
/// check is Info. At most one of each per result.
inline constexpr const char* kThinFeatureLostCode = "THIN_FEATURE_LOST";
inline constexpr const char* kThinFeatureUnresolvedCode = "THIN_FEATURE_UNRESOLVED";
inline constexpr const char* kThinFeatureCheckSkippedCode = "THIN_FEATURE_CHECK_SKIPPED";

/// Quantize DOWN to 2 significant figures, never above the input; 0 for a non-positive or
/// non-finite input. Moved unchanged from the E14 voxel advisor (D-E14-24): the reconstruction
/// divides by an EXACT power of ten so the printed number and the applied number compare equal.
double floorToTwoSigFigs(double v);

enum class ThinFeatureKind : std::uint8_t {
  Wall = 0,  ///< Inward probe: solid material between two opposing faces (fin, wall, floor).
  Gap = 1    ///< Outward probe: void between two opposing faces (coolant gap, slot).
};

/// One paired probe: a ray from `source`'s centroid that met the opposing face `hit`.
struct ThinFeatureProbe {
  ThinFeatureKind kind{ThinFeatureKind::Wall};
  double thickness{0};                ///< Distance centroid -> hit along the normal, m.
  std::array<double, 3> midpoint{};   ///< Halfway along the probe, m (mesh frame).
  std::size_t source{0};              ///< Triangle index the probe starts on.
  std::size_t hit{0};                 ///< Triangle index the probe ends on.
  std::array<double, 3> halfSegment{}; ///< Signed half-length vector from midpoint toward hit, m.
  friend bool operator==(const ThinFeatureProbe&, const ThinFeatureProbe&) = default;
};

/// Grid-independent result of measureThinFeatures. Self-contained: classification needs only
/// this (triangle areas and edge adjacency ride along), so a caller may measure once and classify
/// against several grids or partitions.
struct ThinFeatureMeasurement {
  /// The triangle-test budget ran out: no probes are kept (THIN_FEATURE_CHECK_SKIPPED, Info).
  bool skipped{false};
  /// 4 FLT_EPSILON times the largest absolute vertex coordinate, m: absorbs float32 STL rounding.
  double tolerance{0};
  std::size_t triangleCount{0};
  /// Ray/triangle tests spent (deterministic; counts up to the budget when skipped).
  std::size_t triangleTests{0};
  /// Every counted probe, in ascending source order, Wall before Gap per source.
  std::vector<ThinFeatureProbe> probes;
  /// Per-triangle area, m^2 (0 for a degenerate triangle).
  std::vector<double> triangleArea;
  /// Edge adjacency by exact vertex coordinates, CSR: the neighbours of triangle t are
  /// adjacency[adjacencyOffset[t] .. adjacencyOffset[t + 1]), ascending.
  std::vector<std::size_t> adjacencyOffset;
  std::vector<std::size_t> adjacency;
};

/// The cell holding a point: its edge length and whether the grid filled it.
struct ThinFeatureCell {
  double size{0};    ///< h, m.
  bool solid{false};
};

/// Locates the cell holding a point (mesh frame, m). nullopt when the point lies outside the
/// grid: such a probe is ignored.
using ThinFeatureCellLookup =
    std::function<std::optional<ThinFeatureCell>(const std::array<double, 3>&)>;

/// One connected thin feature, described by its thinnest probe.
struct ThinFeatureGroup {
  ThinFeatureKind kind{ThinFeatureKind::Wall};
  /// Over half the group's probe midpoints sit in a cell of the wrong occupancy (the grid lost
  /// the feature); false means it survives with fewer than kMinCellsAcross cells (Unresolved).
  bool lost{false};
  double thickness{0};                ///< Minimum probe thickness t, m.
  std::array<double, 3> location{};   ///< Midpoint of the thinnest probe, m (mesh frame).
  double cellSize{0};                 ///< Local cell size reported for the thinnest probe, m.
  /// floorToTwoSigFigs((thickness + tolerance) / kMinCellsAcross), m: the cell size that
  /// resolves this group and every thicker one.
  double recommendedCellSize{0};
  double area{0};                     ///< Total area of the group's triangles, m^2.
  std::size_t probeCount{0};          ///< Kept probes whose source lies in the group.
  std::size_t wrongOccupancyCount{0}; ///< Of those, midpoints in a wrong-occupancy cell.
  std::vector<std::size_t> triangles; ///< The group's triangles, ascending.
};

/// Measure every triangle's paired probes. Never throws on bad geometry: degenerate or
/// non-finite triangles simply produce no probe. `maxTriangleTests` defaults to the Adaptive
/// budget; exceeding it returns `skipped` with no probes.
ThinFeatureMeasurement measureThinFeatures(
    const cryo::TriangleMesh& mesh,
    std::size_t maxTriangleTests = kThinFeatureTriangleTestBudget);

/// One measurement shared by the repeated preparations of one solve-for or one cycle-coupled
/// search (step 2C.5b). It holds a single entry. The key is everything measureThinFeatures reads:
/// the exact bits of mesh.positions (count and every float, compared bytewise, so -0 and +0 or
/// two NaN payloads are different keys) and the triangle-test budget. A lookup whose key differs
/// measures afresh and replaces the entry, so a different mesh can never be served a stale
/// measurement. Nothing about the grid is in the key because the measurement does not read the
/// grid: callers classify per preparation (classifyThinFeatures), so a different cell size reuses
/// the measurement and still gets its own groups and text. Not thread-safe: one owner, one thread
/// (the solve-for controller, or the coupled search's RunCache).
class ThinFeatureMeasurementCache {
 public:
  /// The measurement of `mesh` under `maxTriangleTests`, never null: the held one when the key
  /// matches, else a fresh measureThinFeatures that becomes the held one.
  std::shared_ptr<const ThinFeatureMeasurement> measure(
      const cryo::TriangleMesh& mesh,
      std::size_t maxTriangleTests = kThinFeatureTriangleTestBudget);
  /// Lookups that measured (misses) and lookups served from the entry (hits).
  std::size_t measurements() const { return measurements_; }
  std::size_t reuses() const { return reuses_; }

 private:
  std::vector<float> positions_;
  std::size_t budget_{0};
  std::shared_ptr<const ThinFeatureMeasurement> held_;
  std::size_t measurements_{0};
  std::size_t reuses_{0};
};

/// Metres as millimetres for message text, rounded to `sigFigs` significant figures (at least 1),
/// as "%.*g" rounds them but never in exponent form for a finite value: where %g would print an
/// exponent (below 1e-4 mm or at 10^sigFigs mm and above) the same rounded digits are written in
/// fixed notation, trailing zeros dropped. Every other value prints exactly as %g prints it. -0
/// prints as 0. The one formatter of the Uniform and Adaptive thin-feature texts.
std::string thinFeatureMmText(double metres, int sigFigs);

/// "(x, y, z) mm", each coordinate thinFeatureMmText with four significant figures.
std::string thinFeatureLocationText(const std::array<double, 3>& metres);

namespace detail {
/// Test and timing aid (step 2C.5b), not reachable from any design field, flag or UI: how many
/// times this process has run measureThinFeatures. Process-wide and relaxed; read a difference
/// around single-threaded work.
std::uint64_t thinFeatureMeasurementCount();
/// Test-only: false makes every ThinFeatureMeasurementCache lookup measure afresh and hold
/// nothing, the behaviour before the cache, so a test can require identical results with the
/// cache on and off. Process-wide; on by default.
void setThinFeatureCacheForTesting(bool enabled);
bool thinFeatureCacheEnabled();
}  // namespace detail

/// Classify a measurement against any grid (Uniform voxels or an Adaptive partition). Groups are
/// ordered thinnest first; ties go to the group holding the smaller triangle index. A skipped
/// measurement yields no groups.
std::vector<ThinFeatureGroup> classifyThinFeatures(const ThinFeatureMeasurement& measurement,
                                                   const ThinFeatureCellLookup& cellAt);

/// Classify against a Uniform voxel grid: h = grid.dx, occupancy = grid.solid.
std::vector<ThinFeatureGroup> classifyThinFeatures(const ThinFeatureMeasurement& measurement,
                                                   const VoxelGrid& grid);

/// Group probes selected by a partition-specific rule. A kept probe supplies its local
/// cell size for the area filter and readout, and its midpoint occupancy for the Lost test.
using ThinFeatureProbeLookup = std::function<std::optional<ThinFeatureCell>(const ThinFeatureProbe&)>;
std::vector<ThinFeatureGroup> classifyThinFeatureProbes(const ThinFeatureMeasurement& measurement,
                                                       const ThinFeatureProbeLookup& selectProbe);

/// The Uniform solve's thin-feature warnings for `groups` (classifyThinFeatures against the
/// solve's voxel grid) in this order: THIN_FEATURE_CHECK_SKIPPED (Info) when the measurement was
/// skipped, else at most one THIN_FEATURE_LOST and one THIN_FEATURE_UNRESOLVED (Warning), each
/// describing the thinnest group of its kind of outcome and counting the others. When the
/// recommended voxel size would build a grid over the total cell cap (input.maxTotalCells, else
/// MAX_STRUCTURAL_CELLS; voxelGridEstimate over the mesh bounding box), the text says so, naming the
/// cell count and the cap, or, past MAX_STRUCTURAL_CELLS, only that the solver cannot build that
/// grid; it then offers Adaptive only when adaptivePlateCapabilityIssue(input) is null. Only the
/// total cap is checked: the solid-cell cap and IHS or body augmentation would need a voxelization
/// at the recommended size, and voxelize refuses an over-cap grid with its own message (2C.5b,
/// [F] ruling 18). Empty when nothing is thin.
std::vector<cryo::SimWarning> uniformThinFeatureWarnings(
    const cryo::PlateSimInput& input, const ThinFeatureMeasurement& measurement,
    const std::vector<ThinFeatureGroup>& groups);

}  // namespace cryo::plate
