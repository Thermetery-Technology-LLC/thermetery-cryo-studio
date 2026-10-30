// ============================================================================================
// voxel_advisor.cpp — E14 (D-E14-24). See cryo/app/voxel_advisor.hpp for the contract.
//
// Determinism: a single forward pass over the authored features in ascending index order, a
// strict `<` minimum (so the FIRST feature of an exact tie wins and the answer never depends on
// comparison order), no time/rand, fixed-shape arithmetic. -ffp-contract=off via cryo_fp_strict.
// ============================================================================================
#include "cryo/app/voxel_advisor.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

#include "cryo/app/units.hpp"
#include "cryo/plate/stl.hpp"       // meshBounds (cryo_app PRIVATE-links cryo_plate)
#include "cryo/plate/voxelize.hpp"  // MAX_TOTAL_CELLS / MAX_SOLID_CELLS / voxelGridEstimate

namespace cryo::app {
namespace {

constexpr int64_t kCellSaturation = cryo::plate::MAX_STRUCTURAL_CELLS + 1;

/// Grid/cell arithmetic saturates exactly where voxelGridEstimate does, so an absurdly fine
/// recommendation is REFUSED by the ordinary cap path instead of overflowing int64.
int64_t addSat(int64_t a, int64_t b) {
  if (a >= kCellSaturation || b >= kCellSaturation) return kCellSaturation;
  const int64_t s = a + b;
  return s >= kCellSaturation ? kCellSaturation : s;
}

int64_t mulSat(int64_t a, int64_t b) {
  if (a <= 0 || b <= 0) return 0;
  if (a >= kCellSaturation || b >= kCellSaturation) return kCellSaturation;
  if (a > kCellSaturation / b) return kCellSaturation;
  return a * b;
}

bool positiveFinite(double v) { return std::isfinite(v) && v > 0.0; }

std::optional<cryo::plate::MeshBounds> componentBounds(const cryo::PlateSimInput& input,
    const cryo::SourceBodySpec& body,
    const std::vector<std::optional<MeshBoundsPair>>* overrides) {
  if (overrides && body.component && *body.component >= 0 &&
      static_cast<std::size_t>(*body.component) < overrides->size()) {
    const auto& bb = (*overrides)[static_cast<std::size_t>(*body.component)];
    if (bb) return cryo::plate::MeshBounds{(*bb)[0], (*bb)[1]};
    return std::nullopt;
  }
  if (!body.component || *body.component < 0 ||
      static_cast<std::size_t>(*body.component) >= input.sourceBodyComponents.size()) return std::nullopt;
  const auto& mesh = input.sourceBodyComponents[static_cast<std::size_t>(*body.component)];
  if (!mesh || mesh->positions.empty()) return std::nullopt;
  return cryo::plate::meshBounds(*mesh);
}

/// Cells spanned by an extent at this voxel size, as a PROJECTION (the advisor never claims the
/// eps-exact fill rule — four eps conventions live in the engine, see the plan's risk section).
int64_t spanCells(double extent, double dx) {
  if (!positiveFinite(extent) || !positiveFinite(dx)) return 0;
  const double n = std::floor(extent / dx + 0.5);
  if (!(n >= 1.0)) return 1;
  if (n >= static_cast<double>(kCellSaturation)) return kCellSaturation;
  return static_cast<int64_t>(n);
}

/// Layers the downward augmentation adds: the voxelize.cpp rule, max(1, ceil(t/dx)).
int64_t augmentLayers(double thickness, double dx) {
  if (!positiveFinite(thickness) || !positiveFinite(dx)) return 0;
  const double n = std::ceil(thickness / dx);
  if (!(n >= 1.0)) return 1;
  if (n >= static_cast<double>(kCellSaturation)) return kCellSaturation;
  return static_cast<int64_t>(n);
}

int64_t componentLayers(double extent, double dx) {
  if (!positiveFinite(extent) || !positiveFinite(dx)) return 0;
  // Component vertices are f32; use the rasterizer's tolerant dimension estimate, while the
  // analytic-body projection above keeps its original epsilon-free arithmetic.
  return cryo::plate::voxelGridEstimate({dx, dx, extent}, dx).nz;
}

/// 10^k for k >= 0, built by repeated multiplication so it is EXACT up to 10^22 (the largest
/// power of ten a double represents exactly). std::pow is not guaranteed exact for these.
double pow10(int k) {
  double r = 1.0;
  for (int i = 0; i < k; ++i) r *= 10.0;
  return r;
}

/// Quantize DOWN to 2 significant figures (D-E14-24: "so the offer reads as a round number").
/// Scale-invariant, so quantizing in SI gives the same digits the mm readout shows.
///
/// The reconstruction divides by an EXACT power of ten rather than multiplying by 10^negative:
/// 45 / 1e5 is the nearest double to 0.00045, while 45 * pow(10,-5) lands one ulp above it, and
/// the offer's value is written straight into plate.voxelSize where an ulp of drift would make
/// the applied number stop comparing equal to the number the card printed. The decade is
/// re-normalized after the log10 — it can land units on 100 or 9.999…, silently adding or
/// dropping a significant figure — and the result is clamped to never exceed the input (DOWN
/// means DOWN: applying the offer must always be safe).
double floorToTwoSigFigs(double v) {
  if (!positiveFinite(v)) return 0.0;
  int ex = static_cast<int>(std::floor(std::log10(v))) - 1;  // decade of the 2nd sig figure
  if (ex < -300 || ex > 300) return v;                       // physically unreachable; bail
  auto unitsAt = [v](int e) { return e < 0 ? v * pow10(-e) : v / pow10(e); };
  double units = unitsAt(ex);
  if (units >= 100.0) units = unitsAt(++ex);
  if (units < 10.0) units = unitsAt(--ex);
  // 1 + 1e-12 absorbs binary representation noise (units lives in [10, 100), so the nudge is
  // below 1e-10 of a unit) without ever reaching the next integer.
  const double u = std::floor(units * (1.0 + 1e-12));
  const double q = ex < 0 ? u / pow10(-ex) : u * pow10(ex);
  return q > v ? v : q;
}

std::string mmText(double meters) { return cryo::app::fmt(meters * 1e3, 6) + " mm"; }

std::string quoted(const std::string& s) { return "\"" + s + "\""; }

/// `heat source "die"` when labeled, `heat source #2` (1-based) otherwise — the loadmap editor's
/// own fallback shape for an unlabeled row.
std::string featureName(const char* kind, const std::string& id, std::size_t index1) {
  return id.empty() ? std::string(kind) + " #" + std::to_string(index1)
                    : std::string(kind) + " " + quoted(id);
}

/// One candidate: the voxel size that puts 2 cells across `extent`.
struct Candidate {
  double dx{0};
  std::string feature;
  const char* axis{""};
};

/// Fold one extent into the running minimum. STRICT `<`: the first feature of a tie wins, so the
/// answer is a function of authoring order alone.
void consider(Candidate& best, double extent, const char* axis, const std::string& feature) {
  if (!positiveFinite(extent)) return;  // BAD_HEAT_REGION territory — the engine warns, not us
  const double dx = extent / 2.0;
  if (best.dx > 0.0 && !(dx < best.dx)) return;
  best.dx = dx;
  best.axis = axis;
  best.feature = feature;
}

void considerBox(Candidate& best, double w, double d, double h, const std::string& feature) {
  consider(best, w, "width", feature);
  consider(best, d, "depth", feature);
  consider(best, h, "height", feature);
}

}  // namespace

VoxelSizeRecommendation recommendVoxelSize(const cryo::PlateSimInput& input,
    const std::optional<MeshBoundsPair>& bounds,
    const std::vector<std::optional<MeshBoundsPair>>* componentBoundsOverride) {
  VoxelSizeRecommendation out;
  out.activeTotalCap = input.maxTotalCells.value_or(cryo::plate::MAX_TOTAL_CELLS);
  out.activeSolidCap = input.maxSolidCells.value_or(cryo::plate::MAX_SOLID_CELLS);

  // ---- 1. The smallest authored feature, in authoring order ----
  Candidate best;
  for (std::size_t i = 0; i < input.load.sources.size(); ++i) {
    const cryo::HeatSourceRect& r = input.load.sources[i];
    const std::string name = featureName("heat source", r.label.value_or(std::string()), i + 1);
    consider(best, r.w, "width", name);
    consider(best, r.d, "depth", name);  // a rect has no z — 2 cells IN PLANE is its whole rule
  }
  if (input.ihsBlock.has_value()) {
    const cryo::IhsBlockSpec& ib = *input.ihsBlock;
    const std::string name = "the IHS slab";
    consider(best, ib.w, "width", name);
    consider(best, ib.d, "depth", name);
    // The E8 thin-grid rule verbatim: addedLayers = ceil(t/dx) must be >= 2 (simulate_prep.hpp:484).
    consider(best, ib.thicknessMm * 1e-3, "thickness", name);
  }
  for (std::size_t b = 0; b < input.sourceBodies.size(); ++b) {
    const cryo::SourceBodySpec& body = input.sourceBodies[b];
    const std::string bodyName = featureName("source body", body.id, b + 1);
    if (const auto cb = componentBounds(input, body, componentBoundsOverride)) {
      considerBox(best, cb->max[0] - cb->min[0], cb->max[1] - cb->min[1],
                  cb->max[2] - cb->min[2], bodyName);
    } else if (!body.component) {
      considerBox(best, body.w, body.d, body.h, bodyName);
    }
    for (std::size_t r = 0; r < body.regions.size(); ++r) {
      const cryo::HeatRegionSpec& reg = body.regions[r];
      const std::string regName =
          featureName("heat region", reg.id, r + 1) + " in " + bodyName;
      considerBox(best, reg.w, reg.d, reg.h, regName);
    }
  }

  if (!(best.dx > 0.0)) return out;  // nothing authored with a positive extent — stay silent

  out.recommendedDx = floorToTwoSigFigs(best.dx);
  if (!(out.recommendedDx > 0.0)) {
    out.recommendedDx = 0.0;
    return out;
  }
  out.limitingFeature = best.feature;
  out.reason = "The smallest authored feature is " + best.feature + ", " +
               mmText(best.dx * 2.0) + " across (" + best.axis +
               "); two voxels through it needs " + mmText(out.recommendedDx) + " or finer.";

  // ---- 2. What that grid would cost ----
  if (bounds.has_value()) {
    const MeshBoundsPair& bb = *bounds;
    const cryo::plate::VoxelGridEstimate est = cryo::plate::voxelGridEstimate(
        {bb[1][0] - bb[0][0], bb[1][1] - bb[0][1], bb[1][2] - bb[0][2]}, out.recommendedDx);
    const int64_t layer = mulSat(est.nx, est.ny);

    // The downward augmentation (voxelize.cpp augmentGridForIhs / augmentGridForBodies): an IHS
    // slab and source bodies never compose in one solve (SOURCE_BODY_MODE_UNSUPPORTED), so at
    // most one of these branches contributes.
    int64_t addedLayers = 0;
    int64_t addedSolid = 0;
    if (input.ihsBlock.has_value()) {
      const cryo::IhsBlockSpec& ib = *input.ihsBlock;
      addedLayers = augmentLayers(ib.thicknessMm * 1e-3, out.recommendedDx);
      addedSolid = mulSat(mulSat(spanCells(ib.w, out.recommendedDx),
                                 spanCells(ib.d, out.recommendedDx)),
                          addedLayers);
    } else {
      int64_t aboveLayers = 0;
      for (const cryo::SourceBodySpec& body : input.sourceBodies) {
        if (body.component) {
          if (const auto cb = componentBounds(input, body, componentBoundsOverride)) {
            // augmentComponentBodies' f32 tolerance (voxelize.cpp): the part's top is rounded the
            // way the plate's own nz is, so a top flush with the plate's adds no layer; below, an
            // overhang within dx·1e-6 of the origin is a flush face.
            const double eps = out.recommendedDx * 1e-6;
            const double low = bb[0][2] - cb->min[2];
            if (low > eps) addedLayers = std::max(addedLayers, componentLayers(low, out.recommendedDx));
            const int64_t topDim = componentLayers(cb->max[2] - bb[0][2], out.recommendedDx);
            if (topDim > est.nz) aboveLayers = std::max(aboveLayers, topDim - est.nz);
            addedSolid = addSat(addedSolid, mulSat(mulSat(
                spanCells(cb->max[0] - cb->min[0], out.recommendedDx),
                spanCells(cb->max[1] - cb->min[1], out.recommendedDx)),
                componentLayers(cb->max[2] - cb->min[2], out.recommendedDx)));
          }
          continue;
        }
        const int64_t layers = augmentLayers(body.h, out.recommendedDx);
        if (layers > addedLayers) addedLayers = layers;
        addedSolid = addSat(addedSolid, mulSat(mulSat(spanCells(body.w, out.recommendedDx),
                                                      spanCells(body.d, out.recommendedDx)),
                                               layers));
      }
      addedLayers = addSat(addedLayers, aboveLayers);
    }

    out.projectedTotalCells = addSat(est.total, mulSat(layer, addedLayers));
    // The plate's own solid count is bounded above by its bbox cell count — the shipped
    // gridCellCapNote convention. Bodies/slab add cells that ARE solid by construction.
    out.projectedSolidCells = addSat(est.total, addedSolid);

    if (out.projectedTotalCells > out.activeTotalCap)
      out.totalCellsOverCap = out.projectedTotalCells - out.activeTotalCap;
    if (out.projectedSolidCells > out.activeSolidCap)
      out.solidCellsOverCap = out.projectedSolidCells - out.activeSolidCap;
    out.exceedsCaps = out.totalCellsOverCap > 0 || out.solidCellsOverCap > 0;
    out.capToRaise = out.totalCellsOverCap > 0
                         ? (out.solidCellsOverCap > 0 ? VoxelCapToRaise::Both
                                                      : VoxelCapToRaise::Total)
                         : (out.solidCellsOverCap > 0 ? VoxelCapToRaise::Solid
                                                      : VoxelCapToRaise::None);
  }

  // ---- 3. The fire gate: only when the grid is too COARSE for what was authored ----
  out.hasRecommendation =
      positiveFinite(input.voxelSize) && out.recommendedDx < input.voxelSize;
  return out;
}

VoxelSizeRecommendation recommendVoxelSize(const cryo::PlateSimInput& input) {
  std::optional<MeshBoundsPair> bounds;
  if (!input.mesh.positions.empty()) {
    const cryo::plate::MeshBounds mb = cryo::plate::meshBounds(input.mesh);
    bounds = MeshBoundsPair{mb.min, mb.max};
  }
  return recommendVoxelSize(input, bounds);
}

}  // namespace cryo::app
