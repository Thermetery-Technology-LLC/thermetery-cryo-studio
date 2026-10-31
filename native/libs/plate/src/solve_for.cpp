// ============================================================================================
// solve_for.cpp — definitions for cryo/plate/solve_for.hpp (D-V5-1). Lifted VERBATIM from
// simulate.cpp's anonymous namespace so the solve-for-power feasibility policy is single-sourced
// for both the E5γ orchestrator (simulate.cpp) and the v0.5 coupled module (libs/coupled). Same
// arithmetic expressions as the web (src/engine/plate/index.ts). PURE refactor — zero behavior
// change (the plate goldens + plate::system ctest gate byte-identity).
// ============================================================================================
#include "cryo/plate/solve_for.hpp"

#include <cmath>
#include <limits>
#include <string>
#include <vector>

#include "bath.hpp"         // BATH_FILM_BOILING_SUPERHEAT_K (D-V4-8 film-boiling feasibility)
#include "bath_fluids.hpp"  // bathFilmBoilingSuperheatK
#include "faces.hpp"        // cryo::conduction::{GridView, LoadRect, findLoadedCells}
#include "tec.hpp"          // tecSpecUsable

namespace cryo::plate {

namespace {
namespace cc = cryo::conduction;
double qnan() { return std::numeric_limits<double>::quiet_NaN(); }
}  // namespace

// Measure the designated source's junction temperature from a FORWARD result. A junction-bearing
// rect (lumped R″ or on-slab) reads the α decoration's own label-matched
// contactSources.junctionTempPeak — the FULL-PRECISION f64 PEAK objective (D-V4-1), bit-equal to
// what the returned result reports, with the D-E7-13 TEC cold-side anchoring already applied by
// the decoration. A rect WITHOUT a decoration entry: R″ = 0 (D-E5-6, a base-temperature limit)
// and the objective is the rect's PEAK base temperature (v0.4 gate review MAJOR-1) recomputed
// from the PUBLISHED f32 field (the ≤ 1e-5 K publish rounding is documented and identical in
// both engines), or the label-matched tecStages Tc for a usable-`tec` rect. A failed/empty
// forward result yields NaN, which the orchestrator maps to SOLVEFOR_NOT_CONVERGED. Mirror of
// measureJunction (index.ts).
double measureJunction(const cryo::PlateSimResult& r, const cryo::HeatSourceRect& rect) {
  if (r.adaptive && !r.ok) return qnan();
  // E8/α (D-E8-7 / D-E5-6 addendum): junction-bearing ⇔ lumped R″ present OR on-slab (meshed) —
  // both produce a label-matched contactSources entry whose junctionTemp is the full-precision f64
  // objective. Matching by the ENTRY (not by contactResistance) keeps a meshed source (tim splits
  // only) from silently reverting to the base-temperature limit (plan-review B2). Mirror of index.ts.
  if (r.contactSources.has_value()) {
    for (const cryo::ContactSourceResult& e : *r.contactSources) {
      // D-V4-1: the objective is the PEAK junction T (the UI limit is "Max junction temperature");
      // pre-V4 this fed the MEAN-anchored junctionTemp (the reported bug). Mirror of index.ts.
      if (e.label == rect.label) return e.junctionTempPeak;
    }
  }
  // R″-absent designated source: Tj ≡ the anchor (the R″ = 0 flux term vanishes, D-E5-6). This is a
  // BASE-temperature limit (no die stack) — and per the v0.4 gate review (lens 1 MAJOR-1 + lens 2
  // concurrence) it is PEAK-anchored: a mean-anchored bare-base limit under the "Max junction
  // temperature" label would be the D-V4-1 bug class in the one path the fix did not touch. Peak is
  // read from the PUBLISHED f32 field over the same loaded cells (max-over-finite, the finalizeResult
  // TbasePeak seam: -inf seed, n == 0 ⇒ NaN). Affine unchanged (bare single source: uniform P = 0
  // field ⇒ peak affine; multi-source bare already bisects). Mirror of index.ts.
  if (rect.tec.has_value() && tecSpecUsable(*rect.tec) && r.tecStages.has_value()) {
    for (const cryo::TecStageResult& s : *r.tecStages) {
      if (s.label == rect.label) return s.Tc;
    }
  }
  cc::GridView gv{r.grid.nx, r.grid.ny, r.grid.nz, r.grid.dx, &r.solid};
  // E14 (D-E14-5): the bare-die peak walk must read the SAME cells the prep charged, or a
  // face-loaded designated source would be bounded by the temperature of a plate underside it
  // never touches. Absent / explicit NegZ ⇒ the shipped call, byte-identical (D-E14-10).
  //
  // DATUM NOTE (D-E14-7): a published result carries the AUGMENTED origin, so the addedLayers
  // shift a side-face rect needs is not recoverable here. It does not have to be: source bodies
  // are already refused with solve-for (SOURCE_BODY_MODE_UNSUPPORTED), and the prep refuses a
  // side-face rect on any other augmented solve-for grid (LOAD_FACE_UNSUPPORTED), so every rect
  // that reaches this walk with a side face sits on an UN-augmented grid where the shift is 0.
  const bool faceLoad = rect.face.has_value() && *rect.face != cryo::LoadFaceDir::NegZ;
  const std::vector<int64_t> cells =
      faceLoad ? cc::findLoadedCellsOnFace(gv, cc::LoadRect{rect.x, rect.y, rect.w, rect.d},
                                           static_cast<int64_t>(*rect.face))
               : cc::findLoadedCells(gv, cc::LoadRect{rect.x, rect.y, rect.w, rect.d});
  double maxT = -std::numeric_limits<double>::infinity();
  int64_t n = 0;
  for (int64_t cell : cells) {
    const double v = static_cast<double>(r.T[static_cast<std::size_t>(cell)]);
    if (std::isfinite(v)) {
      if (v > maxT) maxT = v;
      n++;
    }
  }
  return n > 0 ? maxT : qnan();
}

// The pool-boiling burnout kind for this input (None ⇒ non-pool ⇒ Tj-only, no bindingConstraint).
// STATIC / input-determined — pool modes never take the affine path. Mirror of poolBurnoutKind (index.ts).
PoolBurnout poolBurnoutKind(const cryo::PlateSimInput& input) {
  if (input.wettedMode == cryo::WettedMode::FloodedPool) return PoolBurnout::Chf;
  if (input.wettedMode == cryo::WettedMode::Bath && input.bath.has_value() &&
      input.bath->family == cryo::BathFamily::NucleatePool)
    return PoolBurnout::FilmBoiling;
  return PoolBurnout::None;
}

// `over` ⇒ infeasible (burnt out); `evaluable` ⇒ the bound could be computed (false ⇒ solve-for warns
// SOLVEFOR_BURNOUT_UNBOUNDED and stays Tj-only). IDENTICAL expressions to measureBurnout (burnout.ts).
// The Chf branch also surfaces the stashed chfRatio it decided `over` from (NaN when inevaluable) —
// the ONE value the CHF-margin resolution exit consumes (kSolveForChfResolutionRel's composition
// invariant: a future effective-CHF multiplier rescales verdict and exit together).
BurnoutState measureBurnout(const cryo::PlateSimResult& r, const cryo::PlateSimInput& input,
                            PoolBurnout kind) {
  if (kind == PoolBurnout::Chf) {
    if (!r.solveForFloodedChf.has_value() || !r.solveForFloodedChf->evaluable ||
        !std::isfinite(r.solveForFloodedChf->ratio))
      return {false, false, qnan()};
    return {r.solveForFloodedChf->ratio >= 1.0, true, r.solveForFloodedChf->ratio};
  }
  // FilmBoiling (nucleatePool bath): the same peakWallSuperheat > per-fluid ceiling BATH_FILM_BOILING_RISK uses.
  if (!r.bath.has_value() || !r.bath->peakWallSuperheat.has_value() ||
      !std::isfinite(*r.bath->peakWallSuperheat))
    return {false, false, qnan()};
  const std::string fluid = input.bath.has_value() ? input.bath->fluid : std::string();
  const double ceilingK = bathFilmBoilingSuperheatK(fluid, BATH_FILM_BOILING_SUPERHEAT_K);
  return {*r.bath->peakWallSuperheat > ceilingK, true, qnan()};
}

// Clone the input with the designated rect's power replaced (all other rects shared). Mirror of the
// web withDesignatedPower — a new v0.5 helper (simulate.cpp mutates a work copy in place; the
// coupled module builds candidates functionally, matching the web).
cryo::PlateSimInput withDesignatedPower(const cryo::PlateSimInput& input, std::size_t index,
                                        double power) {
  cryo::PlateSimInput out = input;
  out.load.sources[index].power = power;
  return out;
}

}  // namespace cryo::plate
