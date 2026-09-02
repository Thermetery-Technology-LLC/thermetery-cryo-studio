// ============================================================================================
// cryo/app/units.hpp — 1:1 port of src/ui/units.ts.
//
// SI <-> display unit conversion + en-US formatting. The store and engine are SI-only; these
// helpers are used ONLY at the presentation boundary (display-only — never feeds goldens).
//
// fmt() mirrors Intl.NumberFormat('en-US', { maximumFractionDigits: digits,
// minimumFractionDigits: 0 }): decimal rounding of the double's shortest round-trip decimal
// value with ECMA-402's default roundingMode halfExpand (half away from zero), trailing
// fraction zeros stripped, integer part grouped with ','. See units.cpp for the rounding
// algorithm (it operates on the shortest round-trip digit string, NOT the exact binary value
// or printf-style round-half-to-even — the two disagree on values like 0.145).
// ============================================================================================
#pragma once

#include <string>

namespace cryo::app {

// units.ts:6
inline constexpr double KC = 273.15;

// units.ts:8-19 — SI <-> display conversions (double -> double, inline).
inline double toC(double K) { return K - KC; }
inline double fromC(double C) { return C + KC; }
inline double toBar(double Pa) { return Pa / 1e5; }
inline double fromBar(double bar) { return bar * 1e5; }
inline double toKPa(double Pa) { return Pa / 1e3; }
inline double toKJkg(double Jkg) { return Jkg / 1e3; }
inline double toGs(double kgs) { return kgs * 1e3; }
inline double toMm(double m) { return m * 1e3; }
inline double fromMm(double mm) { return mm / 1e3; }
inline double toCm3(double m3) { return m3 * 1e6; }
inline double fromCm3(double cm3) { return cm3 / 1e6; }
inline double toRpm(double revPerS) { return revPerS * 60; }
inline double fromRpm(double rpm) { return rpm / 60; }

// units.ts:25-26 — Intl.NumberFormat('en-US', {maximumFractionDigits: digits,
// minimumFractionDigits: 0}).format(v), non-finite -> "—" (U+2014).
std::string fmt(double v, int digits = 2);

// units.ts:28-40 — labeled formatters (suffixes + default digits verbatim from the TS).
std::string fmtT(double K, int digits = 1);        ///< "<C> °C"
std::string fmtP(double Pa, int digits = 2);        ///< "<bar> bar"
std::string fmtQ(double W, int digits = 0);         ///< "<W> W", or "<kW> kW" when |W| >= 10000
std::string fmtH(double Jkg, int digits = 1);       ///< "<kJ/kg> kJ/kg"
std::string fmtMdot(double kgs, int digits = 2);    ///< "<g/s> g/s"
std::string fmtUA(double WK, int digits = 1);       ///< "<W/K> W/K"
std::string fmtCOP(double v, int digits = 2);       ///< bare fmt(), no suffix
std::string fmtK(double K, int digits = 1);         ///< "<K> K" (temperature difference)
std::string fmtMm(double m, int digits = 1);        ///< "<mm> mm"
std::string fmtRes(double KW, int digits = 4);      ///< "<K/W> K/W"
/// Pressure *drop* (e.g. line loss), Pa -> kPa — distinct scale from fmtP's bar.
std::string fmtDeltaP(double Pa, int digits = 1);   ///< "<kPa> kPa"
// E7δ bath readouts (mirror src/ui/units.ts fmtBoiloff / fmtTimeToDry / fmtChfRatio).
std::string fmtBoiloff(double Lh, int digits = 2);      ///< "<L/h> L/h" (already L/h)
std::string fmtTimeToDry(double s);                     ///< s -> h/min/s ("—" when non-finite)
std::string fmtChfRatio(double ratio, int digits = 2);  ///< dimensionless CHF margin ratio

// --------------------------------------------------------------------------------------------
// Raw JS number semantics (N6 Inspector NumberField contract — Inspector.tsx renders inputs
// with `String(roundTo(toDisplay(value), digits))`, UNGROUPED, so fmt() is wrong there).
// --------------------------------------------------------------------------------------------

/// Inspector.tsx roundTo(): Math.round(v * 10^digits) / 10^digits. JS Math.round is
/// half-toward-+infinity on the EXACT value (⌊x+½⌋ mathematically, not FP x+0.5 — V8 returns
/// 0 for Math.round(0.49999999999999994)); implement as floor(x) + (frac >= 0.5).
double jsRoundTo(double v, int digits);

/// Number.prototype.toFixed(digits) mirror: FIXED fraction width (trailing zeros KEPT — the one
/// thing fmt() must never do), rounding the EXACT binary value half-away-from-zero on magnitude,
/// unlike printf's half-even tie rule. Use it wherever a native string has to be byte-equal to a
/// web `.toFixed(d)` string (the E12β jet-CHF ceilings: "3.00× Zuber", "1.00× Zuber"). |v| >= 1e21
/// falls back to jsNumberString, as the spec does.
std::string jsToFixed(double v, int digits);

/// Number.prototype.toString() mirror for FINITE doubles: shortest round-trip digits with the
/// ECMAScript decimal/exponent placement rules (plain decimal for 1e-6 < |v| < 1e21, else
/// "d.dddde±n"; -0 -> "0"). Callers guard non-finite (the web NumberField renders '' there).
std::string jsNumberString(double v);

}  // namespace cryo::app
