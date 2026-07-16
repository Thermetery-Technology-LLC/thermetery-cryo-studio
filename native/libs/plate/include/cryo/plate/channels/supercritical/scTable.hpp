// ============================================================================================
// cryo/plate/channels/supercritical/scTable.hpp — supercritical (sCO2) property table:
// build + C¹ interpolator (1:1 port of src/engine/plate/channels/supercritical/propTable.ts —
// E7ζ, D-E7-26 rev, EXPERIMENTAL).
//
// The LiquidInterp twin over a SupercriticalPropTable, PLUS the exact web build (uniform base
// grid + accuracy-based deterministic refinement bisecting the Tpc-containing interval + the
// ≥90% cp-capture assertion). The build takes an INJECTED property source (the web injects
// PropsAPI) so this library stays COOLPROP-FREE — the golden test injects real CoolProp, the
// unit tests inject the synthetic spike fixture. Node placement is load-bearing (it feeds every
// interpolation), so the build is mirrored exactly, NOT a lossy test-side re-expression (the
// β parity#3 lesson).
//
// The interpolator exposes bandLo/bandHi: consumers that must stay CONSISTENT with the clamped
// lookups (the Jackson c̄p denominator — hField) clamp their temperature argument to these (the
// ζ.1 spurious-hot-fixed-point regression; see hField.cpp).
// ============================================================================================
#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

#include "cryo/types.hpp"  // SupercriticalPropTable, SimWarning

namespace cryo::plate {

/// One local supercritical state (props at a temperature). Mirror of SupercriticalState.
struct SupercriticalState {
  double T{0};    // K
  double rho{0};  // kg/m³
  double mu{0};   // Pa·s
  double k{0};    // W/(m·K)
  double cp{0};   // J/(kg·K)
};

/// Injected property source for the table BUILD (the web's PropsAPI analogue). `at(output, T)`
/// returns PropsSI(output, 'T', T, 'P', pressure, fluid) for output ∈ {'C','H','D','V','L'} at
/// the build's fixed pressure/fluid, or NaN when the point is not computable (the web drops the
/// row on PropsError; NaN is the native equivalent). `Pcrit` is the fluid's critical pressure.
struct ScPropsSource {
  std::function<double(char output, double T)> at;
  double Pcrit{0};
};

struct ScBuildResult {
  bool ok{false};
  cryo::SupercriticalPropTable table;
  std::vector<cryo::SimWarning> warnings;
};

/// Build the table over [tLo, tHi] at the (source-fixed) operating pressure. Deterministic:
/// inputs are (band, nBase) + the source only — never solver state. Mirrors
/// buildSupercriticalPropTable (propTable.ts) including every failure path.
ScBuildResult buildSupercriticalPropTable(const ScPropsSource& props, const std::string& fluid,
                                          double tLo, double tHi, double pressure, int nBase = 48);

/// C¹ Fritsch–Carlson interpolator over a built SupercriticalPropTable (LiquidInterp twin).
class SupercriticalInterp {
 public:
  explicit SupercriticalInterp(const cryo::SupercriticalPropTable& table);

  SupercriticalState atT(double T);  ///< Props at temperature T (columns over the T grid).
  double TfromH(double h);           ///< Local T from enthalpy (inverts the ascending h column).
  double hAtT(double T);             ///< Enthalpy at a temperature (h over the T grid).
  SupercriticalState atH(double h);  ///< Full local state at enthalpy h.

  double bandLo() const noexcept { return xTLo_; }
  double bandHi() const noexcept { return xTHi_; }
  bool clampedLow() const noexcept { return clampedLow_; }
  bool clampedHigh() const noexcept { return clampedHigh_; }

 private:
  static constexpr std::size_t kNumTCols = 5;  // h, rho, mu, k, cp

  std::size_t findInterval(const std::vector<double>& x, double xq) const;

  std::vector<double> xT_;
  std::vector<double> colsT_[kNumTCols];
  std::vector<double> tanT_[kNumTCols];
  double xTLo_{0};
  double xTHi_{0};

  std::vector<double> xH_;
  std::vector<double> colT_;
  std::vector<double> tanTH_;
  double xHLo_{0};
  double xHHi_{0};

  bool clampedLow_{false};
  bool clampedHigh_{false};
};

}  // namespace cryo::plate
