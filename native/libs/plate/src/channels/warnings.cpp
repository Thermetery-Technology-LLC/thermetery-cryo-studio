// warnings.cpp — N4.2 [F] port of src/engine/plate/channels/warnings.ts (E1 SimWarning factories).
//
// The (code, severity) pair is the interchange contract (goldens gate the order-normalized code
// multiset); message TEXT is report-only, so the numeric formatting below is faithful in intent
// but not required to reproduce JS toFixed/toExponential digit-for-digit.
#include "cryo/plate/channels/warnings.hpp"

#include <string>

namespace cryo::plate {

namespace {
using cryo::SimWarning;
using cryo::WarningSeverity;

// E1_WARNING_CODES (kept in exact sync with warnings.ts).
constexpr const char* DRYOUT_RISK = "DRYOUT_RISK";
constexpr const char* LEDINEGG_RISK = "LEDINEGG_RISK";
constexpr const char* FLOW_MALDISTRIBUTION = "FLOW_MALDISTRIBUTION";
constexpr const char* CHANNEL_SPLIT_NOT_CONVERGED = "CHANNEL_SPLIT_NOT_CONVERGED";
constexpr const char* CHANNEL_OUTER_NOT_CONVERGED = "CHANNEL_OUTER_NOT_CONVERGED";
constexpr const char* CHANNEL_MARCH_PRESSURE_FLOOR = "CHANNEL_MARCH_PRESSURE_FLOOR";
constexpr const char* PROPS_TABLE_CLAMP = "PROPS_TABLE_CLAMP";
constexpr const char* CORRELATION_RANGE = "CORRELATION_RANGE";
constexpr const char* CHANNEL_RESOLUTION_LOW = "CHANNEL_RESOLUTION_LOW";
constexpr const char* CHANNEL_TOPOLOGY_BRANCHED = "CHANNEL_TOPOLOGY_BRANCHED";
constexpr const char* KANDLIKAR_FFL_FALLBACK = "KANDLIKAR_FFL_FALLBACK";

std::string num(double v) { return std::to_string(v); }
}  // namespace

SimWarning dryoutRisk(int channelId, std::optional<double> onsetS, bool exitOnly, double marginK) {
  const std::string sText = onsetS.has_value() ? ("s = " + num(*onsetS) + " m") : "unknown position";
  const std::string marginText = "margin " + num(marginK) + " K-equivalent";
  if (exitOnly) {
    return {DRYOUT_RISK, WarningSeverity::Warning,
            "Channel " + std::to_string(channelId) +
                ": exit vapor quality crossed the dryout threshold model (x_di = 0.95, exit bin "
                "uses a looser x >= 0.90 bar) at " +
                sText + " — position is flagged, not predicted; " + marginText + "."};
  }
  return {DRYOUT_RISK, WarningSeverity::Critical,
          "Channel " + std::to_string(channelId) +
              ": an interior bin crossed the dryout threshold model (x_di = 0.95) at " + sText +
              " — position is flagged, not predicted; " + marginText +
              ". Wall superheat and h are unreliable downstream of this point."};
}

SimWarning ledineggRisk(int channelId) {
  return {LEDINEGG_RISK, WarningSeverity::Warning,
          "Channel " + std::to_string(channelId) +
              ": the pressure-drop vs. mass-flow characteristic is non-monotonic (Ledinegg "
              "instability risk) — multiple flow distributions satisfy the same imposed pressure "
              "drop, so the converged split is one solution and real hardware may settle on a "
              "worse one."};
}

SimWarning flowMaldistribution(double ratio) {
  const WarningSeverity severity = ratio > 2.0 ? WarningSeverity::Warning : WarningSeverity::Info;
  return {FLOW_MALDISTRIBUTION, severity,
          "Flow maldistribution across parallel channels: max/min mass-flow ratio is " + num(ratio) +
              "."};
}

SimWarning splitNotConverged(double spread) {
  return {CHANNEL_SPLIT_NOT_CONVERGED, WarningSeverity::Warning,
          "Parallel-channel flow split did not converge — final relative spread " +
              num(spread * 100) + "%."};
}

SimWarning outerNotConverged(double qResidual, int iterations) {
  return {CHANNEL_OUTER_NOT_CONVERGED, WarningSeverity::Warning,
          "Outer CHT loop did not converge after " + std::to_string(iterations) +
              " iterations (heat-duty residual " + num(qResidual) +
              " W) — reporting the best-iterate fallback rather than a converged solution."};
}

SimWarning marchPressureFloor(int channelId) {
  return {CHANNEL_MARCH_PRESSURE_FLOOR, WarningSeverity::Critical,
          "Channel " + std::to_string(channelId) +
              ": the pressure march hit its numerical floor before reaching the outlet — pressure "
              "was clamped to keep the solve finite; results downstream of the clamp point are not "
              "physical."};
}

SimWarning propsTableClamp(const std::string& fluid) {
  return {PROPS_TABLE_CLAMP, WarningSeverity::Info,
          "Saturation-property table for " + fluid +
              " clamped one or more lookups to its tabulated pressure range."};
}

SimWarning correlationRange(double G, double Dh) {
  return {CORRELATION_RANGE, WarningSeverity::Info,
          "Mass flux G = " + num(G) + " kg/(m^2 s) or hydraulic diameter Dh = " + num(Dh * 1e3) +
              " mm falls outside the Gungor-Winterton validity envelope (G in [50, 4000], Dh >= 2 "
              "mm) — the boiling-h correlation is extrapolated here."};
}

SimWarning resolutionLow(double minCrossSectionVoxels) {
  return {CHANNEL_RESOLUTION_LOW, WarningSeverity::Warning,
          "Channel cross-section is resolved by only " + num(minCrossSectionVoxels) +
              " voxel(s) (< 3) — hydraulic diameter and convection coefficient accuracy degrade "
              "quickly below this resolution."};
}

SimWarning topologyBranched(int channelId) {
  return {CHANNEL_TOPOLOGY_BRANCHED, WarningSeverity::Info,
          "Channel " + std::to_string(channelId) +
              ": parallel legs inside this component were homogenized to an equal flow split."};
}

SimWarning kandlikarFflFallback(const std::string& fluid) {
  return {KANDLIKAR_FFL_FALLBACK, WarningSeverity::Info,
          "Kandlikar fluid-surface parameter F_fl is not tabulated for " + fluid +
              " — a fallback value was used."};
}

}  // namespace cryo::plate
