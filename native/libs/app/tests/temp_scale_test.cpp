// ============================================================================================
// temp_scale_test.cpp — case-for-case transliteration of
// src/ui/workshop/materials/tempScale.test.ts (92 lines), N8.0 [F] test contract.
//
// The "byte-identical to the plate-lab colormap" subtest (tempScale.test.ts imports
// src/ui/platelab/geometry.ts `tempColor` directly) is SUBSTITUTED here: cryo::plate::viz::
// tempColor (native/libs/plate/include/cryo/plate/viz.hpp) is the native counterpart, and
// cryo_app does link cryo_plate — but PRIVATE (native/libs/app/CMakeLists.txt), so cryo_plate's
// public include directory does not propagate to this test target, and the lane doctrine
// forbids editing CMakeLists.txt to add it. Per the lane brief's documented fallback, the
// platelab ramp is pinned NUMERICALLY below (platelabTempColor, transliterated straight from
// src/ui/platelab/geometry.ts tempColor()) rather than linked — recorded as a lane deviation.
// ============================================================================================
#include <cmath>
#include <limits>

#include "cryo/app/workshop/temp_scale.hpp"
#include "golden.hpp"

using namespace cryo::app::workshop;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

// src/ui/platelab/geometry.ts tempColor() verbatim (see file header re: why this is a numeric
// substitution rather than a cryo_plate link).
RGB platelabTempColor(double t) {
  if (!std::isfinite(t)) return RGB{0.35, 0.35, 0.4};
  const double x = t < 0.0 ? 0.0 : (t > 1.0 ? 1.0 : t);
  if (x < 1.0 / 3.0) {
    const double f = x * 3.0;
    return RGB{0.0, f, 1.0};  // blue -> cyan
  }
  if (x < 2.0 / 3.0) {
    const double f = (x - 1.0 / 3.0) * 3.0;
    return RGB{f, 1.0, 1.0 - f};  // cyan -> yellow
  }
  const double f = (x - 2.0 / 3.0) * 3.0;
  return RGB{1.0, 1.0 - f, 0.0};  // yellow -> red
}

}  // namespace

int main() {
  // colormap: anchors the four color stops.
  check(colormap(0.0) == RGB{0.0, 0.0, 1.0}, "colormap(0) blue");
  check(colormap(1.0 / 3.0) == RGB{0.0, 1.0, 1.0}, "colormap(1/3) cyan");
  check(colormap(2.0 / 3.0) == RGB{1.0, 1.0, 0.0}, "colormap(2/3) yellow");
  check(colormap(1.0) == RGB{1.0, 0.0, 0.0}, "colormap(1) red");

  // colormap: clamps out-of-range input to the endpoints.
  check(colormap(-5.0) == RGB{0.0, 0.0, 1.0}, "colormap(-5) clamps to blue");
  check(colormap(5.0) == RGB{1.0, 0.0, 0.0}, "colormap(5) clamps to red");

  // colormap: returns neutral gray for non-finite input.
  check(colormap(std::numeric_limits<double>::quiet_NaN()) == kNeutralGray, "colormap(NaN) gray");
  check(colormap(std::numeric_limits<double>::infinity()) == kNeutralGray, "colormap(Inf) gray");

  // colormap: byte-identical to the plate-lab colormap across the ramp (SUBSTITUTED — see file
  // header). Dense sample including the two segment boundaries, plus outside [0,1] / non-finite.
  {
    bool allMatch = true;
    for (int i = 0; i <= 100 && allMatch; ++i) {
      const double t = static_cast<double>(i) / 100.0;
      if (!(colormap(t) == platelabTempColor(t))) allMatch = false;
    }
    check(allMatch, "colormap matches platelab ramp for t in [0,1] (dense)");
    check(colormap(-0.2) == platelabTempColor(-0.2), "colormap matches platelab ramp at -0.2");
    check(colormap(1.3) == platelabTempColor(1.3), "colormap matches platelab ramp at 1.3");
    check(colormap(std::numeric_limits<double>::quiet_NaN()) ==
              platelabTempColor(std::numeric_limits<double>::quiet_NaN()),
          "colormap matches platelab ramp at NaN");
  }

  // normalizeTemp: linearly maps a valid range to [0,1].
  check(normalizeTemp(250.0, 250.0, 350.0) == 0.0, "normalizeTemp lower bound");
  check(normalizeTemp(300.0, 250.0, 350.0) == 0.5, "normalizeTemp midpoint");
  check(normalizeTemp(350.0, 250.0, 350.0) == 1.0, "normalizeTemp upper bound");

  // normalizeTemp: clamps values outside the range.
  check(normalizeTemp(200.0, 250.0, 350.0) == 0.0, "normalizeTemp clamps below");
  check(normalizeTemp(400.0, 250.0, 350.0) == 1.0, "normalizeTemp clamps above");

  // normalizeTemp: maps everything to the midpoint for a degenerate/inverted range.
  check(normalizeTemp(300.0, 300.0, 300.0) == 0.5, "normalizeTemp degenerate range");
  check(normalizeTemp(300.0, 350.0, 250.0) == 0.5, "normalizeTemp inverted range");
  check(normalizeTemp(300.0, std::numeric_limits<double>::quiet_NaN(), 350.0) == 0.5,
        "normalizeTemp non-finite bound");

  // normalizeTemp: keeps a non-finite temperature non-finite.
  check(std::isnan(normalizeTemp(std::numeric_limits<double>::quiet_NaN(), 250.0, 350.0)),
        "normalizeTemp(NaN, ..) stays NaN");

  // tempToRGB: composes normalize + colormap.
  check(tempToRGB(250.0, 250.0, 350.0) == RGB{0.0, 0.0, 1.0}, "tempToRGB at tMin");
  check(tempToRGB(350.0, 250.0, 350.0) == RGB{1.0, 0.0, 0.0}, "tempToRGB at tMax");

  // tempToRGB: falls back to gray for a non-finite temperature.
  check(tempToRGB(std::numeric_limits<double>::quiet_NaN(), 250.0, 350.0) == kNeutralGray,
        "tempToRGB(NaN, ..) gray");

  // rgbToHex: packs pure channels.
  check(rgbToHex(RGB{1.0, 0.0, 0.0}) == 0xff0000u, "rgbToHex red");
  check(rgbToHex(RGB{0.0, 1.0, 0.0}) == 0x00ff00u, "rgbToHex green");
  check(rgbToHex(RGB{0.0, 0.0, 1.0}) == 0x0000ffu, "rgbToHex blue");
  check(rgbToHex(RGB{1.0, 1.0, 1.0}) == 0xffffffu, "rgbToHex white");
  check(rgbToHex(RGB{0.0, 0.0, 0.0}) == 0x000000u, "rgbToHex black");

  // rgbToHex: clamps and rounds, tolerating non-finite channels.
  check(rgbToHex(RGB{2.0, -1.0, 0.5}) == 0xff0080u, "rgbToHex clamps + rounds");
  check(rgbToHex(RGB{std::numeric_limits<double>::quiet_NaN(), 1.0, 0.0}) == 0x00ff00u,
        "rgbToHex tolerates NaN channel");

  return exitCode();
}
