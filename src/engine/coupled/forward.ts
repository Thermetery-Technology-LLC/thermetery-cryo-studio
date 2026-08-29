import type {
  CoupledForwardLoop,
  FloodedPoolSpec,
  PlateSimInput,
  PlateSimResult,
  SatTable,
  SimWarning,
  SolveForResult,
  SystemResult,
} from '../types';
import type { PropsAPI } from '../props/api';
import { type ForwardPlateDiagnostics, runPlateSimForward, withDesignatedPower } from '../plate';
import { COLD_LOOP_INDEX, CURATED_CYCLE_WARNINGS } from './constants';
import { cycleFeasible } from './feasibility';
import { type SeedPool } from './pool';
import { appendJetFromCycleDisclosure, carryJetSpec, floodedFromLoop } from './poolMapping';
import { stampCoupledProvenance } from './provenance';
import type { RunCache } from './types';

/** Attach the solve-for loop readout, preserving the existing loop-versus-seed presence rules. */
export function attachLoopReadout(
  sfr: SolveForResult,
  cyc: SystemResult,
  poolSource: 'loop' | 'seed',
  getSeed: () => SeedPool,
): void {
  const cold = cyc.loops[COLD_LOOP_INDEX];
  if (poolSource === 'loop' && cold && Number.isFinite(cold.Pe) && Number.isFinite(cold.Te) && Number.isFinite(cyc.residual)) {
    sfr.loop = {
      poolPressure: cold.Pe,
      poolTemp: cold.Te,
      cycleResidual: cyc.residual,
      cycleConverged: cyc.ok,
    };
  } else if (poolSource === 'seed') {
    const seed = getSeed();
    if (seed.flooded && Number.isFinite(seed.flooded.pressure) && Number.isFinite(seed.poolTemp) && Number.isFinite(cyc.residual)) {
      sfr.loop = {
        poolPressure: seed.flooded.pressure,
        poolTemp: seed.poolTemp,
        cycleResidual: cyc.residual,
        cycleConverged: false,
      };
    }
  }
}

/** Append the existing curated cycle-envelope warning subset in cycle emission order. */
export function mergeCuratedCycleWarnings(target: SimWarning[], cyc: SystemResult): void {
  for (const w of cyc.warnings) {
    if (CURATED_CYCLE_WARNINGS.has(w.code)) target.push(w);
  }
}

/** A bare failed coupled-forward result: this preserves the established empty-result shape. */
function failedForwardResult(error: string, warnings: SimWarning[]): PlateSimResult {
  return {
    ok: false,
    grid: { nx: 0, ny: 0, nz: 0, dx: 0, origin: [0, 0, 0] },
    solid: new Uint8Array(0),
    T: new Float32Array(0),
    Tmax: Number.NaN,
    TmaxLocation: [0, 0, 0],
    TbaseAvg: Number.NaN,
    Rjc: Number.NaN,
    totalPower: 0,
    wettedArea: 0,
    energyBalance: { Qin: 0, Qout: 0, relError: Number.NaN },
    iterations: 0,
    residual: Number.NaN,
    warnings,
    error,
  };
}

/** One coupled-forward run, selected when solveFor is absent. */
export function runCoupledForward(
  input: PlateSimInput,
  run: RunCache,
  commandedChargeKg: number | undefined,
  props: PropsAPI,
  onProgress?: (pct: number | null, note: string) => void,
): PlateSimResult {
  const Qtotal = input.load.sources.reduce((s, r) => s + r.power, 0);
  const cyc = run.cycleAt(Qtotal);
  const cold = cyc.loops[COLD_LOOP_INDEX];
  if (!cycleFeasible(cyc, props) || !cold || !Number.isFinite(cold.Pe)) {
    const warnings: SimWarning[] = [
      {
        code: 'LOOP_CAPACITY_EXCEEDED',
        severity: 'critical',
        message:
          `The attached cycle has no sub-critical operating point at the imposed load ` +
          `${Qtotal.toFixed(1)} W — the loop capacity is exceeded; reduce the load or increase ` +
          `compressor capacity.`,
      },
    ];
    const result = failedForwardResult('Loop capacity exceeded', warnings);
    stampCoupledProvenance(result);
    return result;
  }
  const flooded = floodedFromLoop(cold, commandedChargeKg);
  const table = run.table(flooded);
  // E12 carry site 1 of 3 (the plain coupled-FORWARD run): the rebuilt pool spec must keep the
  // user's jet block, which floodedFromLoop cannot know about.
  // E12γ: …and it is where a from-cycle drive is RESOLVED against this run's own solved loop.
  const carried = carryJetSpec(flooded, input, cold, table);
  const cand: PlateSimInput = { ...input, flooded: carried.flooded, solveFor: undefined };
  // E12δ: the diagnostics out-parameter is requested here purely so the disclosure below can read
  // the landing's own jetApplied verdict (the other two carry sites already asked for it). It is
  // the non-enumerable side channel — nothing about the returned result changes by asking.
  const diagnostics: ForwardPlateDiagnostics = {};
  const result = runPlateSimForward(cand, onProgress, table, null, null, diagnostics);
  // R2 disclosure, emitted before the curated cycle warnings merged below — the resolution
  // happened before the solve, and the warning order says so. E12δ: and it is annotated when this
  // landing granted no jet credit, so a resolved drive is never read as a granted ceiling.
  appendJetFromCycleDisclosure(result, carried.disclosure, diagnostics);
  const forwardLoop: CoupledForwardLoop = {
    poolPressure: cold.Pe,
    poolTemp: cold.Te,
    cycleResidual: cyc.residual,
    cycleConverged: cyc.ok,
  };
  result.forwardLoop = forwardLoop;
  mergeCuratedCycleWarnings(result.warnings, cyc);
  stampCoupledProvenance(result);
  return result;
}

/** The result of a final/probe forward solve plus the cycle state that selected its pool. */
export interface CoupledForwardAtResult {
  result: PlateSimResult;
  cyc: SystemResult;
  poolSource: 'loop' | 'seed';
  /** Burnout diagnostics captured beside `result` — required by measureBurnout since the
   *  PlateSimResult side channel was retired (they never ride on the serializable result). */
  diagnostics: ForwardPlateDiagnostics;
}

/** Execute one forward solve at an imposed cold-loop load. */
export function forwardAt(
  input: PlateSimInput,
  run: RunCache,
  commandedChargeKg: number | undefined,
  props: PropsAPI,
  Qtotal: number,
  Qref: number,
  getSeed: () => SeedPool,
  warmStart: Float64Array | undefined,
  onProgress?: (pct: number | null, note: string) => void,
  index?: number,
  Qdes?: number,
): CoupledForwardAtResult {
  const cyc = run.cycleAt(Qtotal);
  const cold = cyc.loops[COLD_LOOP_INDEX];
  let flooded: FloodedPoolSpec | undefined;
  let table: SatTable | null = null;
  let poolSource: 'loop' | 'seed';
  if (cold && (cycleFeasible(cyc, props) || Qtotal >= Qref)) {
    flooded = floodedFromLoop(cold, commandedChargeKg);
    table = run.table(flooded);
    poolSource = 'loop';
  } else {
    const seed = getSeed();
    flooded = seed.flooded;
    table = seed.table;
    poolSource = 'seed';
  }
  const base = index !== undefined && Qdes !== undefined ? withDesignatedPower(input, index, Qdes) : input;
  // E12 carry site 2 of 3 (forwardAt — the finish replay and the two solve-for fallbacks).
  // E12γ: resolvable ONLY on the loop branch — a seed-pool candidate has no solved cold loop, so a
  // from-cycle drive stays unresolved there and the plate backstop reports it.
  const carried = carryJetSpec(flooded, input, poolSource === 'loop' ? cold : undefined, table);
  const candFlooded = carried.flooded;
  const cand: PlateSimInput = candFlooded ? { ...base, flooded: candFlooded, solveFor: undefined } : { ...base, solveFor: undefined };
  if (warmStart !== undefined) cand.warmStart = { T: warmStart };
  const diagnostics: ForwardPlateDiagnostics = {};
  const result = runPlateSimForward(cand, onProgress, table, null, null, diagnostics);
  // E12δ: annotated when this landing granted no jet credit (see appendJetFromCycleDisclosure).
  appendJetFromCycleDisclosure(result, carried.disclosure, diagnostics);
  return { result, cyc, poolSource, diagnostics };
}
