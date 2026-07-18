// ============================================================================================
// cryo/plate/channels/singlePhase/liquidTable.hpp — subcooled-liquid property interpolator
// (1:1 port of the makeLiquidInterp surface of
//  src/engine/plate/channels/singlePhase/liquidTable.ts — E7β, D-E7-9).
//
// A SatInterp twin keyed on TEMPERATURE at one operating pressure. atT(T) interpolates props over
// the T grid; TfromH(h) inverts the ascending h column (cp > 0 ⇒ h monotone) to the local T;
// atH(h) composes them (T = T(h), props AT that T). Interpolation is the SAME Fritsch–Carlson
// monotone cubic the saturation table uses (fcTangents/hermite reused from satTable.hpp); queries
// clamp to the nearest endpoint and set STICKY clamp flags. COOLPROP-FREE — the *build*
// (buildLiquidPropTable) stays worker/golden-side; the plate lab receives the finished table.
// ============================================================================================
#pragma once

#include <cstddef>
#include <vector>

#include "cryo/types.hpp"  // LiquidPropTable

namespace cryo::plate {

/// One local liquid state (props at a temperature).
struct LiquidState {
  double T{0};    // K
  double rho{0};  // kg/m³
  double mu{0};   // Pa·s
  double k{0};    // W/(m·K)
  double cp{0};   // J/(kg·K)
};

/// C¹ Fritsch–Carlson interpolator over a built LiquidPropTable (mirror of makeLiquidInterp).
class LiquidInterp {
 public:
  explicit LiquidInterp(const cryo::LiquidPropTable& table);

  LiquidState atT(double T);      ///< Props at temperature T (columns over the T grid).
  double TfromH(double h);        ///< Local T from enthalpy (inverts the ascending h column).
  double hAtT(double T);          ///< Enthalpy at a temperature (h over the T grid).
  LiquidState atH(double h);      ///< Full local state at enthalpy h: T=TfromH(h), props at T.

  bool clampedLow() const noexcept { return clampedLow_; }
  bool clampedHigh() const noexcept { return clampedHigh_; }

 private:
  // Columns over the T grid, in a fixed order (h, rho, mu, k, cp).
  static constexpr std::size_t kNumTCols = 5;

  std::size_t findInterval(const std::vector<double>& x, double xq) const;

  // T-keyed axis: x = T knots; columns h/rho/mu/k/cp.
  std::vector<double> xT_;
  std::vector<double> colsT_[kNumTCols];
  std::vector<double> tanT_[kNumTCols];
  double xTLo_{0};
  double xTHi_{0};

  // H-keyed axis: xH = h knots; single column T.
  std::vector<double> xH_;
  std::vector<double> colT_;   // the T column
  std::vector<double> tanTH_;  // tangents of T over the h grid
  double xHLo_{0};
  double xHHi_{0};

  bool clampedLow_{false};
  bool clampedHigh_{false};
};

}  // namespace cryo::plate
