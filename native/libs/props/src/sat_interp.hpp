// ============================================================================================
// sat_interp.hpp — Fritsch–Carlson monotone-cubic interpolator over a SatTable.
//
// LOCAL header (NOT part of the [F] props.hpp contract). Port of the SatSample / SatInterp /
// makeSatInterp surface from src/engine/plate/channels/satTable.ts. The N4.2 per-channel-march
// port will move/reuse this — it is deliberately kept out of include/cryo/ so that move is a
// relocation, not a contract change.
//
// Interpolation is in x = ln P (the SatTable grid is log-spaced, so this is near-uniform and
// the physical properties are smoother in ln P than in P). Monotone-cubic Hermite gives C¹
// smoothness with no overshoot. Queries outside [P[0], P[last]] clamp to the nearest endpoint
// sample and set a STICKY clamp flag (cumulative across every at() call), matching the TS.
// ============================================================================================
#pragma once

#include <cstddef>
#include <vector>

#include "cryo/types.hpp"  // SatTable

namespace cryo {

/// One saturation sample: one number per SatTable column, plus the precomputed latent heat
/// hfg = hG − hF (so callers never subtract two interpolated values and accumulate error).
struct SatSample {
  double Tbubble{0};  // K
  double Tdew{0};     // K
  double hF{0};       // J/kg
  double hG{0};       // J/kg
  double rhoF{0};     // kg/m³
  double rhoG{0};     // kg/m³
  double muF{0};      // Pa·s
  double muG{0};      // Pa·s
  double kF{0};       // W/(m·K)
  double kG{0};       // W/(m·K)
  double cpF{0};      // J/(kg·K)
  double cpG{0};      // J/(kg·K)
  double sigma{0};    // N/m
  double hfg{0};      // J/kg — latent heat of vaporization.
};

/// C¹ Fritsch–Carlson interpolator over a built SatTable. `at(P)` returns a fully finite
/// SatSample for any P; out-of-range queries clamp to the nearest endpoint and set the sticky
/// clamp flags. Tangents for every column are precomputed once at construction.
class SatInterp {
 public:
  explicit SatInterp(const SatTable& table);

  SatSample at(double P);

  bool clampedLow() const noexcept { return clampedLow_; }
  bool clampedHigh() const noexcept { return clampedHigh_; }

 private:
  // Number of columns interpolated, in the fixed COLUMN_KEYS order of satTable.ts.
  static constexpr std::size_t kNumCols = 13;

  std::size_t findInterval(double xq) const;
  double evalColumn(std::size_t col, std::size_t seg, double xq) const;

  std::vector<double> x_;                       // ln P at each knot.
  std::vector<double> cols_[kNumCols];          // column values (copied from the table).
  std::vector<double> tangents_[kNumCols];      // FC tangents per column (precomputed once).
  double xLo_{0};
  double xHi_{0};
  bool clampedLow_{false};
  bool clampedHigh_{false};
};

/// Fritsch–Carlson tangents for one column y sampled at strictly increasing knots x.
/// Exposed (not just used internally) so sat_interp_test can probe it directly.
std::vector<double> fcTangents(const std::vector<double>& x, const std::vector<double>& y);

/// Cubic Hermite on [x0,x1] with endpoint values y0,y1 and endpoint tangents m0,m1, at xq.
double hermite(double x0, double x1, double y0, double y1, double m0, double m1, double xq);

}  // namespace cryo
