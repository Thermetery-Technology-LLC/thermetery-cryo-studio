/**
 * M8 — per-face h/Tf evaluation ([F]-tier). Runs once per outer evaluation.
 *
 * Regimes by the march's bin-start quality x (design §4.4):
 *   x < 0            subcooled liquid — full-flow Re = G·Dh/μF, blended
 *                    laminar/Gnielinski Nu on liquid properties.
 *   0 ≤ x < 0.05     linear blend liquid → boiling(x=0.05) — kink removal.
 *   0.05 ≤ x < 0.95  saturated boiling: per-face wall-flux closure
 *                    (fixed-40 ln-bisection, wallFlux.ts) against the
 *                    proposed wall temperature. When no wall field exists yet
 *                    (outer 0) the correlation is evaluated directly at the
 *                    uniform lagged flux `fallbackQpp`.
 *   0.95 ≤ x < 1     linear ramp boiling(0.95) → vapor Gnielinski at x = 1.
 *                    Dryout is an honest constant threshold (x_di = 0.95),
 *                    always flagged — detected, not predicted.
 *   x ≥ 1            superheated vapor.
 *
 * COUPLING NOTE: this module returns the SECANT pair (h = q/ΔT against the
 * local fluid temperature). The boiling closure makes q a steep function of
 * wall superheat (Cooper-dominated states approach q ∝ ΔT³), so a plain
 * Picard outer loop on these pairs oscillates, and Newton-style tangent
 * linearization overshoots across the convex curve (both observed on the
 * sample plate). The stabilization lives one level up: couple.ts runs the
 * outer fixed point on the WALL-TEMPERATURE field as safeguarded Picard with
 * the closure's E/S factors frozen at the lagged bin flux (Anderson(3) was
 * tried and rejected — see couple.ts header). That Picard scheme is what the
 * native program's coupled CHT (N4.3) ports 1:1, so this TS implementation
 * doubles as its golden reference. This module stays a pure evaluation:
 * given a proposed wall field (per-face `TwFace` override or the full-grid
 * `Twall`), produce h/Tf per face.
 */
import type { BoilingCorrelation } from '../../types';
import {
  convectionNumber,
  dittusBoelterNu,
  froudeL,
  kandlikar,
  kandlikarFfl,
  singlePhaseNu,
} from './correlations';
import type { GWFactors } from './correlations';
import type { ChannelBins } from './geodesic';
import type { MarchResult } from './march';
import type { SatInterp, SatSample } from './satTable';
import { solveWallFlux } from './wallFlux';

/** Onset of the saturated-boiling regime (below: blend from liquid). */
export const X_ONSET = 0.05;
/** Constant-threshold dryout onset (design D9 — flagged, not predicted). */
export const X_DRYOUT = 0.95;
/** Exit-bin early-warning threshold (warning severity when only exit crosses). */
export const X_EXIT_WARN = 0.9;
/** Gungor-Winterton validity envelope (CORRELATION_RANGE advisory). */
export const GW_G_MIN = 50;
export const GW_G_MAX = 4000;
export const GW_DH_MIN = 2e-3;

export interface ChannelFieldPack {
  bins: ChannelBins;
  march: MarchResult;
  /** Wetted faces owned by this channel — solid-cell linear indices. */
  faceSolidCell: Int32Array;
  /** Per face: s-bin index (from channelGeodesic's binOfFace). */
  binOfFace: Int16Array;
  /**
   * Per-bin LAGGED heat flux (relaxed duty / bin wetted area), W/m² — freezes
   * the Bo-dependent E/S factors per the wallFlux.ts model choice.
   */
  qppBin: Float64Array;
  /**
   * Per-face wall temperatures proposed by the outer iteration.
   * Present ⇒ used in preference to the full-grid Twall lookup.
   */
  TwFace?: Float64Array;
}

export interface HFieldOptions {
  interp: SatInterp;
  Pcrit: number;
  /** Molar mass in g/mol (SatTable.molarMass × 1000 — Cooper convention). */
  molarMassGPerMol: number;
  /** CoolProp fluid name (Kandlikar Ffl lookup). */
  fluid: string;
  correlation: BoilingCorrelation;
  /** Full-grid wall T; used when a pack has no TwFace. Null at outer 0. */
  Twall: Float64Array | null;
}

export interface ChannelDryout {
  flag: boolean;
  /** True when only the exit bin crossed X_EXIT_WARN (warning severity). */
  exitOnly: boolean;
  /** First bin-midpoint s with x ≥ X_DRYOUT, m; null when none. */
  onsetS: number | null;
  /** (X_DRYOUT − x_max)·hfg/cpG at the exit sample — continuous, K-equivalent. */
  marginK: number;
}

export interface HFieldChannelOut {
  /** Per-face film coefficient (secant, vs the local fluid T), W/(m²·K). */
  h: Float64Array;
  /** Per-face fluid temperature, K (local Tsat while wet). */
  Tf: Float64Array;
  /** Per-bin mean h (equal areas ⇒ arithmetic; 0 where no faces). */
  hBinMean: Float64Array;
  dryout: ChannelDryout;
  /** Any face's closure hit the CHF cap (runaway) this evaluation. */
  chf: boolean;
}

export interface HFieldResult {
  channels: HFieldChannelOut[];
  /** Some boiling face sat outside GW's validity envelope (info advisory). */
  correlationRangeHit: boolean;
  /** Kandlikar mode used the Ffl fallback for this fluid. */
  kandlikarFallback: boolean;
}

/** Single-phase h on liquid properties (full-flow Re). */
function liquidH(G: number, Dh: number, s: SatSample): number {
  const Re = (G * Dh) / s.muF;
  const Pr = (s.cpF * s.muF) / s.kF;
  return (singlePhaseNu(Re, Pr) * s.kF) / Dh;
}

/** Single-phase h on vapor properties (full-flow Re). */
function vaporH(G: number, Dh: number, s: SatSample): number {
  const Re = (G * Dh) / s.muG;
  const Pr = (s.cpG * s.muG) / s.kG;
  return (singlePhaseNu(Re, Pr) * s.kG) / Dh;
}

export function evaluateHField(packs: ChannelFieldPack[], opts: HFieldOptions): HFieldResult {
  const { interp, Twall } = opts;
  let correlationRangeHit = false;
  let kandlikarFallback = false;

  const kandMode = opts.correlation === 'kandlikar';
  const ffl = kandMode ? kandlikarFfl(opts.fluid) : null;
  if (ffl?.fallback) kandlikarFallback = true;

  /**
   * Boiling h at (state, lagged bin flux, ΔT). GW: wall-flux closure with
   * E/S frozen at the lagged flux (wallFlux.ts model choice) — ΔT ≤ 0 or no
   * wall yet degenerates to the direct lagged-flux coefficient inside
   * solveWallFlux. Kandlikar: Bo at the lagged flux makes h ΔT-independent —
   * direct evaluation, no closure.
   */
  const boilH = (
    xq: number,
    G: number,
    Dh: number,
    s: SatSample,
    P: number,
    dT: number,
    qppLag: number,
    cachedFactors: GWFactors | null,
  ): { h: number; chf: boolean; factors: GWFactors | null } => {
    const pr = P / opts.Pcrit;
    if (!kandMode) {
      const r = solveWallFlux({
        Tw: Number.isFinite(dT) ? dT : 0, // only Tw − Tf matters
        Tf: 0,
        state: {
          G,
          x: xq,
          Dh,
          rhoF: s.rhoF,
          rhoG: s.rhoG,
          muF: s.muF,
          muG: s.muG,
          kF: s.kF,
          PrF: (s.cpF * s.muF) / s.kF,
          hfg: s.hfg,
          pr,
          mGramsPerMol: opts.molarMassGPerMol,
          horizontal: true,
        },
        laggedQpp: qppLag,
        sigma: s.sigma,
        // Per-bin E/S/hL bundle: the GW factors depend only on the (per-bin)
        // state, so the caller freezes them once per bin (null on first face).
        factors: cachedFactors ?? undefined,
      });
      return { h: r.h, chf: r.chf, factors: r.factors };
    }
    const ReL = Math.max((G * (1 - xq) * Dh) / s.muF, 50);
    const PrF = (s.cpF * s.muF) / s.kF;
    const hL = (dittusBoelterNu(ReL, PrF) * s.kF) / Dh;
    const Co = convectionNumber(xq, s.rhoG, s.rhoF);
    const FrL = froudeL(G, s.rhoF, Dh);
    return {
      h: kandlikar({
        Co,
        Bo: Math.max(0, qppLag) / (G * s.hfg),
        FrL,
        hL,
        ffl: (ffl as { ffl: number }).ffl,
        horizontal: true,
      }).h,
      chf: false,
      factors: null,
    };
  };

  const out: HFieldChannelOut[] = packs.map((pack) => {
    const { bins, march, faceSolidCell, binOfFace, qppBin, TwFace } = pack;
    const nf = faceSolidCell.length;
    const h = new Float64Array(nf);
    const Tf = new Float64Array(nf);
    const hBinSum = new Float64Array(bins.nBins);
    const hBinCount = new Float64Array(bins.nBins);
    let chf = false;

    // Per-bin memo of the per-face-loop hoists. `interp.at` is per-bin (P is)
    // AND mutates the interpolator's sticky clamp flags, so the sample is cached
    // LAZILY — one at() call per bin a face actually touches, matching the exact
    // set of clamped pressures the per-face code produced (idempotent flags ⇒
    // byte-identical). `factorsByBin` freezes the ΔT-independent GW E/S/hL bundle
    // per bin (GW mode only); all faces of a bin call boil() with the same
    // regime-clamped xq, so one solveWallFlux computes it and the rest reuse it.
    const sByBin: (SatSample | null)[] = new Array(bins.nBins).fill(null);
    const factorsByBin: (GWFactors | null)[] = kandMode ? [] : new Array(bins.nBins).fill(null);

    for (let f = 0; f < nf; f++) {
      const j0 = binOfFace[f];
      const j = j0 < 0 ? bins.nBins - 1 : j0;
      const x = march.x[j];
      const P = march.P[j];
      const G = march.G[j];
      const Dh = bins.Dh[j];
      const s = sByBin[j] ?? (sByBin[j] = interp.at(P));
      const TfBin = march.Tf[j];
      const Tw = TwFace ? TwFace[f] : Twall ? Twall[faceSolidCell[f]] : Number.NaN;
      const dT = Tw - TfBin;

      /** Boiling h at clamped quality xq, honoring wall availability. */
      const boil = (xq: number): number => {
        if (G < GW_G_MIN || G > GW_G_MAX || Dh < GW_DH_MIN) correlationRangeHit = true;
        const cached = kandMode ? null : factorsByBin[j];
        const b = boilH(xq, G, Dh, s, P, dT, qppBin[j], cached);
        if (!kandMode && cached === null) factorsByBin[j] = b.factors;
        if (b.chf) chf = true;
        return b.h;
      };

      let hf: number;
      if (x < 0) {
        hf = liquidH(G, Dh, s);
      } else if (x < X_ONSET) {
        const t = x / X_ONSET;
        hf = (1 - t) * liquidH(G, Dh, s) + t * boil(X_ONSET);
      } else if (x < X_DRYOUT) {
        hf = boil(x);
      } else if (x < 1) {
        const t = (x - X_DRYOUT) / (1 - X_DRYOUT);
        hf = (1 - t) * boil(X_DRYOUT) + t * vaporH(G, Dh, s);
      } else {
        hf = vaporH(G, Dh, s);
      }

      h[f] = hf;
      Tf[f] = TfBin;
      hBinSum[j] += hf;
      hBinCount[j] += 1;
    }

    const hBinMean = new Float64Array(bins.nBins);
    for (let j = 0; j < bins.nBins; j++) hBinMean[j] = hBinCount[j] > 0 ? hBinSum[j] / hBinCount[j] : 0;

    // Dryout statistics from the march profile (threshold model, honest).
    let interior = false;
    let onsetS: number | null = null;
    let xMax = Number.NEGATIVE_INFINITY;
    for (let j = 0; j < bins.nBins; j++) {
      const x = march.x[j];
      if (x > xMax) xMax = x;
      if (x >= X_DRYOUT) {
        if (onsetS === null) onsetS = (j + 0.5) * bins.ds;
        if (j < bins.nBins - 1) interior = true;
      }
    }
    const exitCross = march.x[bins.nBins - 1] >= X_EXIT_WARN;
    const sExit = interp.at(march.exit.P);
    const marginK = ((X_DRYOUT - xMax) * sExit.hfg) / sExit.cpG;
    const dryout: ChannelDryout = {
      flag: interior || exitCross || chf,
      exitOnly: !interior && exitCross && !chf,
      onsetS,
      marginK: chf ? 0 : marginK,
    };

    return { h, Tf, hBinMean, dryout, chf };
  });

  return { channels: out, correlationRangeHit, kandlikarFallback };
}
