/**
 * E7γ.1 — TEC composition with the LINEAR (E0 uniform-h) base mode: the DIRECT affine solve
 * (D-E7-20). The plate solve is linear in loads, so the rect-to-rect thermal-response matrix A is
 * extracted EXACTLY with a handful of linearized conduction solves (one non-TEC baseline for b,
 * one isolated unit-probe per TEC rect for the A columns), the composed system
 * (I − A·diag(C))·Th = A·d + b is solved in closed form, and a final solve with the resolved Qh
 * loads produces the reported field. `1 − A·C ≤ 0` (a non-positive Gaussian pivot) is the physical
 * thermal-runaway state — TEC_THERMAL_RUNAWAY, never TEC_NOT_CONVERGED (D-E7-20). The nonlinear
 * base modes fold the same TEC algebra into their existing outer Picard loop (see ./fold.ts) —
 * this file owns only the closed-form E0 path.
 *
 * Transliterated 1:1 into native/libs/plate/src/tec.cpp.
 */
import type { HeatSourceRect, ResultProvenance, SimWarning, SolveAudit, TecStageResult } from '../../types';
import type { ConductionSolution, NeumannSource, RobinFace } from '../fdm';
import { solveConduction } from '../fdm';
import type { VoxelGrid } from '../voxelize';
import { E7_TEC_ENGINE_VERSION } from './version';
import {
  deriveTecModule,
  directSolveBaseTemps,
  tecCoefficients,
  tecColdSide,
  tecDatasheetInconsistent,
  type TecModule,
} from './model';
import {
  tecDatasheetInconsistent as warnDatasheetInconsistent,
  tecDeltaTExceeded,
  tecNoCooling,
  tecOvercurrent,
  tecThermalRunaway,
  tecThermalRunawayMatrix,
} from './warnings';

/** Unit probe load (W) for the isolated A-column solves. The map is exactly linear, so the
 * magnitude only affects conditioning; an isolated 1 W probe is resolved to full CG tolerance. */
export const TEC_PROBE_W = 1;

/** Warn margin: TEC_DELTA_T_EXCEEDED (warning) once the lift reaches this fraction of ΔTmax. */
export const TEC_DELTA_T_WARN_FRACTION = 0.9;

/** One TEC-carrying load rect with its solid cells and derived module constants. */
export interface TecTrack {
  rect: HeatSourceRect;
  cells: number[];
  /** Die dissipation = rect.power, W (the fixed cold load). */
  Qdie: number;
  mod: TecModule;
}

export interface TecE0Args {
  grid: VoxelGrid;
  k: number;
  /** E0 uniform-h Robin set (echoed to finalizeResult for the energy balance). */
  robin: RobinFace[];
  /** Fluid temperature the zero-load field equilibrates to (E0: input.Tcoolant), K. */
  Tcoolant: number;
  tolerance?: number;
  maxIterations?: number;
  /** Neumann loads from the NON-TEC rects only (TEC rects are driven by the solved Qh). */
  nonTecNeumann: NeumannSource[];
  tecTracks: TecTrack[];
  onProgress?: (pct: number | null, note: string) => void;
}

export interface TecOutcome {
  sol: ConductionSolution;
  robin: RobinFace[];
  /** Per-stage readouts, or null on thermal runaway (no steady state ⇒ no valid stage result). */
  stages: TecStageResult[] | null;
  /** rect → solved cold-side Tc, for the TEC-aware contactSources decoration (D-E7-13). */
  coldByRect: Map<HeatSourceRect, number>;
  /**
   * Total power actually APPLIED to the solved cells, W = Σ non-TEC loads + Σ Qh (the TEC hot-side
   * load, die power + electrical). The die dissipates Q_die but the plate must reject Qh, so the
   * energy balance / Rjc / totalPower use THIS, not Σ rect.power (which is Q_die-based).
   */
  appliedPower: number;
  warnings: SimWarning[];
  provenance: ResultProvenance;
  runaway: boolean;
}

/** Sum the Neumann loads (W) — the total power applied to the solve. */
function sumNeumann(neumann: NeumannSource[]): number {
  let total = 0;
  for (const s of neumann) total += s.Q;
  return total;
}

/** Build a fresh solver problem from a Neumann set (all TEC E0 solves share geometry/BC). */
function solveWith(args: TecE0Args, neumann: NeumannSource[], initialT?: Float64Array): ConductionSolution {
  return solveConduction({
    nx: args.grid.nx,
    ny: args.grid.ny,
    nz: args.grid.nz,
    dx: args.grid.dx,
    solid: args.grid.solid,
    k: args.k,
    robin: args.robin,
    neumann,
    tolerance: args.tolerance,
    maxIterations: args.maxIterations,
    initialT,
  });
}

/** Mean temperature over a rect's cells (finite entries only) — the base-temp reading under a rect. */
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

/** Spread a rect's total load uniformly over its cells (matching the E0 load loop). */
function spread(cells: number[], total: number): NeumannSource[] {
  const perCell = total / cells.length;
  return cells.map((cell) => ({ cell, Q: perCell }));
}

/**
 * The E0 direct TEC solve (D-E7-20). Returns the final field, per-stage readouts, the rect→Tc map
 * for contactSources, warnings, and a TEC provenance block.
 */
export function runTecE0(args: TecE0Args): TecOutcome {
  const { tecTracks } = args;
  const n = tecTracks.length;
  const warnings: SimWarning[] = [];
  const progress = (pct: number, note: string): void => args.onProgress?.(pct, note);

  // Datasheet cross-check (info) — independent of the solve.
  for (const t of tecTracks) {
    if (tecDatasheetInconsistent(t.mod)) {
      warnings.push(warnDatasheetInconsistent(t.rect.label, t.mod.qMaxDatasheet, t.mod.qMaxImplied));
    }
  }

  // --- extract the affine plate response A (K/W) and baseline base temps b (K) -----------------
  // F1 (γ-review math): A is a DIFFERENCE OF TWO SOLVES — the non-TEC baseline (b) vs the baseline
  // WITH one unit probe added — so it is exact for ANY Robin set. Subtracting the fluid temperature
  // `Tcoolant` (the earlier form) was correct only when the zero-load field equilibrates uniformly
  // to Tcoolant; with an ambient/heat-loss Robin face (Tambient ≠ Tcoolant) the zero-load field
  // T0 ≠ Tcoolant, and the isolated-probe form baked the spurious offset (T0 − Tcoolant) into every
  // A column, corrupting Th/Tc/Qh and the runaway flag. The incremental probe (nonTecNeumann + the
  // 1 W probe, minus the baseline base temp b[r]) cancels T0 by superposition. Byte-identical where
  // nonTecNeumann is empty and T0 = Tcoolant (the current goldens): the probe set and the subtracted
  // baseline both reduce to the earlier expression exactly.
  progress(32, 'TEC: baseline conduction solve');
  const baseSol = solveWith(args, args.nonTecNeumann);
  const b: number[] = tecTracks.map((t) => meanCellTemp(baseSol.T, t.cells));
  // A[r][c] = base-temp rise at rect r per unit load at rect c (incremental probe, superposition).
  const A: number[][] = Array.from({ length: n }, () => new Array<number>(n).fill(0));
  for (let c = 0; c < n; c++) {
    progress(34 + Math.round((20 * c) / Math.max(n, 1)), `TEC: response probe ${c + 1}/${n}`);
    const probeSol = solveWith(args, [...args.nonTecNeumann, ...spread(tecTracks[c].cells, TEC_PROBE_W)], baseSol.T);
    for (let r = 0; r < n; r++) {
      A[r][c] = (meanCellTemp(probeSol.T, tecTracks[r].cells) - b[r]) / TEC_PROBE_W;
    }
  }

  // --- TEC-side coefficients and the direct composed solve -------------------------------------
  const C = tecTracks.map((t) => tecCoefficients(t.mod, t.rect.tec!.current, t.Qdie).C);
  const d = tecTracks.map((t) => tecCoefficients(t.mod, t.rect.tec!.current, t.Qdie).d);
  const direct = directSolveBaseTemps(A, b, C, d);

  if (direct.runaway) {
    // Physical thermal runaway (D-E7-20): no steady state. Report the die heat honestly (each TEC
    // rect applies its raw die power — the "TEC bypassed" degraded field) with the critical
    // warning, and emit NO tecStages (a diverged stage has no valid Tc/Qh — canonicalize would
    // also throw on any non-finite). tec provenance is still stamped (present-IFF-tec).
    // F2: the scalar (n = 1) message reports the honest A·C; the matrix case reports the failing
    // Gaussian pivot + rect index (a max-diagonal gain would misreport "< 1 ≥ 1"), naming the rect
    // where the pivot went non-positive.
    if (direct.runawayPivot !== undefined && direct.runawayIndex !== undefined) {
      warnings.push(
        tecThermalRunawayMatrix(tecTracks[direct.runawayIndex].rect.label, direct.runawayPivot, direct.runawayIndex),
      );
    } else {
      warnings.push(tecThermalRunaway(tecTracks[0].rect.label, direct.feedbackGain));
    }
    progress(96, 'TEC: runaway — degraded solve');
    const degraded: NeumannSource[] = [...args.nonTecNeumann];
    for (const t of tecTracks) degraded.push(...spread(t.cells, t.Qdie));
    const sol = solveWith(args, degraded, baseSol.T);
    return {
      sol,
      robin: args.robin,
      stages: null,
      coldByRect: new Map(),
      appliedPower: sumNeumann(degraded),
      warnings,
      provenance: tecProvenance(sol, args.maxIterations),
      runaway: true,
    };
  }

  // --- per-stage cold-side state + honesty warnings --------------------------------------------
  const stages: TecStageResult[] = [];
  const coldByRect = new Map<HeatSourceRect, number>();
  const finalNeumann: NeumannSource[] = [...args.nonTecNeumann];
  for (let r = 0; r < n; r++) {
    const t = tecTracks[r];
    const spec = t.rect.tec!;
    const cold = tecColdSide(t.mod, spec.current, t.Qdie, direct.Th[r]);
    coldByRect.set(t.rect, cold.Tc);
    finalNeumann.push(...spread(t.cells, cold.Qh));

    if (spec.current > spec.iMax) warnings.push(tecOvercurrent(t.rect.label, spec.current, spec.iMax));
    const lift = direct.Th[r] - cold.Tc;
    if (lift <= 0) {
      warnings.push(tecNoCooling(t.rect.label, lift));
    } else if (lift >= t.mod.dtMax) {
      warnings.push(tecDeltaTExceeded(t.rect.label, lift, t.mod.dtMax, true));
    } else if (lift >= TEC_DELTA_T_WARN_FRACTION * t.mod.dtMax) {
      warnings.push(tecDeltaTExceeded(t.rect.label, lift, t.mod.dtMax, false));
    }

    const stage: TecStageResult = {
      label: t.rect.label,
      current: spec.current,
      alpha: t.mod.alpha,
      R: t.mod.R,
      K: t.mod.K,
      Tc: cold.Tc,
      Th: direct.Th[r],
      Qc: cold.Qc,
      Qh: cold.Qh,
      powerElec: cold.powerElec,
    };
    if (cold.COP !== undefined) stage.COP = cold.COP; // finite-guarded (D-E7-21)
    stages.push(stage);
  }

  // --- final field at the resolved Qh loads ----------------------------------------------------
  progress(96, 'TEC: final conduction solve');
  const sol = solveWith(args, finalNeumann, baseSol.T);

  return {
    sol,
    robin: args.robin,
    stages,
    coldByRect,
    appliedPower: sumNeumann(finalNeumann),
    warnings,
    provenance: tecProvenance(sol, args.maxIterations),
    runaway: false,
  };
}

/**
 * TEC provenance on an E0 base (D-E7-15/contracts#7): E0 stamps no provenance of its own, so TEC
 * CREATES the block carrying `engineVersion = E7_TEC_ENGINE_VERSION` (no `tecEngineVersion`). The
 * single cg audit is the final reported solve.
 */
export function tecProvenance(sol: ConductionSolution, maxIterations?: number): ResultProvenance {
  const audits: SolveAudit[] = [
    {
      level: 'cg',
      iterations: sol.iterations,
      cap: maxIterations ?? 5000,
      residual: Number.isFinite(sol.residual) ? sol.residual : 0,
      converged: sol.ok,
    },
  ];
  return { backend: 'wasm-cpu', precision: 'f64', deterministic: 'byte', engineVersion: E7_TEC_ENGINE_VERSION, audits };
}

/** Derive a TecModule for a rect carrying `tec` (shared by the E0 and folded paths). */
export function moduleFor(rect: HeatSourceRect): TecModule {
  return deriveTecModule(rect.tec!);
}
