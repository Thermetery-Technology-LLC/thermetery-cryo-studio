// ============================================================================================
// env.cpp — 1:1 transliteration of src/engine/cycle/env.ts.
//
// Line-locked against env.ts. Magnus/Sonntag coefficients, the coldest-surface comparison and the
// frost/condensation branch are transliterated verbatim; `double` everywhere. Message text is
// report-only (never gated). The (code, severity) pairs FROST_RISK/CONDENSATION_RISK (both
// warning) byte-match the registry.
// ============================================================================================
#include "cryo/cycle/env.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace cryo::cycle {

namespace {

// env.ts:17-19 — Magnus (Sonntag 1990) coefficients over water + Celsius offset.
constexpr double MAGNUS_B = 17.62;
constexpr double MAGNUS_C = 243.12;  // °C
constexpr double C0 = 273.15;

// Report-only formatting (message text, never gated).
std::string toFixed(double v, int digits) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.*f", digits, v);
  return std::string(buf);
}

}  // namespace

// env.ts:26-31
double dewPointK(double T, double relHumidity) {
  const double rh = std::min(1.0, std::max(1e-4, relHumidity));
  const double tC = T - C0;
  const double gamma = std::log(rh) + (MAGNUS_B * tC) / (MAGNUS_C + tC);
  return (MAGNUS_C * gamma) / (MAGNUS_B - gamma) + C0;
}

// env.ts:39-69
cryo::SystemResult& decorateAmbient(const cryo::AmbientConditions& ambient,
                                    cryo::SystemResult& result) {
  if (!result.ok) return result;

  const bool hasRh =
      ambient.relHumidity.has_value() && std::isfinite(*ambient.relHumidity);
  std::optional<double> dewPoint =
      hasRh ? std::optional<double>(dewPointK(ambient.T, *ambient.relHumidity)) : std::nullopt;

  cryo::SystemResult::AmbientEcho echo;
  echo.T = ambient.T;
  if (hasRh) {
    echo.relHumidity = ambient.relHumidity;
    echo.dewPoint = dewPoint;
  }
  result.ambient = echo;
  if (!dewPoint.has_value()) return result;

  for (const cryo::LoopResult& loop : result.loops) {
    const cryo::StatePoint* p1 = nullptr;
    for (const cryo::StatePoint& p : loop.statePoints) {
      if (p.id == "1") {
        p1 = &p;
        break;
      }
    }
    // Coldest surface exposed to room air on this loop.
    const double coldSurface = std::min(loop.Te, p1 ? p1->T : loop.Te);
    if (!std::isfinite(coldSurface) || coldSurface >= *dewPoint) continue;
    const bool frost = coldSurface < C0;
    cryo::SimWarning warning;
    warning.code = frost ? "FROST_RISK" : "CONDENSATION_RISK";
    warning.severity = cryo::WarningSeverity::Warning;
    warning.message =
        "Loop '" + loop.loopId + "': suction-side surfaces (≈" + toFixed(coldSurface - C0, 1) +
        " °C) are below the ambient dew point (" + toFixed(*dewPoint - C0, 1) + " °C) — " +
        (frost ? "expect condensation freezing to frost/ice on uninsulated lines; insulate the "
                 "suction line and evaporator."
               : "expect condensation on uninsulated lines; insulate the suction line.");
    result.warnings.push_back(warning);
  }
  return result;
}

}  // namespace cryo::cycle
