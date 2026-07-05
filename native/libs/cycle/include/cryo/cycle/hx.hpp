// ============================================================================================
// cryo/cycle/hx.hpp — 1:1 transliteration of src/engine/cycle/hx.ts.
//
// Single-zone ε-NTU heat exchanger with an isothermal refrigerant side
// (condensing/evaporating refrigerant treated as infinite capacity rate, at
// the saturation mid-temperature (Tdew + Tbubble)/2 — v1 model per
// ARCHITECTURE.md). With one stream at infinite capacity rate,
// ε = 1 − exp(−UA/C) regardless of flow arrangement.
// ============================================================================================
#pragma once

namespace cryo::cycle {

/**
 * Heat flow for driving temperature difference dT (positive = heat flows the
 * intended way), medium capacity rate C (W/K, Infinity = fixed-temperature
 * reservoir) and overall conductance UA (W/K).
 */
double hxHeatFlow(double UA, double C, double dT);

}  // namespace cryo::cycle
