/**
 * E7β — single-phase per-face h/Tf evaluation (D-E7-8). The single-phase twin of
 * channels/hField.ts, but with NO regimes, NO boiling closure, NO wall dependence: the
 * single-phase liquid film coefficient is
 *
 *     h = singlePhaseNu(Re, Pr) · k_liq / Dh          [correlations.ts singlePhaseNu — shipped]
 *
 * evaluated at the LOCAL liquid state (Re = G·Dh/μ, Pr = cp·μ/k on the props at the local fluid
 * temperature T(h_local)). Because h does not depend on the wall temperature, this is a pure
 * per-face evaluation with no secant/closure — the outer wall loop (couple.ts) still runs (the
 * duty ↔ marched-Tf ↔ Robin ↔ wall fixed point is real), but this field is constant across it.
 *
 * Recorded fidelity limitation (D-E7-8, review physics#8 — NOT changed): `singlePhaseNu` returns
 * the fully-developed laminar Nu = 4.36 below Re = 2300, which under-predicts h in short
 * (mm-scale) waterblock channels where the thermal entrance length is a large fraction of the
 * channel — a conservative (die-temperature-OVER-predicting) but real limitation. An
 * entrance-length (Hausen) Nu is NOT added: the user-frozen scope pins the closure to the shipped
 * `singlePhaseNu`.
 */
import { singlePhaseNu } from '../correlations';
import type { ChannelBins } from '../geodesic';
import type { LiquidInterp } from './liquidTable';
import type { SinglePhaseMarchResult } from './march';

export interface SinglePhaseFieldPack {
  bins: ChannelBins;
  march: SinglePhaseMarchResult;
  /** Wetted faces owned by this channel — solid-cell linear indices. */
  faceSolidCell: Int32Array;
  /** Per face: s-bin index (from channelGeodesic's binOfFace). */
  binOfFace: Int16Array;
}

export interface SinglePhaseHFieldOptions {
  interp: LiquidInterp;
}

export interface SinglePhaseHFieldChannelOut {
  /** Per-face film coefficient, W/(m²·K). */
  h: Float64Array;
  /** Per-face fluid temperature, K (the local T(h)). */
  Tf: Float64Array;
  /** Per-bin mean h (equal areas ⇒ arithmetic; 0 where no faces). */
  hBinMean: Float64Array;
}

export interface SinglePhaseHFieldResult {
  channels: SinglePhaseHFieldChannelOut[];
}

/** Single-phase h on the local liquid state (full-flow Re; ρ is not in the Nu correlation). */
function liquidH(G: number, Dh: number, mu: number, k: number, cp: number): number {
  const Re = (G * Dh) / mu;
  const Pr = (cp * mu) / k;
  return (singlePhaseNu(Re, Pr) * k) / Dh;
}

export function evaluateSinglePhaseHField(
  packs: SinglePhaseFieldPack[],
  opts: SinglePhaseHFieldOptions,
): SinglePhaseHFieldResult {
  const { interp } = opts;

  const out: SinglePhaseHFieldChannelOut[] = packs.map((pack) => {
    const { bins, march, faceSolidCell, binOfFace } = pack;
    const nf = faceSolidCell.length;
    const h = new Float64Array(nf);
    const Tf = new Float64Array(nf);
    const hBinSum = new Float64Array(bins.nBins);
    const hBinCount = new Float64Array(bins.nBins);

    // Per-bin memo of the local liquid state (props at the bin's local fluid T). One atT() call
    // per bin a face actually touches (order-independent, byte-identical to a per-face lookup).
    const stByBin: (ReturnType<LiquidInterp['atT']> | null)[] = new Array(bins.nBins).fill(null);

    for (let f = 0; f < nf; f++) {
      const j0 = binOfFace[f];
      const j = j0 < 0 ? bins.nBins - 1 : j0;
      const G = march.G[j];
      const Dh = bins.Dh[j];
      const st = stByBin[j] ?? (stByBin[j] = interp.atT(march.T[j]));
      const hf = liquidH(G, Dh, st.mu, st.k, st.cp);
      h[f] = hf;
      Tf[f] = march.T[j];
      hBinSum[j] += hf;
      hBinCount[j] += 1;
    }

    const hBinMean = new Float64Array(bins.nBins);
    for (let j = 0; j < bins.nBins; j++) hBinMean[j] = hBinCount[j] > 0 ? hBinSum[j] / hBinCount[j] : 0;

    return { h, Tf, hBinMean };
  });

  return { channels: out };
}
