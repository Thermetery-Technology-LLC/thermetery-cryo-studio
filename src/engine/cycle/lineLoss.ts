/**
 * Pure line-loss correlations for refrigerant runs — NO CoolProp imports.
 *
 * All SI: mdot kg/s, length/diameter m, density kg/m³, viscosity Pa·s, ΔP Pa.
 *
 * Single-phase: Darcy–Weisbach with the Churchill (1977) friction factor — a
 * single smooth expression spanning laminar → turbulent (no branch
 * discontinuity, Newton-friendly for the FD Jacobian in evalCycleCore).
 * Bends enter as equivalent length so their loss rides the same friction
 * factor and scales with Re.
 *
 * Two-phase: homogeneous equilibrium model (harmonic-mean mixture density,
 * McAdams viscosity), then the same Darcy/Churchill machinery on the mixture.
 * ±30% accuracy class; Lockhart–Martinelli deferred to v3.
 *
 * Charge void fraction: Zivi (1964) slip-ratio model — the standard closed-form
 * choice for refrigerant liquid holdup. Both void fraction and the derived mean
 * density are exposed; the charge module uses Zivi.
 */

import type { LineSpec } from '../types';

/** Absolute wall roughness of drawn copper tube, m (default single-phase ε). */
export const DRAWN_COPPER_ROUGHNESS = 1.5e-6;

/** Crane TP-410 equivalent-length ratio Le/D for a ~90° fillet bend (r/D ≈ 3–5). */
const BEND_LE_OVER_D = 15;

/** Bends below this turn angle contribute no equivalent length, rad. */
const MIN_BEND_ANGLE = (2 * Math.PI) / 180; // 2°

/**
 * Churchill (1977) Darcy friction factor. Reduces to 64/Re in the laminar
 * limit and tracks the Colebrook curve in the turbulent regime through a
 * single continuous, differentiable expression.
 *
 * @param Re       Reynolds number (must be > 0).
 * @param relRough relative roughness ε/D (dimensionless, ≥ 0).
 */
export function churchillF(Re: number, relRough: number): number {
  // Guard the Re → 0 limit: below this the flow is effectively stagnant and
  // the laminar term dominates; clamp to avoid Infinity·0 in the algebra.
  const re = Re > 1e-6 ? Re : 1e-6;
  const a = Math.pow(
    2.457 * Math.log(1 / (Math.pow(7 / re, 0.9) + 0.27 * relRough)),
    16,
  );
  const b = Math.pow(37530 / re, 16);
  return (
    8 * Math.pow(Math.pow(8 / re, 12) + 1 / Math.pow(a + b, 1.5), 1 / 12)
  );
}

/**
 * Equivalent length of a line including bends, m.
 * L_eq = L + 15·D·(totalBendAngle / (π/2)); falls back to 15·D·bendCount when
 * totalBendAngle is absent (each bend then treated as 90°).
 */
function equivalentLength(line: LineSpec): number {
  const D = line.innerDiameter;
  let bendEq: number;
  if (line.totalBendAngle !== undefined) {
    // Angles below the router's dead-band contribute nothing.
    const angle = line.totalBendAngle >= MIN_BEND_ANGLE ? line.totalBendAngle : 0;
    bendEq = BEND_LE_OVER_D * D * (angle / (Math.PI / 2));
  } else {
    bendEq = BEND_LE_OVER_D * D * line.bendCount;
  }
  return line.length + bendEq;
}

/**
 * Single-phase Darcy–Weisbach pressure drop across a line, Pa.
 *
 *   Re = 4·mdot / (π·μ·D)
 *   ΔP = f · (L_eq/D) · (ρ·v²/2),  v = mdot / (ρ·A),  A = π·D²/4
 *
 * Zero length with no bends ⇒ 0. Roughness fixed at drawn-copper ε.
 */
export function singlePhaseDP(
  mdot: number,
  line: LineSpec,
  rho: number,
  mu: number,
): number {
  const D = line.innerDiameter;
  const Leq = equivalentLength(line);
  if (Leq <= 0 || mdot <= 0 || rho <= 0 || D <= 0) return 0;

  const A = (Math.PI * D * D) / 4;
  const Re = (4 * mdot) / (Math.PI * mu * D);
  const f = churchillF(Re, DRAWN_COPPER_ROUGHNESS / D);
  const v = mdot / (rho * A);
  return f * (Leq / D) * 0.5 * rho * v * v;
}

/**
 * Two-phase homogeneous-model pressure drop across a line, Pa.
 *
 * Mixture density is the void-weighted (homogeneous) harmonic blend in quality;
 * viscosity uses the McAdams (1942) weighting 1/μ_h = x/μg + (1−x)/μf. Darcy /
 * Churchill is then applied to the mixture. ±30% accuracy class.
 */
export function twoPhaseDP(
  mdot: number,
  line: LineSpec,
  rhoF: number,
  rhoG: number,
  muF: number,
  muG: number,
  x: number,
): number {
  const q = Math.min(1, Math.max(0, x));
  // Homogeneous mixture density: 1/ρ_h = x/ρg + (1−x)/ρf.
  const invRho = q / rhoG + (1 - q) / rhoF;
  const rhoH = invRho > 0 ? 1 / invRho : rhoF;
  // McAdams viscosity: 1/μ_h = x/μg + (1−x)/μf.
  const invMu = q / muG + (1 - q) / muF;
  const muH = invMu > 0 ? 1 / invMu : muF;
  return singlePhaseDP(mdot, line, rhoH, muH);
}

/**
 * Zivi (1964) void fraction:
 *   α = [1 + ((1−x)/x)·(ρg/ρf)^(2/3)]⁻¹
 *
 * Slip-ratio S = (ρf/ρg)^(1/3) minimizing kinetic-energy flux. Returns 0 at
 * x = 0 (all liquid) and 1 at x = 1 (all vapor).
 */
export function ziviVoidFraction(x: number, rhoG: number, rhoF: number): number {
  const q = Math.min(1, Math.max(0, x));
  if (q <= 0) return 0;
  if (q >= 1) return 1;
  const ratio = ((1 - q) / q) * Math.pow(rhoG / rhoF, 2 / 3);
  return 1 / (1 + ratio);
}

/**
 * Mean two-phase density using the Zivi void fraction, kg/m³:
 *   ρ̄ = α·ρg + (1−α)·ρf
 *
 * Monotonically decreasing in x from ρf (x=0) to ρg (x=1).
 */
export function ziviMeanDensity(x: number, rhoG: number, rhoF: number): number {
  const alpha = ziviVoidFraction(x, rhoG, rhoF);
  return alpha * rhoG + (1 - alpha) * rhoF;
}
