// ============================================================================================
// warnings.cpp (supercritical) — 1:1 transliteration of
// src/engine/plate/channels/supercritical/warnings.ts. Messages byte-pinned to the TS
// (toFixed/toExponential mirrors, byte-copied from bath.cpp/flooded.cpp). Codes are the gated
// surface; the six-code set is frozen at ζ.0.
// ============================================================================================
#include "cryo/plate/channels/supercritical/warnings.hpp"

#include <cmath>   // std::isnan, std::isinf, std::fabs
#include <cstdio>  // std::snprintf
#include <string>

namespace cryo::plate {

namespace {

const char* SC_EXPERIMENTAL = "SC_EXPERIMENTAL";
const char* SC_SUBCRITICAL_PRESSURE = "SC_SUBCRITICAL_PRESSURE";
const char* SC_DETERIORATION_RISK = "SC_DETERIORATION_RISK";
const char* SC_PSEUDOCRITICAL_CROSSED = "SC_PSEUDOCRITICAL_CROSSED";
const char* SC_PROPS_RANGE = "SC_PROPS_RANGE";
const char* SC_LOW_RE = "SC_LOW_RE";

// JS Number.prototype.toFixed (byte-copied from bath.cpp — half-away-from-zero tie handling).
std::string toFixed(double v, int digits) {
  if (std::isnan(v)) return "NaN";
  if (std::isinf(v)) return v > 0 ? "Infinity" : "-Infinity";
  char wide[512];
  std::snprintf(wide, sizeof(wide), "%.*f", digits + 20, std::fabs(v));
  const std::string w = wide;
  const std::size_t dot = w.find('.');
  bool tie = dot != std::string::npos && dot + static_cast<std::size_t>(digits) + 1 < w.size() &&
             w[dot + static_cast<std::size_t>(digits) + 1] == '5';
  for (std::size_t i = dot + static_cast<std::size_t>(digits) + 2; tie && i < w.size(); ++i)
    tie = w[i] == '0';
  if (!tie) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.*f", digits, v);
    return std::string(buf);
  }
  std::string s = digits > 0 ? w.substr(0, dot + 1 + static_cast<std::size_t>(digits)) : w.substr(0, dot);
  int i = static_cast<int>(s.size()) - 1;
  for (; i >= 0; --i) {
    if (s[i] == '.') continue;
    if (s[i] != '9') {
      s[i] += 1;
      break;
    }
    s[i] = '0';
  }
  if (i < 0) s.insert(s.begin(), '1');
  return (v < 0 ? "-" : "") + s;
}

// JS Number.prototype.toExponential (byte-copied from bath.cpp — minimum-width exponent).
std::string toExponential(double v, int digits) {
  if (std::isnan(v)) return "NaN";
  if (std::isinf(v)) return v > 0 ? "Infinity" : "-Infinity";
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.*e", digits, v);
  std::string s = buf;
  const std::size_t e = s.find('e');
  if (e != std::string::npos && e + 2 < s.size()) {
    std::size_t d = e + 2;
    std::size_t nz = d;
    while (nz + 1 < s.size() && s[nz] == '0') ++nz;
    if (nz > d) s.erase(d, nz - d);
  }
  return s;
}

cryo::SimWarning make(const char* code, cryo::WarningSeverity sev, const std::string& msg) {
  return cryo::SimWarning{code, sev, msg};
}

}  // namespace

cryo::SimWarning scExperimental() {
  return make(SC_EXPERIMENTAL, cryo::WarningSeverity::Info,
              "Supercritical (sCO2) channel mode is EXPERIMENTAL: the Jackson property-ratio "
              "Nusselt closure and the dense deterministic property table are a correlation-class "
              "model of forced convection across the pseudo-critical line — treat the readouts as "
              "indicative, not validated.");
}

cryo::SimWarning scSubcriticalPressure(double pressure, double Pcrit) {
  return make(SC_SUBCRITICAL_PRESSURE, cryo::WarningSeverity::Critical,
              "Supercritical channels require an operating pressure above the critical pressure "
              "(P = " + toFixed(pressure / 1e6, 4) + " MPa ≤ Pcrit = " + toFixed(Pcrit / 1e6, 4) +
                  " MPa) — the fluid is not supercritical here; two-phase CO2 belongs to the "
                  "E1 boiling channel path. No supercritical solve.");
}

cryo::SimWarning scDeteriorationRisk(double sbo, double sboCrit) {
  return make(SC_DETERIORATION_RISK, cryo::WarningSeverity::Warning,
              "Supercritical (sCO2): peak supercritical boiling number SBO = " + toExponential(sbo, 3) +
                  " exceeded the published CO2 deterioration onset SBO_cr = " + toExponential(sboCrit, 3) +
                  " (Zhu et al. 2019) — heat-transfer deterioration is likely and the reported "
                  "Jackson h over-predicts it. Deterioration is WARNED, not modeled.");
}

cryo::SimWarning scPseudocriticalCrossed(double Tpc) {
  return make(SC_PSEUDOCRITICAL_CROSSED, cryo::WarningSeverity::Info,
              "Supercritical (sCO2): the bulk temperature crossed the pseudo-critical temperature "
              "Tpc = " + toFixed(Tpc, 2) +
                  " K along a channel — the cp peak and the violent property variation are "
                  "inside the plate; the Jackson property-ratio correction is doing the heavy "
                  "lifting there.");
}

cryo::SimWarning scPropsRange(const std::string& fluid, const std::string& message) {
  return make(SC_PROPS_RANGE, cryo::WarningSeverity::Critical,
              "Supercritical property table for " + fluid + " could not be built (" + message +
                  ") — fell back to the uniform-h solve.");
}

cryo::SimWarning scPropsRangeClamp(const std::string& fluid) {
  return make(SC_PROPS_RANGE, cryo::WarningSeverity::Info,
              "Supercritical (sCO2): a property lookup for " + fluid +
                  " fell outside the tabulated band and was clamped to the nearest endpoint — "
                  "Re/Pr/Nu near the affected bin(s) may be inaccurate.");
}

cryo::SimWarning scLowRe(double reMin) {
  return make(SC_LOW_RE, cryo::WarningSeverity::Info,
              "Supercritical (sCO2): a channel ran Re_b = " + toFixed(reMin, 0) +
                  " < 4000 — the Jackson turbulent property-ratio closure does not apply "
                  "there; that channel used the laminar Nu without property-ratio factors. The "
                  "reported h is a laminar estimate.");
}

}  // namespace cryo::plate
