/**
 * Thermodynamic evaluation of one vapor-compression loop at given
 * (Pe, Pc, superheat, subcooling). Pressures are the primary unknowns so
 * glide refrigerants are handled correctly: superheat is measured from
 * Tdew(Pe), subcooling from Tbubble(Pc).
 *
 * State points: 1 suction, 2 discharge (2s isentropic), 3 condenser outlet,
 * 4 evaporator inlet (isenthalpic expansion).
 */
import type { CompressorParams, StatePoint } from '../types';
import { PropsError, type PropsAPI } from '../props/api';
import { compressorFlow } from './compressor';
import { SAT_EPS_K } from './constants';
import { clamp } from './solverUtils';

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
  /** m_dot·(h1 − h4), W. */
  Qevap: number;
  /** m_dot·(h2 − h3), W. */
  Qcond: number;
  /** Shaft power m_dot·wShaft, W. */
  Wcomp: number;
}

export function evalCycleCore(
  props: PropsAPI,
  fluid: string,
  comp: CompressorParams,
  Pe: number,
  Pc: number,
  superheat: number,
  subcooling: number,
): CycleCore {
  const TdewE = props.TdewAtP(fluid, Pe);
  const TbubbleE = props.TbubbleAtP(fluid, Pe);
  const TdewC = props.TdewAtP(fluid, Pc);
  const TbubbleC = props.TbubbleAtP(fluid, Pc);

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
    TsatE: 0.5 * (TdewE + TbubbleE),
    TsatC: 0.5 * (TdewC + TbubbleC),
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
  };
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
  /** Discharge temperature T(Pc, h2), K. */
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

  const T2 = props.props('T', 'P', core.Pc, 'H', core.h2, fluid);
  const s2 = props.props('S', 'P', core.Pc, 'H', core.h2, fluid);
  const rho2 = props.props('D', 'P', core.Pc, 'H', core.h2, fluid);
  const T2s = props.props('T', 'P', core.Pc, 'H', core.h2s, fluid);
  const rho2s = props.props('D', 'P', core.Pc, 'H', core.h2s, fluid);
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
      P: core.Pe,
      T: core.T1,
      h: core.h1,
      s: core.s1,
      rho: core.rho1,
      quality: core.superheat < SAT_EPS_K ? 1 : quality(core.Pe, core.h1),
    },
    {
      id: '2',
      label: 'Discharge',
      P: core.Pc,
      T: T2,
      h: core.h2,
      s: s2,
      rho: rho2,
      quality: quality(core.Pc, core.h2),
    },
    {
      id: '2s',
      label: 'Discharge (isentropic)',
      P: core.Pc,
      T: T2s,
      h: core.h2s,
      s: core.s1,
      rho: rho2s,
      quality: quality(core.Pc, core.h2s),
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
