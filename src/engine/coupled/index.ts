/**
 * Coupled solve-for-power (v0.6, D-V6-1..4 — the two-stage redesign). The plate-local solve-for
 * (runPlateSim) bisects the designated source's power against a FIXED pool state; honest about the
 * die + the plate's own dryout (D-V4-8) but silent about the attached vapor-compression cycle's
 * capacity — the 1hp/1hp R404A/R1150 cascade cannot absorb kilowatts at −69.8 °C even though the die
 * is far under its junction limit. This module closes that gap for a From-cycle flooded pool.
 *
 * v0.6 replaces the v0.5/v0.5.1 zero-anchored bisection (three field failures were all defects of the
 * leading probe at Q_des = 0, where the physics is degenerate) with a TWO-STAGE search:
 *
 *   Stage 1 (cycle-only) — the loop capacity ceiling x: cycle feasibility in load is an INTERVAL
 *   [turndown, capacity] (monotone, hole-free — inspect-cycle-lowload). Seed from Q_ref (the load the
 *   seed cycle converged at, feasible by construction) and bracket UPWARD to the pin; bisect on the
 *   BOOLEAN cycleFeasible predicate (never residual magnitude — a cliff at the pin). The turndown
 *   floor is the symmetric downward edge (reported first-class + the stage-2 lower bound). NEVER
 *   bracket from 0 (the predicate is non-monotone below the turndown floor).
 *
 *   Stage 2 (plate) — the junction/burnout bound y, ANCHORED at x: evaluate the plate at the ceiling
 *   pool(x); if the die holds temp there the LOOP binds (p = xDes, 'loop'). Else bracket up from
 *   rect.power capped at xDes and bisect down — junction/chf binds below the ceiling. No zero probe,
 *   no probe below the turndown floor, EVER. The allowable is p = min(loop ceiling, junction/chf).
 *
 * The per-candidate pipeline (D-V5-3, unchanged): Q_total = Q_des + Σ others → solve the cycle at
 * {imposedLoad, Q_total, flooded} → the feasibility oracle (cyc.ok ∧ !CASCADE_DT_INVERTED ∧
 * !anyPcPinned) → map the solved cold loop to a flooded spec exactly like selectEffectiveFloodedSpec
 * fromCycle → buildSatTable [0.4·Pe, 1.6·Pe], 128, 'eos' exactly like prepareFloodedRun →
 * runPlateSimForward → Tj + CHF feasibility.
 *
 * D-V6-3 coupled-FORWARD mode (solveFor absent): a plain From-cycle flooded-pool run also routes here
 * (the store gate drops the solveFor requirement). One cycle solve at Q_total(input powers): infeasible
 * ⇒ REFUSE (LOOP_CAPACITY_EXCEEDED critical, ok:false — the 8000 W case is a refusal, not a confident
 * 87.7 °C headline); feasible ⇒ the forward plate solve against the FLOATED pool + the forward loop
 * block + the merged cycle envelope warnings.
 *
 * Layering: a SIBLING engine module (not under plate/), so it may import BOTH plate/ and cycle/. Props
 * are a parameter (the worker owns props). Deterministic: no wall clock, no randomness.
 */
import type {
  BindingConstraint,
  CoupledForwardLoop,
  FloodedPoolSpec,
  LoopResult,
  PlateSimInput,
  PlateSimResult,
  ResultProvenance,
  SatTable,
  SimWarning,
  SolveForResult,
  SystemResult,
  SystemSpec,
} from '../types';
import type { PropsAPI } from '../props/api';
import { solveSystem } from '../cycle';
import {
  measureBurnout,
  measureJunction,
  runPlateSimForward,
  withDesignatedPower,
  SOLVEFOR_DEFAULT_HI_W,
  SOLVEFOR_INTERVAL_ABS_W,
  SOLVEFOR_INTERVAL_REL,
  SOLVEFOR_MAX_BISECTIONS,
  SOLVEFOR_POWER_CAP_W,
} from '../plate';
import { buildSatTable } from '../plate/channels/satTable';
import { COUPLED_ENGINE_VERSION } from './version';

/** Arguments for the coupled run (D-V5-1). solveFor present ⇒ the two-stage solve-for; absent ⇒ the
 *  D-V6-3 coupled-forward run. */
export interface CoupledPlateArgs {
  /** A floodedPool PlateSimInput. `input.flooded` is only a SEED — it is overridden per candidate
   *  from the re-solved cycle's cold loop; when present it also serves as the reference (turndown)
   *  pool snapshot for reference resolution (D-V5.1-1). */
  input: PlateSimInput;
  /** The compiled cycle spec (from the graph). loops[COLD_LOOP_INDEX].evaporator is overridden per
   *  candidate with {mode:'imposedLoad', Q:Q_total, flooded:true}. */
  cycleSpec: SystemSpec;
  /** Commanded system charge, kg (compressor refrigerantCharge/1000) — for the per-candidate
   *  chargeInverse, exactly like selectEffectiveFloodedSpec fromCycle. Absent ⇒ no chargeInverse. */
  commandedChargeKg?: number;
}

// --- coupled feasibility policy (D-V5-3) --------------------------------------------------------
/** The cold (low-stage) loop index — adopted D-V5-7: the evaporator (flooded pool) always rides
 *  loops[0] (single-stage: the only loop; cascade: the low stage). */
const COLD_LOOP_INDEX = 0;
/** Pc ceiling fraction of Pcrit (loopModel.ts:474 — the cycle solver's condensing-pressure bound). */
const PC_CEILING_FRACTION = 0.95;
/** Pc-pin tolerance (D-V5-3): a loop is "pinned" at Pc ≥ 0.95·Pcrit·(1 − PIN_TOL). PIN_TOL sized so
 *  the loop-feasibility boundary does not ulp-flip across engines (the cross-engine determinism risk). */
const PIN_TOL = 1e-4;
/** SatTable RANGE + shape, EXACTLY prepareFloodedRun (channelsPrep.ts): [0.4·Pe, 1.6·Pe], 128, 'eos'. */
const SATTABLE_LO_FACTOR = 0.4;
const SATTABLE_HI_FACTOR = 1.6;
const SATTABLE_KNOTS = 128;
/** Stage-1 (cycle-only) capacity + turndown-floor bisection tolerance, W (D-V6-1: the feasibility
 *  boundary is < 0.1 W sharp, so 0.5 W is already at the physical resolution of the model). */
const STAGE1_ABS_W = 0.5;
/** D-V6-3: the cycle envelope warnings merged into a coupled-forward plate result (curated subset —
 *  the loop-capacity + operating-envelope tells the Plate Lab must surface). */
const CURATED_CYCLE_WARNINGS: ReadonlySet<string> = new Set([
  'SUBATMOSPHERIC_EVAP',
  'NEAR_CRITICAL_COND',
  'CASCADE_DT_INVERTED',
  'HIGH_DISCHARGE_TEMP',
  'HIGH_PRESSURE_RATIO',
  'COMPRESSOR_TURNDOWN_CLAMPED',
  'LOOP_DEEP_VACUUM',
]);

function hasCode(cyc: SystemResult, code: string): boolean {
  return cyc.warnings.some((w) => w.code === code);
}

/** anyPcPinned is the AUTHORITATIVE monotone boundary: any loop with Pc ≥ 0.95·Pcrit·(1 − PIN_TOL). */
function anyPcPinned(cyc: SystemResult, props: PropsAPI): boolean {
  return cyc.loops.some((loop) => loop.Pc >= PC_CEILING_FRACTION * props.Pcrit(loop.refrigerant) * (1 - PIN_TOL));
}

/** cycleFeasible: raw `ok` is the least monotone signal (a backstop only); NEAR_CRITICAL_COND is
 *  deliberately NOT a gate (it is a soft 0.9·Pcrit precursor).
 *
 *  D-V6-1 LOOSE hardening (adopted for DETERMINISM): also reject LOOSE_CONVERGENCE. `ok` alone accepts
 *  a barely-converged solve whose residual sits just under OK_RESIDUAL (1e-3) — for a rig whose loop
 *  capacity is a NO_CONVERGENCE boundary (not a Pc pin), the last feasible load is exactly such a
 *  LOOSE point (residual ≈ 9.4e-4). Whether `ok` holds there is a CoolProp-guess-state knife-edge, so
 *  the stage-1 capacity bisection landing (serialized as loop.capacity) becomes non-reproducible
 *  run-to-run. Requiring residual < SOLVE_TOL (⇔ !LOOSE_CONVERGENCE) moves the boundary onto the sharp
 *  residual cliff (clean-converged one side, ≫1e-7 the other; ×30–×900 margins), which is a true
 *  Newton root and therefore state-insensitive. Pc-pin boundaries (the cascade) already sit at clean
 *  convergence, so they are unaffected. */
function cycleFeasible(cyc: SystemResult, props: PropsAPI): boolean {
  return (
    cyc.ok &&
    !hasCode(cyc, 'LOOSE_CONVERGENCE') &&
    !hasCode(cyc, 'CASCADE_DT_INVERTED') &&
    !anyPcPinned(cyc, props)
  );
}

/** Build the overridden cycle spec: loops[COLD_LOOP_INDEX].evaporator = {imposedLoad, Qtotal, flooded}. */
function withImposedLoad(cycleSpec: SystemSpec, Qtotal: number): SystemSpec {
  return {
    ...cycleSpec,
    loops: cycleSpec.loops.map((lp, i) =>
      i === COLD_LOOP_INDEX ? { ...lp, evaporator: { mode: 'imposedLoad', Q: Qtotal, flooded: true } } : lp,
    ),
  };
}

/** Map a solved cold loop to a flooded pool spec — EXACTLY selectEffectiveFloodedSpec fromCycle. */
function floodedFromLoop(loop: LoopResult, commandedChargeKg: number | undefined): FloodedPoolSpec {
  const flooded: FloodedPoolSpec = { refrigerant: loop.refrigerant, pressure: loop.Pe };
  if (commandedChargeKg !== undefined && commandedChargeKg > 0 && loop.charge) {
    const externalInventoryKg = loop.charge.items
      .filter((item) => item.segment !== 'evaporator')
      .reduce((sum, item) => sum + item.mass, 0);
    flooded.chargeInverse = {
      commandedKg: commandedChargeKg,
      externalInventoryKg,
      mdotTotal: loop.massFlow,
    };
  }
  return flooded;
}

/** Build the SatTable for a flooded spec — [0.4·Pe, 1.6·Pe], 128, 'eos' (prepareFloodedRun). */
function tableFor(props: PropsAPI, flooded: FloodedPoolSpec): SatTable | null {
  return (
    buildSatTable(
      props,
      flooded.refrigerant,
      SATTABLE_LO_FACTOR * flooded.pressure,
      SATTABLE_HI_FACTOR * flooded.pressure,
      SATTABLE_KNOTS,
      'eos',
    ).table ?? null
  );
}

/**
 * Q_ref + the reference solve (D-V5.1-1; MAJOR-1 v0.5.1 review — SURVIVES v0.6 for reference
 * resolution only). Q_ref is the reference load the seed cycle converged at (feasible by
 * construction), the stage-1 bracketing seed. imposedLoad (a COLD-PLATE node): Q_ref = the imposed
 * evaporator Q (exact, no solve). thermal / UA (an EVAPORATOR node): solve the cycle AS-GIVEN once and
 * read the SOLVED cold-loop heat (loops[0].Qevap) as Q_ref; that same solve's cold loop is the
 * reference pool (returned so makeSeedPool reuses it — no second solve).
 */
function resolveReference(cycleSpec: SystemSpec, props: PropsAPI): { Qref: number; referenceSolve?: SystemResult } {
  const ev = cycleSpec.loops[COLD_LOOP_INDEX]?.evaporator;
  if (ev && ev.mode === 'imposedLoad' && Number.isFinite(ev.Q)) return { Qref: ev.Q };
  const referenceSolve = solveSystem(cycleSpec, props); // as-given: the thermal evaporator sets the load
  const cold = referenceSolve.loops[COLD_LOOP_INDEX];
  const Qref = cold && Number.isFinite(cold.Qevap) ? cold.Qevap : 0;
  return { Qref, referenceSolve };
}

/** The reference (seed) pool used for the empty-loops / stale-seed decoration fallbacks. */
interface SeedPool {
  flooded?: FloodedPoolSpec;
  table: SatTable | null;
  /** Pool dew temperature at the seed pressure, K (the loop readout's poolTemp convention). NaN if unresolved. */
  poolTemp: number;
}

/**
 * Lazily resolve the reference (seed) pool ONCE (D-V5.1-1). Prefer the caller-supplied `input.flooded`
 * (the store's selectEffectiveFloodedSpec snapshot at the reference load); when absent (the CLI/native
 * paths do not pre-snapshot flooded) reconstruct it by solving the cycle at Q_ref and mapping its cold
 * loop. Deterministic: a single cycle solve at Q_ref + one table build. Used ONLY by the decoration
 * fallbacks (bad-source / stale-seed forward solves) in v0.6 — the two-stage search never probes below
 * the turndown floor, so the turndown-region seed-pool usage is retired.
 */
function makeSeedPool(
  input: PlateSimInput,
  cycleSpec: SystemSpec,
  commandedChargeKg: number | undefined,
  props: PropsAPI,
  Qref: number,
  referenceSolve: SystemResult | undefined,
): () => SeedPool {
  let resolved: SeedPool | undefined;
  return () => {
    if (resolved === undefined) {
      let flooded: FloodedPoolSpec | undefined = input.flooded;
      let poolTemp = Number.NaN;
      if (!flooded) {
        const ref = referenceSolve ?? (Qref > 0 ? solveSystem(withImposedLoad(cycleSpec, Qref), props) : undefined);
        const cold = ref?.loops[COLD_LOOP_INDEX];
        if (cold && Number.isFinite(cold.Pe)) {
          flooded = floodedFromLoop(cold, commandedChargeKg);
          poolTemp = cold.Te; // dew temperature at Pe — the loop readout convention
        }
      }
      let table: SatTable | null = null;
      if (flooded && Number.isFinite(flooded.pressure)) {
        table = tableFor(props, flooded);
        if (!Number.isFinite(poolTemp)) {
          try {
            poolTemp = props.TdewAtP(flooded.refrigerant, flooded.pressure);
          } catch {
            poolTemp = Number.NaN;
          }
        }
      }
      resolved = { flooded, table, poolTemp };
    }
    return resolved;
  };
}

/**
 * Attach the loop readout (present-IFF a cold loop OR a seed pool is resolvable, D-V5-4 / D-V5.1-3).
 * `poolSource === 'loop'`: the final solve used the solved/pinned cold loop ⇒ report its state
 * (cycleConverged = cyc.ok). `poolSource === 'seed'`: the decoration fell back to the reference pool
 * (a stale-seed / bad-source forward) ⇒ report it with cycleConverged=false (the presenter suppresses
 * the pool rows + tones the residual when !cycleConverged).
 */
function attachLoopReadout(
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

/** Merge the curated cycle-envelope warnings into a coupled-forward plate result (D-V6-3). Codes only
 *  from the CURATED set; message text is carried verbatim (the cross-engine gate is code-only). */
function mergeCuratedCycleWarnings(target: SimWarning[], cyc: SystemResult): void {
  for (const w of cyc.warnings) {
    if (CURATED_CYCLE_WARNINGS.has(w.code)) target.push(w);
  }
}

/** A bare failed forward result (D-V6-3 refusal) — the emptyResult shape, ok:false, no plate solve.
 *  Mirrors plate/index.ts emptyResult (the voxelize.ts:344-350 refuse-before-solving precedent). */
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

/**
 * D-V6-3 coupled-FORWARD run (solveFor absent). One cycle solve at Q_total = Σ input powers:
 *  - infeasible ⇒ REFUSE (LOOP_CAPACITY_EXCEEDED critical, ok:false, no plate solve).
 *  - feasible ⇒ the forward E4 plate solve against the FLOATED pool + the forward loop block +
 *    the merged curated cycle envelope warnings.
 */
function coupledForward(
  input: PlateSimInput,
  cycleSpec: SystemSpec,
  commandedChargeKg: number | undefined,
  props: PropsAPI,
  onProgress?: (pct: number | null, note: string) => void,
): PlateSimResult {
  const Qtotal = input.load.sources.reduce((s, r) => s + r.power, 0);
  const cyc = solveSystem(withImposedLoad(cycleSpec, Qtotal), props);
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
  // Feasible: solve the plate against the honest FLOATED pool at the imposed load.
  const flooded = floodedFromLoop(cold, commandedChargeKg);
  const table = tableFor(props, flooded);
  const cand: PlateSimInput = { ...input, flooded, solveFor: undefined };
  const result = runPlateSimForward(cand, onProgress, table, null, null);
  // The forward loop block (present-IFF poolFromCycle — always true on this routed path). capacity is
  // absent: a forward run does ONE cycle solve, not the full stage-1 bisection (D-V6-2/D-V6-3).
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

/**
 * The public coupled entry (D-V5-1 / D-V6-1). solveFor present ⇒ the two-stage solve-for (returns the
 * forward E4 solve AT the loop-limited allowable, with a post-assigned solveForResult whose
 * bindingConstraint may be 'loop' + the loop readout block). solveFor absent ⇒ the D-V6-3
 * coupled-forward run. Probe solves run with NO progress; only the final forward solve reports it.
 */
export function runCoupledPlateSim(
  args: CoupledPlateArgs,
  props: PropsAPI,
  onProgress?: (pct: number | null, note: string) => void,
): PlateSimResult {
  const { input, cycleSpec, commandedChargeKg } = args;
  const spec = input.solveFor;

  // --- D-V6-3 coupled-FORWARD mode -------------------------------------------------------------
  if (spec === undefined) {
    return coupledForward(input, cycleSpec, commandedChargeKg, props, onProgress);
  }

  // --- Q_ref + the reference (seed) pool, for the decoration fallbacks + the stage-1 seed --------
  const { Qref, referenceSolve } = resolveReference(cycleSpec, props);
  const getSeed = makeSeedPool(input, cycleSpec, commandedChargeKg, props, Qref, referenceSolve);

  // --- designation validation: the label must match EXACTLY ONE source (mirror runPlateSim) -----
  const matches: number[] = [];
  input.load.sources.forEach((r, i) => {
    if (r.label === spec.label) matches.push(i);
  });
  if (matches.length !== 1 || !Number.isFinite(spec.maxJunctionTemp)) {
    // Degenerate designation: forward-solve at the input powers through a cycle-derived pool, with
    // SOLVEFOR_BAD_SOURCE — the plate-local runPlateSim's bad-source shape (no solveForResult).
    const totalInput = input.load.sources.reduce((s, r) => s + r.power, 0);
    const result = forwardAt(input, cycleSpec, commandedChargeKg, props, totalInput, Qref, getSeed, onProgress).result;
    result.warnings.push({
      code: 'SOLVEFOR_BAD_SOURCE',
      severity: 'critical',
      message: !Number.isFinite(spec.maxJunctionTemp)
        ? `solveFor is invalid: maxJunctionTemp (${spec.maxJunctionTemp} K) must be finite — solved forward at the input powers instead.`
        : `solveFor label "${spec.label}" matches ${matches.length} heat sources (must match exactly one) — solved forward at the input powers instead.`,
    });
    return result;
  }
  const index = matches[0];
  const rect = input.load.sources[index];
  const Tlimit = spec.maxJunctionTemp;
  const label = spec.label;
  // Only the designated source varies; Q_total(Q_des) = Q_des + Σ others (D-V5-2 multi-source).
  const sumOthers = input.load.sources.reduce((s, r, i) => (i === index ? s : s + r.power), 0);

  const solveCycleAt = (Qtotal: number): SystemResult => solveSystem(withImposedLoad(cycleSpec, Qtotal), props);
  const cycFeasibleAt = (Qtotal: number): boolean => cycleFeasible(solveCycleAt(Qtotal), props);

  // A stage-2 candidate: the cycle result at Q_total AND — IFF the loop was feasible — the plate probe.
  // The two-stage search only probes inside [turndownFloor, capacity], so the cycle is feasible by
  // construction; the loopFeasible=false branch is a defensive guard (never taken in range).
  interface Candidate {
    loopFeasible: boolean;
    Tj: number; // NaN when the loop was infeasible (no plate solve)
    over: boolean;
    cyc: SystemResult;
  }
  let plateSolves = 0;
  const probePlate = (Qdes: number, flooded: FloodedPoolSpec, table: SatTable | null): { Tj: number; over: boolean } => {
    const cand: PlateSimInput = { ...withDesignatedPower(input, index, Qdes), flooded, solveFor: undefined };
    const pr = runPlateSimForward(cand, undefined, table, null, null);
    plateSolves++;
    return { Tj: measureJunction(pr, rect), over: measureBurnout(pr, cand, 'chf').over };
  };
  const evaluate = (Qdes: number): Candidate => {
    const Qtotal = Qdes + sumOthers;
    const cyc = solveCycleAt(Qtotal);
    if (cycleFeasible(cyc, props)) {
      const loop = cyc.loops[COLD_LOOP_INDEX];
      const flooded = floodedFromLoop(loop, commandedChargeKg);
      const { Tj, over } = probePlate(Qdes, flooded, tableFor(props, flooded));
      return { loopFeasible: true, Tj, over, cyc };
    }
    return { loopFeasible: false, Tj: Number.NaN, over: false, cyc };
  };

  // feasible(Q_des) = loopFeasible ∧ (Tj ≤ L) ∧ !over. Two boundaries (mirror runPlateSim): bracketing
  // is strict (Tj < L), bisection accepts the ≤ L boundary.
  const bracketFeasible = (c: Candidate): boolean => c.loopFeasible && c.Tj < Tlimit && !c.over;
  const acceptFeasible = (c: Candidate): boolean => c.loopFeasible && c.Tj <= Tlimit && !c.over;
  const plateDegenerate = (c: Candidate): boolean => c.loopFeasible && !Number.isFinite(c.Tj);
  // bindingConstraint at the final infeasible upper bracket (stage 2 only reaches this when the plate,
  // not the loop, binds): junction → chf (loop is handled by the ceiling check).
  const classify = (hi: Candidate): BindingConstraint => (hi.Tj > Tlimit ? 'junction' : 'chf');

  // Final verification solve at `power` — the RETURNED result (with progress). Re-solves the cycle at
  // the allowable Q_total to attach the loop readout, appends SOLVEFOR_LOOP_LIMITED when binding is
  // 'loop', attaches capacity + turndownFloor, and stamps the coupled provenance.
  const finish = (
    power: number,
    converged: boolean,
    extra: SimWarning | undefined,
    binding: BindingConstraint,
    capacity: number | undefined,
    turndownFloor: number,
  ): PlateSimResult => {
    const { result, cyc, poolSource } = forwardAt(
      input, cycleSpec, commandedChargeKg, props, power + sumOthers, Qref, getSeed, onProgress, index, power,
    );
    plateSolves++;
    // C-2 (v0.6 review): surface the final operating point's cycle envelope. A loop-limited allowable
    // sits at the near-critical loop ceiling, where NEAR_CRITICAL_COND / SUBATMOSPHERIC_EVAP / etc. fire
    // on this final cycle solve — merge the SAME curated set the coupled-forward path merges so the Plate
    // Lab shows them (inspect-forward-honesty D3). Placed after the plate warnings, before the SOLVEFOR_*
    // verdict warnings.
    mergeCuratedCycleWarnings(result.warnings, cyc);
    const achieved = measureJunction(result, rect);
    // D-V4-8 parity: the coupled route is ALWAYS a flooded pool, so the burnout bound is always
    // requested — but `probePlate` keeps only `.over` and discards `.evaluable`, and nothing
    // re-measured it here. A From-cycle solve whose accepted state has chfEvaluable === false
    // therefore reported an allowable power with bindingConstraint 'junction' plus a reassuring
    // "CHF ratio 0.0 %" row and NO tell, while the same geometry on the plate-local route
    // (channels.source = 'manual') warned. What was lost is the DISCLOSURE, not the bound: `over`
    // is ANDed into both feasibility predicates, and in the inevaluable state the plate-local
    // route cannot enforce CHF either. Emitted before `extra` so the warning order matches the
    // plate-local twin at plate/index.ts:1459-1470. (`input` is unused by measureBurnout for
    // 'chf' — it reads the result's flooded CHF block.)
    if (Number.isFinite(achieved) && !measureBurnout(result, input, 'chf').evaluable) {
      result.warnings.push({
        code: 'SOLVEFOR_BURNOUT_UNBOUNDED',
        severity: 'warning',
        message:
          `solveFor("${label}"): the pool-boiling burnout bound could not be evaluated ` +
          `(critical heat flux unavailable at the pool state) — the allowable power is limited by the ` +
          `junction temperature ONLY; verify it against the pool's dryout limit separately.`,
      });
    }
    if (extra) result.warnings.push(extra);
    if (binding === 'loop') {
      result.warnings.push({
        code: 'SOLVEFOR_LOOP_LIMITED',
        severity: 'warning',
        message:
          `solveFor("${label}"): the allowable power is capped by the attached cycle — the loop has no ` +
          `sub-critical operating point above this load, though the die stays under its junction limit.`,
      });
    }
    const sfr: SolveForResult = { label, method: 'bisection', solves: plateSolves, converged };
    if (Number.isFinite(power)) sfr.allowablePower = power;
    if (Number.isFinite(achieved)) sfr.achievedJunctionTemp = achieved;
    sfr.bindingConstraint = binding;
    attachLoopReadout(sfr, cyc, poolSource, getSeed);
    if (sfr.loop) {
      if (capacity !== undefined && Number.isFinite(capacity)) sfr.loop.capacity = capacity;
      if (Number.isFinite(turndownFloor)) sfr.loop.turndownFloor = turndownFloor;
    }
    result.solveForResult = sfr;
    stampCoupledProvenance(result);
    return result;
  };

  const notConverged = (why: string): PlateSimResult => {
    const totalInput = input.load.sources.reduce((s, r) => s + r.power, 0);
    const { result, cyc, poolSource } = forwardAt(
      input, cycleSpec, commandedChargeKg, props, totalInput, Qref, getSeed, onProgress,
    );
    plateSolves++;
    // C-2 (v0.6 review): merge the curated cycle envelope of the input-powers operating point too
    // (D3 called for finish() AND notConverged()). Byte-safe for the goldens — none reach notConverged.
    mergeCuratedCycleWarnings(result.warnings, cyc);
    result.warnings.push({
      code: 'SOLVEFOR_NOT_CONVERGED',
      severity: 'warning',
      message: `solveFor("${label}") could not determine an allowable power (${why}) — solved forward at the input powers instead.`,
    });
    const sfr: SolveForResult = { label, method: 'bisection', solves: plateSolves, converged: false };
    attachLoopReadout(sfr, cyc, poolSource, getSeed);
    result.solveForResult = sfr;
    stampCoupledProvenance(result);
    return result;
  };

  // === STAGE 1 (cycle-only): the loop capacity ceiling x + the turndown floor (D-V6-1) ==========
  // Seed from Q_ref (feasible by construction). If the seed is stale (the cycle does not converge at
  // its own reference load), the cycle is broken — refuse honestly (never bracket from a bad seed).
  if (!(Number.isFinite(Qref) && Qref > 0) || !cycFeasibleAt(Qref)) {
    return notConverged('the attached cycle does not converge at its reference load');
  }
  const { x, bounded } = loopCapacity(cycFeasibleAt, Qref);
  const tf = turndownFloorOf(cycFeasibleAt, Qref);
  const capacity = bounded ? x : undefined; // absent when the loop is generous to the search cap
  const xDes = x - sumOthers; // the max designated power the loop sustains

  // === STAGE 2 (plate): the junction/burnout bound y, ANCHORED at x (D-V6-1) ====================
  // The background sources alone meet/exceed the loop capacity ⇒ no room for the designated source.
  if (xDes <= 0) {
    return finish(0, true, {
      code: 'SOLVEFOR_LIMIT_UNREACHABLE',
      severity: 'warning',
      message:
        `solveFor("${label}"): the attached cycle has no sub-critical operating point even at zero ` +
        `designated power (the other sources alone exceed the loop capacity) — the allowable power is 0 W.`,
    }, 'loop', capacity, tf);
  }

  // Evaluate the plate at the loop ceiling pool(x). If the die holds temp there, the LOOP binds.
  const cCeil = evaluate(xDes);
  if (plateDegenerate(cCeil)) return notConverged(`the probe at the loop ceiling ${xDes.toFixed(1)} W is not finite`);
  if (acceptFeasible(cCeil)) {
    return finish(xDes, true, undefined, 'loop', capacity, tf);
  }

  // The plate is infeasible at the ceiling ⇒ junction/chf binds BELOW it. Confirm the lowest
  // cycle-convergent designated power is plate-feasible (else even the min sustainable load overheats).
  const loDes = Math.max(0, tf - sumOthers);
  const cLo = evaluate(loDes);
  if (plateDegenerate(cLo)) return notConverged(`the probe at ${loDes.toFixed(3)} W is not finite`);
  if (!acceptFeasible(cLo)) {
    return finish(loDes, true, {
      code: 'SOLVEFOR_LIMIT_UNREACHABLE',
      severity: 'warning',
      message:
        `solveFor("${label}"): even the minimum sustainable load keeps the junction above its limit — ` +
        `no feasible power exists; the allowable power is the minimum sustainable load.`,
    }, classify(cLo), capacity, tf);
  }

  // Bracket UP from rect.power, capped at the loop ceiling xDes (so the LOOP-bound case costs ~2 plate
  // solves and the junction/chf-bound case is a normal plate bisection). feasible(lo), search for hi.
  let lo = loDes;
  let hi = Math.min(rect.power > 0 ? rect.power : SOLVEFOR_DEFAULT_HI_W, xDes);
  if (hi <= lo) hi = xDes;
  let th = evaluate(hi);
  if (plateDegenerate(th)) return notConverged(`the probe at ${hi.toFixed(1)} W is not finite`);
  while (bracketFeasible(th) && hi < xDes) {
    lo = hi;
    hi = Math.min(hi * 2, xDes);
    th = evaluate(hi);
    if (plateDegenerate(th)) return notConverged(`the probe at ${hi.toFixed(1)} W is not finite`);
  }
  if (bracketFeasible(th)) {
    // Feasible all the way up to the loop ceiling xDes — the LOOP binds (equivalently, the ceiling
    // check above should have caught it; this covers the bracket reaching xDes from below).
    return finish(hi, true, undefined, 'loop', capacity, tf);
  }
  // Bracketed: feasible(lo), infeasible(hi ≤ xDes). Retain the infeasible upper bracket to classify.
  let hiC = th;
  let iter = 0;
  const width = (): number => Math.max(SOLVEFOR_INTERVAL_REL * hi, SOLVEFOR_INTERVAL_ABS_W);
  while (hi - lo > width() && iter < SOLVEFOR_MAX_BISECTIONS) {
    const mid = 0.5 * (lo + hi);
    const tm = evaluate(mid);
    if (plateDegenerate(tm)) return notConverged(`the probe at ${mid.toFixed(3)} W is not finite`);
    if (acceptFeasible(tm)) {
      lo = mid;
    } else {
      hi = mid;
      hiC = tm;
    }
    iter++;
  }
  if (hi - lo > width()) {
    return finish(lo, false, {
      code: 'SOLVEFOR_NOT_CONVERGED',
      severity: 'warning',
      message: `solveFor("${label}"): the bisection iteration cap was reached; the reported allowable power is the best feasible iterate.`,
    }, classify(hiC), capacity, tf);
  }
  // P* = lo, the FEASIBLE side: the returned solve satisfies the cycle feasibility, the junction limit,
  // and the pool CHF bound. The plate (junction/chf) binds below the loop ceiling.
  return finish(lo, true, undefined, classify(hiC), capacity, tf);
}

/**
 * Stage-1 loop capacity ceiling x (D-V6-1). Seed feasible; bracket UPWARD to the pin, then bisect on
 * the BOOLEAN cycleFeasible predicate. `bounded` false ⇒ the loop is feasible even at the search cap
 * (generous beyond the range) ⇒ capacity is not reported.
 *
 * PRECONDITION (v0.6 review NOTE-3): cycleFeasible is MONOTONE on the seed's feasible interval [tf, x]
 * — feasible from the turndown floor up to the capacity, infeasible outside. The LOOSE-rejection in
 * cycleFeasible assumes no LOOSE "island" strictly interior to [tf, x] (a load band where the residual
 * drifts into [SOLVE_TOL, OK_RESIDUAL) and back). Such an island would read as an interior infeasible
 * pocket and the upward-seeded bisection could latch its lower edge as capacity. Not observed for the
 * reference rigs (inspect-cycle-lowload C2: the interior is monotone, hole-free, residual mostly
 * < 1e-9); and excluding a load the solver cannot cleanly resolve is defensible — that band is
 * non-reproducible anyway.
 */
function loopCapacity(cycFeasibleAt: (Q: number) => boolean, Qref: number): { x: number; bounded: boolean } {
  let lo = Qref; // feasible (precondition)
  let hi = Math.min(Qref * 2, SOLVEFOR_POWER_CAP_W);
  let hiFeas = cycFeasibleAt(hi);
  while (hiFeas && hi < SOLVEFOR_POWER_CAP_W) {
    lo = hi;
    hi = Math.min(hi * 2, SOLVEFOR_POWER_CAP_W);
    hiFeas = cycFeasibleAt(hi);
  }
  if (hiFeas) return { x: SOLVEFOR_POWER_CAP_W, bounded: false };
  while (hi - lo > STAGE1_ABS_W) {
    const mid = 0.5 * (lo + hi);
    if (cycFeasibleAt(mid)) lo = mid;
    else hi = mid;
  }
  return { x: lo, bounded: true }; // lo = feasible side
}

/**
 * Stage-1 turndown floor (D-V6-1) — the lower edge of the feasible cycle interval. Symmetric downward
 * expansion from Q_ref by halving, then bisection on the SAME cycleFeasible predicate. Returns the
 * feasible side (a safe upper estimate of the minimum sustainable load). A NUMERIC solver limit.
 */
function turndownFloorOf(cycFeasibleAt: (Q: number) => boolean, Qref: number): number {
  let hi = Qref; // feasible (precondition) — the upper side going down
  let lo = Qref * 0.5;
  let loFeas = cycFeasibleAt(lo);
  while (loFeas && lo > STAGE1_ABS_W) {
    hi = lo;
    lo = lo * 0.5;
    loFeas = cycFeasibleAt(lo);
  }
  if (loFeas) return lo; // still feasible down to the resolution — the floor is at/below it
  while (hi - lo > STAGE1_ABS_W) {
    const mid = 0.5 * (lo + hi);
    if (cycFeasibleAt(mid)) hi = mid;
    else lo = mid;
  }
  return hi; // hi = feasible side = the floor
}

/**
 * One forward solve at an imposed cold-loop load: solve the cycle at `Qtotal`, choose the pool, build
 * its SatTable, and run the forward E4 plate solve. When `index`/`Qdes` are given the designated
 * source is set to `Qdes`; otherwise the input powers ride through (the bad-source / not-converged
 * fallbacks). Returns the plate result, the cycle result (for the loop readout), and the pool used.
 *
 * Pool choice: the solved/pinned cold loop when the cycle yields one AND (the cycle is feasible OR
 * Q_total ≥ Q_ref — the loop pin at/above the reference is a genuine operating point); otherwise the
 * reference (seed) pool. A table is ALWAYS built for the pool actually used — a present flooded spec is
 * never paired with a null table (FLOODED_TABLE_MISSING is unreachable from the coupled path).
 */
function forwardAt(
  input: PlateSimInput,
  cycleSpec: SystemSpec,
  commandedChargeKg: number | undefined,
  props: PropsAPI,
  Qtotal: number,
  Qref: number,
  getSeed: () => SeedPool,
  onProgress?: (pct: number | null, note: string) => void,
  index?: number,
  Qdes?: number,
): { result: PlateSimResult; cyc: SystemResult; poolSource: 'loop' | 'seed' } {
  const cyc = solveSystem(withImposedLoad(cycleSpec, Qtotal), props);
  const cold = cyc.loops[COLD_LOOP_INDEX];
  let flooded: FloodedPoolSpec | undefined;
  let table: SatTable | null = null;
  let poolSource: 'loop' | 'seed';
  if (cold && (cycleFeasible(cyc, props) || Qtotal >= Qref)) {
    flooded = floodedFromLoop(cold, commandedChargeKg);
    table = tableFor(props, flooded);
    poolSource = 'loop';
  } else {
    const seed = getSeed();
    flooded = seed.flooded;
    table = seed.table;
    poolSource = 'seed';
  }
  const base = index !== undefined && Qdes !== undefined ? withDesignatedPower(input, index, Qdes) : input;
  const cand: PlateSimInput = flooded ? { ...base, flooded, solveFor: undefined } : { ...base, solveFor: undefined };
  const result = runPlateSimForward(cand, onProgress, table, null, null);
  return { result, cyc, poolSource };
}

/**
 * D-V5-4: stamp the coupled engine version (present-IFF-coupled). On a flooded base that carries no
 * provenance of its own the coupled module CREATES the block; on a base that already stamps provenance
 * (an IHS-lidded flooded plate) the coupled version rides as a sub-field. `coupledEngineVersion` is
 * ALWAYS set on the paths that reach this stamp (the two-stage solve-for paths + the coupled-forward
 * FEASIBLE path + the forward refusal). The bad-source forward path returns UNSTAMPED (harmless,
 * cross-engine-consistent, not golden-reachable).
 */
function stampCoupledProvenance(result: PlateSimResult): void {
  const base: ResultProvenance = result.provenance ?? {
    backend: 'wasm-cpu',
    precision: 'f64',
    deterministic: 'byte',
    engineVersion: COUPLED_ENGINE_VERSION,
    audits: [],
  };
  result.provenance = { ...base, coupledEngineVersion: COUPLED_ENGINE_VERSION };
}
