// ============================================================================================
// warnings.cpp — 1:1 transliteration of src/engine/cycle/warnings.ts.
//
// Line-locked against warnings.ts. Thresholds, branch order and (code, severity) emission sites
// are transliterated verbatim (byte-matching the warnings_registry). Message strings mirror the
// TS templates but are NEVER part of a parity gate (JS/C++ number formatting differs), so the
// numeric-format helpers here are best-effort report-only text.
// ============================================================================================
#include "cryo/cycle/warnings.hpp"

#include <cmath>
#include <cstdio>
#include <string>

namespace cryo::cycle {

namespace {

// warnings.ts:20-28 — module thresholds.
constexpr double T_DISCHARGE_WARN = 383.15;  // 110 °C
constexpr double T_DISCHARGE_CRIT = 408.15;  // 135 °C
constexpr double PR_WARN = 10;
constexpr double PR_CRIT = 16;
constexpr double P_ATM = 101325;
constexpr double P_DEEP_VACUUM = 0.5 * P_ATM;  // D-V6-4: deep vacuum below ~0.5 atm.
constexpr double ETA_VOL_FLOOR = 0.05;         // D-V6-4: the volumetric-efficiency clamp floor.
constexpr double SUCTION_DP_FRACTION = 0.2;
constexpr double TWO_PHASE_DP_FRACTION = 0.02;

// Report-only formatting helpers (message text, never gated). toFixed mirrors JS Number.toFixed.
std::string toFixed(double v, int digits) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.*f", digits, v);
  return std::string(buf);
}

// warnings.ts:30 — `${(K - 273.15).toFixed(1)} °C`.
std::string degC(double K) { return toFixed(K - 273.15, 1) + " °C"; }

cryo::SimWarning make(const char* code, cryo::WarningSeverity sev, const std::string& msg) {
  cryo::SimWarning w;
  w.code = code;
  w.severity = sev;
  w.message = msg;
  return w;
}

}  // namespace

// warnings.ts:49-156
std::vector<cryo::SimWarning> loopWarnings(const LoopWarningArgs& a) {
  std::vector<cryo::SimWarning> w;
  using S = cryo::WarningSeverity;

  if (a.dischargeT > T_DISCHARGE_CRIT) {
    w.push_back(make("HIGH_DISCHARGE_TEMP", S::Critical,
                     "Discharge temperature " + degC(a.dischargeT) +
                         " exceeds 135 °C — oil breakdown and compressor damage likely"));
  } else if (a.dischargeT > T_DISCHARGE_WARN) {
    w.push_back(make("HIGH_DISCHARGE_TEMP", S::Warning,
                     "Discharge temperature " + degC(a.dischargeT) + " exceeds 110 °C"));
  }

  if (a.pressureRatio > PR_CRIT) {
    w.push_back(make("HIGH_PRESSURE_RATIO", S::Critical,
                     "Pressure ratio " + toFixed(a.pressureRatio, 1) +
                         " exceeds 16 — outside a single-stage compressor envelope"));
  } else if (a.pressureRatio > PR_WARN) {
    w.push_back(make("HIGH_PRESSURE_RATIO", S::Warning,
                     "Pressure ratio " + toFixed(a.pressureRatio, 1) + " exceeds 10"));
  }

  // D-V6-4: the volumetric-efficiency clamp is active — a deep-turndown fiction.
  if (a.etaVolEff <= ETA_VOL_FLOOR) {
    w.push_back(make("COMPRESSOR_TURNDOWN_CLAMPED", S::Warning,
                     "Volumetric efficiency is clamped at its 0.05 floor — this operating point is "
                     "enabled by the clamp; a real single-stage machine cannot sustain this pressure "
                     "ratio"));
  }

  if (a.Pe < P_ATM) {
    w.push_back(make("SUBATMOSPHERIC_EVAP", S::Info,
                     "Evaporating pressure " + toFixed(a.Pe / 1e5, 3) +
                         " bar is below 1 atm — air ingress risk at leaks"));
  }

  // D-V6-4: deep vacuum (below ~0.5 atm) — a distinct escalation of the subatmospheric caveat.
  if (a.Pe < P_DEEP_VACUUM) {
    w.push_back(make("LOOP_DEEP_VACUUM", S::Warning,
                     "Evaporating pressure " + toFixed(a.Pe / 1e5, 3) +
                         " bar is below 0.5 atm — deep vacuum; air-ingress and oil-return hazards"));
  }

  if (a.Pc > 0.9 * a.Pcrit) {
    w.push_back(make("NEAR_CRITICAL_COND", S::Warning,
                     "Condensing pressure exceeds 90% of critical pressure — single-zone "
                     "condenser model accuracy degrades"));
  }

  if (a.isCaptube) {
    w.push_back(make("CAPTUBE_APPROX", S::Info,
                     "Capillary tube uses an approximate power-law rating correlation (typically "
                     "±25%); mass flow and superheat are indicative"));
    if (a.slhxActive) {
      w.push_back(make("CAPTUBE_HX_APPROX", S::Info,
                       "Suction-line heat exchange modeled with a single-constant eps-NTU closure "
                       "(UA' effectiveness-anchored; RP-948 recalibration pending held-out "
                       "qualification) — treat the magnitude as correlation-grade"));
      if (a.slhxWetSuction) {
        w.push_back(make("SUCTION_WET_VAPOR", S::Warning,
                         "Reverse suction-line heat exchange cooled the compressor inlet below "
                         "the dew line — wet suction; the sensible-heat closure is extrapolating "
                         "and the real machine would see liquid at the compressor"));
      }
    }
    if (a.shPinnedLow) {
      w.push_back(make("NEGATIVE_SUPERHEAT_LIMIT", S::Warning,
                       "Cap-tube balance drove suction superheat to the 0.5 K lower bound — the "
                       "real system would flood the compressor"));
    }
    if (a.shPinnedHigh) {
      w.push_back(make("HIGH_SUPERHEAT_LIMIT", S::Warning,
                       "Cap-tube balance drove suction superheat to the 40 K upper bound — the "
                       "tube is undersized for this compressor"));
    }
  }

  if (a.lineDrops.has_value() && a.lineDrops->suction > SUCTION_DP_FRACTION * a.Pe) {
    w.push_back(make("SUCTION_DP_EXCESSIVE", S::Critical,
                     "Suction-line pressure drop " + toFixed(a.lineDrops->suction / 1e3, 1) +
                         " kPa exceeds 20% of the evaporating pressure — the fixed two-pass line "
                         "model is out of its range; increase the suction line diameter"));
  }

  if (a.liquidLineFlash) {
    w.push_back(make("LIQUID_LINE_FLASH", S::Warning,
                     "Liquid-line pressure drop flashes the refrigerant upstream of the expansion "
                     "device — expansion capacity and the cycle solution are unreliable; add "
                     "subcooling or enlarge the liquid line"));
  }

  if (a.lineDrops.has_value() && a.lineDrops->twoPhase > TWO_PHASE_DP_FRACTION * a.Pe) {
    w.push_back(make("TWO_PHASE_DP_APPROX", S::Info,
                     "Two-phase line pressure drop " + toFixed(a.lineDrops->twoPhase / 1e3, 1) +
                         " kPa exceeds 2% of the evaporating pressure — the homogeneous model "
                         "(±30%) materially affects the result"));
  }

  if (a.viscosityFallback) {
    w.push_back(make("LINE_VISCOSITY_FALLBACK", S::Info,
                     "Viscosity data unavailable for this refrigerant — line pressure drops use "
                     "fixed representative viscosities (vapor 12 µPa·s, liquid 200 µPa·s)"));
  }

  return w;
}

}  // namespace cryo::cycle
