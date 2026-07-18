/**
 * E7ζ — single-channel supercritical (sCO2) SENSIBLE march (D-E7-27 — EXPERIMENTAL). The
 * supercritical twin of `singlePhase/march.ts`: one forward pass over the channel's s-bins with a
 * PRESCRIBED per-bin duty `Q_j` (W), NO quality, NO void, the boiling closure NEVER reached. The
 * ONLY differences from the β sensible march are (1) the property source is the SupercriticalInterp
 * (a dense deterministic CO2 table) instead of the LiquidInterp, and (2) it reports the bulk-T
 * extent so the orchestrator can detect a pseudo-critical crossing.
 *
 * State + numerics (identical form to the β march — the enthalpy state is exactly the right variable
 * through the cp spike, D-E7-26):
 *  - Energy (THE state update): h_{j+1} = h_j + Q_j/ṁ — exact, so ṁ·(h_out − h_in) = ΣQ_j holds to
 *    machine precision.
 *  - Local temperature is resolved FROM ENTHALPY: T_j = T(h_j) via the table's inverted h column,
 *    and every property (ρ, μ, k, cp) is evaluated at that local T.
 *  - Momentum: P_{j+1} = P_j − ΔP_fric − ΔP_acc. Friction reuses the cycle engine's single-phase
 *    Churchill correlation (`cycle/lineLoss.ts singlePhaseDP`) at the LOCAL ρ/μ; ACCELERATION uses
 *    the standard variable-density momentum-integral term Δ(G²/ρ) = (G²/ρ)_{j+1} − (G²/ρ)_j per bin
 *    (Todreas & Kazimi, *Nuclear Systems I*, §11 — for constant channel area this is G²·Δ(1/ρ), the
 *    D-E7-27 form). This term is LARGE for sCO2 because ρ can more than halve across the pseudo-
 *    critical line; it is byte-identical in form to the β sensible march (`singlePhase/march.ts:119`)
 *    and the E1 two-phase march (`channels/march.ts:153`) — verified reusable at ζ.0, so it is reused
 *    verbatim rather than re-derived. Gravity neglected (mm-scale plates).
 *  - Pressure floor: P never drops below `pFloor`; an undershoot clamps, sets `pressureFloored`, and
 *    the march continues finite. Never NaN.
 */
import type { LineSpec } from '../../../types';
import { singlePhaseDP } from '../../../cycle/lineLoss';
import type { ChannelBins } from '../geodesic';
import type { SupercriticalInterp } from './propTable';

export interface SupercriticalMarchInput {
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
  /** Supercritical-property interpolator (built once per solve). */
  interp: SupercriticalInterp;
  /** Numerical pressure floor, Pa — the march's hard floor. */
  pFloor: number;
}

export interface SupercriticalMarchResult {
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
  /** Fluid mass in the channel, kg (Σ ρ_local·A_j·ds). */
  charge: number;
  /** Minimum / maximum bulk temperature over the marched bins + exit, K (crossing detection). */
  Tmin: number;
  Tmax: number;
  /** ACCELERATION share of the total ΔP, Pa (Σ ΔP_acc over the REALIZED bins — accumulation stops
   * once the pressure floors, so it stays consistent with the floored `dP`; review physics#8). */
  dPacc: number;
  /** True when the pressure floor clamped the march (caller warns critical). */
  pressureFloored: boolean;
}

export function marchSupercriticalChannel(inp: SupercriticalMarchInput): SupercriticalMarchResult {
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
  let dPaccTotal = 0;
  let Tmin = Number.POSITIVE_INFINITY;
  let Tmax = Number.NEGATIVE_INFINITY;

  let Pj = Math.max(inp.inletP, pFloor);
  if (Pj !== inp.inletP) pressureFloored = true;
  let hj = inp.inletH;

  const line: LineSpec = { length: ds, innerDiameter: 1, bendCount: 0 };

  for (let j = 0; j < n; j++) {
    const st = interp.atH(hj);

    P[j] = Pj;
    h[j] = hj;
    T[j] = st.T;
    if (st.T < Tmin) Tmin = st.T;
    if (st.T > Tmax) Tmax = st.T;
    const Gj = mdot / bins.A[j];
    G[j] = Gj;

    charge += st.rho * bins.A[j] * ds;
    dTdiag[j] = inp.Q[j] / (mdot * st.cp);

    // Energy update (exact) — THE state.
    const hNext = hj + inp.Q[j] / mdot;

    // Momentum: single-phase friction at the local ρ/μ.
    line.innerDiameter = bins.Dh[j];
    const dPfric = singlePhaseDP(mdot, line, st.rho, st.mu);

    // Acceleration: Δ(G²/ρ) — large for sCO2 (density can halve). Same form as the β/E1 marches.
    const aNext = bins.A[Math.min(j + 1, n - 1)];
    const GNext = mdot / aNext;
    const stNext = interp.atH(hNext);
    const dPacc = (GNext * GNext) / stNext.rho - (Gj * Gj) / st.rho;
    // Only bins whose ΔP is actually REALIZED (before the pressure floors) contribute to the
    // reported acceleration share (review physics#8): once the march floors, `dP` is clamped to
    // `inletP − pFloor` but the per-bin momentum-flux differences keep accumulating, so a raw
    // signed sum would make the "acceleration share of dP" meaningless on a floored march. Gating
    // the accumulation on `!pressureFloored` keeps `dPacc ≤ dP`-consistent. Un-floored marches
    // (the goldens) are byte-unchanged — every bin still counts.
    if (!pressureFloored) dPaccTotal += dPacc;

    let PNext = Pj - dPfric - dPacc;
    if (PNext < pFloor) {
      PNext = pFloor;
      pressureFloored = true;
    }

    Pj = PNext;
    hj = hNext;
  }

  const exitState = interp.atH(hj);
  if (exitState.T < Tmin) Tmin = exitState.T;
  if (exitState.T > Tmax) Tmax = exitState.T;

  return {
    P,
    h,
    T,
    G,
    dTdiag,
    exit: { P: Pj, h: hj, T: exitState.T },
    dP: Math.max(0, inp.inletP - Pj),
    charge,
    Tmin,
    Tmax,
    dPacc: dPaccTotal,
    pressureFloored,
  };
}
