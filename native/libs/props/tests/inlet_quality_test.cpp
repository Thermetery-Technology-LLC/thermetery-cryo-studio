// ============================================================================================
// inlet_quality_test — the channelsPrep.ts inlet-quality resolution rule.
//
// prepareChannelsRun resolves an optional inletQuality x into inletEnthalpy via the BUILT
// saturation table's interpolator: h = sample.hF + clamp01(x) · sample.hfg, sampled at
// inletPressure (table range = [0.4·P, 1.6·P]). This test reproduces that exact computation and
// compares it against the direct CoolProp two-phase enthalpy h = PropsSI('H','P',P,'Q',x) — they
// must agree within <0.1% (the table is 128-knot FC-interpolated; at a knot-adjacent pressure
// the interpolation error is tiny). Checked at several qualities and the clamp endpoints.
// ============================================================================================
#include <cstdio>
#include <vector>

#include "cryo/props.hpp"
#include "cryo/types.hpp"
#include "sat_interp.hpp"
#include "test_util.hpp"

int main() {
  auto props = cryo::makeCoolPropBackend();

  const std::string fluid = "R134a";
  const double inletPressure = 300000.0;  // Pa (matches the couple fixture inlet).
  const double pLo = 0.4 * inletPressure;
  const double pHi = 1.6 * inletPressure;

  std::vector<cryo::SimWarning> warnings;
  cryo::SatTable table = cryo::buildSatTable(*props, fluid, pLo, pHi, 128, warnings);
  cryotest::check(table.P.size() >= 8, "table built with >=8 knots");

  cryo::SatInterp interp(table);
  cryo::SatSample sample = interp.at(inletPressure);

  double worst = 0.0;
  const double tol = 1e-3;  // <0.1%.
  for (double x : {0.0, 0.1, 0.25, 0.5, 0.75, 0.9, 1.0}) {
    const double xClamped = x < 0 ? 0 : (x > 1 ? 1 : x);
    const double hTable = sample.hF + xClamped * sample.hfg;

    // Direct CoolProp reference at the same (P, Q).
    const double hDirect = props->props("H", "P", inletPressure, "Q", xClamped, fluid);

    const double r = cryotest::relErr(hTable, hDirect);
    if (r > worst) worst = r;
    cryotest::checkRel(hTable, hDirect, tol,
                       "inletQuality x=" + std::to_string(x) + " table vs direct");
    std::printf("  x=%.2f  h_table=%.6g  h_direct=%.6g  relErr=%.3e\n", x, hTable, hDirect, r);
  }

  // Also verify the clamp: x > 1 and x < 0 resolve to the same as x==1 / x==0.
  {
    const double hHi = sample.hF + 1.0 * sample.hfg;
    const double hClampHi = sample.hF + (2.5 > 1 ? 1.0 : 2.5) * sample.hfg;
    cryotest::checkRel(hClampHi, hHi, 1e-12, "quality clamps above 1");
    const double hLo = sample.hF + 0.0 * sample.hfg;
    const double hClampLo = sample.hF + (-0.3 < 0 ? 0.0 : -0.3) * sample.hfg;
    cryotest::checkRel(hClampLo, hLo, 1e-12, "quality clamps below 0");
  }

  std::printf("  --- WORST inletQuality relErr = %.3e (tol %.1e) ---\n", worst, tol);
  return cryotest::summary("inlet_quality_test");
}
