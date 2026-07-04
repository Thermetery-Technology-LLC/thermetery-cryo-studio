/**
 * Single-zone ε-NTU heat exchanger with an isothermal refrigerant side
 * (condensing/evaporating refrigerant treated as infinite capacity rate, at
 * the saturation mid-temperature (Tdew + Tbubble)/2 — v1 model per
 * ARCHITECTURE.md). With one stream at infinite capacity rate,
 * ε = 1 − exp(−UA/C) regardless of flow arrangement.
 */

/**
 * Heat flow for driving temperature difference dT (positive = heat flows the
 * intended way), medium capacity rate C (W/K, Infinity = fixed-temperature
 * reservoir) and overall conductance UA (W/K).
 */
export function hxHeatFlow(UA: number, C: number, dT: number): number {
  if (!Number.isFinite(C)) return UA * dT;
  return (1 - Math.exp(-UA / C)) * C * dT;
}
