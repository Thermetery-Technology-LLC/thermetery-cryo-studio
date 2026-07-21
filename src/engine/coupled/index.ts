/**
 * Coupled solve-for-power (v0.5, D-V5-1..4; v0.5.1 turndown fix, D-V5.1-1..3). The plate-local
 * solve-for (runPlateSim) bisects the designated source's power against a FIXED pool state; that is
 * honest about the die + the plate's own dryout (D-V4-8), but silent about the attached
 * vapor-compression cycle's capacity — the 1hp/1hp R404A/R1150 cascade rig cannot absorb kilowatts
 * at −69.8 °C even though the die is far under its junction limit. This module closes that gap for a
 * From-cycle flooded pool: it re-solves the CYCLE at each candidate load, so the reported allowable
 * is the LOOP-limited one, and adds a new `'loop'` binding constraint + a loop readout block.
 *
 * Per-candidate pipeline (D-V5-3): Q_total = Q_des + Σ others → solve the cycle at
 * {imposedLoad, Q_total, flooded} → feasibility oracle (cyc.ok ∧ !CASCADE_DT_INVERTED ∧ !anyPcPinned)
 * → map the solved cold loop to a flooded spec exactly like selectEffectiveFloodedSpec fromCycle →
 * buildSatTable [0.4·Pe, 1.6·Pe], 128, 'eos' exactly like prepareFloodedRun → runPlateSimForward →
 * Tj + CHF feasibility. The bracket + bisection reuse the SAME SOLVEFOR_* numeric policy the
 * plate-local orchestrator uses (single-sourced from plate/index.ts). bindingConstraint priority at
 * the final infeasible upper bracket: loop → junction → chf.
 *
 * v0.5.1 (D-V5.1): cycle feasibility in load is an INTERVAL [turndown, capacity], not [0, capacity].
 * A cycle failure at Q_total < Q_ref (the reference load the seed cycle converged at,
 * cycleSpec.loops[coldIdx].evaporator.Q) is TURNDOWN, not a capacity bound — the loop is treated as
 * FEASIBLE and the plate probe runs against the reference (seed) pool state (conservative: the
 * reference-load pool is WARMER than a true part-load pool, so the die's cooling is understated). A
 * cycle failure at Q_total ≥ Q_ref stays a genuine capacity bound ('loop'). This restores a monotone
 * feasible set [0, Q*] and eliminates the sole-source false-'loop'-at-zero bug. The decoration solve
 * always builds a table for whatever pool it uses ⇒ FLOODED_TABLE_MISSING is unreachable here.
 *
 * Layering: this is a SIBLING engine module (not under plate/), so it may import BOTH plate/ and
 * cycle/. Props are a parameter (the worker owns props). Deterministic: no wall clock, no randomness
 * (the determinism guard scans this dir, D-V5-6).
 */
import type {
  BindingConstraint,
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

/** Arguments for the coupled solve-for-power run (D-V5-1). */
export interface CoupledPlateArgs {
  /** A floodedPool PlateSimInput carrying `solveFor` + `load`. `input.flooded` is only a SEED — it
   *  is overridden per candidate from the re-solved cycle's cold loop. When present it also serves
   *  as the reference (turndown) pool snapshot (D-V5.1-1). */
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

function hasCode(cyc: SystemResult, code: string): boolean {
  return cyc.warnings.some((w) => w.code === code);
}

/** anyPcPinned is the AUTHORITATIVE monotone boundary: any loop with Pc ≥ 0.95·Pcrit·(1 − PIN_TOL). */
function anyPcPinned(cyc: SystemResult, props: PropsAPI): boolean {
  return cyc.loops.some((loop) => loop.Pc >= PC_CEILING_FRACTION * props.Pcrit(loop.refrigerant) * (1 - PIN_TOL));
}

/** cycleFeasible: raw `ok` is the least monotone signal (a backstop only); NEAR_CRITICAL_COND is
 *  deliberately NOT a gate (it is a soft 0.9·Pcrit precursor). */
function cycleFeasible(cyc: SystemResult, props: PropsAPI): boolean {
  return cyc.ok && !hasCode(cyc, 'CASCADE_DT_INVERTED') && !anyPcPinned(cyc, props);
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
 * Q_ref + the reference solve (D-V5.1-1; MAJOR-1 v0.5.1 review). Q_ref is the reference load the seed
 * cycle converged at — the load the user last solved. The seed cycle converged at Q_ref by
 * construction, so Q_ref ≥ the loop's turndown floor and rising-load monotonicity ⇒ every cycle
 * failure above Q_ref is a genuine pin.
 *
 * Two cold-loop absorber kinds reach the coupled route (selectEffectiveFloodedSpec binds the
 * From-cycle pool to loops[0].Pe regardless of absorber kind, plateInput.ts):
 *  - imposedLoad (a COLD-PLATE node, compile.ts): Q_ref = the imposed evaporator Q (exact, no solve).
 *  - thermal / UA (an EVAPORATOR node, compile.ts): the load is NOT in the spec — solve the cycle
 *    AS-GIVEN once and read the SOLVED cold-loop heat (loops[0].Qevap) as Q_ref; that same solve's
 *    cold loop is the reference pool (returned so makeSeedPool reuses it — no second solve). Before
 *    this fix referenceLoad returned 0 for thermal, which collapsed the turndown interval to exactly
 *    Q_total==0 AND (via the old Q_ref>0 seed gate) voided the CLI seed-pool reconstruction, so a
 *    sole-source thermal rig on raw --plate-coupled re-leaked the original 0-W + FLOODED_TABLE_MISSING
 *    defects.
 */
function resolveReference(cycleSpec: SystemSpec, props: PropsAPI): { Qref: number; referenceSolve?: SystemResult } {
  const ev = cycleSpec.loops[COLD_LOOP_INDEX]?.evaporator;
  if (ev && ev.mode === 'imposedLoad' && Number.isFinite(ev.Q)) return { Qref: ev.Q };
  const referenceSolve = solveSystem(cycleSpec, props); // as-given: the thermal evaporator sets the load
  const cold = referenceSolve.loops[COLD_LOOP_INDEX];
  const Qref = cold && Number.isFinite(cold.Qevap) ? cold.Qevap : 0;
  return { Qref, referenceSolve };
}

/** The reference (seed) pool used for turndown-region probes + the empty-loops decoration fallback. */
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
 * loop — equivalently the reference-load pool. Both are WARMER than a true part-load pool ⇒ using it at
 * part load is physically conservative. Deterministic: a single cycle solve at Q_ref + one table build.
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
        // Reconstruct the reference pool when the caller did not snapshot one (the CLI/native-direct
        // path). Thermal: reuse the as-given reference solve (MAJOR-1 — NO Q_ref>0 gate, so a thermal
        // loop whose Q_ref is a solved load still reconstructs). imposedLoad: solve the cycle at Q_ref,
        // matching the per-candidate imposedLoad solves.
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
 * (cycleConverged = cyc.ok). `poolSource === 'seed'`: the final load fell in the loop's turndown
 * region (the cycle has no converged operating point there) ⇒ the plate used the reference pool, so
 * report that pool with cycleConverged=false (the MINOR-1 presenter suppresses the pool rows and tones
 * the residual as a warning when !cycleConverged — the honest non-converged tell).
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

/**
 * Coupled solve-for-power: the public entry (D-V5-1). Returns the forward E4 solve AT the
 * loop-limited allowable power, with a post-assigned solveForResult whose bindingConstraint may be
 * 'loop' and which carries the loop readout block. Probe solves run with NO progress; only the final
 * forward solve reports progress.
 */
export function runCoupledPlateSim(
  args: CoupledPlateArgs,
  props: PropsAPI,
  onProgress?: (pct: number | null, note: string) => void,
): PlateSimResult {
  const { input, cycleSpec, commandedChargeKg } = args;
  const spec = input.solveFor;

  // --- Q_ref + the reference (seed) pool, established up front (independent of the designation) ----
  const { Qref, referenceSolve } = resolveReference(cycleSpec, props);
  const getSeed = makeSeedPool(input, cycleSpec, commandedChargeKg, props, Qref, referenceSolve);

  // --- designation validation: the label must match EXACTLY ONE source (mirror runPlateSim) -----
  const matches: number[] = [];
  input.load.sources.forEach((r, i) => {
    if (spec && r.label === spec.label) matches.push(i);
  });
  if (!spec || matches.length !== 1 || !Number.isFinite(spec.maxJunctionTemp)) {
    // Degenerate designation: forward-solve at the input powers through a cycle-derived pool, with
    // SOLVEFOR_BAD_SOURCE — the plate-local runPlateSim's bad-source shape (no solveForResult).
    const totalInput = input.load.sources.reduce((s, r) => s + r.power, 0);
    const result = forwardAt(input, cycleSpec, commandedChargeKg, props, totalInput, Qref, getSeed, onProgress).result;
    result.warnings.push({
      code: 'SOLVEFOR_BAD_SOURCE',
      severity: 'critical',
      message:
        spec && !Number.isFinite(spec.maxJunctionTemp)
          ? `solveFor is invalid: maxJunctionTemp (${spec?.maxJunctionTemp} K) must be finite — solved forward at the input powers instead.`
          : `solveFor label "${spec?.label ?? '(none)'}" matches ${matches.length} heat sources (must match exactly one) — solved forward at the input powers instead.`,
    });
    return result;
  }
  const index = matches[0];
  const rect = input.load.sources[index];
  const Tlimit = spec.maxJunctionTemp;
  const label = spec.label;
  // Only the designated source varies; Q_total(Q_des) = Q_des + Σ others (D-V5-2 multi-source).
  const sumOthers = input.load.sources.reduce((s, r, i) => (i === index ? s : s + r.power), 0);

  // Solve the cycle at an imposed cold-loop load (flooded evaporator exit).
  const solveCycleAt = (Qtotal: number): SystemResult => solveSystem(withImposedLoad(cycleSpec, Qtotal), props);

  // A candidate: the cycle result at Q_total, and — IFF the loop was feasible (converged, OR turndown
  // below Q_ref) — the plate probe. `turndown` ⇒ the probe used the reference (seed) pool (D-V5.1-1).
  interface Candidate {
    loopFeasible: boolean;
    turndown: boolean;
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
      return { loopFeasible: true, turndown: false, Tj, over, cyc };
    }
    // Cycle failed. Below Q_ref (or at Q_total == 0) this is TURNDOWN, not a capacity bound — the loop
    // is FEASIBLE; probe the plate against the conservative reference (seed) pool (D-V5.1-1).
    if (Qtotal <= 0 || Qtotal < Qref) {
      const seed = getSeed();
      if (seed.flooded && seed.table) {
        const { Tj, over } = probePlate(Qdes, seed.flooded, seed.table);
        return { loopFeasible: true, turndown: true, Tj, over, cyc };
      }
    }
    // Genuine capacity bound (Q_total ≥ Q_ref), or turndown with no resolvable seed pool.
    return { loopFeasible: false, turndown: false, Tj: Number.NaN, over: false, cyc };
  };

  // feasible(Q_des) = loopFeasible ∧ (Tj ≤ L) ∧ !over. Two boundaries (mirror runPlateSim): bracketing
  // is strict (Tj < L), bisection accepts the ≤ L boundary.
  const bracketFeasible = (c: Candidate): boolean => c.loopFeasible && c.Tj < Tlimit && !c.over;
  const acceptFeasible = (c: Candidate): boolean => c.loopFeasible && c.Tj <= Tlimit && !c.over;
  // A GENUINE plate degeneracy: the loop was feasible but the plate probe returned a non-finite
  // objective (dropped/excluded designated rect / failed forward solve). NOT the loop-infeasible
  // bracket (where Tj is NaN because no plate solve ran).
  const plateDegenerate = (c: Candidate): boolean => c.loopFeasible && !Number.isFinite(c.Tj);
  // bindingConstraint at the final infeasible upper bracket: loop → junction → chf (D-V5-3).
  const classify = (hi: Candidate): BindingConstraint =>
    !hi.loopFeasible ? 'loop' : hi.Tj > Tlimit ? 'junction' : 'chf';

  // Final verification solve at `power` — the RETURNED result (with progress). Re-solves the cycle at
  // the allowable Q_total to attach the loop readout, appends SOLVEFOR_LOOP_LIMITED when binding is
  // 'loop', and stamps the coupled provenance.
  const finish = (
    power: number,
    converged: boolean,
    extra: SimWarning | undefined,
    binding: BindingConstraint,
  ): PlateSimResult => {
    const { result, cyc, poolSource } = forwardAt(
      input, cycleSpec, commandedChargeKg, props, power + sumOthers, Qref, getSeed, onProgress, index, power,
    );
    plateSolves++;
    const achieved = measureJunction(result, rect);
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

  // --- shared leading probe at Q_des = 0 --------------------------------------------------------
  const t0 = evaluate(0);
  // Infeasible-at-zero: the cycle has no sub-critical operating point even at Σ others alone — AND that
  // is a genuine capacity bound (Q_total = Σ others ≥ Q_ref), so the other sources really do exceed the
  // loop capacity ⇒ allowable 0, binding 'loop' (D-V5-2 / D-V5.1-2). A sole-source rig (Σ others = 0 ⇒
  // Q_total = 0 < Q_ref) is TURNDOWN and never reaches here — it is loopFeasible at zero.
  if (!t0.loopFeasible) {
    return finish(0, true, {
      code: 'SOLVEFOR_LIMIT_UNREACHABLE',
      severity: 'warning',
      message:
        `solveFor("${label}"): the attached cycle has no sub-critical operating point even at zero ` +
        `designated power (the other sources alone exceed the loop capacity) — the allowable power is 0 W.`,
    }, 'loop');
  }
  if (plateDegenerate(t0)) return notConverged('the zero-power junction temperature is not finite');
  // Loop feasible at zero, but the junction limit is already below the zero-power junction temp ⇒
  // no positive power satisfies it; the junction binds (mirror runPlateSim's unreachable).
  if (t0.Tj > Tlimit) {
    return finish(0, true, {
      code: 'SOLVEFOR_LIMIT_UNREACHABLE',
      severity: 'warning',
      message:
        `solveFor("${label}"): the junction limit ${Tlimit.toFixed(2)} K is below the zero-power ` +
        `junction temperature ${t0.Tj.toFixed(2)} K — no positive power satisfies it; the allowable power is 0 W.`,
    }, 'junction');
  }

  // --- deterministic bracket + bisection over Q_des (reusing the SOLVEFOR_* policy) --------------
  let lo = 0; // invariant once loFeasible: feasible(lo)
  let loFeasible = !t0.over; // loopFeasible(0) ∧ Tj(0) ≤ Tlimit already established; feasible iff !over
  let hi = Math.min(rect.power > 0 ? rect.power : SOLVEFOR_DEFAULT_HI_W, SOLVEFOR_POWER_CAP_W);
  let th = evaluate(hi);
  if (plateDegenerate(th)) return notConverged(`the probe at ${hi.toFixed(1)} W is not finite`);
  while (bracketFeasible(th) && hi < SOLVEFOR_POWER_CAP_W) {
    lo = hi;
    loFeasible = true;
    hi = Math.min(hi * 2, SOLVEFOR_POWER_CAP_W);
    th = evaluate(hi);
    if (plateDegenerate(th)) return notConverged(`the probe at ${hi.toFixed(1)} W is not finite`);
  }
  if (bracketFeasible(th)) {
    // Feasible even at the 1e6 W cap: report the cap as a LOWER BOUND, not converged. (Unreachable for
    // a real loop, which caps far below.) Nothing bound within range — the junction was the target.
    return finish(hi, false, {
      code: 'SOLVEFOR_NOT_CONVERGED',
      severity: 'warning',
      message:
        `solveFor("${label}"): the junction limit is not reached even at the ` +
        `${SOLVEFOR_POWER_CAP_W.toExponential(0)} W bracketing cap — the reported allowable power is a lower bound.`,
    }, 'junction');
  }
  // Bracketed: feasible(lo), infeasible(hi). Retain the infeasible upper bracket for the classification.
  let hiC = th;
  let iter = 0;
  const width = (): number => Math.max(SOLVEFOR_INTERVAL_REL * hi, SOLVEFOR_INTERVAL_ABS_W);
  while (hi - lo > width() && iter < SOLVEFOR_MAX_BISECTIONS) {
    const mid = 0.5 * (lo + hi);
    const tm = evaluate(mid);
    if (plateDegenerate(tm)) return notConverged(`the probe at ${mid.toFixed(3)} W is not finite`);
    if (acceptFeasible(tm)) {
      lo = mid;
      loFeasible = true;
    } else {
      hi = mid;
      hiC = tm;
    }
    iter++;
  }
  if (!loFeasible) {
    // No probed power above 0 W was ever feasible — the allowable power is 0, the infimum answer.
    return finish(0, true, {
      code: 'SOLVEFOR_LIMIT_UNREACHABLE',
      severity: 'warning',
      message:
        `solveFor("${label}"): no probed power above 0 W keeps the run feasible — the allowable power is 0 W.`,
    }, classify(hiC));
  }
  if (hi - lo > width()) {
    return finish(lo, false, {
      code: 'SOLVEFOR_NOT_CONVERGED',
      severity: 'warning',
      message: `solveFor("${label}"): the bisection iteration cap was reached; the reported allowable power is the best feasible iterate.`,
    }, classify(hiC));
  }
  // P* = lo, the FEASIBLE side: the returned solve satisfies the cycle feasibility, the junction limit,
  // and the pool CHF bound.
  return finish(lo, true, undefined, classify(hiC));
}

/**
 * One forward solve at an imposed cold-loop load: solve the cycle at `Qtotal`, choose the pool, build
 * its SatTable, and run the forward E4 plate solve. When `index`/`Qdes` are given the designated
 * source is set to `Qdes` (the plate load then matches Q_total); otherwise the input powers ride
 * through (the bad-source / not-converged fallbacks). Returns the plate result, the cycle result (for
 * the loop readout), and which pool it used.
 *
 * Pool choice (D-V5.1-3): the solved/pinned cold loop when the cycle yields one AND (the cycle is
 * feasible OR Q_total ≥ Q_ref — the byte-frozen pre-v0.5.1 path, which also covers the pinned
 * infeasible-at-zero decoration); otherwise the reference (seed) pool. A table is ALWAYS built for the
 * pool actually used — a present flooded spec is never paired with a null table, so the coupled path
 * can never surface FLOODED_TABLE_MISSING (v0.5.1 defect 2).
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
    // Turndown (Q_total < Q_ref) or empty loops (Q_total == 0 ⇒ INVALID_SPEC): the reference pool.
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
 * provenance of its own the coupled module CREATES the block; on a base that already stamps
 * provenance (an IHS-lidded flooded plate) the coupled version rides as a sub-field. RECORDED
 * deviation from the tec/ihs standalone precedent: `coupledEngineVersion` is ALWAYS set (a uniform
 * present-IFF-coupled marker), even on the created standalone block — cleaner for the contract, and
 * both keys are recognized by caseRunner.currentProvenanceVersions.
 * NOTE-4 (v0.5 review): "always" is scoped to the solve-for paths that reach this stamp — the
 * degenerate SOLVEFOR_BAD_SOURCE forward path (above) returns UNSTAMPED. That is harmless, consistent
 * cross-engine (native coupled.cpp does the same), and not golden-reachable (every golden designates a
 * valid source), so the marker is present-IFF (coupled AND a valid designation solved).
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
