/**
 * Thermodynamic evaluation of one vapor-compression loop at given
 * (Pe, Pc, superheat, subcooling). Pressures are the primary unknowns so
 * glide refrigerants are handled correctly: superheat is measured from
 * Tdew(Pe), subcooling from Tbubble(Pc).
 *
 * State points: 1 suction, 2 discharge (2s isentropic), 3 condenser outlet,
 * 4 evaporator inlet (isenthalpic expansion).
 *
 * v2 (PLAN-v2 §1.2): evalCycleCore optionally folds refrigerant-line losses
 * into the state construction. (Pe, Pc) keep their meaning as heat-exchanger
 * saturation pressures; the compressor sees flange pressures
 * P1 = Pe − ΔP_suc and P2 = Pc + ΔP_dis. Lines absent or zero-length take a
 * fast path that is the v1 code verbatim (byte-identical determinism).
 */
import type {
  CompressorParams,
  LineDrops,
  LineSpec,
  LoopLines,
  StatePoint,
} from '../types';
import { PropsError, type PropsAPI } from '../props/api';
import { compressorFlow } from './compressor';
import { singlePhaseDP, twoPhaseDP } from './lineLoss';
import { marchLine } from './lineSegments';
import { SAT_EPS_K } from './constants';
import { clamp } from './solverUtils';

/**
 * Suction-flange pressure floor as a fraction of Pe. pressureBounds() clamps
 * Pe near the EOS floor, and P1 = Pe − ΔP_suc could undercut it — flooring P1
 * keeps CoolProp from throwing mid-Newton; SUCTION_DP_EXCESSIVE fires (at
 * decoration) long before the floor is reached.
 */
export const SUCTION_P1_FLOOR = 0.6;

/**
 * Representative fallback viscosities for refrigerants whose EOS lacks
 * transport data (some blends), Pa·s. Used with a LINE_VISCOSITY_FALLBACK
 * info warning — never NaN propagation. Exported (with SUCTION_P1_FLOOR)
 * so report.ts's decoration march reuses the exact residual-path values.
 */
export const VAPOR_MU_FALLBACK = 12e-6;
export const LIQUID_MU_FALLBACK = 200e-6;

export interface CycleCore {
  Pe: number;
  Pc: number;
  superheat: number;
  subcooling: number;
  TdewE: number;
  TbubbleE: number;
  TdewC: number;
  TbubbleC: number;
  /** Saturation mid-temperature at Pe (isothermal-refrigerant ε-NTU side). */
  TsatE: number;
  /** Saturation mid-temperature at Pc. */
  TsatC: number;
  T1: number;
  h1: number;
  s1: number;
  rho1: number;
  h2s: number;
  h2: number;
  T3: number;
  h3: number;
  rho3: number;
  h4: number;
  pressureRatio: number;
  etaVolEff: number;
  mdot: number;
  /** Specific shaft work (h2s − h1)/etaIsentropic, J/kg. */
  wShaft: number;
  /** m_dot·(h_evapOut − h4), W (suction heat gain is NOT capacity). */
  Qevap: number;
  /** m_dot·(h2 − h3), W. */
  Qcond: number;
  /** Shaft power m_dot·wShaft, W. */
  Wcomp: number;
  /** Compressor suction-flange pressure max(Pe − ΔP_suc − evapDP, 0.6·Pe); = Pe without lines/evapDP. */
  P1: number;
  /** Compressor discharge-flange pressure Pc + ΔP_dis; = Pc without lines. */
  P2: number;
  /** Evaporator-outlet enthalpy, upstream of the suction line; = h1 without lines. */
  hEvapOut: number;
  /** Evaporator-outlet temperature TdewE + superheat; = T1 without lines. */
  TevapOut: number;
  /**
   * Heat picked up along the suction line, W, reported as mdot·(h1 − hEvapOut)
   * so the invariant Qcond = Qevap + Wcomp·(1 − heatLoss) + suctionHeatGain
   * closes exactly. 0 without lines.
   */
  suctionHeatGain: number;
  /** Per-line pressure drops, Pa. Present iff any line was active. */
  lineDrops?: LineDrops;
  /** True when a viscosity lookup failed and a representative fallback was used. */
  viscosityFallback: boolean;
}

/** A line participates only when it has developed length (LineSpec contract). */
function activeLine(line: LineSpec | undefined): LineSpec | undefined {
  return line && line.length > 0 ? line : undefined;
}

export function evalCycleCore(
  props: PropsAPI,
  fluid: string,
  comp: CompressorParams,
  Pe: number,
  Pc: number,
  superheat: number,
  subcooling: number,
  lines?: LoopLines,
  /**
   * Evaporator-internal pressure drop, Pa (E1: plate-computed channel ΔP via
   * "Apply to loop"). Rides the suction ΔP as an additive CONSTANT inside the
   * same fixed two-pass structure — no new iteration, FD smoothness intact.
   * Absent/0 ⇒ prior behavior byte-identical (incl. the v1 fast path).
   */
  evapDP = 0,
): CycleCore {
  const TdewE = props.TdewAtP(fluid, Pe);
  const TbubbleE = props.TbubbleAtP(fluid, Pe);
  const TdewC = props.TdewAtP(fluid, Pc);
  const TbubbleC = props.TbubbleAtP(fluid, Pc);
  const TsatE = 0.5 * (TdewE + TbubbleE);
  const TsatC = 0.5 * (TdewC + TbubbleC);

  const suction = activeLine(lines?.suction);
  const discharge = activeLine(lines?.discharge);
  const liquid = activeLine(lines?.liquid);
  const twoPhase = activeLine(lines?.twoPhase);
  const evap = Number.isFinite(evapDP) && evapDP > 0 ? evapDP : 0;

  if (!suction && !discharge && !liquid && !twoPhase && evap === 0) {
    // ---- v1 fast path (verbatim) — lines absent or all zero-length. -------
    // Guarantees the byte-identical determinism test and zero cost for v1
    // designs: P1 = Pe, P2 = Pc, no extra property calls.

    // State 1 — suction: dew point at Pe plus superheat.
    const T1 = TdewE + superheat;
    let h1: number;
    let s1: number;
    let rho1: number;
    if (superheat >= SAT_EPS_K) {
      h1 = props.props('H', 'P', Pe, 'T', T1, fluid);
      s1 = props.props('S', 'P', Pe, 'T', T1, fluid);
      rho1 = props.props('D', 'P', Pe, 'T', T1, fluid);
    } else {
      h1 = props.props('H', 'P', Pe, 'Q', 1, fluid);
      s1 = props.props('S', 'P', Pe, 'Q', 1, fluid);
      rho1 = props.props('D', 'P', Pe, 'Q', 1, fluid);
    }

    const flow = compressorFlow(comp, Pe, Pc, rho1);

    // State 2 — discharge. The gas receives shaft work minus the ambient loss:
    // w_shaft = (h2s − h1)/etaIsentropic; h2 = h1 + w_shaft·(1 − heatLossFraction).
    const h2s = props.props('H', 'P', Pc, 'S', s1, fluid);
    const wShaft = (h2s - h1) / comp.etaIsentropic;
    const h2 = h1 + wShaft * (1 - comp.heatLossFraction);

    // State 3 — condenser outlet: bubble point at Pc minus subcooling.
    const T3 = TbubbleC - subcooling;
    let h3: number;
    let rho3: number;
    if (subcooling >= SAT_EPS_K) {
      h3 = props.props('H', 'P', Pc, 'T', T3, fluid);
      rho3 = props.props('D', 'P', Pc, 'T', T3, fluid);
    } else {
      h3 = props.props('H', 'P', Pc, 'Q', 0, fluid);
      rho3 = props.props('D', 'P', Pc, 'Q', 0, fluid);
    }

    // State 4 — evaporator inlet: isenthalpic expansion.
    const h4 = h3;

    const Qevap = flow.mdot * (h1 - h4);
    const Qcond = flow.mdot * (h2 - h3);
    const Wcomp = flow.mdot * wShaft;

    return {
      Pe,
      Pc,
      superheat,
      subcooling,
      TdewE,
      TbubbleE,
      TdewC,
      TbubbleC,
      TsatE,
      TsatC,
      T1,
      h1,
      s1,
      rho1,
      h2s,
      h2,
      T3,
      h3,
      rho3,
      h4,
      pressureRatio: flow.pressureRatio,
      etaVolEff: flow.etaVolEff,
      mdot: flow.mdot,
      wShaft,
      Qevap,
      Qcond,
      Wcomp,
      P1: Pe,
      P2: Pc,
      hEvapOut: h1,
      TevapOut: T1,
      suctionHeatGain: 0,
      viscosityFallback: false,
    };
  }

  // ---- v2 path: line losses folded into the state construction ------------
  // Fixed TWO-PASS mdot↔ΔP update (PLAN-v2 §1.2): pass 1 evaluates the
  // compressor at ΔP = 0 (mdot⁰); pass 2 computes the line drops from mdot⁰,
  // re-flashes state 1 at the suction flange and re-evaluates the compressor.
  // The pass count is FIXED — never tolerance-iterated — so the residual
  // surface stays smooth for the FD Jacobian (fdStep 1e-4 in ln P) and the
  // solve stays deterministic. Error is O((ΔP/P)²) in mdot and the duties.

  let viscosityFallback = false;
  const mu = (fallback: number, n1: string, v1: number, n2: string, v2: number): number => {
    try {
      return props.props('V', n1, v1, n2, v2, fluid);
    } catch (e) {
      if (e instanceof PropsError) {
        viscosityFallback = true;
        return fallback;
      }
      throw e;
    }
  };

  // 1. Evaporator outlet 'eo': dew point at Pe plus superheat. The TXV
  //    superheat reference stays at the evaporator outlet, not the flange.
  const TevapOut = TdewE + superheat;
  const satEo = superheat < SAT_EPS_K;
  const hEo = satEo
    ? props.props('H', 'P', Pe, 'Q', 1, fluid)
    : props.props('H', 'P', Pe, 'T', TevapOut, fluid);
  const rhoEo = satEo
    ? props.props('D', 'P', Pe, 'Q', 1, fluid)
    : props.props('D', 'P', Pe, 'T', TevapOut, fluid);

  // Pass 1: compressor flow at ΔP = 0.
  const mdot0 = compressorFlow(comp, Pe, Pc, rhoEo).mdot;

  // 2. Suction line: ΔP from mdot⁰ at evaporator-outlet properties; state 1
  //    re-flashed at the flange (P1, h1) with the line heat gain. Lower rho1
  //    → lower mdot → the physical capacity penalty.
  let dPsuc = 0; // suction LINE drop only (reported in lineDrops.suction)
  let P1 = Pe;
  let h1: number;
  let T1: number;
  let s1: number;
  let rho1: number;
  if (suction) {
    const muEo = satEo
      ? mu(VAPOR_MU_FALLBACK, 'P', Pe, 'Q', 1)
      : mu(VAPOR_MU_FALLBACK, 'P', Pe, 'T', TevapOut);
    dPsuc = suction.segments?.length
      ? marchLine(props, fluid, 'suction', mdot0, suction.segments, { P: Pe, h: hEo, rho: rhoEo, mu: muEo }, { vaporMuFallback: VAPOR_MU_FALLBACK, liquidMuFallback: LIQUID_MU_FALLBACK, pFloorFrac: SUCTION_P1_FLOOR, heatGain: suction.heatGain, onFallback: () => { viscosityFallback = true; } }).dP
      : singlePhaseDP(mdot0, suction, rhoEo, muEo);
  }
  // evapDP joins as a constant term: the flange sees the evaporator-internal
  // drop plus the suction line; lineDrops.suction stays line-only, so
  // P1 = max(Pe − lineDrops.suction − evapDP, 0.6·Pe).
  const dPsucTotal = dPsuc + evap;
  if (dPsucTotal > 0) {
    P1 = Math.max(Pe - dPsucTotal, SUCTION_P1_FLOOR * Pe);
    h1 = hEo + (suction ? (suction.heatGain ?? 0) / mdot0 : 0);
    T1 = props.props('T', 'P', P1, 'H', h1, fluid);
    s1 = props.props('S', 'P', P1, 'H', h1, fluid);
    rho1 = props.props('D', 'P', P1, 'H', h1, fluid);
  } else {
    h1 = hEo;
    T1 = TevapOut;
    s1 = satEo
      ? props.props('S', 'P', Pe, 'Q', 1, fluid)
      : props.props('S', 'P', Pe, 'T', T1, fluid);
    rho1 = rhoEo;
  }

  // 3+4. Discharge line + compressor. ΔP_dis from mdot⁰ at a discharge-state
  //      estimate evaluated at Pc; the pressure ratio becomes the physical
  //      flange ratio P2/P1 (reduces to Pc/Pe with zero lines, so etaVolSlope
  //      behavior is v1-identical). The discharge LINE is adiabatic: h2 is
  //      the same at the flange and at the condenser inlet.
  let dPdis = 0;
  let P2 = Pc;
  if (discharge) {
    const h2sEst = props.props('H', 'P', Pc, 'S', s1, fluid);
    const h2Est = h1 + ((h2sEst - h1) / comp.etaIsentropic) * (1 - comp.heatLossFraction);
    const rho2Est = props.props('D', 'P', Pc, 'H', h2Est, fluid);
    const mu2Est = mu(VAPOR_MU_FALLBACK, 'P', Pc, 'H', h2Est);
    dPdis = discharge.segments?.length
      ? marchLine(props, fluid, 'discharge', mdot0, discharge.segments, { P: Pc, h: h2Est, rho: rho2Est, mu: mu2Est }, { vaporMuFallback: VAPOR_MU_FALLBACK, liquidMuFallback: LIQUID_MU_FALLBACK, onFallback: () => { viscosityFallback = true; } }).dP
      : singlePhaseDP(mdot0, discharge, rho2Est, mu2Est);
    P2 = Pc + dPdis;
  }
  const flow = compressorFlow(comp, P1, P2, rho1);
  const h2s = props.props('H', 'P', P2, 'S', s1, fluid);
  const wShaft = (h2s - h1) / comp.etaIsentropic;
  const h2 = h1 + wShaft * (1 - comp.heatLossFraction);

  // 5. State 3 unchanged at Pc: subcooling measured from Tbubble(Pc), as v1.
  const T3 = TbubbleC - subcooling;
  const satC = subcooling < SAT_EPS_K;
  const h3 = satC
    ? props.props('H', 'P', Pc, 'Q', 0, fluid)
    : props.props('H', 'P', Pc, 'T', T3, fluid);
  const rho3 = satC
    ? props.props('D', 'P', Pc, 'Q', 0, fluid)
    : props.props('D', 'P', Pc, 'T', T3, fluid);

  // 6. Liquid line: ΔP only — h3' = h3 (no heat exchange modelled). Flash-gas
  //    onset (h3 above the bubble enthalpy at P3' = Pc − ΔP_liq) is detected
  //    at decoration time (LIQUID_LINE_FLASH), never per-residual.
  let dPliq = 0;
  if (liquid) {
    const mu3 = satC
      ? mu(LIQUID_MU_FALLBACK, 'P', Pc, 'Q', 0)
      : mu(LIQUID_MU_FALLBACK, 'P', Pc, 'T', T3);
    dPliq = liquid.segments?.length
      ? marchLine(props, fluid, 'liquid', flow.mdot, liquid.segments, { P: Pc, h: h3, rho: rho3, mu: mu3 }, { vaporMuFallback: VAPOR_MU_FALLBACK, liquidMuFallback: LIQUID_MU_FALLBACK, onFallback: () => { viscosityFallback = true; } }).dP
      : singlePhaseDP(flow.mdot, liquid, rho3, mu3);
  }

  // 7. Two-phase line: expansion device + line treated as one lumped
  //    isenthalpic drop — the expansion discharges to P4 = Pe + ΔP_2ph and the
  //    evaporator still sees Pe; h4 = h3' = h3. Homogeneous-model ΔP at the
  //    evaporator-inlet quality. Inert for TXV loops; matters for cap-tube
  //    back-pressure (capTubeConditions) and charge.
  const h4 = h3;
  let dP2ph = 0;
  if (twoPhase) {
    const hF = props.props('H', 'P', Pe, 'Q', 0, fluid);
    const hG = props.props('H', 'P', Pe, 'Q', 1, fluid);
    const rhoF = props.props('D', 'P', Pe, 'Q', 0, fluid);
    const rhoG = props.props('D', 'P', Pe, 'Q', 1, fluid);
    const x4 = clamp((h4 - hF) / Math.max(hG - hF, 1e-9), 0, 1);
    const muF = mu(LIQUID_MU_FALLBACK, 'P', Pe, 'Q', 0);
    const muG = mu(VAPOR_MU_FALLBACK, 'P', Pe, 'Q', 1);
    dP2ph = twoPhase.segments?.length
      ? marchLine(props, fluid, 'twoPhase', flow.mdot, twoPhase.segments, { P: Pe, h: h4, rho: rhoF, mu: muF }, { vaporMuFallback: VAPOR_MU_FALLBACK, liquidMuFallback: LIQUID_MU_FALLBACK, onFallback: () => { viscosityFallback = true; } }).dP
      : twoPhaseDP(flow.mdot, twoPhase, rhoF, rhoG, muF, muG, x4);
  }

  // 8. Duties. Suction heat gain is NOT evaporator capacity: Qevap spans
  //    evaporator inlet → evaporator outlet. Energy invariant (exact):
  //    Qcond = Qevap + Wcomp·(1 − heatLossFraction) + suctionHeatGain.
  const Qevap = flow.mdot * (hEo - h4);
  const Qcond = flow.mdot * (h2 - h3);
  const Wcomp = flow.mdot * wShaft;
  const suctionHeatGain = flow.mdot * (h1 - hEo);

  return {
    Pe,
    Pc,
    superheat,
    subcooling,
    TdewE,
    TbubbleE,
    TdewC,
    TbubbleC,
    TsatE,
    TsatC,
    T1,
    h1,
    s1,
    rho1,
    h2s,
    h2,
    T3,
    h3,
    rho3,
    h4,
    pressureRatio: flow.pressureRatio,
    etaVolEff: flow.etaVolEff,
    mdot: flow.mdot,
    wShaft,
    Qevap,
    Qcond,
    Wcomp,
    P1,
    P2,
    hEvapOut: hEo,
    TevapOut,
    suctionHeatGain,
    lineDrops: { suction: dPsuc, discharge: dPdis, liquid: dPliq, twoPhase: dP2ph },
    viscosityFallback,
  };
}

// ---------------------------------------------------------------------------
// Cap-tube post-line conditions (PLAN-v2 §1.2)
// ---------------------------------------------------------------------------

export interface CapTubeConditions {
  /** Liquid density at the tube inlet: D(P3', h3); rho3 without line drops. */
  rho3: number;
  /** Tube inlet pressure P3' = Pc − ΔP_liq. */
  Pin: number;
  /** Tube outlet pressure P4 = Pe + ΔP_2ph. */
  Pout: number;
  /** Effective inlet subcooling max(0, Tbubble(P3') − T3), K. */
  subcool: number;
}

/**
 * Post-line inlet/outlet conditions for the cap-tube correlation. With no
 * liquid/two-phase line drops this returns the v1 quantities with zero extra
 * property calls (determinism-preserving); otherwise the correlation must be
 * satisfied at (P3', P4) with rho3' = D(P3', h3') and the subcooling reduced
 * by the liquid-line saturation-temperature shift.
 */
export function capTubeConditions(
  props: PropsAPI,
  fluid: string,
  core: CycleCore,
): CapTubeConditions {
  const dpLiq = core.lineDrops?.liquid ?? 0;
  const dp2ph = core.lineDrops?.twoPhase ?? 0;
  if (dpLiq <= 0 && dp2ph <= 0) {
    return { rho3: core.rho3, Pin: core.Pc, Pout: core.Pe, subcool: core.subcooling };
  }
  const Pin = core.Pc - dpLiq;
  const Pout = core.Pe + dp2ph;
  let rho3 = core.rho3;
  let subcool = core.subcooling;
  if (dpLiq > 0) {
    rho3 = props.props('D', 'P', Pin, 'H', core.h3, fluid); // h3' = h3
    subcool = Math.max(0, props.TbubbleAtP(fluid, Pin) - core.T3);
  }
  return { rho3, Pin, Pout, subcool };
}

// ---------------------------------------------------------------------------
// Pressure bounds & guess helpers
// ---------------------------------------------------------------------------

export interface PressureBounds {
  lo: number;
  hi: number;
}

/**
 * Robust iteration bounds per contract: [max(Pmin·1.05, Pdew(Tmin + 2)), 0.95·Pcrit].
 * A 200 Pa floor is added locally: some fluids (e.g. R290) report Pmin around
 * 1e-4 Pa and CoolProp saturation flashes are unreliable at micro-pascal
 * pressures.
 */
export function pressureBounds(props: PropsAPI, fluid: string): PressureBounds {
  const Pcrit = props.Pcrit(fluid);
  const Tmin = props.Tmin(fluid);
  let lo = 200;
  try {
    lo = Math.max(lo, props.Pmin(fluid) * 1.05);
  } catch (e) {
    if (!(e instanceof PropsError)) throw e;
  }
  try {
    lo = Math.max(lo, props.PdewAtT(fluid, Tmin + 2));
  } catch (e) {
    if (!(e instanceof PropsError)) throw e;
  }
  const hi = 0.95 * Pcrit;
  if (!(lo < hi)) throw new PropsError(`degenerate pressure bounds for '${fluid}'`);
  return { lo, hi };
}

/** Dew pressure at T for initial guesses, clamped into [lo, hi]; never throws for PropsError. */
export function pdewClamped(
  props: PropsAPI,
  fluid: string,
  T: number,
  lo: number,
  hi: number,
): number {
  let P: number | null = null;
  try {
    P = props.PdewAtT(fluid, T);
  } catch (e) {
    if (!(e instanceof PropsError)) throw e;
  }
  if (P === null || !Number.isFinite(P)) P = Math.sqrt(lo * hi);
  return clamp(P, lo, hi);
}

// ---------------------------------------------------------------------------
// State-point decoration (final result only)
// ---------------------------------------------------------------------------

export interface DecoratedPoints {
  points: StatePoint[];
  /** Discharge temperature T(P2, h2), K (P2 = Pc without lines). */
  T2: number;
}

export function buildStatePoints(
  props: PropsAPI,
  fluid: string,
  core: CycleCore,
  condOutletLabel: string,
): DecoratedPoints {
  // Vapor quality from a P,h flash; null when single phase (CoolProp returns −1).
  const quality = (P: number, h: number): number | null => {
    try {
      const q = props.props('Q', 'P', P, 'H', h, fluid);
      return q >= 0 && q <= 1 ? q : null;
    } catch (e) {
      if (e instanceof PropsError) return null;
      throw e;
    }
  };

  // Points 1/2/2s live at the compressor flanges (P1/P2 = Pe/Pc without
  // lines, so the v1 property-call keys are unchanged). Point 3 stays at Pc
  // (condenser outlet) and point 4 at Pe (evaporator inlet — the two-phase
  // line drop is lumped into the isenthalpic expansion upstream of it).
  const T2 = props.props('T', 'P', core.P2, 'H', core.h2, fluid);
  const s2 = props.props('S', 'P', core.P2, 'H', core.h2, fluid);
  const rho2 = props.props('D', 'P', core.P2, 'H', core.h2, fluid);
  const T2s = props.props('T', 'P', core.P2, 'H', core.h2s, fluid);
  const rho2s = props.props('D', 'P', core.P2, 'H', core.h2s, fluid);
  const T4 = props.props('T', 'P', core.Pe, 'H', core.h4, fluid);
  const s4 = props.props('S', 'P', core.Pe, 'H', core.h4, fluid);
  const rho4 = props.props('D', 'P', core.Pe, 'H', core.h4, fluid);
  const s3 =
    core.subcooling >= SAT_EPS_K
      ? props.props('S', 'P', core.Pc, 'T', core.T3, fluid)
      : props.props('S', 'P', core.Pc, 'Q', 0, fluid);

  const points: StatePoint[] = [
    {
      id: '1',
      label: 'Suction',
      P: core.P1,
      T: core.T1,
      h: core.h1,
      s: core.s1,
      rho: core.rho1,
      quality:
        core.superheat < SAT_EPS_K && !core.lineDrops ? 1 : quality(core.P1, core.h1),
    },
    {
      id: '2',
      label: 'Discharge',
      P: core.P2,
      T: T2,
      h: core.h2,
      s: s2,
      rho: rho2,
      quality: quality(core.P2, core.h2),
    },
    {
      id: '2s',
      label: 'Discharge (isentropic)',
      P: core.P2,
      T: T2s,
      h: core.h2s,
      s: core.s1,
      rho: rho2s,
      quality: quality(core.P2, core.h2s),
    },
    {
      id: '3',
      label: condOutletLabel,
      P: core.Pc,
      T: core.T3,
      h: core.h3,
      s: s3,
      rho: core.rho3,
      quality: core.subcooling < SAT_EPS_K ? 0 : quality(core.Pc, core.h3),
    },
    {
      id: '4',
      label: 'Evaporator inlet',
      P: core.Pe,
      T: T4,
      h: core.h4,
      s: s4,
      rho: rho4,
      quality: quality(core.Pe, core.h4),
    },
  ];

  return { points, T2 };
}
