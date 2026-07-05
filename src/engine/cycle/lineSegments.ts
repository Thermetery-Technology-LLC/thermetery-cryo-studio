/**
 * Distributed-line march (M11.2) — a fixed single forward pass over the legs of
 * a segmented refrigerant line. This is a DISCRETIZATION of the same lumped
 * line-loss physics in ./lineLoss, not an iteration: there are no adaptive
 * steps, no tolerance loops, and no per-residual property caching. The pass
 * count equals `segments.length`, so the residual surface stays smooth for the
 * FD Jacobian in evalCycleCore.
 *
 * All SI: mdot kg/s, length/diameter m, pressure Pa, enthalpy J/kg,
 * density kg/m³, viscosity Pa·s, heat gain W.
 *
 * LOAD-BEARING IDENTITY (byte-reproducibility): segment 0 consumes the
 * caller-provided inlet ρ/μ VERBATIM and feeds them into the SAME
 * singlePhaseDP / twoPhaseDP call the lumped path in loopModel.ts makes. A
 * one-segment line whose fields equal the lumped LineSpec therefore reproduces
 * the lumped ΔP arithmetic byte-for-byte (identical function, identical float
 * arguments). Segments ≥ 1 re-evaluate properties at their local inlet state
 * (P_i, h_i).
 *
 * This module has NO CoolProp import of its own; every property value arrives
 * through the injected PropsAPI, exactly like the cycle solver. Viscosity
 * lookups mirror the loopModel.ts LINE_VISCOSITY_FALLBACK discipline via the
 * caller-supplied fallback constant and onFallback callback — the march itself
 * emits NO warnings (it runs in the residual path).
 */

import type { LineProfilePoint, LineSegment, LineSpec } from '../types';
import { PropsError, type PropsAPI } from '../props/api';
import { singlePhaseDP, twoPhaseDP } from './lineLoss';
import { clamp } from './solverUtils';

/** Which physical line a march is stepping through; sets the property model and anchor. */
export type LineRole = 'suction' | 'discharge' | 'liquid' | 'twoPhase';

/**
 * Flow-inlet state handed to the march by the caller. For segment 0 the ρ/μ
 * here are used VERBATIM (see the module header identity construction); P and h
 * seed the pressure/enthalpy walk.
 */
export interface LineMarchInlet {
  /** Inlet pressure, Pa. */
  P: number;
  /** Inlet specific enthalpy, J/kg. */
  h: number;
  /** Inlet density, kg/m³ (used verbatim for segment 0). */
  rho: number;
  /** Inlet viscosity, Pa·s (used verbatim for segment 0). */
  mu: number;
}

/**
 * Per-role options. `fluid`, the fallback constants, and the pressure floor /
 * march direction are role-specific; the fallback callback lets the caller
 * raise its own viscosityFallback flag without the march emitting warnings.
 */
export interface LineMarchOpts {
  /**
   * Total line heat gain to distribute by length share when the segments carry
   * no per-segment heatGain, W. Ignored when any segment has its own heatGain.
   * Absent ⇒ 0. Meaningful on the suction role only.
   */
  heatGain?: number;
  /**
   * Vapor viscosity fallback constant (VAPOR_MU_FALLBACK), Pa·s. Used for the
   * vapor side of every property re-evaluation on segments ≥ 1.
   */
  vaporMuFallback: number;
  /**
   * Liquid viscosity fallback constant (LIQUID_MU_FALLBACK), Pa·s. Used for the
   * liquid side of two-phase / liquid property re-evaluation on segments ≥ 1.
   */
  liquidMuFallback: number;
  /**
   * Suction-flange pressure floor as a fraction of the inlet Pe (SUCTION_P1_FLOOR).
   * Applies to the suction role only; the marched pressure never drops below
   * `pFloorFrac · inlet.P`.
   */
  pFloorFrac?: number;
  /** Raised (once per failed lookup) when a viscosity fallback constant is used. */
  onFallback?: () => void;
}

/** Result of a distributed-line march. */
export interface LineMarchResult {
  /**
   * Total line pressure drop, Pa — the exact Σ of per-segment |ΔP_i| in
   * array-index order, sign-consistent with the lumped path (always ≥ 0; the
   * caller applies the role's direction to the flange pressure).
   */
  dP: number;
  /** n+1 boundary states, s cumulative from the flow inlet. */
  boundaries: LineProfilePoint[];
  /** Per-segment drop and charge-mean inputs, array-index order. */
  perSegment: { dP: number; meanRho: number; volume: number }[];
}

/** Circular-tube internal volume, m³ (mirrors charge.ts::lineVolume). */
function segmentVolume(innerDiameter: number, length: number): number {
  return (Math.PI / 4) * innerDiameter * innerDiameter * length;
}

/**
 * Per-segment LineSpec view for the pure ΔP correlations. Only the fields
 * equivalentLength/singlePhaseDP read are copied, and they are copied VERBATIM
 * from the LineSegment so the arithmetic in lineLoss.ts is bit-identical to the
 * lumped call when the segment equals the lumped spec.
 */
function segmentSpec(seg: LineSegment): LineSpec {
  return {
    length: seg.length,
    innerDiameter: seg.innerDiameter,
    bendCount: seg.bendCount,
    totalBendAngle: seg.totalBendAngle,
  };
}

/**
 * Vapor roles (suction/discharge): density and viscosity from the local
 * (P, h). Viscosity failure falls back to the vapor constant and raises the
 * caller's flag — never NaN propagation.
 */
function vaporProps(
  props: PropsAPI,
  fluid: string,
  P: number,
  h: number,
  opts: LineMarchOpts,
): { rho: number; mu: number } {
  const rho = props.props('D', 'P', P, 'H', h, fluid);
  let mu: number;
  try {
    mu = props.props('V', 'P', P, 'H', h, fluid);
  } catch (e) {
    if (e instanceof PropsError) {
      opts.onFallback?.();
      mu = opts.vaporMuFallback;
    } else {
      throw e;
    }
  }
  return { rho, mu };
}

/**
 * Single distributed-line march. Fixed forward pass over `segments`; see the
 * module header for the segment-0 identity construction and the per-role anchor
 * semantics documented at each call site in loopModel.ts.
 *
 * @param props    Injected fluid-property API (no CoolProp import here).
 * @param fluid    CoolProp fluid name.
 * @param role     Line role — selects the property model and pressure direction.
 * @param mdot     Mass flow, kg/s (the caller's mdot⁰ or flow.mdot per role).
 * @param segments Authoritative per-leg geometry, flow order.
 * @param inlet    Flow-inlet state; ρ/μ used verbatim for segment 0.
 * @param opts     Role-specific fallback constants, pressure floor, callback.
 */
export function marchLine(
  props: PropsAPI,
  fluid: string,
  role: LineRole,
  mdot: number,
  segments: LineSegment[],
  inlet: LineMarchInlet,
  opts: LineMarchOpts,
): LineMarchResult {
  const vapor = role === 'suction' || role === 'discharge';
  // Suction/liquid march DOWNSTREAM (pressure falls with flow); discharge and
  // twoPhase are anchored at the condenser/evaporator inlet and marched AGAINST
  // flow (pressure rises toward the compressor / expansion outlet). Either way
  // dP accumulates as a positive magnitude and the caller applies the sign.
  const pFloor =
    role === 'suction' && opts.pFloorFrac !== undefined ? opts.pFloorFrac * inlet.P : -Infinity;

  // Heat-gain distribution: per-segment heatGain is authoritative when ANY
  // segment carries it; otherwise LineSpec.heatGain is split by length share
  // (deterministic — array-index order, length-weighted). Vapor-role note: the
  // suction line is the only role with meaningful heat gain, but the walk is
  // role-agnostic and harmless (0) elsewhere.
  const n = segments.length;
  const anySegHeat = segments.some((s) => s.heatGain !== undefined);
  let totalLen = 0;
  for (let i = 0; i < n; i++) totalLen += segments[i].length;
  const heatGainOf = (i: number): number => {
    const seg = segments[i];
    if (anySegHeat) return seg.heatGain ?? 0;
    const total = opts.heatGain ?? 0;
    if (total === 0 || totalLen <= 0) return 0;
    return total * (seg.length / totalLen);
  };

  const boundaries: LineProfilePoint[] = [];
  const perSegment: { dP: number; meanRho: number; volume: number }[] = [];

  let P = inlet.P;
  let h = inlet.h;
  let s = 0;
  let dPtotal = 0;

  // Boundary 0 — the flow inlet. x is null in vapor roles; in liquid/twoPhase
  // roles it is the clamped inlet quality (continuous across flash onset).
  const inletX = vapor ? null : inletQuality(props, fluid, P, h);
  boundaries.push({ s, P, h, x: inletX, rho: inlet.rho });

  for (let i = 0; i < n; i++) {
    const seg = segments[i];
    const spec = segmentSpec(seg);

    // Local properties: segment 0 uses the caller inlet ρ/μ verbatim (identity
    // construction); segments ≥ 1 re-evaluate at (P_i, h_i).
    let dPi: number;
    let meanRho: number;
    if (vapor) {
      const rho = i === 0 ? inlet.rho : props.props('D', 'P', P, 'H', h, fluid);
      const mu = i === 0 ? inlet.mu : vaporProps(props, fluid, P, h, opts).mu;
      dPi = singlePhaseDP(mdot, spec, rho, mu);
      meanRho = rho;
    } else {
      // Liquid / two-phase: ALWAYS-clamped quality x_i so the switch to
      // twoPhaseDP is continuous at flash onset (no C⁰ kink for the FD Jacobian).
      const hF = props.props('H', 'P', P, 'Q', 0, fluid);
      const hG = props.props('H', 'P', P, 'Q', 1, fluid);
      const x = clamp((h - hF) / Math.max(hG - hF, 1e-9), 0, 1);
      if (x > 0) {
        const rhoF = props.props('D', 'P', P, 'Q', 0, fluid);
        const rhoG = props.props('D', 'P', P, 'Q', 1, fluid);
        const muF = muWithFallback(props, fluid, 'Q', 0, P, opts.liquidMuFallback, opts);
        const muG = muWithFallback(props, fluid, 'Q', 1, P, opts.vaporMuFallback, opts);
        dPi = twoPhaseDP(mdot, spec, rhoF, rhoG, muF, muG, x);
        // Homogeneous mixture density (charge-mean input, matches twoPhaseDP).
        const invRho = x / rhoG + (1 - x) / rhoF;
        meanRho = invRho > 0 ? 1 / invRho : rhoF;
      } else {
        // Single-phase liquid: segment 0 uses inlet ρ/μ verbatim, else re-evaluate.
        const rho = i === 0 ? inlet.rho : props.props('D', 'P', P, 'H', h, fluid);
        const mu =
          i === 0
            ? inlet.mu
            : muWithFallbackPH(props, fluid, P, h, opts.liquidMuFallback, opts);
        dPi = singlePhaseDP(mdot, spec, rho, mu);
        meanRho = rho;
      }
    }

    // Pressure walk anchored per role; magnitude accumulates positively.
    dPtotal += dPi;
    if (role === 'suction' || role === 'liquid') {
      P = Math.max(P - dPi, pFloor);
    } else {
      // discharge / twoPhase: against flow from the HX-inlet anchor.
      P = P + dPi;
    }

    // Enthalpy walk: h_{i+1} = h_i + heatGain_i / mdot (adiabatic ⇒ heatGain 0).
    const dh = mdot > 0 ? heatGainOf(i) / mdot : 0;
    h = h + dh;
    s += seg.length;

    const outX = vapor ? null : inletQuality(props, fluid, P, h);
    const outRho = vapor
      ? props.props('D', 'P', P, 'H', h, fluid)
      : boundaryRho(props, fluid, P, h);
    boundaries.push({ s, P, h, x: outX, rho: outRho });

    perSegment.push({ dP: dPi, meanRho, volume: segmentVolume(seg.innerDiameter, seg.length) });
  }

  return { dP: dPtotal, boundaries, perSegment };
}

/**
 * Clamped inlet quality for a liquid/two-phase boundary point, [0, 1]. Uses the
 * same hF/hG span as the ΔP model so the reported profile quality matches the
 * value the march acted on. Returns 0 when the flash denominator collapses.
 */
function inletQuality(props: PropsAPI, fluid: string, P: number, h: number): number {
  const hF = props.props('H', 'P', P, 'Q', 0, fluid);
  const hG = props.props('H', 'P', P, 'Q', 1, fluid);
  return clamp((h - hF) / Math.max(hG - hF, 1e-9), 0, 1);
}

/** Boundary density for a liquid/two-phase point: (P,h) flash, homogeneous in the wet region. */
function boundaryRho(props: PropsAPI, fluid: string, P: number, h: number): number {
  const hF = props.props('H', 'P', P, 'Q', 0, fluid);
  const hG = props.props('H', 'P', P, 'Q', 1, fluid);
  const x = clamp((h - hF) / Math.max(hG - hF, 1e-9), 0, 1);
  if (x <= 0) return props.props('D', 'P', P, 'H', h, fluid);
  const rhoF = props.props('D', 'P', P, 'Q', 0, fluid);
  const rhoG = props.props('D', 'P', P, 'Q', 1, fluid);
  const invRho = x / rhoG + (1 - x) / rhoF;
  return invRho > 0 ? 1 / invRho : rhoF;
}

/** Saturated-phase viscosity with fallback: V at (P, Q=q), fallback constant on PropsError. */
function muWithFallback(
  props: PropsAPI,
  fluid: string,
  qName: 'Q',
  q: number,
  P: number,
  fallback: number,
  opts: LineMarchOpts,
): number {
  try {
    return props.props('V', 'P', P, qName, q, fluid);
  } catch (e) {
    if (e instanceof PropsError) {
      opts.onFallback?.();
      return fallback;
    }
    throw e;
  }
}

/** Single-phase viscosity with fallback: V at (P, H), fallback constant on PropsError. */
function muWithFallbackPH(
  props: PropsAPI,
  fluid: string,
  P: number,
  h: number,
  fallback: number,
  opts: LineMarchOpts,
): number {
  try {
    return props.props('V', 'P', P, 'H', h, fluid);
  } catch (e) {
    if (e instanceof PropsError) {
      opts.onFallback?.();
      return fallback;
    }
    throw e;
  }
}
