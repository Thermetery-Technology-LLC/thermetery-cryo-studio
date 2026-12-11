// ============================================================================================
// cryo/app/voxel_advisor.hpp — E14 (D-E14-24): the voxel-size advisor.
//
// The under-resolution remedy is an OFFER, not a lecture. When the authored geometry is finer
// than the grid can resolve, the app proposes a number instead of emitting a warning the user
// must decode — the owner's words (2026-09-26, Q6): "the size of voxels might be too small for
// the set up, would you like to adjust the size of voxel to the minimum size recommended given
// the current data at X.XXmm?".
//
// PURE and ImGui-free (its own ctest, app::voxel_advisor). It READS a PlateSimInput and returns
// a recommendation; it never mutates anything and never decides to apply itself — the GUI offer
// card (plate_panel_model.cpp) owns that, and only the user's click writes plate.voxelSize.
//
// THE RULE (the shipped one made explicit): every authored feature — heat region, source body,
// load rect, IHS slab — needs its SMALLEST extent resolved to at least 2 cells (the E8
// `addedLayers >= 2` rule of preparePlate, simulate_prep.hpp, generalized from through-thickness
// to every axis), so
//
//     recommendedDx = min over features of (smallest extent / 2)
//
// quantized DOWN to 2 significant figures so the offer reads as a round number. The offer FIRES
// only when recommendedDx < input.voxelSize (the grid is too COARSE for what was authored — the
// owner's case); a finer grid than the data needs is never nagged about.
//
// Layering: this header names no cryo_plate type. The cell caps (the design's keys, else
// MAX_STRUCTURAL_CELLS, voxelize.hpp) and the grid-shape rule (voxelGridEstimate) resolve in
// voxel_advisor.cpp, which sees cryo_plate through cryo_app's PRIVATE link — the exact
// gridCellCapNote idiom (plate_panel_model.hpp). The resolved caps come BACK in the result so a
// caller (and the ctest) can read them without inheriting that include path.
// ============================================================================================
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>

#include "cryo/types.hpp"

namespace cryo::app {

/// Which cap a recommendation would cross. `Both` ⇒ raising either alone is not enough.
enum class VoxelCapToRaise : std::uint8_t { None = 0, Total = 1, Solid = 2, Both = 3 };

/// The advisor's whole answer. Every field is populated whenever a smallest authored feature
/// exists — `hasRecommendation` is the FIRE gate alone (recommendedDx < input.voxelSize), so a
/// caller can inspect the computed number even when the offer stays silent.
struct VoxelSizeRecommendation {
  /// The offer gate: true IFF a feature was found AND the quantized recommendation is strictly
  /// finer than input.voxelSize. The GUI card is visible IFF this is true.
  bool hasRecommendation{false};
  /// Recommended voxel edge length, METERS, quantized DOWN to 2 significant figures. 0 when no
  /// authored feature bounds the grid (no rects, bodies, regions or slab with positive extents).
  double recommendedDx{0};
  /// One sentence naming the feature, its smallest extent and what 2 cells across it costs.
  /// Empty when recommendedDx == 0. Display-ready (the GUI composes, never re-derives).
  std::string reason;
  /// The feature's identity alone, e.g. `heat source "die"`, `heat region "hot" in source body
  /// "gpu-1"`, `source body #2`, `the IHS slab`. Empty when recommendedDx == 0.
  std::string limitingFeature;
  /// Grid the solve would build AT recommendedDx: bbox cells (the voxelGridEstimate rule) plus
  /// the lower/upper augmentation an IHS slab or source bodies add. 0 when the mesh bounds are
  /// unknown or recommendedDx == 0.
  int64_t projectedTotalCells{0};
  /// Solid unknowns at recommendedDx. The plate contribution is the bbox estimate — an UPPER
  /// BOUND on the solid count, the same convention gridCellCapNote's soft "may exceed" branch
  /// uses (plate_panel_model.cpp) — plus the slab/body cells the augmentation fills.
  int64_t projectedSolidCells{0};
  /// A projection over a cap the design carries (maxTotalCells / maxSolidCells). E19 no-cap: an
  /// absent key is never exceeded.
  bool exceedsCaps{false};
  VoxelCapToRaise capToRaise{VoxelCapToRaise::None};
  /// BY HOW MUCH, in cells. 0 when that cap is not crossed (D-E14-24: raising a cap is offered
  /// as an explicit second choice, never done quietly, so the offer has to state the number).
  int64_t totalCellsOverCap{0};
  int64_t solidCellsOverCap{0};
  /// The caps actually in force: the input's keys, else MAX_STRUCTURAL_CELLS (E19 no-cap).
  int64_t activeTotalCap{0};
  int64_t activeSolidCap{0};
};

/// Mesh bounds as the store holds them: [min, max] in meters.
using MeshBoundsPair = std::array<std::array<double, 3>, 2>;

/// The advisor. Bounds come from `input.mesh` (cryo::plate::meshBounds); an empty mesh leaves the
/// projections at 0 and the recommendation itself unaffected.
VoxelSizeRecommendation recommendVoxelSize(const cryo::PlateSimInput& input);

/// Same function with mesh/component bounds supplied instead of re-derived. The GUI uses it
/// to build a probe PlateSimInput without copying the imported mesh
/// (AppState::plateInput() copies it by value), and `plate.meshBounds` is the same bbox
/// setPlateMesh already stored. Absent bounds ⇒ projections 0, recommendation unchanged.
VoxelSizeRecommendation recommendVoxelSize(const cryo::PlateSimInput& input,
                                           const std::optional<MeshBoundsPair>& meshBounds,
    const std::vector<std::optional<MeshBoundsPair>>* componentBounds = nullptr);

}  // namespace cryo::app
