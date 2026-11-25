// ============================================================================================
// warnings.cpp (singlePhase) — 1:1 transliteration of
// src/engine/plate/channels/singlePhase/warnings.ts. Messages byte-pinned to the TS (toFixed(2)
// mirror, copied from bath.cpp/flooded.cpp). Codes are the gated surface.
// ============================================================================================
#include "cryo/plate/channels/singlePhase/warnings.hpp"

#include <cmath>    // std::isnan, std::isinf, std::fabs
#include <cstdio>   // std::snprintf
#include <string>

namespace cryo::plate {

namespace {

const char* SP_PROPS_RANGE = "SP_PROPS_RANGE";
const char* SP_BOILING_ONSET = "SP_BOILING_ONSET";
const char* SP_HIGH_EXIT_DT = "SP_HIGH_EXIT_DT";
const char* SP_PARALLEL_LEGS = "SP_PARALLEL_LEGS";  // E18 2D.8, native only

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

cryo::SimWarning make(const char* code, cryo::WarningSeverity sev, const std::string& msg) {
  return cryo::SimWarning{code, sev, msg};
}

}  // namespace

cryo::SimWarning spPropsRange(const std::string& fluid, const std::string& message) {
  return make(SP_PROPS_RANGE, cryo::WarningSeverity::Critical,
              "Single-phase liquid-property table for " + fluid + " could not be built (" + message +
                  ") — fell back to the uniform-h solve.");
}

cryo::SimWarning spPropsRangeClamp(const std::string& fluid) {
  return make(SP_PROPS_RANGE, cryo::WarningSeverity::Info,
              "Single-phase waterblock: a liquid-property lookup for " + fluid +
                  " fell outside the tabulated band and was clamped to the nearest endpoint — "
                  "Re/Pr/h near the affected bin(s) may be inaccurate.");
}

cryo::SimWarning spBoilingOnset(double peakWallT, double Tsat) {
  return make(SP_BOILING_ONSET, cryo::WarningSeverity::Warning,
              "Single-phase waterblock: peak wall temperature " + toFixed(peakWallT, 2) +
                  " K crossed the saturation temperature Tsat = " + toFixed(Tsat, 2) +
                  " K at the operating pressure — the coolant is boiling here and the single-phase "
                  "model under-predicts h; the block is being run past its single-phase regime.");
}

cryo::SimWarning spHighExitDt(double exitDtK, double subcoolingK) {
  return make(SP_HIGH_EXIT_DT, cryo::WarningSeverity::Info,
              "Single-phase waterblock: coolant temperature rise ΔT = " + toFixed(exitDtK, 2) +
                  " K is a large fraction of the available subcooling (" + toFixed(subcoolingK, 2) +
                  " K to Tsat) — property variation across the channel is significant and the exit "
                  "is approaching the boiling regime.");
}

cryo::SimWarning spParallelLegs(int channelId, double legs) {
  char n[32];
  std::snprintf(n, sizeof(n), "%.0f", legs);
  return make(SP_PARALLEL_LEGS, cryo::WarningSeverity::Info,
              "Single-phase channel " + std::to_string(channelId) + ": its section between the ports "
                  "holds " + n + " parallel legs. They are treated as " + n + " equal ducts with an "
                  "equal flow split, and the header losses are not modelled.");
}

}  // namespace cryo::plate
