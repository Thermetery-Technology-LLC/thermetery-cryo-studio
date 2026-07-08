// ============================================================================================
// level_test.cpp (labels cpu;plate) — E4/P3 M2 level-from-charge inverse unit tests. 1:1
// transliteration of src/engine/plate/flooded/level.test.ts: free-volume profile arithmetic
// on hand-built solid masks, partial-layer proration, the local Zivi copy vs hand calculation
// (and vs the cycle original it duplicates — bit-identical), the pinned characteristic
// quality, bisection round-trips, and the pinned insufficient/overcharged edges with
// byte-pinned warning messages (the four E4/P3 factories, incl. the toExponential template).
// ============================================================================================
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "cryo/cycle/lineLoss.hpp"  // cryo::cycle::ziviVoidFraction (the original the copy pins)
#include "flooded.hpp"              // E4/P3 warning factories (byte pins)
#include "golden.hpp"
#include "level.hpp"

namespace cp = cryo::plate;
using cryo::SimWarning;
using cryo::WarningSeverity;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

/// vitest toBeCloseTo(expected, digits): |a − e| < 0.5·10^−digits.
void closeTo(double actual, double expected, int digits, const std::string& what) {
  const double tol = 0.5 * std::pow(10.0, -digits);
  check(std::abs(actual - expected) < tol, what,
        "actual " + std::to_string(actual) + " expected " + std::to_string(expected));
}

/// Hand-built 2×2×3 mask: layer 0 has 2 solid cells, layer 1 has 1, layer 2 has 4 (fully
/// solid). With dx = 1e-3 (cell volume 1e-9 m³) the free volumes are V_0 = 2e-9, V_1 = 3e-9,
/// V_2 = 0; total 5e-9 m³.
std::vector<uint8_t> handSolid() {
  std::vector<uint8_t> solid(12, 0);
  solid[0] = 1;  // layer 0: cells 0..3
  solid[1] = 1;
  solid[5] = 1;  // layer 1: cells 4..7
  solid[8] = 1;  // layer 2: cells 8..11 all solid
  solid[9] = 1;
  solid[10] = 1;
  solid[11] = 1;
  return solid;
}

cp::FreeVolumeGrid handGrid(const std::vector<uint8_t>& solid) {
  cp::FreeVolumeGrid g;
  g.nx = 2;
  g.ny = 2;
  g.dx = 1e-3;
  g.solid = &solid;
  return g;
}

// --- buildFreeVolumeProfile — bbox-minus-solid layer arithmetic --------------------------------
void profileArithmetic() {
  const std::vector<uint8_t> solid = handSolid();

  // counts per-layer free volume V_k = (nx·ny − solidCount_k)·dx³ over the solid z-extent.
  {
    const cp::FreeVolumeProfile p = cp::buildFreeVolumeProfile(handGrid(solid), 0, 2);
    check(p.kminSolid == 0, "profile: kminSolid 0");
    check(p.kmaxSolid == 2, "profile: kmaxSolid 2");
    check(p.dx == 1e-3, "profile: dx carried");
    check(p.layerFreeVolume.size() == 3, "profile: 3 layers");
    closeTo(p.layerFreeVolume[0], 2e-9, 18, "profile: V_0 = 2e-9");
    closeTo(p.layerFreeVolume[1], 3e-9, 18, "profile: V_1 = 3e-9");
    check(p.layerFreeVolume[2] == 0, "profile: V_2 = 0 (fully solid layer)");
    closeTo(p.totalFreeVolume, 5e-9, 18, "profile: total 5e-9");
  }

  // respects a kminSolid offset (layers below the solid extent are excluded).
  {
    const cp::FreeVolumeProfile p = cp::buildFreeVolumeProfile(handGrid(solid), 1, 2);
    check(p.layerFreeVolume.size() == 2, "profile offset: 2 layers");
    closeTo(p.layerFreeVolume[0], 3e-9, 18, "profile offset: V_0 = 3e-9");
    check(p.layerFreeVolume[1] == 0, "profile offset: V_1 = 0");
    closeTo(p.totalFreeVolume, 3e-9, 18, "profile offset: total 3e-9");
  }
}

// --- freeVolumeBelow — partial-layer proration ---------------------------------------------------
void freeVolumeBelowCases() {
  const std::vector<uint8_t> solid = handSolid();
  const cp::FreeVolumeProfile p = cp::buildFreeVolumeProfile(handGrid(solid), 0, 2);

  // is 0 at L = 0 and the total at L = 1.
  check(cp::freeVolumeBelow(p, 0) == 0, "below: 0 at L = 0");
  closeTo(cp::freeVolumeBelow(p, 1), 5e-9, 18, "below: total at L = 1");

  // full layers sum exactly at layer boundaries.
  closeTo(cp::freeVolumeBelow(p, 1.0 / 3), 2e-9, 18, "below: V_0 at L = 1/3");
  closeTo(cp::freeVolumeBelow(p, 2.0 / 3), 5e-9, 18, "below: V_0+V_1 at L = 2/3 (V_2 = 0)");

  // prorates the partial top layer linearly.
  // L = 0.5 ⇒ 1.5 layers ⇒ V_0 + 0.5·V_1 = 2e-9 + 1.5e-9.
  closeTo(cp::freeVolumeBelow(p, 0.5), 3.5e-9, 18, "below: proration at L = 0.5");
  // L = 1/6 ⇒ 0.5 layers ⇒ 0.5·V_0 = 1e-9.
  closeTo(cp::freeVolumeBelow(p, 1.0 / 6), 1e-9, 18, "below: proration at L = 1/6");

  // clamps L outside [0, 1].
  check(cp::freeVolumeBelow(p, -0.5) == 0, "below: clamp L < 0");
  closeTo(cp::freeVolumeBelow(p, 1.5), 5e-9, 18, "below: clamp L > 1");
}

// --- ziviVoidFraction (local copy) — hand values + parity with the cycle original ---------------
void ziviCases() {
  // matches the hand calculation at x = 0.05, ρg/ρf = 10/1200:
  // ratio = (0.95/0.05)·(10/1200)^(2/3) = 19·0.0411037… = 0.780970…
  // α = 1/(1 + ratio) = 0.561495…
  closeTo(cp::ziviVoidFraction(0.05, 10, 1200), 0.5615, 4, "zivi: hand value at x = 0.05");

  // pins the endpoints and out-of-range clamps.
  check(cp::ziviVoidFraction(0, 10, 1200) == 0, "zivi: x = 0 → 0");
  check(cp::ziviVoidFraction(-0.2, 10, 1200) == 0, "zivi: x < 0 → 0");
  check(cp::ziviVoidFraction(1, 10, 1200) == 1, "zivi: x = 1 → 1");
  check(cp::ziviVoidFraction(1.5, 10, 1200) == 1, "zivi: x > 1 → 1");

  // is bit-identical to cryo::cycle::ziviVoidFraction (the copy it pins).
  const double xs[] = {0, 0.01, 0.05, 0.1, 0.3, 0.5, 0.9, 1};
  for (const double x : xs) {
    check(cp::ziviVoidFraction(x, 10, 1200) == cryo::cycle::ziviVoidFraction(x, 10, 1200),
          "zivi: bit-identical to the cycle original (10/1200)", std::to_string(x));
    check(cp::ziviVoidFraction(x, 31.2, 987.4) ==
              cryo::cycle::ziviVoidFraction(x, 31.2, 987.4),
          "zivi: bit-identical to the cycle original (31.2/987.4)", std::to_string(x));
  }
}

// --- characteristicQuality — pinned x_char = clamp(0.5·Q/(ṁ·h_fg), 0, 0.3) ----------------------
void characteristicQualityCases() {
  // pins the constants.
  check(cp::X_CHAR_FACTOR == 0.5, "x_char: factor pinned 0.5");
  check(cp::X_CHAR_MAX == 0.3, "x_char: max pinned 0.3");

  // mid-range hand value: 0.5·100/(0.005·2e5) = 0.05.
  closeTo(cp::characteristicQuality(100, 0.005, 2e5), 0.05, 12, "x_char: mid-range 0.05");

  // clamps at 0.3 for large duty and at 0 for zero/negative duty.
  check(cp::characteristicQuality(1e6, 0.005, 2e5) == 0.3, "x_char: large duty → 0.3");
  check(cp::characteristicQuality(0, 0.005, 2e5) == 0, "x_char: zero duty → 0");
  check(cp::characteristicQuality(-50, 0.005, 2e5) == 0, "x_char: negative duty → 0");

  // degrades deterministically on non-finite ratios.
  check(cp::characteristicQuality(0, 0, 2e5) == 0, "x_char: 0/0 → NaN → 0");
  check(cp::characteristicQuality(100, 0, 2e5) == 0.3, "x_char: +inf → clamp 0.3");
}

// --- mixtureDensity -------------------------------------------------------------------------------
void mixtureDensityCases() {
  check(cp::mixtureDensity(0, 1200, 10) == 1200, "mix: α = 0 → ρf");
  check(cp::mixtureDensity(1, 1200, 10) == 10, "mix: α = 1 → ρg");
  closeTo(cp::mixtureDensity(0.5, 1200, 10), 605, 12, "mix: α = 0.5 → 605");
}

// --- solveLevelFromCharge — bisection inversion ---------------------------------------------------
void solveLevelCases() {
  const std::vector<uint8_t> solid = handSolid();
  const cp::FreeVolumeProfile p = cp::buildFreeVolumeProfile(handGrid(solid), 0, 2);
  const double rhoMix = 500;
  const double rhoG = 10;

  const auto solveWith = [&](double commandedKg, double externalKg) -> cp::LevelSolveResult {
    cp::LevelSolveArgs la;
    la.profile = &p;
    la.rhoMix = rhoMix;
    la.rhoG = rhoG;
    la.commandedKg = commandedKg;
    la.externalInventoryKg = externalKg;
    return cp::solveLevelFromCharge(la);
  };

  // round-trips: mass at a known level in, the same level out.
  {
    const double lStar = 0.37;
    const double vBelow = cp::freeVolumeBelow(p, lStar);
    const double target = vBelow * rhoMix + (p.totalFreeVolume - vBelow) * rhoG;
    const double external = 1e-3;
    const cp::LevelSolveResult res = solveWith(target + external, external);
    check(res.edge == cp::LevelEdge::None, "round-trip: no edge");
    closeTo(res.levelFraction, lStar, 5, "round-trip: level recovered");
    // Re-computing the mass at the solved level recovers the target charge (bisection
    // resolution: 1e-6 in L ⇒ ~2e-12 kg here).
    closeTo(res.liquidMassKg + res.vaporMassKg, target, 11, "round-trip: total mass");
    closeTo(res.liquidMassKg, vBelow * rhoMix, 11, "round-trip: liquid mass");
    closeTo(res.vaporMassKg, (p.totalFreeVolume - vBelow) * rhoG, 11, "round-trip: vapor mass");
  }

  // lands inside the prorated partial layer (non-boundary target).
  {
    // Target between the layer-0 fill and the layer-1 fill ⇒ level in (1/3, 2/3).
    const double vBelow = 2e-9 + 1.2e-9;  // V_0 + 0.4·V_1 ⇒ L = (1 + 0.4)/3
    const double target = vBelow * rhoMix + (p.totalFreeVolume - vBelow) * rhoG;
    const cp::LevelSolveResult res = solveWith(target, 0);
    check(res.edge == cp::LevelEdge::None, "partial layer: no edge");
    closeTo(res.levelFraction, 1.4 / 3, 5, "partial layer: level 1.4/3");
  }

  // insufficient: target below the vapor fill pins level 0 (external exceeds commanded).
  {
    const cp::LevelSolveResult res = solveWith(1e-3, 2e-3);
    check(res.edge == cp::LevelEdge::Insufficient, "insufficient: edge");
    check(res.levelFraction == 0, "insufficient: level 0");
    check(res.liquidMassKg == 0, "insufficient: liquid 0");
    // Geometric vapor fill (documented: exceeds the available charge).
    closeTo(res.vaporMassKg, p.totalFreeVolume * rhoG, 15, "insufficient: geometric vapor fill");
  }

  // insufficient: fires even for a positive target at or below V_total·ρg.
  {
    const cp::LevelSolveResult res = solveWith(0.5 * p.totalFreeVolume * rhoG, 0);
    check(res.edge == cp::LevelEdge::Insufficient, "insufficient (positive target): edge");
    check(res.levelFraction == 0, "insufficient (positive target): level 0");
  }

  // overcharged: target above the full-column mass pins level 1.
  {
    const cp::LevelSolveResult res = solveWith(2 * p.totalFreeVolume * rhoMix, 0);
    check(res.edge == cp::LevelEdge::Overcharged, "overcharged: edge");
    check(res.levelFraction == 1, "overcharged: level 1");
    closeTo(res.liquidMassKg, p.totalFreeVolume * rhoMix, 12, "overcharged: full liquid column");
    check(res.vaporMassKg == 0, "overcharged: vapor 0");
  }

  // monotone: a larger target charge gives a higher level.
  {
    const double targets[] = {1e-7, 5e-7, 1.5e-6};
    double levels[3];
    for (int i = 0; i < 3; ++i) levels[i] = solveWith(targets[i], 0).levelFraction;
    check(levels[0] > 0, "monotone: first level > 0");
    check(levels[1] > levels[0], "monotone: level rises with charge (1)");
    check(levels[2] > levels[1], "monotone: level rises with charge (2)");
    check(levels[2] < 1, "monotone: last level < 1");
  }
}

// --- E4/P3 M2 warning factories — byte-pinned messages (byte-copies of the web) ------------------
void warningFactoryPins() {
  {
    const SimWarning w = cryo::plate::floodedChargeInsufficient();
    check(w.code == "FLOODED_CHARGE_INSUFFICIENT", "factory: INSUFFICIENT code");
    check(w.severity == WarningSeverity::Critical, "factory: INSUFFICIENT critical");
    check(w.message ==
              "commanded charge leaves no liquid in the evaporator (external inventory "
              "exceeds the commanded total) — flood level 0",
          "factory: INSUFFICIENT message byte-matches the web", w.message);
  }
  {
    const SimWarning w = cryo::plate::floodedOvercharged();
    check(w.code == "FLOODED_OVERCHARGED", "factory: OVERCHARGED code");
    check(w.severity == WarningSeverity::Warning, "factory: OVERCHARGED warning");
    check(w.message ==
              "commanded charge exceeds the evaporator free volume — flood level 1 (liquid "
              "backing up the suction line is not modeled)",
          "factory: OVERCHARGED message byte-matches the web", w.message);
  }
  {
    // Factory-only pin: the runtime never emits it yet (web parity).
    const SimWarning w = cryo::plate::floodedVolumeMismatch();
    check(w.code == "FLOODED_VOLUME_MISMATCH", "factory: VOLUME_MISMATCH code");
    check(w.severity == WarningSeverity::Info, "factory: VOLUME_MISMATCH info");
    check(w.message ==
              "evaporator z-profile volume differs from the cycle volumes.evaporator by "
              "more than 25% — level accuracy degraded",
          "factory: VOLUME_MISMATCH message byte-matches the web", w.message);
  }
  {
    // Incl. the toExponential formatting (0.0123 → "1.23e-2", minimum-width exponent).
    const SimWarning w = cryo::plate::floodedLevelNotConverged(6, 0.0123);
    check(w.code == "FLOODED_LEVEL_NOT_CONVERGED", "factory: NOT_CONVERGED code");
    check(w.severity == WarningSeverity::Warning, "factory: NOT_CONVERGED warning");
    check(w.message ==
              "flooded pool: level-from-charge loop did not converge after 6 iterations "
              "(Δlevel 1.23e-2) — reporting the best-iterate level.",
          "factory: NOT_CONVERGED template incl. exponential", w.message);
  }
}

}  // namespace

int main() {
  profileArithmetic();
  freeVolumeBelowCases();
  ziviCases();
  characteristicQualityCases();
  mixtureDensityCases();
  solveLevelCases();
  warningFactoryPins();
  return exitCode();
}
