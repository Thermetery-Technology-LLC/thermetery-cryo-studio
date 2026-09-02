// Focused regression coverage for transient modules split from the stateful march.
#include <cmath>
#include <cstdint>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

#include "cryo/plate/channels/satTable.hpp"
#include "cryo/plate/voxelize.hpp"
#include "cryo/types.hpp"
#include "transient_frames.hpp"
#include "transient_pool_dynamics.hpp"
#include "transient_profile_schedule.hpp"

namespace cp = cryo::plate;
namespace td = cryo::plate::transient_detail;

namespace {

int failures = 0;

void check(bool pass, const std::string& what) {
  if (pass) return;
  std::cerr << "FAIL: " << what << '\n';
  ++failures;
}

/// vitest toBeCloseTo-style relative check for the transcendental boiling-curve arithmetic
/// (pow/sqrt/log10 results are not guaranteed bit-identical to an independent recomputation).
void closeRel(double actual, double expected, double relTol, const std::string& what) {
  const double tol = relTol * std::max(1.0, std::fabs(expected));
  check(std::fabs(actual - expected) < tol,
        what + " (actual " + std::to_string(actual) + " expected " +
            std::to_string(expected) + ")");
}

void testProfileAndSchedule() {
  const cp::PowerProfile jump{{{0.0, 5.0}, {0.0, 1.0}, {1.0, 3.0}}};
  check(cp::evalProfileLeft(jump, 0.0) == 5.0,
        "transient helpers: profile jump remains left-continuous");
  check(cp::evalProfileLeft(jump, 0.5) == 2.0,
        "transient helpers: profile interpolation remains unchanged");

  cp::TransientInput input;
  cp::TransientSpec spec;
  spec.durationS = 1.0;
  spec.step.dtMaxS = 0.5;
  const cp::TransientSchedule schedule = cp::buildTransientSchedule(input, spec);
  check(schedule.ok && schedule.totalSteps == 2 &&
            schedule.timeS == std::vector<double>({0.5, 1.0}),
        "transient helpers: schedule retains exact equal-substep nodes");
}

void testFramePlanAndReplaySelection() {
  cp::TransientSchedule schedule;
  schedule.totalSteps = 8;
  schedule.forcedNode = {0, 1, 0, 0, 1, 0, 0, 1};
  cp::TransientFramesSpec frames;
  frames.keyframeStride = 3;
  frames.keepPeak = false;
  const std::vector<uint8_t> keep = td::planKeyframes(schedule, frames, 1);
  const std::vector<uint8_t> expected = {1, 0, 1, 1, 0, 1, 1, 0, 1};
  check(keep == expected, "transient helpers: static frame plan stays byte-for-byte stable");

  schedule.macroBoundary = {0, 1, 0, 1, 0, 1, 0, 1};
  frames.keyframeStride = 1;
  const std::vector<uint8_t> dynamicKeep = td::planKeyframes(schedule, frames, 1);
  const std::vector<uint8_t> dynamicExpected = {1, 1, 1, 1, 1, 1, 1, 1, 1};
  check(dynamicKeep == dynamicExpected,
        "transient helpers: dynamic frame plan accepts every schedule-step replay base");

  const std::vector<cp::TransientKeyframe> unsorted = {
      {2, 2.0, {2.0}}, {5, 5.0, {5.0}}, {3, 3.0, {3.0}}};
  const cp::TransientKeyframe* selected = td::nearestKeyframeAtOrBefore(unsorted, 4);
  check(selected != nullptr && selected->stepIndex == 3,
        "transient helpers: replay lookup preserves unsorted linear-scan semantics");
}

void testReadouts() {
  const std::vector<double> timeS = {0.0, 2.0, 4.0};
  const std::vector<double> values = {0.0, 2.0, 0.0};
  const std::optional<double> crossing = td::firstCrossing(timeS, values, 1.0);
  check(crossing.has_value() && *crossing == 1.0,
        "transient helpers: crossing interpolation remains unchanged");
  check(td::timeAbove(timeS, values, 1.0) == 2.0,
        "transient helpers: time-above triangular measure remains unchanged");
}

void testGammaPostChfCurve() {
  cp::GammaBoilingCurve curve;
  curve.qCHF = 120.0;
  curve.qMin = 30.0;
  curve.dTchf = 10.0;
  curve.dTmfb = 20.0;
  check(cp::gammaPostChfFlux(curve, 0.0) == 0.0,
        "transient helpers: non-positive gamma superheat has no flux");
  check(cp::gammaPostChfFlux(curve, 5.0) == 60.0,
        "transient helpers: gamma deadband keeps the CHF-point h");
  check(cp::gammaPostChfFlux(curve, 20.0) == 30.0,
        "transient helpers: gamma MFB joins the film branch");
  check(cp::gammaPostChfFlux(curve, 40.0) == 30.0 * std::pow(2.0, 0.75),
        "transient helpers: gamma film branch retains its 3/4 exponent");
}

// buildPoolGeometry is pure geometry (kminSolid/kmaxSolid scan + buildFreeVolumeProfile) plus
// two straight passthrough fields (molarG, floodVaporH) — fully exercisable without a march.
void testPoolGeometry() {
  // Hand-built 2x2x3 grid (nx=2, ny=2, nz=3; nxny=4 cells/layer):
  //   layer 0: all void                              -> not solid, skipped by the kmin scan
  //   layer 1: 1 solid cell (index 4)                 -> free = 3 cells -> first solid layer
  //   layer 2: 2 solid cells (indices 8, 9)            -> free = 2 cells -> last solid layer
  cp::VoxelGrid grid;
  grid.nx = 2;
  grid.ny = 2;
  grid.nz = 3;
  grid.dx = 1e-3;
  grid.solid.assign(12, 0);
  grid.solid[4] = 1;  // layer 1: one solid cell
  grid.solid[8] = 1;  // layer 2: two solid cells
  grid.solid[9] = 1;

  cryo::SatTable table;
  table.molarMass = 0.018;  // kg/mol; buildPoolGeometry reports molarG = molarMass * 1000

  cryo::PlateSimInput input;
  input.floodVaporH = 5.0;

  const td::PoolGeometry g = td::buildPoolGeometry(input, grid, /*addedLayers=*/0, table);
  check(g.kminSolid == 1, "pool geometry: kminSolid is the first layer carrying solid");
  check(g.kmaxSolid == 2, "pool geometry: kmaxSolid is the last layer carrying solid");
  check(g.molarG == 0.018 * 1000.0, "pool geometry: molarG is molarMass in g/mol");
  check(g.floodVaporH == 5.0, "pool geometry: positive floodVaporH passes through");

  const double cellVolume = 1e-3 * 1e-3 * 1e-3;
  check(g.profile.kminSolid == 1 && g.profile.kmaxSolid == 2,
        "pool geometry: profile carries the same solid extent");
  check(g.profile.layerFreeVolume.size() == 2, "pool geometry: profile has 2 layers");
  check(g.profile.layerFreeVolume[0] == 3.0 * cellVolume,
        "pool geometry: layer 1 free volume is 3 void cells");
  check(g.profile.layerFreeVolume[1] == 2.0 * cellVolume,
        "pool geometry: layer 2 free volume is 2 void cells");
  check(g.profile.totalFreeVolume == 5.0 * cellVolume,
        "pool geometry: total free volume sums the two layers");

  // floodVaporH's "present and > 0" gate (module header: 0/absent both mean adiabatic).
  cryo::PlateSimInput noVapor;  // floodVaporH left absent
  check(td::buildPoolGeometry(noVapor, grid, 0, table).floodVaporH == 0.0,
        "pool geometry: absent floodVaporH degrades to 0");
  cryo::PlateSimInput negativeVapor;
  negativeVapor.floodVaporH = -1.0;
  check(td::buildPoolGeometry(negativeVapor, grid, 0, table).floodVaporH == 0.0,
        "pool geometry: non-positive floodVaporH degrades to 0");
}

// levelFromMass inverts freeVolumeBelow(profile, L)*rhoMix = m by bisection. With every layer
// carrying the SAME free volume, freeVolumeBelow(profile, L) reduces to L*totalFreeVolume
// exactly (full*1 + frac*1 == layers == L*n), so the inverse has a closed form to check against.
void testLevelFromMass() {
  cp::FreeVolumeProfile profile;
  profile.kminSolid = 0;
  profile.kmaxSolid = 3;
  profile.dx = 1e-3;
  profile.layerFreeVolume = {1.0, 1.0, 1.0, 1.0};
  profile.totalFreeVolume = 4.0;
  const double rhoMix = 2.0;  // total*rhoMix = 8.0 kg at a full column

  check(td::levelFromMass(profile, rhoMix, 0.0) == 0.0,
        "levelFromMass: zero mass is level 0");
  check(td::levelFromMass(profile, rhoMix, -3.0) == 0.0,
        "levelFromMass: negative mass degrades to level 0");
  check(td::levelFromMass(profile, rhoMix, 8.0) == 1.0,
        "levelFromMass: mass at the full-column threshold is level 1 (>= boundary)");
  check(td::levelFromMass(profile, rhoMix, 20.0) == 1.0,
        "levelFromMass: mass beyond the full column clamps to level 1");
  // m = 3.2 kg -> L = m/(total*rhoMix) = 3.2/8 = 0.4 exactly, converged to the pinned bisection
  // tolerance.
  const double level = td::levelFromMass(profile, rhoMix, 3.2);
  check(std::fabs(level - 0.4) < 2e-6,
        "levelFromMass: bisection converges to the closed-form level within tolerance");
}

// gammaBoilingCurveAt (Zuber/Cooper/Berenson closures) is pure arithmetic over a SatSample.
// Expected values below are independently derived from the documented formulas (module header
// citations) at hand-picked inputs, computed to full precision offline — NOT copied from a run
// of the function under test. A relative tolerance absorbs libm-level (pow/sqrt/log10) ULP
// differences across toolchains while still catching any real constant/exponent regression.
void testGammaBoilingCurveAt() {
  cp::SatSample sat;
  sat.rhoF = 1000.0;
  sat.rhoG = 10.0;
  sat.hfg = 200000.0;
  sat.sigma = 0.02;
  sat.muG = 1e-5;
  const double P = 500000.0;
  const double Pcrit = 5000000.0;
  const double molarGramsPerMol = 44.0;

  // cooperK, qCHF, dTchf and qMin do not depend on kG; only dTmfb (and hence the clamp
  // decision) does. Case A: kG small -> the Berenson dTmfb dominates (no clamp). Case B: kG
  // large -> dTmfb collapses below 1.05*dTchf and the well-formedness guard clamps it.
  sat.kG = 0.02;
  const cp::GammaBoilingCurve unclamped =
      cp::gammaBoilingCurveAt(P, Pcrit, molarGramsPerMol, sat);
  closeRel(unclamped.cooperK, 6.289792976873686, 1e-6, "gamma curve: cooperK");
  closeRel(unclamped.qCHF, 309303.504510251, 1e-6, "gamma curve: qCHF (Zuber)");
  closeRel(unclamped.dTchf, 10.308385376808769, 1e-6, "gamma curve: dTchf");
  closeRel(unclamped.qMin, 21144.40007976981, 1e-6, "gamma curve: qMin (Berenson)");
  closeRel(unclamped.dTmfb, 83.21860586824101, 1e-6,
          "gamma curve: dTmfb rides the Berenson value when it exceeds 1.05*dTchf");

  sat.kG = 5.0;
  const cp::GammaBoilingCurve clamped = cp::gammaBoilingCurveAt(P, Pcrit, molarGramsPerMol, sat);
  closeRel(clamped.cooperK, 6.289792976873686, 1e-6, "gamma curve: cooperK unaffected by kG");
  closeRel(clamped.qCHF, 309303.504510251, 1e-6, "gamma curve: qCHF unaffected by kG");
  closeRel(clamped.dTchf, 10.308385376808769, 1e-6, "gamma curve: dTchf unaffected by kG");
  closeRel(clamped.dTmfb, 1.05 * 10.308385376808769, 1e-6,
          "gamma curve: dTmfb clamps to 1.05*dTchf when the Berenson value collapses");
}

}  // namespace

int main() {
  testProfileAndSchedule();
  testFramePlanAndReplaySelection();
  testReadouts();
  testGammaPostChfCurve();
  testPoolGeometry();
  testLevelFromMass();
  testGammaBoilingCurveAt();
  return failures == 0 ? 0 : 1;
}
