/**
 * E7β — single-channel SENSIBLE (single-phase) march (D-E7-8 / review physics#8). The
 * single-phase twin of channels/march.ts: one forward pass over the channel's s-bins with a
 * PRESCRIBED per-bin duty `Q_j` (W), NO quality, NO void, the boiling closure NEVER reached.
 *
 * State + numerics (determinism rulebook — a fixed N-step discretization, one forward pass, no
 * convergence branch):
 *  - Energy (THE state update): h_{j+1} = h_j + Q_j/ṁ — exact by construction, so the invariant
 *    ṁ·(h_out − h_in) = ΣQ_j holds to machine precision.
 *  - Local temperature is resolved FROM ENTHALPY: T_j = T(h_j) via the LiquidPropTable's inverted
 *    h column (`interp.atH`), and every property (ρ, μ, k, cp) is evaluated at that local T. This
 *    is the authoritative local-T rule (review physics#8): `h_out = h_in + Q_bin/ṁ` is the state,
 *    `dT = q/(ṁ·cp)` is a DIAGNOSTIC that diverges from the enthalpy update when cp varies with T
 *    — pinning T off enthalpy removes that ambiguity. `dTdiag` carries the diagnostic; nothing
 *    downstream consumes it.
 *  - Momentum: P_{j+1} = P_j − ΔP_fric − ΔP_acc. Friction reuses the cycle engine's single-phase
 *    Churchill correlation (cycle/lineLoss.ts singlePhaseDP) on a synthetic per-bin LineSpec
 *    {length: ds, innerDiameter: Dh_j, bends: 0} at the LOCAL liquid ρ/μ; acceleration uses
 *    G²/ρ at both bin edges (A may vary bin to bin; ρ varies weakly with T). Gravity neglected
 *    (mm-scale plates). The LiquidPropTable is at a single operating pressure, so the marched P
 *    does NOT feed back into the property lookups (liquid props are ~P-independent) — P is tracked
 *    purely for the reported ΔP.
 *  - Pressure floor: P never drops below `pFloor`; an undershoot clamps, sets `pressureFloored`,
 *    and the march continues finite. Never NaN.
 *
 * Charge per bin: local liquid ρ × bin volume (A_j·ds).
 */
import type { LineSpec } from '../../../types';
import { singlePhaseDP } from '../../../cycle/lineLoss';
import type { ChannelBins } from '../geodesic';
import type { LiquidInterp } from './liquidTable';

export interface SinglePhaseMarchInput {
  /** Mass flow through THIS channel, kg/s. */
  mdot: number;
  /** Channel geometry from channelGeodesic. */
  bins: ChannelBins;
  /** Inlet pressure, Pa. */
  inletP: number;
  /** Inlet enthalpy, J/kg (the worker resolved it from inletTemperature). */
  inletH: number;
  /** Prescribed per-bin duty, W; length bins.nBins. */
  Q: Float64Array;
  /** Liquid-property interpolator (built once per solve). */
  interp: LiquidInterp;
  /** Numerical pressure floor, Pa — the march's hard floor. */
  pFloor: number;
}

export interface SinglePhaseMarchResult {
  /** Bin-START pressures, Pa; length nBins. */
  P: Float64Array;
  /** Bin-START enthalpies, J/kg. */
  h: Float64Array;
  /** Bin fluid temperature at the start state, K (= T(h_j)). */
  T: Float64Array;
  /** Per-bin mass flux ṁ/A_j, kg/(m²·s). */
  G: Float64Array;
  /** DIAGNOSTIC per-bin temperature step Q_j/(ṁ·cp_j), K — never a state (review physics#8). */
  dTdiag: Float64Array;
  /** State after the last bin. */
  exit: { P: number; h: number; T: number };
  /** Total inlet→outlet pressure drop, Pa (≥ 0 even when floored). */
  dP: number;
  /** Liquid mass in the channel, kg (Σ ρ_local·A_j·ds). */
  charge: number;
  /** True when the pressure floor clamped the march (caller warns critical). */
  pressureFloored: boolean;
}

export function marchSinglePhaseChannel(inp: SinglePhaseMarchInput): SinglePhaseMarchResult {
  const { mdot, bins, interp, pFloor } = inp;
  const n = bins.nBins;
  const ds = bins.ds;

  const P = new Float64Array(n);
  const h = new Float64Array(n);
  const T = new Float64Array(n);
  const G = new Float64Array(n);
  const dTdiag = new Float64Array(n);

  let pressureFloored = false;
  let charge = 0;

  let Pj = Math.max(inp.inletP, pFloor);
  if (Pj !== inp.inletP) pressureFloored = true;
  let hj = inp.inletH;

  // Reused per-bin synthetic line spec (Dh set per bin).
  const line: LineSpec = { length: ds, innerDiameter: 1, bendCount: 0 };

  for (let j = 0; j < n; j++) {
    // Local liquid state resolved from enthalpy: T = T(h_j), props AT that T.
    const st = interp.atH(hj);

    P[j] = Pj;
    h[j] = hj;
    T[j] = st.T;
    const Gj = mdot / bins.A[j];
    G[j] = Gj;

    // Charge bookkeeping at the local state (bin volume = A_j·ds).
    charge += st.rho * bins.A[j] * ds;

    // DIAGNOSTIC temperature step (NOT the state): q/(ṁ·cp) at the local cp.
    dTdiag[j] = inp.Q[j] / (mdot * st.cp);

    // Energy update (exact) — THE state.
    const hNext = hj + inp.Q[j] / mdot;

    // Momentum: single-phase liquid friction at the local ρ/μ.
    line.innerDiameter = bins.Dh[j];
    const dPfric = singlePhaseDP(mdot, line, st.rho, st.mu);

    // Acceleration: G²/ρ at bin end minus bin start (A may vary; ρ tracks local T).
    const aNext = bins.A[Math.min(j + 1, n - 1)];
    const GNext = mdot / aNext;
    const stNext = interp.atH(hNext);
    const dPacc = (GNext * GNext) / stNext.rho - (Gj * Gj) / st.rho;

    let PNext = Pj - dPfric - dPacc;
    if (PNext < pFloor) {
      PNext = pFloor;
      pressureFloored = true;
    }

    Pj = PNext;
    hj = hNext;
  }

  const exitState = interp.atH(hj);
  return {
    P,
    h,
    T,
    G,
    dTdiag,
    exit: { P: Pj, h: hj, T: exitState.T },
    dP: Math.max(0, inp.inletP - Pj),
    charge,
    pressureFloored,
  };
}
