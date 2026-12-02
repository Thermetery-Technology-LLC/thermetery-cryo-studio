// ============================================================================================
// coolant_table.cpp — E15/M0 buildCoolantTable: kinds (a) CoolProp HEOS and (b) INCOMP, with the
// (c)/(d) dispatch (see cryo/coolant_table.hpp). cryo_props lane (CRYO_BUILD_COOLPROP).
//
// Kind (a) is the former apps/cryostudio/solver_thread.cpp buildAppLiquidPropTable body MOVED
// VERBATIM (2026-10-30): the same Q = 0 Tsat read, the same `lo > 0 && hi > lo` refusal, the same
// 64-knot linear grid over [lo, min(hi, Tsat − 0.5)], the same per-row drop and ≥ 4-row floor,
// the same silent nullopt on failure (the engine dispatch is the sole SP_PROPS_RANGE emitter —
// the β-review contracts#1 dedup). An absent `channels.fluid` reaches exactly this arm with
// {coolprop, "Water"}, which is the M0 absent ⇒ byte-identical proof (props::incomp_table pins
// the arm against a verbatim copy of the old body).
//
// Kind (b) reaches CoolProp's incompressible backend through PropsAPI::props with the fluid
// string "INCOMP::<name>[<fraction>]" (CoolProp's own bracket syntax, %.17g so the authored
// fraction round-trips exactly); coolprop_backend.cpp's stateFor parses it with CoolProp's
// extract_fractions and builds an INCOMP AbstractState. T_freeze, Tmin, Tmax, fraction_min and
// fraction_max are read from CoolProp itself (trivial parameters), never typed here.
// ============================================================================================
#include "cryo/coolant_table.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <string>

namespace cryo {

namespace {

SimWarning make(const char* code, WarningSeverity sev, const std::string& msg) {
  return SimWarning{code, sev, msg};
}

std::string fmt(double v) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.17g", v);
  return buf;
}

/// The props-door string for kind (b): "INCOMP::MEG[0.29999999999999999]" (exact) or
/// "INCOMP::Water" for a pure fluid.
std::string incompPropsName(const CoolantFluidSpec& spec) {
  std::string s = "INCOMP::" + spec.name;
  if (spec.massFraction.has_value()) s += "[" + fmt(*spec.massFraction) + "]";
  return s;
}

// ---- (a) the former buildAppLiquidPropTable, VERBATIM ---------------------------------------
std::optional<LiquidPropTable> buildHeosLiquidTable(PropsAPI& props, const std::string& fluid,
                                                    double tLo, double tHi, double pressure) {
  double Tsat = 0;
  try {
    Tsat = props.props("T", "P", pressure, "Q", 0, fluid);
  } catch (const std::exception&) {
    return std::nullopt;  // TS: SP_PROPS_RANGE (dropped by the prep's dedup rule)
  }
  const double lo = tLo;
  const double hi = std::min(tHi, Tsat - kCoolantTsatMarginK);
  if (!(lo > 0) || !(hi > lo)) return std::nullopt;  // TS: empty liquid range after clamping

  LiquidPropTable t;
  t.fluid = fluid;
  t.pressure = pressure;
  t.Tsat = Tsat;
  for (int i = 0; i < kCoolantTableN; ++i) {
    const double Ti = lo + ((hi - lo) * i) / (kCoolantTableN - 1);
    try {
      const double hi_ = props.props("H", "T", Ti, "P", pressure, fluid);
      const double rhoi = props.props("D", "T", Ti, "P", pressure, fluid);
      const double mui = props.props("V", "T", Ti, "P", pressure, fluid);
      const double ki = props.props("L", "T", Ti, "P", pressure, fluid);
      const double cpi = props.props("C", "T", Ti, "P", pressure, fluid);
      t.T.push_back(Ti);
      t.h.push_back(hi_);
      t.rho.push_back(rhoi);
      t.mu.push_back(mui);
      t.k.push_back(ki);
      t.cp.push_back(cpi);
    } catch (const std::exception&) {
      // Drop this grid point (all columns together so rows stay aligned) — the TS PropsError path.
    }
  }
  if (static_cast<int>(t.T.size()) < kCoolantMinValidPoints) return std::nullopt;
  return t;
}

// ---- (b) CoolProp incompressible ------------------------------------------------------------
CoolantTableBuild buildIncompTable(PropsAPI& props, const CoolantFluidSpec& spec, double pressure,
                                   double tLo, double tHi) {
  CoolantTableBuild out;
  out.domeless = true;
  const std::string door = incompPropsName(spec);
  const std::string shown = coolantFluidName(spec);
  // Fitted bounds, read from CoolProp itself (trivial parameters on the INCOMP state).
  double xmin = 0, xmax = 0, Tmin = 0, Tmax = 0;
  auto readBounds = [&](const std::string& via) {
    xmin = props.props("fraction_min", "T", 0, "P", 0, via);
    xmax = props.props("fraction_max", "T", 0, "P", 0, via);
    Tmin = props.props("Tmin", "T", 0, "P", 0, via);
    Tmax = props.props("Tmax", "T", 0, "P", 0, via);
  };
  try {
    readBounds(door);
  } catch (const std::exception&) {
    // The fraction itself may have thrown at state construction (CoolProp's checkX); the bounds
    // do not depend on it, so re-read them through the bare name and let the range check below
    // name the refusal. A bare name CoolProp does not know is the UNKNOWN refusal.
    try {
      readBounds("INCOMP::" + spec.name);
    } catch (const std::exception& err) {
      out.warnings.push_back(make(COOLANT_FLUID_UNKNOWN, WarningSeverity::Critical,
                                  "CoolProp has no incompressible fluid '" + spec.name + "' (" +
                                      err.what() + ")."));
      return out;
    }
  }
  const double x = spec.massFraction.value_or(0.0);
  if (spec.massFraction.has_value() && (!std::isfinite(x) || x < xmin || x > xmax)) {
    out.warnings.push_back(make(COOLANT_FRACTION_OUT_OF_RANGE, WarningSeverity::Critical,
                                "Mass fraction " + fmt(x) + " for INCOMP::" + spec.name +
                                    " is outside CoolProp's fitted range [" + fmt(xmin) + ", " +
                                    fmt(xmax) + "]."));
    return out;
  }
  if (!std::isfinite(tLo) || !std::isfinite(tHi) || !(tHi > tLo)) {
    out.warnings.push_back(make(COOLANT_TABLE_INVALID, WarningSeverity::Critical,
                                "Coolant table span [" + fmt(tLo) + ", " + fmt(tHi) +
                                    "] K is empty or non-finite."));
    return out;
  }
  std::optional<double> freezeT;
  try {
    const double tf = props.props("T_freeze", "T", 0, "P", 0, door);
    if (std::isfinite(tf) && tf > 0) freezeT = tf;
  } catch (const std::exception&) {
    // A pure INCOMP fluid may carry no T_freeze fit — absent then.
  }
  double lo = tLo;
  double hi = tHi;
  bool clipped = false;
  const double floor = std::max(Tmin, freezeT.value_or(Tmin));
  if (lo < floor) {
    lo = floor;
    clipped = true;
  }
  if (hi > Tmax) {
    hi = Tmax;
    clipped = true;
  }
  if (!(hi > lo)) {
    out.warnings.push_back(make(COOLANT_TABLE_INVALID, WarningSeverity::Critical,
                                "Coolant table span [" + fmt(tLo) + ", " + fmt(tHi) +
                                    "] K lies outside " + shown + "'s fitted range [" + fmt(floor) +
                                    ", " + fmt(Tmax) + "] K."));
    return out;
  }
  if (clipped) {
    out.warnings.push_back(make(COOLANT_TABLE_CLIPPED, WarningSeverity::Warning,
                                "Coolant table span [" + fmt(tLo) + ", " + fmt(tHi) +
                                    "] K was clipped to " + shown + "'s fitted range: built over [" +
                                    fmt(lo) + ", " + fmt(hi) + "] K (Tmin " + fmt(Tmin) +
                                    ", T_freeze " + (freezeT ? fmt(*freezeT) : std::string("n/a")) +
                                    ", Tmax " + fmt(Tmax) + ")."));
  }
  LiquidPropTable t;
  t.fluid = shown;
  t.pressure = pressure;
  t.Tsat = Tmax;  // the validity ceiling (D-E15-3, recorded deviation: Tmax, not the span top)
  std::string lastErr;
  for (int i = 0; i < kCoolantTableN; ++i) {
    const double Ti = lo + ((hi - lo) * i) / (kCoolantTableN - 1);
    try {
      const double hi_ = props.props("H", "T", Ti, "P", pressure, door);
      const double rhoi = props.props("D", "T", Ti, "P", pressure, door);
      const double mui = props.props("V", "T", Ti, "P", pressure, door);
      const double ki = props.props("L", "T", Ti, "P", pressure, door);
      const double cpi = props.props("C", "T", Ti, "P", pressure, door);
      t.T.push_back(Ti);
      t.h.push_back(hi_);
      t.rho.push_back(rhoi);
      t.mu.push_back(mui);
      t.k.push_back(ki);
      t.cp.push_back(cpi);
    } catch (const std::exception& err) {
      lastErr = err.what();  // a row inside the clipped span failing is an INVALID table below
    }
  }
  if (static_cast<int>(t.T.size()) < kCoolantTableN) {
    out.warnings.push_back(make(COOLANT_TABLE_INVALID, WarningSeverity::Critical,
                                "Coolant table for " + shown + ": " +
                                    std::to_string(kCoolantTableN - static_cast<int>(t.T.size())) +
                                    " of " + std::to_string(kCoolantTableN) +
                                    " rows failed inside the clipped span (" + lastErr + ")."));
    return out;
  }
  for (std::size_t i = 0; i < t.T.size(); ++i) {
    if (!(t.rho[i] > 0) || !(t.cp[i] > 0) || !(t.k[i] > 0) || !(t.mu[i] > 0) ||
        !std::isfinite(t.h[i]) || (i > 0 && !(t.h[i] > t.h[i - 1]))) {
      out.warnings.push_back(make(COOLANT_TABLE_INVALID, WarningSeverity::Critical,
                                  "Coolant table for " + shown + " is not a usable liquid table at T = " +
                                      fmt(t.T[i]) + " K (rho " + fmt(t.rho[i]) + ", cp " +
                                      fmt(t.cp[i]) + ", k " + fmt(t.k[i]) + ", mu " + fmt(t.mu[i]) +
                                      ", h " + fmt(t.h[i]) + ")."));
      return out;
    }
  }
  t.freezeT = freezeT;
  out.table = std::move(t);
  return out;
}

}  // namespace

CoolantTableBuild buildCoolantTable(PropsAPI& props, const CoolantFluidSpec& spec, double pressure,
                                    double tLo, double tHi, bool localSaturation) {
  switch (spec.kind) {
    case CoolantFluidKind::CoolProp: {
      CoolantTableBuild out;
      out.domeless = false;
      out.table = buildHeosLiquidTable(props, spec.name, tLo, tHi, pressure);
      if (out.table && localSaturation) {
        // The channel refuses pressures below its floor. Cap the sampling range
        // at the fluid's EOS minimum; a march leaving this band also refuses.
        try {
          const double low = std::max(SP_PRESSURE_FLOOR_FRACTION * pressure, props.Pmin(spec.name));
          if (!(low < pressure)) throw PropsError("no valid pressure interval");
          constexpr int intervals = 32;
          for (int i = 0; i <= intervals; ++i) {
            const double p = i == intervals ? pressure : low + (pressure - low) * i / intervals;
            const double t = props.TbubbleAtP(spec.name, p);
            if (!(t > 0 && std::isfinite(t))) throw PropsError("invalid bubble-point temperature");
            out.table->saturationByPressure.push_back({p, t});
          }
        } catch (const std::exception& e) {
          out.table.reset();
          out.warnings.push_back(make("SP_PROPS_RANGE", WarningSeverity::Critical,
            "Could not obtain local saturation temperatures for " + spec.name + ". " + e.what()));
        }
      }
      return out;
    }
    case CoolantFluidKind::Incomp: return buildIncompTable(props, spec, pressure, tLo, tHi);
    case CoolantFluidKind::Library: return buildLibraryCoolantTable(spec, pressure, tLo, tHi);
    case CoolantFluidKind::Custom: return buildCustomCoolantTable(spec, pressure, tLo, tHi);
  }
  CoolantTableBuild out;
  out.warnings.push_back(make(COOLANT_FLUID_UNKNOWN, WarningSeverity::Critical,
                              "Unknown coolant fluid kind."));
  return out;
}

}  // namespace cryo
