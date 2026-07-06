// ============================================================================================
// cryo/plate/channels/satTable.hpp — saturation-table interpolator
// (1:1 port of the SatSample / SatInterp / makeSatInterp surface of
//  src/engine/plate/channels/satTable.ts).
//
// COOLPROP-FREE copy of the proven props-lane interpolator (native/libs/props/src/sat_interp.hpp,
// gated by props::sat_interp). The plate lab owns its own copy so the whole lab builds without
// CoolProp — the *build* (buildSatTable) stays in cryo_props; module + couple goldens embed the
// SatTable verbatim. Interpolation is Fritsch–Carlson monotone cubic in x = ln P (C¹, no
// overshoot); out-of-range queries clamp to the nearest endpoint and set STICKY clamp flags
// (cumulative across every at() call), matching the TS.  Module golden gate: interp ≤ 1e-14 rel.
// ============================================================================================
#pragma once

#include <cstddef>
#include <vector>

#include "cryo/types.hpp"  // SatTable

namespace cryo::plate {

/// One saturation sample: one number per SatTable column, plus hfg = hG − hF precomputed.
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
  double hfg{0};      // J/kg — latent heat of vaporization (hG − hF).
};

/// Abstract saturation-interpolator interface. march/hField/couple consume this so the module
/// goldens can inject a constant-property test fake (the fixtures use a fake interp, not a real
/// SatInterp — see march.test.ts marchFakeInterp). SatInterp below is the production impl.
class ISatInterp {
 public:
  virtual ~ISatInterp() = default;
  virtual SatSample at(double P) = 0;
  virtual bool clampedLow() const noexcept = 0;
  virtual bool clampedHigh() const noexcept = 0;
};

/// C¹ Fritsch–Carlson interpolator over a built SatTable. at(P) returns a fully finite sample
/// for any P; out-of-range clamps and sets the sticky flags. Tangents precomputed once.
class SatInterp : public ISatInterp {
 public:
  explicit SatInterp(const cryo::SatTable& table);

  SatSample at(double P) override;

  bool clampedLow() const noexcept override { return clampedLow_; }
  bool clampedHigh() const noexcept override { return clampedHigh_; }

 private:
  static constexpr std::size_t kNumCols = 13;  // COLUMN_KEYS order of satTable.ts.

  std::size_t findInterval(double xq) const;
  double evalColumn(std::size_t col, std::size_t seg, double xq) const;

  std::vector<double> x_;                   // ln P at each knot.
  std::vector<double> cols_[kNumCols];      // column values (copied from the table).
  std::vector<double> tangents_[kNumCols];  // FC tangents per column (precomputed once).
  double xLo_{0};
  double xHi_{0};
  bool clampedLow_{false};
  bool clampedHigh_{false};
};

/// TS-parity factory: makeSatInterp(table) ≡ SatInterp(table).
inline SatInterp makeSatInterp(const cryo::SatTable& table) { return SatInterp(table); }

/// Fritsch–Carlson tangents for one column y at strictly increasing knots x (exposed for test).
std::vector<double> fcTangents(const std::vector<double>& x, const std::vector<double>& y);

/// Cubic Hermite on [x0,x1] with endpoint values y0,y1 and tangents m0,m1, at xq.
double hermite(double x0, double x1, double y0, double y1, double m0, double m1, double xq);

}  // namespace cryo::plate
