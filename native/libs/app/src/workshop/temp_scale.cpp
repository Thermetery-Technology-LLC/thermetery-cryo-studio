// ============================================================================================
// workshop/temp_scale.cpp — 1:1 transliteration of src/ui/workshop/materials/tempScale.ts
// (81 lines). Blue → cyan → yellow → red colormap; see temp_scale.hpp for the pinned semantics.
// ============================================================================================
#include "cryo/app/workshop/temp_scale.hpp"

#include <cmath>
#include <limits>

namespace cryo::app::workshop {

namespace {

// tempScale.ts clamp01(v): v < 0 ? 0 : v > 1 ? 1 : v (NOT NaN-safe by itself — callers gate on
// Number.isFinite first, exactly as the web does; transliterated verbatim, no added guard).
double clamp01(double v) { return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v); }

}  // namespace

RGB colormap(double t) {
  if (!std::isfinite(t)) return kNeutralGray;
  const double x = clamp01(t);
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

double normalizeTemp(double T, double tMin, double tMax) {
  if (!std::isfinite(T)) return std::numeric_limits<double>::quiet_NaN();
  if (!std::isfinite(tMin) || !std::isfinite(tMax) || tMax <= tMin) return 0.5;
  return clamp01((T - tMin) / (tMax - tMin));
}

RGB tempToRGB(double T, double tMin, double tMax) { return colormap(normalizeTemp(T, tMin, tMax)); }

uint32_t rgbToHex(const RGB& rgb) {
  auto ch = [](double v) -> uint32_t {
    const double n = std::isfinite(v) ? std::round(clamp01(v) * 255.0) : 0.0;
    return static_cast<uint32_t>(n) & 0xffu;
  };
  return (ch(rgb[0]) << 16) | (ch(rgb[1]) << 8) | ch(rgb[2]);
}

}  // namespace cryo::app::workshop
