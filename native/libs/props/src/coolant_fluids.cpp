// ============================================================================================
// coolant_fluids.cpp — E15/M0 (D-E15-2 kinds (c)/(d) + the registry). CoolProp-FREE: this TU is
// the `cryo_coolant` static library, built in every preset (see cryo/coolant_table.hpp).
//
// Library entry "IPA" — isopropanol (2-propanol, CAS 67-63-0) subcooled-liquid knots, PROMOTED
// from libs/plate/src/bath_ipa_props.cpp (D-E15-2(c)): the SAME eight knots, the same band, the
// same provenance. The bath keeps its own copy byte-frozen (props::library_ipa pins this copy
// `==` against ipaLiquidStateAt at every knot).
//
// BAND [184 K, 300 K]: 184 K is the IPA freezing floor (a dry-ice/IPA slurry at the 194.7 K CO₂
// sublimation point is a valid subcooled liquid). Points are denser near 184–250 K.
//
// PROVENANCE (D-E5-3 materials-table discipline; AccuracyClass 'correlation30'):
//  - ρ, cp, k: NIST Chemistry WebBook / NIST-TRC Web Thermo Tables anchors (ρ(298.15 K)=781.9
//    kg/m³; cp(298 K)≈2.66 kJ/kg·K; k(298 K)≈0.135 W/m·K; NIST-TRC lists liquid k over
//    190–450 K). Off-anchor points follow the standard DIPPR-801 temperature-correlation FORMS
//    for 2-propanol (density DIPPR-105; k/cp near-linear), evaluated across the band and rounded.
//  - μ: Yaws' Handbook / DIPPR-801 VFT liquid-viscosity form anchored to μ(298 K)=2.05 mPa·s and
//    μ(273 K)≈4.6 mPa·s; the deeply-subcooled tail (< ~250 K) is a VFT extrapolation below the
//    dense experimental range — the DOMINANT uncertainty, why the bath family carries
//    BATH_SLURRY_UNCERTAINTY and the correlation30 caveat. The loop's Re and h on IPA below
//    ~250 K inherit that band (kickoff "Risks").
//  - h: NOT a knot column — integrated from cp by the trapezoid rule at build time
//    (`h(T_i) = \sum_{j<i} \tfrac12 (c_{p,j} + c_{p,j+1})(T_{j+1} - T_j)`), so the march's exact
//    enthalpy update stays exact and T(h) stays monotone (cp > 0 on every knot).
//
// Determinism: static tables + fixed-shape loops. No chrono/rand.
// ============================================================================================
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>

#include "cryo/coolant_table.hpp"

namespace cryo {

namespace {

constexpr int kIpaN = 8;
// Node arrays — BYTE-IDENTICAL to bath_ipa_props.cpp (IPA_T / IPA_RHO / IPA_MU / IPA_K / IPA_CP).
constexpr std::array<double, kIpaN> IPA_T = {184, 195, 210, 230, 250, 270, 290, 300};
constexpr std::array<double, kIpaN> IPA_RHO = {881.5, 872.8, 860.6, 844.0, 826.8, 809.0, 790.3, 780.6};
constexpr std::array<double, kIpaN> IPA_MU = {0.34, 0.16, 0.06, 0.022, 0.0095, 0.0047, 0.0026, 0.00195};
constexpr std::array<double, kIpaN> IPA_K = {0.171, 0.168, 0.164, 0.158, 0.152, 0.145, 0.138, 0.134};
constexpr std::array<double, kIpaN> IPA_CP = {1830, 1880, 1960, 2080, 2210, 2360, 2560, 2670};
constexpr double kIpaBandMin = 184;  ///< the freezing floor (bath_ipa_props.hpp IPA_BAND_MIN)
constexpr double kIpaBandMax = 300;  ///< the table top (IPA_BAND_MAX) — the validity ceiling

/// Linear-in-T interpolation with edge clamping — 1:1 with bath_ipa_props.cpp interp().
double ipaInterp(double T, const std::array<double, kIpaN>& col) {
  if (T <= IPA_T[0]) return col[0];
  if (T >= IPA_T[kIpaN - 1]) return col[kIpaN - 1];
  int i = 0;
  while (i < kIpaN - 1 && !(T < IPA_T[i + 1])) i++;
  const double frac = (T - IPA_T[i]) / (IPA_T[i + 1] - IPA_T[i]);
  return col[i] + frac * (col[i + 1] - col[i]);
}

SimWarning make(const char* code, WarningSeverity sev, const std::string& msg) {
  return SimWarning{code, sev, msg};
}

std::string fmt(double v) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.17g", v);
  return buf;
}

/// Trapezoid h over the built knots, h = 0 at the first knot (the (c) rule of D-E15-2).
void integrateTrapezoid(LiquidPropTable& t) {
  t.h.assign(t.T.size(), 0.0);
  for (std::size_t i = 1; i < t.T.size(); ++i) {
    t.h[i] = t.h[i - 1] + 0.5 * (t.cp[i - 1] + t.cp[i]) * (t.T[i] - t.T[i - 1]);
  }
}

}  // namespace

const std::vector<CoolantLibraryEntry>& coolantLibrary() {
  static const std::vector<CoolantLibraryEntry> kLibrary = {
      {CoolantFluidKind::CoolProp, "Water", "Water (R718)", false},
      {CoolantFluidKind::CoolProp, "Ethanol", "Ethanol (HEOS)", false},
      {CoolantFluidKind::CoolProp, "Methanol", "Methanol (HEOS)", false},
      {CoolantFluidKind::Incomp, "Water", "Water (INCOMP fit)", false},
      {CoolantFluidKind::Incomp, "MEG", "MEG \xE2\x80\x94 ethylene glycol brine", true},
      {CoolantFluidKind::Incomp, "MPG", "MPG \xE2\x80\x94 propylene glycol brine", true},
      {CoolantFluidKind::Incomp, "MEA", "MEA \xE2\x80\x94 ethanol\xE2\x80\x93water", true},
      {CoolantFluidKind::Incomp, "MMA", "MMA \xE2\x80\x94 methanol\xE2\x80\x93water", true},
      {CoolantFluidKind::Incomp, "MKA", "MKA \xE2\x80\x94 potassium acetate brine", true},
      {CoolantFluidKind::Incomp, "MKC", "MKC \xE2\x80\x94 potassium formate brine", true},
      {CoolantFluidKind::Incomp, "MNA", "MNA \xE2\x80\x94 sodium chloride brine", true},
      {CoolantFluidKind::Incomp, "MCA", "MCA \xE2\x80\x94 calcium chloride brine", true},
      {CoolantFluidKind::Library, "IPA", "Isopropanol (library table)", false},
  };
  return kLibrary;
}

CoolantTableBuild buildLibraryCoolantTable(const CoolantFluidSpec& spec, double pressure,
                                           double tLo, double tHi) {
  CoolantTableBuild out;
  out.domeless = true;
  if (spec.name != "IPA") {
    out.warnings.push_back(make(COOLANT_FLUID_UNKNOWN, WarningSeverity::Critical,
                                "Coolant library has no table named '" + spec.name +
                                    "' (the M0 registry carries IPA only)."));
    return out;
  }
  if (!std::isfinite(tLo) || !std::isfinite(tHi) || !(tHi > tLo)) {
    out.warnings.push_back(make(COOLANT_TABLE_INVALID, WarningSeverity::Critical,
                                "Coolant table span [" + fmt(tLo) + ", " + fmt(tHi) +
                                    "] K is empty or non-finite."));
    return out;
  }
  double lo = tLo;
  double hi = tHi;
  bool clipped = false;
  if (lo < kIpaBandMin) {
    lo = kIpaBandMin;
    clipped = true;
  }
  if (hi > kIpaBandMax) {
    hi = kIpaBandMax;
    clipped = true;
  }
  if (!(hi > lo)) {
    out.warnings.push_back(make(COOLANT_TABLE_INVALID, WarningSeverity::Critical,
                                "Coolant table span [" + fmt(tLo) + ", " + fmt(tHi) +
                                    "] K lies outside the IPA library band [184, 300] K."));
    return out;
  }
  if (clipped) {
    out.warnings.push_back(make(COOLANT_TABLE_CLIPPED, WarningSeverity::Warning,
                                "Coolant table span [" + fmt(tLo) + ", " + fmt(tHi) +
                                    "] K was clipped to the IPA library band: built over [" +
                                    fmt(lo) + ", " + fmt(hi) + "] K."));
  }
  LiquidPropTable t;
  t.fluid = coolantFluidName(spec);
  t.pressure = pressure;
  t.Tsat = kIpaBandMax;
  t.freezeT = kIpaBandMin;
  auto push = [&t](double T) {
    t.T.push_back(T);
    t.rho.push_back(ipaInterp(T, IPA_RHO));
    t.mu.push_back(ipaInterp(T, IPA_MU));
    t.k.push_back(ipaInterp(T, IPA_K));
    t.cp.push_back(ipaInterp(T, IPA_CP));
  };
  push(lo);
  for (int i = 0; i < kIpaN; ++i) {
    if (IPA_T[i] > lo && IPA_T[i] < hi) push(IPA_T[i]);
  }
  push(hi);
  integrateTrapezoid(t);
  out.table = std::move(t);
  return out;
}

double customCoolantCeiling(const CoolantFluidSpec& spec) {
  const double T0 = spec.T0.value_or(0.0);
  double ceiling = std::numeric_limits<double>::infinity();
  auto cross = [&](std::optional<double> v0, std::optional<double> slope) {
    if (!v0.has_value()) return;
    const double s = slope.value_or(0.0);
    if (s < 0.0) ceiling = std::min(ceiling, T0 - *v0 / s);
  };
  cross(spec.rho0, spec.rhoSlope);
  cross(spec.k0, spec.kSlope);
  cross(spec.cp0, spec.cpSlope);
  return ceiling;
}

CoolantTableBuild buildCustomCoolantTable(const CoolantFluidSpec& spec, double pressure,
                                          double tLo, double tHi) {
  CoolantTableBuild out;
  out.domeless = true;
  auto invalid = [&out](const std::string& why) {
    out.warnings.push_back(make(COOLANT_TABLE_INVALID, WarningSeverity::Critical,
                                "Custom coolant fluid refused: " + why));
    return out;
  };
  auto finiteOpt = [](const std::optional<double>& v) {
    return !v.has_value() || std::isfinite(*v);
  };
  if (!spec.T0.has_value() || !spec.rho0.has_value() || !spec.cp0.has_value() ||
      !spec.k0.has_value() || !spec.mu0.has_value()) {
    return invalid("T0, rho0, cp0, k0 and mu0 are all required.");
  }
  if (!std::isfinite(*spec.T0) || !std::isfinite(*spec.rho0) || !std::isfinite(*spec.cp0) ||
      !std::isfinite(*spec.k0) || !std::isfinite(*spec.mu0) || !finiteOpt(spec.rhoSlope) ||
      !finiteOpt(spec.cpSlope) || !finiteOpt(spec.kSlope) || !finiteOpt(spec.muLogSlope) ||
      !finiteOpt(spec.freezeT)) {
    return invalid("a value or slope is non-finite.");
  }
  if (!(*spec.mu0 > 0.0)) return invalid("mu0 must be positive (mu0 = " + fmt(*spec.mu0) + " Pa·s).");
  if (!std::isfinite(tLo) || !std::isfinite(tHi) || !(tHi > tLo)) {
    return invalid("the table span [" + fmt(tLo) + ", " + fmt(tHi) + "] K is empty or non-finite.");
  }
  double lo = tLo;
  if (spec.freezeT.has_value() && lo < *spec.freezeT) {
    lo = *spec.freezeT;
    if (!(tHi > lo)) {
      return invalid("the whole span [" + fmt(tLo) + ", " + fmt(tHi) +
                     "] K lies at or below the authored freezing point " + fmt(*spec.freezeT) +
                     " K.");
    }
    out.warnings.push_back(make(COOLANT_TABLE_CLIPPED, WarningSeverity::Warning,
                                "Coolant table span floor raised from " + fmt(tLo) +
                                    " K to the authored freezing point " + fmt(lo) + " K."));
  }
  const double T0 = *spec.T0;
  const double rho0 = *spec.rho0, rhoS = spec.rhoSlope.value_or(0.0);
  const double cp0 = *spec.cp0, cpS = spec.cpSlope.value_or(0.0);
  const double k0 = *spec.k0, kS = spec.kSlope.value_or(0.0);
  const double mu0 = *spec.mu0, b = spec.muLogSlope.value_or(0.0);

  LiquidPropTable t;
  t.fluid = coolantFluidName(spec);
  t.pressure = pressure;
  t.Tsat = customCoolantCeiling(spec);
  t.freezeT = spec.freezeT;
  for (int i = 0; i < kCoolantTableN; ++i) {
    const double Ti = lo + ((tHi - lo) * i) / (kCoolantTableN - 1);
    const double dT = Ti - T0;
    const double rho = rho0 + rhoS * dT;
    const double cp = cp0 + cpS * dT;
    const double k = k0 + kS * dT;
    const double mu = mu0 * std::exp(-b * dT);
    const double h = cp0 * dT + 0.5 * cpS * dT * dT;
    if (!(rho > 0.0) || !(cp > 0.0) || !(k > 0.0) || !std::isfinite(mu) || !(mu > 0.0) ||
        !std::isfinite(h)) {
      return invalid("rho/cp/k/mu must stay positive and finite inside the span; at T = " +
                     fmt(Ti) + " K: rho = " + fmt(rho) + ", cp = " + fmt(cp) + ", k = " + fmt(k) +
                     ", mu = " + fmt(mu) + ".");
    }
    t.T.push_back(Ti);
    t.h.push_back(h);
    t.rho.push_back(rho);
    t.mu.push_back(mu);
    t.k.push_back(k);
    t.cp.push_back(cp);
  }
  out.table = std::move(t);
  return out;
}

}  // namespace cryo
