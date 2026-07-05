/**
 * Ambient-air advisory: Magnus dew point + condensation/frost warnings.
 *
 * Pure decoration — never touches cycle numbers. solveSystem() calls
 * decorateAmbient() on an ok result when the spec carries AmbientConditions;
 * the coldest exposed suction-side surface per loop (min of Te and the
 * compressor-suction temperature T1) is compared against the ambient dew
 * point. Below dew point ⇒ condensation on uninsulated lines; additionally
 * below 0 °C ⇒ the condensate freezes (frost/ice buildup).
 *
 * Dew point: Magnus formula with Sonntag 1990 coefficients over water
 * (b = 17.62, c = 243.12 °C), accuracy ≈ ±0.35 °C for −45…60 °C — plenty for
 * an advisory. Strict SI at the interface (K, fraction RH).
 */
import type { AmbientConditions, SimWarning, SystemResult } from '../types';

const MAGNUS_B = 17.62;
const MAGNUS_C = 243.12; // °C
const C0 = 273.15;

/**
 * Magnus dew point, K. `relHumidity` is a fraction (0–1], clamped to
 * [1e-4, 1] so pathological inputs stay finite; RH = 1 returns T exactly
 * (up to float noise).
 */
export function dewPointK(T: number, relHumidity: number): number {
  const rh = Math.min(1, Math.max(1e-4, relHumidity));
  const tC = T - C0;
  const gamma = Math.log(rh) + (MAGNUS_B * tC) / (MAGNUS_C + tC);
  return (MAGNUS_C * gamma) / (MAGNUS_B - gamma) + C0;
}

/**
 * Attach `result.ambient` and push condensation/frost warnings. Returns the
 * same object (mutation is safe: callers own the freshly built result).
 * No-ops on error results; without relHumidity only the echo is attached
 * (no dew point ⇒ no warnings).
 */
export function decorateAmbient(ambient: AmbientConditions, result: SystemResult): SystemResult {
  if (!result.ok) return result;

  const hasRh = ambient.relHumidity !== undefined && Number.isFinite(ambient.relHumidity);
  const dewPoint = hasRh ? dewPointK(ambient.T, ambient.relHumidity as number) : undefined;
  result.ambient = hasRh
    ? { T: ambient.T, relHumidity: ambient.relHumidity, dewPoint }
    : { T: ambient.T };
  if (dewPoint === undefined) return result;

  for (const loop of result.loops) {
    const p1 = loop.statePoints.find((p) => p.id === '1');
    // Coldest surface exposed to room air on this loop: the evaporator shell /
    // suction line (dew(Pe) and the flange temperature bracket it).
    const coldSurface = Math.min(loop.Te, p1 ? p1.T : loop.Te);
    if (!Number.isFinite(coldSurface) || coldSurface >= dewPoint) continue;
    const frost = coldSurface < C0;
    const warning: SimWarning = {
      code: frost ? 'FROST_RISK' : 'CONDENSATION_RISK',
      severity: 'warning',
      message:
        `Loop '${loop.loopId}': suction-side surfaces (≈${(coldSurface - C0).toFixed(1)} °C) ` +
        `are below the ambient dew point (${(dewPoint - C0).toFixed(1)} °C) — ` +
        (frost
          ? 'expect condensation freezing to frost/ice on uninsulated lines; insulate the suction line and evaporator.'
          : 'expect condensation on uninsulated lines; insulate the suction line.'),
    };
    result.warnings.push(warning);
  }
  return result;
}
