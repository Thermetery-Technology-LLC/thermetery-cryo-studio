/**
 * E7ζ — supercritical (sCO2) per-face h/Tf evaluation via the Jackson closure (D-E7-27 —
 * EXPERIMENTAL). Unlike the β single-phase h-field (wall-INDEPENDENT), the Jackson correlation
 * depends on the WALL temperature (through ρ_w and c̄p = (h_w − h_b)/(T_w − T_b)), so this field is
 * WALL-DEPENDENT: the orchestrator threads the current (lagged) wall-temperature iterate per face
 * into this evaluation each outer loop, exactly as the two-phase boiling closure lags the wall.
 *
 *     Re_b = G·Dh/μ_b (bulk props at the local bulk temperature T(h_local))
 *     Re_b ≥ 4000  ⇒  h = jacksonNu(...)·k_b/Dh          (turbulent property-ratio closure)
 *     Re_b < 4000  ⇒  h = singlePhaseNu(Re_b, Pr_b)·k_b/Dh, Pr_b = cp_b·μ_b/k_b   (laminar fallback,
 *                     NO property-ratio factors — the caller emits SC_LOW_RE, D-E7-27)
 *
 * Bulk props are memoised per bin (one atT() per bin a face touches). ρ_w and h_w are per-face table
 * lookups at that face's lagged wall temperature.
 */
import { singlePhaseNu } from '../correlations';
import type { ChannelBins } from '../geodesic';
import type { SupercriticalInterp, SupercriticalState } from './propTable';
import type { SupercriticalMarchResult } from './march';
import { jacksonNu, SC_TURBULENT_RE } from './jackson';

export interface SupercriticalFieldPack {
  bins: ChannelBins;
  march: SupercriticalMarchResult;
  /** Wetted faces owned by this channel — solid-cell linear indices. */
  faceSolidCell: Int32Array;
  /** Per face: s-bin index (from channelGeodesic's binOfFace). */
  binOfFace: Int16Array;
  /** Per face: the current (lagged) wall temperature at this face's solid cell, K. */
  wallT: Float64Array;
}

export interface SupercriticalHFieldOptions {
  interp: SupercriticalInterp;
  /** Pseudo-critical temperature, K (the Jackson n-branch key). */
  Tpc: number;
}

export interface SupercriticalHFieldChannelOut {
  /** Per-face film coefficient, W/(m²·K). */
  h: Float64Array;
  /** Per-face fluid (bulk) temperature, K (the local T(h)). */
  Tf: Float64Array;
  /** Per-bin mean h (equal areas ⇒ arithmetic; 0 where no faces). */
  hBinMean: Float64Array;
}

export interface SupercriticalHFieldResult {
  channels: SupercriticalHFieldChannelOut[];
  /** True if ANY face ran Re_b < 4000 (⇒ SC_LOW_RE). */
  lowRe: boolean;
  /** Minimum bulk Reynolds number seen across all faces (for the SC_LOW_RE message). */
  reMin: number;
}

export function evaluateSupercriticalHField(
  packs: SupercriticalFieldPack[],
  opts: SupercriticalHFieldOptions,
): SupercriticalHFieldResult {
  const { interp, Tpc } = opts;
  let lowRe = false;
  let reMin = Number.POSITIVE_INFINITY;

  const out: SupercriticalHFieldChannelOut[] = packs.map((pack) => {
    const { bins, march, faceSolidCell, binOfFace, wallT } = pack;
    const nf = faceSolidCell.length;
    const h = new Float64Array(nf);
    const Tf = new Float64Array(nf);
    const hBinSum = new Float64Array(bins.nBins);
    const hBinCount = new Float64Array(bins.nBins);

    // Per-bin memo of the bulk state (props at the bin's local bulk fluid T).
    const stByBin: (SupercriticalState | null)[] = new Array(bins.nBins).fill(null);

    for (let f = 0; f < nf; f++) {
      const j0 = binOfFace[f];
      const j = j0 < 0 ? bins.nBins - 1 : j0;
      const G = march.G[j];
      const Dh = bins.Dh[j];
      const T_b = march.T[j];
      const h_b = march.h[j];
      const st = stByBin[j] ?? (stByBin[j] = interp.atT(T_b));
      const Re_b = (G * Dh) / st.mu;
      if (Re_b < reMin) reMin = Re_b;

      let hf: number;
      if (Re_b >= SC_TURBULENT_RE) {
        // CLAMP-CONSISTENCY (ζ.1 spurious-fixed-point regression): the wall lookups clamp to the
        // tabulated band, so the T_w fed to the Jackson c̄p denominator MUST be the clamped
        // temperature too. Feeding the RAW T_w with a band-clamped h_w makes
        // c̄p = (h_w − h_b)/(T_w − T_b) → 0 as the wall overshoots the band — Jackson h collapses,
        // the wall runs hotter, and the outer loop converges to a spurious ~5000 K fixed point
        // (reproduced in hField.test.ts). Evaluating the closure at the clamped wall STATE keeps
        // c̄p at the physical band-edge value; the raw-T lookup still fires the sticky clamp flag
        // (⇒ one SC_PROPS_RANGE info per solve — the honesty signal that the band was left).
        const T_w_raw = wallT[f];
        const rho_w = interp.atT(T_w_raw).rho; // raw query — sets the sticky clamp flag when out of band
        const h_w = interp.hAtT(T_w_raw);
        const T_w = T_w_raw < interp.bandLo ? interp.bandLo : T_w_raw > interp.bandHi ? interp.bandHi : T_w_raw;
        const jr = jacksonNu({
          Re_b,
          mu_b: st.mu,
          k_b: st.k,
          cp_b: st.cp,
          h_b,
          T_b,
          rho_b: st.rho,
          rho_w,
          h_w,
          T_w,
          Tpc,
        });
        hf = (jr.Nu * st.k) / Dh;
      } else {
        // Laminar fallback: bulk Pr, NO property-ratio factors (D-E7-27).
        lowRe = true;
        const Pr = (st.cp * st.mu) / st.k;
        hf = (singlePhaseNu(Re_b, Pr) * st.k) / Dh;
      }
      h[f] = hf;
      Tf[f] = T_b;
      hBinSum[j] += hf;
      hBinCount[j] += 1;
    }

    const hBinMean = new Float64Array(bins.nBins);
    for (let j = 0; j < bins.nBins; j++) hBinMean[j] = hBinCount[j] > 0 ? hBinSum[j] / hBinCount[j] : 0;

    return { h, Tf, hBinMean };
  });

  return { channels: out, lowRe, reMin: Number.isFinite(reMin) ? reMin : 0 };
}
