/**
 * M8.1 — single-channel fixed-step hydraulic march ([F]-tier).
 *
 * Marches (P, h) along a channel's s-bins with a PRESCRIBED per-bin duty Q_j
 * (design D4: the flow split runs "hydraulic" marches against the lagged wall
 * duty; the boiling correlation is evaluated separately, once per outer
 * iteration, in hField.ts). This keeps ΔP(ṁ) cheap and smooth for the split's
 * finite differences.
 *
 * Numerics (determinism rulebook: a fixed N-step discretization, not an
 * iteration — one forward pass, no convergence branch):
 *  - Energy: h_{j+1} = h_j + Q_j/ṁ — exact by construction, so the invariant
 *    ṁ·(h_out − h_in) = ΣQ_j holds to machine precision (test-asserted 1e-12).
 *  - Momentum: P_{j+1} = P_j − ΔP_fric − ΔP_acc. Friction reuses the cycle
 *    engine's Churchill/homogeneous correlations (cycle/lineLoss.ts — both
 *    closed-side; consistency with the M1 line model is deliberate) on a
 *    synthetic per-bin LineSpec {length: ds, innerDiameter: Dh_j, bends: 0},
 *    evaluated at the bin-mean quality with the START pressure's saturation
 *    sample (lagged-P property error is O(ΔP_bin/P) — documented, small).
 *    Acceleration uses the homogeneous mixture density at both bin edges.
 *    Gravity is neglected (mm-scale plates: ρgΔz ≲ 100 Pa).
 *  - Local Tsat comes from the table at each P_j, so superheat "eaten" by
 *    in-plate pressure drop is captured.
 *  - Pressure floor: P is never allowed below `pFloor` (the sat-table's lowest
 *    valid pressure). Undershoot clamps, sets `pressureFloored`, and the march
 *    continues finite — the caller emits CHANNEL_MARCH_PRESSURE_FLOOR
 *    (critical). Never NaN.
 *
 * Fluid temperature per regime (glide handled linearly in x):
 *    subcooled   T = Tbubble − (hF − h)/cpF
 *    two-phase   T = Tbubble + x·(Tdew − Tbubble)
 *    superheated T = Tdew + (h − hG)/cpG
 *
 * Charge per bin: Zivi mean density (two-phase) / ρF (liquid) / ρG (vapor)
 * × bin volume — the per-channel contribution to the charge inventory.
 */
import type { LineSpec } from '../../types';
import { singlePhaseDP, twoPhaseDP, ziviMeanDensity } from '../../cycle/lineLoss';
import type { ChannelBins } from './geodesic';
import type { SatInterp, SatSample } from './satTable';

export interface MarchInput {
  /** Mass flow through THIS channel, kg/s. */
  mdot: number;
  /** Channel geometry from channelGeodesic. */
  bins: ChannelBins;
  /** Inlet pressure, Pa. */
  inletP: number;
  /** Inlet enthalpy, J/kg. */
  inletH: number;
  /** Prescribed per-bin duty, W; length bins.nBins. */
  Q: Float64Array;
  /** Saturation-property interpolator (built once per solve). */
  interp: SatInterp;
  /** Lowest valid table pressure, Pa — the march's hard floor. */
  pFloor: number;
}

export interface MarchResult {
  /** Bin-START pressures, Pa; length nBins. */
  P: Float64Array;
  /** Bin-START enthalpies, J/kg. */
  h: Float64Array;
  /** Bin-START qualities (h − hF)/hfg — UNCLAMPED (may be < 0 or > 1). */
  x: Float64Array;
  /** Bin fluid temperature at the start state, K. */
  Tf: Float64Array;
  /** Per-bin mass flux ṁ/A_j, kg/(m²·s). */
  G: Float64Array;
  /** State after the last bin. superheat = 0 while two-phase/subcooled. */
  exit: { P: number; h: number; quality: number | null; superheat: number };
  /** Total inlet→outlet pressure drop, Pa (≥ 0 even when floored). */
  dP: number;
  /** Refrigerant mass in the channel, kg. */
  charge: number;
  /** True when the pressure floor clamped the march (caller warns critical). */
  pressureFloored: boolean;
}

/** Homogeneous two-phase mixture density; liquid/vapor endpoints outside the dome. */
function homogeneousRho(x: number, s: SatSample): number {
  if (x <= 0) return s.rhoF;
  if (x >= 1) return s.rhoG;
  return 1 / (x / s.rhoG + (1 - x) / s.rhoF);
}

/** Fluid temperature for a (h, sample) state per the regime formulas above. */
function fluidT(h: number, x: number, s: SatSample): number {
  if (x <= 0) return s.Tbubble - (s.hF - h) / s.cpF;
  if (x >= 1) return s.Tdew + (h - s.hG) / s.cpG;
  return s.Tbubble + x * (s.Tdew - s.Tbubble);
}

export function marchChannel(inp: MarchInput): MarchResult {
  const { mdot, bins, interp, pFloor } = inp;
  const n = bins.nBins;
  const ds = bins.ds;

  const P = new Float64Array(n);
  const h = new Float64Array(n);
  const x = new Float64Array(n);
  const Tf = new Float64Array(n);
  const G = new Float64Array(n);

  let pressureFloored = false;
  let charge = 0;

  let Pj = Math.max(inp.inletP, pFloor);
  if (Pj !== inp.inletP) pressureFloored = true;
  let hj = inp.inletH;

  // Reused per-bin synthetic line spec (no allocation in the loop body beyond
  // the sat samples the interpolator returns).
  const line: LineSpec = { length: ds, innerDiameter: 1, bendCount: 0 };

  for (let j = 0; j < n; j++) {
    const s = interp.at(Pj);
    const hfg = s.hfg;
    const xj = (hj - s.hF) / hfg;

    P[j] = Pj;
    h[j] = hj;
    x[j] = xj;
    Tf[j] = fluidT(hj, xj, s);
    const Gj = mdot / bins.A[j];
    G[j] = Gj;

    // Charge bookkeeping at the start state (bin volume = A_j·ds).
    const rhoCharge =
      xj <= 0 ? s.rhoF : xj >= 1 ? s.rhoG : ziviMeanDensity(Math.min(1, Math.max(0, xj)), s.rhoG, s.rhoF);
    charge += rhoCharge * bins.A[j] * ds;

    // Energy update (exact).
    const hNext = hj + inp.Q[j] / mdot;

    // Bin-mean quality for friction, using the lagged-P sample (documented).
    const xNext = (hNext - s.hF) / hfg;
    const xMean = 0.5 * (xj + xNext);

    line.innerDiameter = bins.Dh[j];
    let dPfric: number;
    if (xMean <= 0) {
      dPfric = singlePhaseDP(mdot, line, s.rhoF, s.muF);
    } else if (xMean >= 1) {
      dPfric = singlePhaseDP(mdot, line, s.rhoG, s.muG);
    } else {
      dPfric = twoPhaseDP(mdot, line, s.rhoF, s.rhoG, s.muF, s.muG, xMean);
    }

    // Acceleration: G²/ρh at bin end minus bin start (A may vary bin to bin).
    const aNext = bins.A[Math.min(j + 1, n - 1)];
    const GNext = mdot / aNext;
    const dPacc = (GNext * GNext) / homogeneousRho(xNext, s) - (Gj * Gj) / homogeneousRho(xj, s);

    let PNext = Pj - dPfric - dPacc;
    if (PNext < pFloor) {
      PNext = pFloor;
      pressureFloored = true;
    }

    Pj = PNext;
    hj = hNext;
  }

  // Exit state at the outlet (after the last bin), on the exit-pressure sample.
  const sExit = interp.at(Pj);
  const xExit = (hj - sExit.hF) / sExit.hfg;
  const superheat = xExit >= 1 ? (hj - sExit.hG) / sExit.cpG : 0;

  return {
    P,
    h,
    x,
    Tf,
    G,
    exit: { P: Pj, h: hj, quality: xExit >= 1 ? null : xExit, superheat },
    dP: Math.max(0, inp.inletP - Pj),
    charge,
    pressureFloored,
  };
}
