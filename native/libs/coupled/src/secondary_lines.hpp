// ============================================================================================
// secondary_lines.hpp — E15/M1 (D-E15-6): the coolant LINE primitives of the secondary loop.
// Header-only, CoolProp-FREE (the plate_loop_split.hpp precedent): pulls the shipped
// cryo::cycle::singlePhaseDP (Darcy–Weisbach + Churchill, drawn-copper roughness) and the
// plate lane's LiquidInterp, nothing else. Lives in src/ so coupled::determinism_guard globs it.
//
// One line, fixed TWO passes (ARCHITECTURE-v2 §1.2 applied to a line whose ΔT is a few kelvin —
// never a tolerance loop):
//   pass 1: properties at the INLET state → q1 = heatGain + UA·(T_amb − T_in) → h_out1 → T_out1;
//   pass 2: Tbar = (T_in + T_out1)/2 → ρ(Tbar), μ(Tbar) → q = heatGain + UA·(T_amb − Tbar) →
//           h_out → T_out, ΔP = singlePhaseDP(mdot, line, ρ(Tbar), μ(Tbar)),
//           Re = 4·mdot/(π·μ(Tbar)·D), V = (π/4)·D²·L, m = ρ(Tbar)·V.
// Identity rules (the degenerate-block byte gate): an ABSENT line returns the inlet state verbatim
// with every number 0; a present line with zero net gain carries h AND T through verbatim (never
// T(h(T)) through the interpolator — the D-E13-20 argument), so only ΔP acts on the state.
// ============================================================================================
#pragma once

#include <cmath>
#include <optional>

#include "cryo/cycle/lineLoss.hpp"                           // singlePhaseDP (CoolProp-free)
#include "cryo/plate/channels/singlePhase/liquidTable.hpp"   // LiquidInterp (CoolProp-free)
#include "cryo/plate_loop.hpp"                               // SecondaryLineSpec, CoolantState

namespace cryo::coupled::detail {

/// JS Math.PI — the same literal lineLoss.cpp keeps, so the reported Re equals the one inside
/// singlePhaseDP bit for bit.
inline constexpr double kLinePi = 3.141592653589793;
/// Laminar disclosure threshold (D-E15-6): Re below this ⇒ LINE_LAMINAR{info}.
inline constexpr double kLaminarRe = 2300.0;

struct SecondaryLineEval {
  cryo::CoolantState outlet;
  double dP{0};
  double heatGain{0};    ///< W into the coolant (pass-2 value).
  double reynolds{0};    ///< 0 when the line is absent or has no length.
  bool laminar{false};   ///< 0 < Re < kLaminarRe.
  double meanT{0};       ///< K, the pass-2 mean (== inlet T for an absent line).
  double rhoMean{0};     ///< kg/m³ at meanT (0 for an absent line).
  double volume{0};      ///< m³.
  double mass{0};        ///< kg.
};

inline double lineVolume(const cryo::LineSpec& l) {
  if (!(l.length > 0) || !(l.innerDiameter > 0)) return 0.0;
  return (kLinePi / 4.0) * l.innerDiameter * l.innerDiameter * l.length;
}

inline double lineReynolds(double mdot, double D, double mu) {
  if (!(D > 0) || !(mu > 0) || !(mdot > 0)) return 0.0;
  return (4.0 * mdot) / (kLinePi * mu * D);
}

/// A FRESH interpolator per resolution so the sticky clamp flags describe THIS state only (the
/// plate_loop.cpp resolveTx discipline).
inline cryo::CoolantState lineStateFromH(double pressure, double enthalpy,
                                         const cryo::LiquidPropTable& table) {
  cryo::plate::LiquidInterp interp(table);
  cryo::CoolantState s;
  s.pressure = pressure;
  s.enthalpy = enthalpy;
  s.temperature = interp.TfromH(enthalpy);
  s.clamped = interp.clampedLow() || interp.clampedHigh();
  return s;
}

inline SecondaryLineEval evaluateSecondaryLine(const std::optional<cryo::SecondaryLineSpec>& spec,
                                               double mdot, const cryo::CoolantState& in,
                                               const cryo::LiquidPropTable& table) {
  SecondaryLineEval e;
  e.outlet = in;
  e.meanT = in.temperature;
  if (!spec.has_value()) return e;
  const cryo::SecondaryLineSpec& ls = *spec;
  const double heatGain = ls.line.heatGain.value_or(0.0);
  const double ua = ls.uaAmbient.value_or(0.0);
  const double tAmb = ls.tAmbient.value_or(in.temperature);

  // Pass 1: inlet-state properties → provisional outlet.
  const double q1 = heatGain + ua * (tAmb - in.temperature);
  double tOut1 = in.temperature;
  if (q1 != 0.0) tOut1 = lineStateFromH(in.pressure, in.enthalpy + q1 / mdot, table).temperature;
  const double tBar = 0.5 * (in.temperature + tOut1);

  // Pass 2: mean-state properties → the reported outlet, ΔP, Re, inventory.
  cryo::plate::LiquidInterp interp(table);
  const cryo::plate::LiquidState mean = interp.atT(tBar);
  e.meanT = tBar;
  e.rhoMean = mean.rho;
  e.heatGain = heatGain + ua * (tAmb - tBar);
  e.dP = cryo::cycle::singlePhaseDP(mdot, ls.line, mean.rho, mean.mu);
  e.reynolds = ls.line.length > 0 ? lineReynolds(mdot, ls.line.innerDiameter, mean.mu) : 0.0;
  e.laminar = e.reynolds > 0 && e.reynolds < kLaminarRe;
  e.volume = lineVolume(ls.line);
  e.mass = mean.rho * e.volume;

  const double pOut = in.pressure - e.dP;
  if (e.heatGain == 0.0) {
    // Zero net gain: h and T ride through VERBATIM; only the pressure moves.
    e.outlet = in;
    e.outlet.pressure = pOut;
  } else {
    e.outlet = lineStateFromH(pOut, in.enthalpy + e.heatGain / mdot, table);
  }
  return e;
}

}  // namespace cryo::coupled::detail
