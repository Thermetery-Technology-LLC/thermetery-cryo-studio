/**
 * E7γ.1 — TEC folded into a NONLINEAR base mode (E1/flooded/bath) per D-E7-13. Unlike the linear
 * E0 path (a closed-form direct solve, ./couple.ts), a nonlinear base already runs a damped-Picard
 * outer loop whose frozen-Robin conduction solve is linear per iterate. The TEC load update FOLDS
 * into that existing loop at its cadence — ONE loop, not a nested loop: each base-mode iterate
 * re-solves the affine Tc/Qh from the LATEST base temperatures under the TEC rects and feeds the
 * updated Qh Neumann loads into the next iterate. A relaxation factor keeps the (positive-feedback)
 * Qh lag from destabilising the base loop; the base loop's own best-iterate/cap logic guards
 * convergence (TEC_NOT_CONVERGED when it caps).
 *
 * This is a stateful fixed-point helper: `neumannFor(T)` advances the relaxed Qh state from a field
 * and returns the full Neumann set; `neumannFor(null)` returns the current state without advancing
 * (bootstrap). Transliterated 1:1 into native/libs/plate/src/tec.cpp.
 */
import type { HeatSourceRect, SimWarning, TecStageResult } from '../../types';
import type { NeumannSource } from '../fdm';
import { tecColdSide } from './model';
import type { TecTrack } from './couple';
import {
  tecDatasheetInconsistent as warnDatasheetInconsistent,
  tecDeltaTExceeded,
  tecNoCooling,
  tecNotConverged,
  tecOvercurrent,
} from './warnings';
import { tecDatasheetInconsistent } from './model';

/** Relaxation on the folded Qh lag. Under-relaxing the positive-feedback map (gain A·C > 0) keeps
 * it from fighting the base-mode wall Picard; the base loop still owns final convergence. */
export const TEC_FOLD_OMEGA = 0.5;

/** Warn margin mirror of ./couple.ts (kept identical so both paths fire the same thresholds). */
export const TEC_DELTA_T_WARN_FRACTION = 0.9;

function meanCellTemp(T: Float64Array, cells: number[]): number {
  let sum = 0;
  let n = 0;
  for (const c of cells) {
    const v = T[c];
    if (Number.isFinite(v)) {
      sum += v;
      n++;
    }
  }
  return n > 0 ? sum / n : NaN;
}

function spread(cells: number[], total: number): NeumannSource[] {
  const perCell = total / cells.length;
  return cells.map((cell) => ({ cell, Q: perCell }));
}

export interface TecFold {
  /** Advance the relaxed Qh from a field (or return the bootstrap state when T is null) and build
   * the full Neumann set = non-TEC loads + TEC rects at the current relaxed Qh. */
  neumannFor: (T: Float64Array | null) => NeumannSource[];
  /**
   * The TEC_NOT_CONVERGED honesty warnings (one per folded rect) — emitted by the base-mode solver
   * when its outer loop CAPS with the TEC load still folded in (D-E7-14; contracts MINOR 3 wired
   * this dead-but-registered code). Distinct from TEC_THERMAL_RUNAWAY (a physical E0 divergence):
   * here the fixed point exists but was not reached within the cap, so the reported Qh (recomputed
   * fresh from the capped field by `finalize`) may lag the load the field was solved with.
   */
  notConvergedWarnings: () => SimWarning[];
  /** Per-stage readouts + rect→Tc + honesty warnings + the Qh-based applied power from the
   * CONVERGED field (called once). `appliedPower` = Σ non-TEC loads + Σ Qh (the plate rejects Qh). */
  finalize: (T: Float64Array) => {
    stages: TecStageResult[];
    coldByRect: Map<HeatSourceRect, number>;
    warnings: SimWarning[];
    appliedPower: number;
  };
}

/**
 * Build a folded-TEC helper for a nonlinear base mode. `omega` under-relaxes the Qh lag; the
 * per-track Qh is initialised to the die power (the "TEC off" bootstrap) so the first base-mode
 * solve is well posed.
 */
export function makeTecFold(
  tracks: TecTrack[],
  nonTecNeumann: NeumannSource[],
  omega: number = TEC_FOLD_OMEGA,
): TecFold {
  // Relaxed hot-side load state, one per track. Bootstrap at the die power (TEC off).
  const qh = tracks.map((t) => t.Qdie);
  let nonTecTotal = 0;
  for (const s of nonTecNeumann) nonTecTotal += s.Q;

  const build = (): NeumannSource[] => {
    const neumann: NeumannSource[] = [...nonTecNeumann];
    for (let i = 0; i < tracks.length; i++) neumann.push(...spread(tracks[i].cells, qh[i]));
    return neumann;
  };

  return {
    notConvergedWarnings(): SimWarning[] {
      return tracks.map((t) => tecNotConverged(t.rect.label));
    },
    neumannFor(T: Float64Array | null): NeumannSource[] {
      if (T !== null) {
        for (let i = 0; i < tracks.length; i++) {
          const t = tracks[i];
          const Th = meanCellTemp(T, t.cells);
          const target = tecColdSide(t.mod, t.rect.tec!.current, t.Qdie, Th).Qh;
          if (Number.isFinite(target)) qh[i] = qh[i] + omega * (target - qh[i]);
        }
      }
      return build();
    },
    finalize(T: Float64Array) {
      const stages: TecStageResult[] = [];
      const coldByRect = new Map<HeatSourceRect, number>();
      const warnings: SimWarning[] = [];
      let appliedPower = nonTecTotal;
      for (const t of tracks) {
        const spec = t.rect.tec!;
        const Th = meanCellTemp(T, t.cells);
        const cold = tecColdSide(t.mod, spec.current, t.Qdie, Th);
        coldByRect.set(t.rect, cold.Tc);
        if (tecDatasheetInconsistent(t.mod)) {
          warnings.push(warnDatasheetInconsistent(t.rect.label, t.mod.qMaxDatasheet, t.mod.qMaxImplied));
        }
        if (spec.current > spec.iMax) warnings.push(tecOvercurrent(t.rect.label, spec.current, spec.iMax));
        const lift = Th - cold.Tc;
        if (lift <= 0) warnings.push(tecNoCooling(t.rect.label, lift));
        else if (lift >= t.mod.dtMax) warnings.push(tecDeltaTExceeded(t.rect.label, lift, t.mod.dtMax, true));
        else if (lift >= TEC_DELTA_T_WARN_FRACTION * t.mod.dtMax)
          warnings.push(tecDeltaTExceeded(t.rect.label, lift, t.mod.dtMax, false));
        const stage: TecStageResult = {
          label: t.rect.label,
          current: spec.current,
          alpha: t.mod.alpha,
          R: t.mod.R,
          K: t.mod.K,
          Tc: cold.Tc,
          Th,
          Qc: cold.Qc,
          Qh: cold.Qh,
          powerElec: cold.powerElec,
        };
        if (cold.COP !== undefined) stage.COP = cold.COP;
        stages.push(stage);
        appliedPower += cold.Qh;
      }
      return { stages, coldByRect, warnings, appliedPower };
    },
  };
}
