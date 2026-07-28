// ============================================================================================
// cycle_components_test — hand-anchor tests for compressor.cpp, hx.cpp, captube.cpp.
//
// NOTE ON PROVENANCE: unlike lineLoss.test.ts (which exists and was ported verbatim into
// cycle_lineloss_test.cpp), the repo at this HEAD contains NO compressor.test.ts / hx.test.ts /
// captube.test.ts — the task brief lists them but they are absent from every git ref (verified:
// `git rev-list --all | xargs git ls-tree` finds only lineLoss.test.ts under src/engine/cycle).
// These anchors are therefore derived directly from the contract formulas documented in each
// module header (which quote ARCHITECTURE.md), with expected values computed to full double
// precision. They pin the exact arithmetic so a later Fable-authored *.test.ts can diff against
// them, and they exercise every branch (clamp floor, ?? default, isfinite(C), max() clamps).
// Expected values were computed in double precision (Python math, IEEE-754) from the same
// literals — see the per-case comment.
// ============================================================================================
#include <cmath>
#include <limits>
#include <optional>

#include "cryo/cycle/captube.hpp"
#include "cryo/cycle/compressor.hpp"
#include "cryo/cycle/hx.hpp"
#include "cryo/types.hpp"
#include "cycle_test_util.hpp"

using cryo::CompressorParams;
using namespace cryo::cycle;

namespace {
constexpr double PI = 3.141592653589793;

CompressorParams comp(double disp, double speed, double etaVol,
                      std::optional<double> slope = std::nullopt) {
  CompressorParams c;
  c.displacement = disp;
  c.speed = speed;
  c.etaVolumetric = etaVol;
  c.etaVolSlope = slope;
  return c;
}
}  // namespace

int main() {
  // ---- compressor: etaVol_eff = clamp(etaVolumetric − etaVolSlope·(PR−1), 0.05, 1) ----

  // PR = Pc/Pe = 1e6/2e5 = 5; etaEff = clamp(0.92 − 0.02·4, .05, 1) = 0.84;
  // mdot = rho·disp·speed·etaEff = 10·30e-6·50·0.84 = 0.0126.
  {
    const CompressorFlow f = compressorFlow(comp(30e-6, 50, 0.92, 0.02), 200000.0, 1000000.0, 10.0);
    cyctest::closeTo(f.pressureRatio, 5.0, 13, "compressor PR = Pc/Pe");
    cyctest::closeTo(f.etaVolEff, 0.84000000000000008, 13, "compressor etaVolEff (slope)");
    cyctest::closeTo(f.mdot, 0.012600000000000002, 13, "compressor mdot (slope)");
  }

  // Missing etaVolSlope ⇒ 0 (TS `?? 0`): etaEff = clamp(0.92, .05, 1) = 0.92;
  // mdot = 10·30e-6·50·0.92 = 0.0138.
  {
    const CompressorFlow f = compressorFlow(comp(30e-6, 50, 0.92), 200000.0, 1000000.0, 10.0);
    cyctest::closeTo(f.etaVolEff, 0.92000000000000004, 13, "compressor etaVolEff (no slope ?? 0)");
    cyctest::closeTo(f.mdot, 0.013800000000000002, 13, "compressor mdot (no slope)");
  }

  // Clamp to the 0.05 floor: PR = 100 ⇒ 0.92 − 0.02·99 = −1.06 ⇒ clamp to 0.05.
  {
    const CompressorFlow f =
        compressorFlow(comp(30e-6, 50, 0.92, 0.02), 10000.0, 1000000.0, 10.0);
    cyctest::closeTo(f.pressureRatio, 100.0, 10, "compressor PR = 100");
    cyctest::closeTo(f.etaVolEff, 0.05, 15, "compressor etaVolEff clamps to 0.05 floor");
  }

  // ---- hx: hxHeatFlow(UA, C, dT) ----

  // Finite C: (1 − exp(−UA/C))·C·dT with UA=250, C=500, dT=8 → 1573.8773611494662.
  cyctest::closeTo(hxHeatFlow(250.0, 500.0, 8.0), 1573.8773611494662, 8,
                   "hxHeatFlow finite C (eps-NTU)");

  // Infinite C (fixed-T reservoir): !isfinite(C) ⇒ UA·dT. UA=180, dT=5 → 900.
  cyctest::exact(hxHeatFlow(180.0, std::numeric_limits<double>::infinity(), 5.0), 900.0,
                 "hxHeatFlow infinite C is UA*dT");

  // Sign passes through dT (negative driving ΔT ⇒ negative heat flow).
  cyctest::closeTo(hxHeatFlow(250.0, 500.0, -8.0), -1573.8773611494662, 8,
                   "hxHeatFlow negative dT");

  // ---- captube: capTubeMassFlow(diameter, length, lengthHX, rho3, Pc, Pe, subcoolK) ----

  // A = π·d²/4 with d=0.0015 → 1.7671458676442586e-06; L/D = 1.5/0.0015 = 1000;
  // mdot = 0.7·A·sqrt(1100·1e6)·1000^-0.48·(1+0.1·5) → 0.0022343851746895434.
  // lengthHX = 0 ⇒ π3 clamps to 1 ⇒ the HX factor is exactly 1.0, so this adiabatic value is
  // unchanged from the pre-lengthHX engine (and from the web engine).
  cyctest::closeTo(capTubeMassFlow(0.0015, 1.5, 0.0, 1100.0, 1200000.0, 200000.0, 5.0),
                   0.0022343851746895434, 15, "capTubeMassFlow hand case");

  // dP clamp: Pc < Pe ⇒ max(0, Pc−Pe) = 0 ⇒ mdot = 0 exactly.
  cyctest::exact(capTubeMassFlow(0.0015, 1.5, 0.0, 1100.0, 200000.0, 1200000.0, 5.0), 0.0,
                 "capTubeMassFlow Pc<Pe clamps dP to 0");

  // L/D floor: length < diameter ⇒ max(1, L/D) = 1 ⇒ (L/D)^-0.48 = 1.
  // A = π·(0.01)²/4, sqrt(rho3·dP)=sqrt(1000·100000), (1+0.1·0)=1.
  {
    const double A = (PI * 0.01 * 0.01) / 4;
    const double expected = 0.7 * A * std::sqrt(1000.0 * 100000.0) * std::pow(1.0, -0.48) * 1.0;
    cyctest::closeTo(capTubeMassFlow(0.01, 0.005, 0.0, 1000.0, 200000.0, 100000.0, 0.0), expected,
                     12, "capTubeMassFlow L/D floor of 1");
  }

  // ---- captube: the native-only π3 = L_hx/D_c heat-exchange factor -------------------------
  // ASHRAE Handbook—Refrigeration (2014) Ch. 11 p. 11.31, Table 4 + Eq. (5): the mass flow
  // scales with π3^0.07751. Everything below pins that factor against the adiabatic base.

  // BIT-EXACT INERTNESS is the whole reason this landed without an engine-version bump:
  // lengthHX = 0 and lengthHX < 0 must both reproduce the adiabatic result exactly, not
  // merely to within a tolerance.
  {
    const double adiabatic = capTubeMassFlow(0.0015, 1.5, 0.0, 1100.0, 1200000.0, 200000.0, 5.0);
    cyctest::exact(capTubeMassFlow(0.0015, 1.5, 0.0, 1100.0, 1200000.0, 200000.0, 5.0), adiabatic,
                   "capTubeMassFlow lengthHX=0 is bit-identical to adiabatic");
    cyctest::exact(capTubeMassFlow(0.0015, 1.5, -2.0, 1100.0, 1200000.0, 200000.0, 5.0), adiabatic,
                   "capTubeMassFlow negative lengthHX clamps to inert");
    // A heated length below one bore diameter also floors π3 at 1.
    cyctest::exact(capTubeMassFlow(0.0015, 1.5, 0.001, 1100.0, 1200000.0, 200000.0, 5.0),
                   adiabatic, "capTubeMassFlow lengthHX < diameter floors π3 at 1");
  }

  // Hand case with heat exchange: d = 0.0015, L = 1.5, L_hx = 0.75 ⇒ π3 = 500.
  // Expected = adiabatic · 500^0.07751.
  {
    const double adiabatic = capTubeMassFlow(0.0015, 1.5, 0.0, 1100.0, 1200000.0, 200000.0, 5.0);
    const double expected = adiabatic * std::pow(0.75 / 0.0015, kPi3HxLengthExponent);
    cyctest::closeTo(capTubeMassFlow(0.0015, 1.5, 0.75, 1100.0, 1200000.0, 200000.0, 5.0),
                     expected, 15, "capTubeMassFlow π3 factor at L_hx/D = 500");
    // Direction of the physics: suction-line heat exchange RAISES the tube's capacity.
    cyctest::check(capTubeMassFlow(0.0015, 1.5, 0.75, 1100.0, 1200000.0, 200000.0, 5.0) >
                       adiabatic,
                   "capTubeMassFlow heat exchange increases mass flow");
  }

  // π3 ceiling: the heated length cannot exceed the tube, so L_hx > L saturates at π3 = L/D.
  {
    const double atFull = capTubeMassFlow(0.0015, 1.5, 1.5, 1100.0, 1200000.0, 200000.0, 5.0);
    cyctest::exact(capTubeMassFlow(0.0015, 1.5, 9.9, 1100.0, 1200000.0, 200000.0, 5.0), atFull,
                   "capTubeMassFlow lengthHX > length clamps π3 to L/D");
  }

  // The exponent is the ASHRAE Eq. (5) π3 coefficient, not a rounded stand-in.
  cyctest::exact(kPi3HxLengthExponent, 0.07751, "π3 exponent is ASHRAE Eq. (5) 0.07751");

  return cyctest::summary("cycle_components_test");
}
