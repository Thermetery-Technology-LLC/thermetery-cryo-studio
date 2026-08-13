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
 * v0.7 PROBE-EFFICIENCY change set (no physics, no feasibility PREDICATE touched — every change is a
 * deterministic pure function of the input, and each is documented at its site):
 *   1. Stage-2 HYBRID SECANT probe selection (this module only — the plate-local solve-for in
 *      plate/index.ts keeps its pure midpoint). The bracketing phase, the feasibility predicates, the
 *      width() exit and the bisection cap are IDENTICAL; only the next probe point changes.
 *   1b. Stage-2 Tj-RESOLUTION EXIT (amendment): a SECOND termination condition beside width() — a
 *      junction-bound bracket is done once its Tj SPAN is inside the flooded closure's own 0.05 K wall
 *      tolerance (STAGE2_TJ_RESOLUTION_K). This is the fix for 1×4: the plate warm start changes which
 *      Picard iterate clears that tolerance, so Tj(Q_des) is non-monotone at ~2e-3 K, while width()
 *      alone asks the bracket to close ~50× BELOW the closure's resolution — the secant then has no
 *      usable slope and clamps to its guard band. Measured on the junction rig: 21 probes → 5.
 *   2. Stage-1 RELATIVE capacity tolerance (0.05 % of the ceiling, floored at the old 0.5 W).
 *   3. (WITHDRAWN — measured pessimization.) Cycle warm-start seeding was wired here and then unwired;
 *      the `solveSystem` seed seam survives, unused by this module. See makeRunCache's note.
 *   4. Plate CROSS-CANDIDATE warm start: each candidate's flooded solve starts from the previous
 *      candidate's temperature field (types.ts PlateWarmStart) — the plate solves dominate the budget.
 *   5. Sat-table BUCKET CACHE: one table per (refrigerant, 2 % ln-P bucket) instead of one per
 *      candidate, built at the bucket's canonical pressure.
 * 4–5 are pure work-avoidance whose ACCEPTANCE tests are untouched; 1/1b/2 move where the search LANDS
 * (always on the feasible side, always inside the model's own resolution), which is why
 * COUPLED_ENGINE_VERSION bumps to coupled-0.7.0 and the 5 coupled goldens regenerate. The other 38
 * goldens are frozen: the two new optional seams (cycle `seed`, plate `warmStart`) are byte-identical
 * when absent, and no non-coupled caller passes either.
 *
 * v0.7.2 — the 2026-08-12 ADVERSARIAL-REVIEW REMEDIATION (two changes in THIS module, both
 * result-moving, hence the version bump + golden regen; see version.ts for the full nine-finding list):
 *   A. finish/probe IDENTITY (`loField`): the final verification solve now warm-starts from the field
 *      that was INPUT to the probe which established the accepted `lo`, not from whatever the LAST
 *      probe left behind. Pre-v0.7 probe and finish were bit-identical solves, so `achieved` was
 *      byte-equal to `loTj ≤ Tlimit` by construction; the cross-candidate warm start (item 4) broke
 *      that identity and let a junction-bound landing publish achievedJunctionTemp ABOVE the limit with
 *      converged:true and no warning. Restoring the input field restores the identity exactly.
 *   B. tjResolved's CHF guard (`hiC.over`): the Tj-resolution exit (item 1b) documented that it
 *      "cannot be reached on a CHF- or loop-bound bracket" but only tested hiTj — an upper endpoint
 *      infeasible on BOTH CHF and junction slipped through, abandoning a well-resolved CHF boundary
 *      and mislabelling the binding as 'junction'. The exit now tests `over` explicitly.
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
import { makeCachedProps } from '../cycle/propsCache';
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
/** Stage-1 (cycle-only) bisection tolerance FLOOR, W (D-V6-1: the feasibility boundary is < 0.1 W
 *  sharp, so 0.5 W is already at the physical resolution of the model). It is the sole tolerance for
 *  the turndown floor (a small number — a few watts on the reference rigs — where an absolute 0.5 W is
 *  already ~20 % relative, and a relative rule would resolve it far past any physical meaning). */
const STAGE1_ABS_W = 0.5;
/** Stage-1 CAPACITY bisection tolerance, RELATIVE to the ceiling (v0.7): width ≤ max(0.5 W, 5e-4·hi).
 *  WHY relative: the capacity ceiling spans three decades across the reference rigs (≈329 W cascade,
 *  ≈4799 W loop-generous single-stage), so a fixed 0.5 W spends log2(hi/0.5) bisections — 13 on the
 *  cascade, 14 on the single-stage — to resolve a number reported to 0.1 W and consumed as a search
 *  bound. 0.05 % of the ceiling is ≈0.16 W at 329 W and ≈2.4 W at 4799 W: still far finer than the
 *  ≈1 W band the coupled tests assert, and it saves ~3–4 cycle solves per stage-1 run. Deterministic:
 *  a fixed constant times the current bracket top — no adaptivity, no history. */
const STAGE1_CAPACITY_REL = 5e-4;
/** SatTable bucket width as a PRESSURE RATIO (v0.7 bucket cache): consecutive bucket canonical
 *  pressures differ by 2 %, so a candidate sits at most 1 % from its bucket's canonical pressure. */
const SATTABLE_BUCKET_RATIO = 1.02;
/** ln of the bucket ratio — the bucket key is round(ln P / this). Module-level so the divisor is one
 *  fixed value for the whole process (a deterministic pure constant, evaluated once). */
const SATTABLE_BUCKET_LN = Math.log(SATTABLE_BUCKET_RATIO);
/** Stage-2 secant guard band, as a fraction of the current bracket width (v0.7). The proposed secant
 *  point is clamped into [lo + f·(hi−lo), hi − f·(hi−lo)] so EVERY probe shrinks the bracket by at
 *  least this fraction — the property a pure secant iteration lacks and the reason it can stall. */
const SECANT_GUARD_FRACTION = 0.1;
/**
 * Stage-2 junction-temperature RESOLUTION, K — the second stage-2 termination condition (v0.7
 * amendment 1). MIRRORS the flooded closure's wall-field tolerance W_TOL_K (plate/flooded/index.ts):
 * that Picard loop accepts an iterate once the wall field moves less than 0.05 K, so 0.05 K is the
 * finest Tj distinction the pool solve actually resolves.
 *
 * WHY a Tj-side exit exists at all: the pre-existing width() rule is a POWER tolerance
 * (SOLVEFOR_INTERVAL_REL·hi = 1e-4 relative). On a rig whose junction slope is ≈0.25 K/W that asks the
 * bracket to close to ≈1e-3 K in Tj — about 50× BELOW the 0.05 K the closure resolves. Every probe
 * spent under that floor is bisecting noise, not physics: the measured Tj(Q_des) of the coupled search
 * is non-monotone at the ~2e-3 K level (the cross-candidate warm start changes WHICH Picard iterate
 * clears W_TOL_K, so the accepted field — and its Tj — varies inside the closure's own tolerance).
 * That noise is what starved the secant of a usable slope and drove it into the guard band; capping the
 * search at the resolution floor removes the starved regime instead of tolerating it. Once the Tj SPAN
 * across the bracket is inside 0.05 K, both endpoints are the same operating point as far as the pool
 * solve can tell, and `lo` — the FEASIBLE side — is the honest answer.
 *
 * DETERMINISM: a fixed constant compared against two already-computed probe values. It cannot be
 * reached on a CHF- or loop-bound bracket — the guard tests hi's CHF flag (`hiC.over`) EXPLICITLY and
 * requires hi's infeasibility to be the junction (finite Tj > Tlimit) — so it never short-circuits a
 * bound whose signal is not Tj. (Testing hiTj alone left the both-infeasible endpoint open; v0.7.2
 * remediation B.)
 */
const STAGE2_TJ_RESOLUTION_K = 0.05;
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

/** Build the SatTable at a pool pressure — [0.4·P, 1.6·P], 128, 'eos' (prepareFloodedRun). */
function buildTableAt(props: PropsAPI, refrigerant: string, pressure: number): SatTable | null {
  return (
    buildSatTable(
      props,
      refrigerant,
      SATTABLE_LO_FACTOR * pressure,
      SATTABLE_HI_FACTOR * pressure,
      SATTABLE_KNOTS,
      'eos',
    ).table ?? null
  );
}

/**
 * Run-scoped cache shared by every solve of ONE coupled run (v0.7 item 5), plus the single funnel every
 * cycle solve of the run goes through:
 *
 *  - `cycleAt(Qtotal)`: the imposed-load cycle solve. SEEDLESS — see the note below.
 *  - `table(flooded)`: the SatTable, cached per (refrigerant, 2 % ln-P bucket) instead of rebuilt per
 *    candidate — ~19 128-knot EOS table builds collapse to a handful.
 *
 * NOT SEEDED (v0.7 amendment 2, measured): `solveSystem` grew an optional warm-start `seed` in this same
 * change set (cycle/seed.ts) and this search was its first consumer — every probe seeded from the nearest
 * already-solved Q_total. It was UNWIRED after measurement: the run-scoped props memo below already makes
 * the cold pre-sweeps nearly free, because the coordinate sweep evaluates a FIXED 9-point grid over the
 * pressure box that is identical for all ~30 stage-1 solves (cache hits from the second solve onward),
 * and the cold Newton trajectories all start from that same shaped point and largely repeat too. Seeding
 * deliberately starts each probe somewhere new, so it traded that cached work for fresh CoolProp misses —
 * 10–25 % SLOWER on the four stage-1-dominated reference rigs, and byte-neutral on all five. The seam is
 * kept (tested, zero-cost when the parameter is absent) for a later speculative-evaluation lane; do not
 * re-wire it here without re-measuring against the props memo.
 *
 * DETERMINISM: a cached table is bit-equal to the table any other candidate in its bucket would have
 * built, because it is keyed on the bucket's CANONICAL pressure, never on the candidate's own.
 */
interface RunCache {
  /** Cycle solve at an imposed cold-loop load (seedless — see the note above). */
  cycleAt(Qtotal: number): SystemResult;
  /** Bucketed SatTable for a pool spec (null cached too — a fluid whose table fails, fails once). */
  table(flooded: FloodedPoolSpec): SatTable | null;
}

function makeRunCache(cycleSpec: SystemSpec, props: PropsAPI): RunCache {
  const tables = new Map<string, SatTable | null>();

  const cycleAt = (Qtotal: number): SystemResult => solveSystem(withImposedLoad(cycleSpec, Qtotal), props);

  const table = (flooded: FloodedPoolSpec): SatTable | null => {
    const P = flooded.pressure;
    // A non-finite / non-positive pressure never reaches the cache: bucketing it is meaningless
    // (ln P is −∞ or NaN), so build at the raw pressure exactly as pre-v0.7 did — buildSatTable owns
    // the refusal and returns null.
    if (!(Number.isFinite(P) && P > 0)) return buildTableAt(props, flooded.refrigerant, P);
    // SIZING (v0.7.2 review, finding 3 — the PIN_TOL-style note this knife-edge is owed). The bucket
    // key is a STEP function of a CONTINUOUS pressure, so unlike PIN_TOL there is no bimodal gap for a
    // tolerance to sit in and no guard band can remove the boundary — it can only be relocated. What
    // is bounded is the STEP itself, and that is why it is accepted rather than engineered away:
    //   * WHY it can flip cross-engine. IEEE 754 does not require correctly-rounded transcendentals,
    //     so V8's Math.log and MSVC/GCC's std::log may differ by ~1 ulp on identical input (as may
    //     the divisor, Math.log(1.02) vs std::log(1.02)); and the input Pe itself already differs
    //     cross-engine by ulps (native CoolProp vs the WASM oracle — coupled_golden_test's own
    //     header). Any solved Pe within that delta of a bucket boundary buckets differently on the
    //     two engines, which is a strictly WIDER trigger surface than an exact half-integer tie.
    //   * HOW BIG the step is. Consecutive buckets are 2 % apart in P, i.e. their 128-knot [0.4, 1.6]
    //     ln-P grids are offset by ln(1.02)/((ln 1.6 − ln 0.4)/127) ≈ 1.81 knots. The pool properties
    //     the flooded solver reads (Tsat and the CHF columns, both at P itself) therefore move by an
    //     interpolation-error-sized amount: ~1e-4 K in Tj — BELOW the flooded closure's own documented
    //     ~2e-3 K cross-candidate Picard noise, and 500× below the STAGE2_TJ_RESOLUTION_K = 0.05 K
    //     floor the stage-2 search terminates on.
    //   * WHY NOT build near-boundary candidates at their own P: that breaks the cache's within-engine
    //     "bit-equal for every candidate in the bucket" invariant, which is what makes the cache legal
    //     at all. Per-engine byte determinism is unaffected either way (one libm per process).
    // Accepted as MEASURE-ZERO: no golden sits on a boundary, and the failure it could cause is a
    // one-off discrete-gate flip, triaged per the coupled_golden CROSS-ENGINE POLICY note.
    const bucket = Math.round(Math.log(P) / SATTABLE_BUCKET_LN);
    const key = `${flooded.refrigerant}|${bucket}`;
    // `has` (not a truthiness test) is what makes a cached NULL a real hit — a fluid whose table
    // build fails must fail ONCE, not once per candidate.
    if (tables.has(key)) return tables.get(key) ?? null;
    // Built at the bucket's CANONICAL pressure, NOT the candidate's: that is what makes one table
    // legitimately serve every candidate in the bucket. The candidate is then at most 1 % from the
    // canonical pressure, so the [0.4, 1.6]× window still brackets it with ≈0.4×/1.58× margins —
    // deeply inside the table's range, nowhere near the edge extrapolation the interpolant guards.
    const built = buildTableAt(props, flooded.refrigerant, Math.pow(SATTABLE_BUCKET_RATIO, bucket));
    tables.set(key, built);
    return built;
  };

  return { cycleAt, table };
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
  run: RunCache,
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
        const ref = referenceSolve ?? (Qref > 0 ? run.cycleAt(Qref) : undefined);
        const cold = ref?.loops[COLD_LOOP_INDEX];
        if (cold && Number.isFinite(cold.Pe)) {
          flooded = floodedFromLoop(cold, commandedChargeKg);
          poolTemp = cold.Te; // dew temperature at Pe — the loop readout convention
        }
      }
      let table: SatTable | null = null;
      if (flooded && Number.isFinite(flooded.pressure)) {
        table = run.table(flooded);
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
  run: RunCache,
  commandedChargeKg: number | undefined,
  props: PropsAPI,
  onProgress?: (pct: number | null, note: string) => void,
): PlateSimResult {
  const Qtotal = input.load.sources.reduce((s, r) => s + r.power, 0);
  // One cycle solve, so there is no seed to warm-start from and no second table to cache — the run
  // cache rides this path only to keep ONE solve/table code path for both modes.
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
  // Feasible: solve the plate against the honest FLOATED pool at the imposed load.
  const flooded = floodedFromLoop(cold, commandedChargeKg);
  const table = run.table(flooded);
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
  // Run-scoped props memo (byte-safe: makeCachedProps is purely functional, exact-float keys).
  // solveSystem re-wraps internally per solve, but THIS wrapper spans the whole two-stage search
  // — the ~48 cycle solves and ~19 table builds of a solve-for overlap heavily in evaluated
  // states (finish() literally re-solves a Qtotal the search already solved), and per-solve
  // caches discard all of it. Shadowing the parameter routes every downstream consumer
  // (solveCycleAt, run.table, resolveReference, makeSeedPool, forwardAt) through one cache.
  props = makeCachedProps(props);
  const { input, cycleSpec, commandedChargeKg } = args;
  const spec = input.solveFor;
  // v0.7 run-scoped cycle FUNNEL + bucketed-sat-table cache (see RunCache): created ONCE per run so
  // every solve of this run, in both modes, shares them. (The funnel is SEEDLESS — item 3's seeding
  // was measured and withdrawn; see makeRunCache's NOT SEEDED note.)
  const run = makeRunCache(cycleSpec, props);

  // --- D-V6-3 coupled-FORWARD mode -------------------------------------------------------------
  if (spec === undefined) {
    return coupledForward(input, run, commandedChargeKg, props, onProgress);
  }

  // v0.7 plate cross-candidate warm start: the LAST plate solve's temperature field, handed to the
  // next one as an initial guess. The coupled module is the sole owner of `input.warmStart` (a
  // runtime-only field no caller supplies), and every plate solve of a run shares one geometry — same
  // mesh, voxel size and ihsBlock — so the field always matches the grid. It is APPROXIMATE by design:
  // `PlateSimResult.T` is Float32Array (the published-rounding contract), widened back to f64 here.
  let warmField: Float64Array | undefined;
  const keepWarm = (result: PlateSimResult): void => {
    // A failed/empty result (refusal shapes carry a zero-length T) leaves the previous field in place
    // rather than clearing it — a guess is never worse for being one candidate stale.
    if (result.T.length > 0) warmField = Float64Array.from(result.T);
  };
  /**
   * v0.7.2 remediation A — the PROBE/FINISH IDENTITY pair (2026-08-12 review, finding 0).
   *
   * `probeField` is the warm start that was handed to the LAST plate probe; `loField` is that same
   * field for the probe which established the currently-accepted feasible point. finish() then
   * re-solves the landing power from `loField`, NOT from the live `warmField`.
   *
   * WHY: everything else about finish's solve already matches the accepting probe — same designated
   * power, same Q_total ⇒ same deterministic cycle solve, same bucket-cached table, same flooded spec,
   * same forward plate call (only the numerically-inert onProgress differs). Before v0.7 that made
   * `achieved` BYTE-EQUAL to the probe's `loTj ≤ Tlimit`, so a junction-bound answer could not
   * self-contradict. Item 4's cross-candidate warm start added one more input to that solve, and
   * keepWarm overwrites it after EVERY probe — so finish was warm-started from whatever the last
   * probe (usually the INFEASIBLE hi-side one) produced. The flooded Picard loop accepts the first
   * iterate inside W_TOL_K = 0.05 K, so a different start can accept a different iterate and shift Tj
   * by ~2e-3 K (this module's own 1×4 measurement) — while the junction-bound landing margin
   * Tlimit − loTj is bounded only by width() = max(1e-4·hi, 1e-4 W), a few mK at a ≈0.25 K/W slope.
   * The published result could therefore read achievedJunctionTemp > maxJunctionTemp with
   * converged:true, bindingConstraint 'junction' and no SOLVEFOR_* tell.
   *
   * Feeding finish the ACCEPTING probe's own input field reproduces that probe bit-for-bit, so
   * achieved == loTj ≤ Tlimit again — the invariant plate/solveFor.test.ts:443 asserts on the
   * plate-local twin, now gated on the coupled route too (coupled.test.ts / coupled_test.cpp).
   * DETERMINISM: both are plain aliases of fields the search already computed — no new state, no
   * history sensitivity, and `undefined` (the run's first probe warm-starts from nothing) is a
   * first-class value here, not a missing one.
   */
  let probeField: Float64Array | undefined;
  let loField: Float64Array | undefined;

  // --- Q_ref + the reference (seed) pool, for the decoration fallbacks + the stage-1 seed --------
  const { Qref, referenceSolve } = resolveReference(cycleSpec, props);
  const getSeed = makeSeedPool(input, run, commandedChargeKg, props, Qref, referenceSolve);

  // --- designation validation: the label must match EXACTLY ONE source (mirror runPlateSim) -----
  const matches: number[] = [];
  input.load.sources.forEach((r, i) => {
    if (r.label === spec.label) matches.push(i);
  });
  if (matches.length !== 1 || !Number.isFinite(spec.maxJunctionTemp)) {
    // Degenerate designation: forward-solve at the input powers through a cycle-derived pool, with
    // SOLVEFOR_BAD_SOURCE — the plate-local runPlateSim's bad-source shape (no solveForResult).
    const totalInput = input.load.sources.reduce((s, r) => s + r.power, 0);
    const result = forwardAt(
      input, run, commandedChargeKg, props, totalInput, Qref, getSeed, warmField, onProgress,
    ).result;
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

  // Every cycle solve of the search goes through the run cache — the ONE funnel that owns the solve
  // (v0.7 item 3, whose seeding was measured and withdrawn: the funnel stayed, the seed did not — see
  // makeRunCache's NOT SEEDED note before re-wiring it). The solves are SEEDLESS: each starts from the
  // same cold shaped point, and what makes the ~48 of them affordable is the RUN-SCOPED PROPS MEMO
  // above (the fixed 9-point coordinate sweep is a cache hit from the second solve onward), not a warm
  // start. `cycFeasibleAt` therefore reads exactly the cold-path verdict, by construction.
  const solveCycleAt = (Qtotal: number): SystemResult => run.cycleAt(Qtotal);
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
    // Record the field this probe RUNS WITH, before keepWarm below replaces it with the probe's own
    // output (v0.7.2 remediation A — see the loField note).
    probeField = warmField;
    // v0.7 item 4: hand the previous candidate's field to this one. Consecutive candidates differ by a
    // few percent of load on the same grid, so the sampled wall field replaces the flooded solver's
    // uniform-flux bootstrap EVALUATION outright — the dominant cost at fine grids. The candidate's own
    // field then becomes the next one's guess. Convergence tests are untouched (types.ts / flooded).
    if (warmField !== undefined) cand.warmStart = { T: warmField };
    const pr = runPlateSimForward(cand, undefined, table, null, null);
    plateSolves++;
    keepWarm(pr);
    return { Tj: measureJunction(pr, rect), over: measureBurnout(pr, cand, 'chf').over };
  };
  const evaluate = (Qdes: number): Candidate => {
    const Qtotal = Qdes + sumOthers;
    const cyc = solveCycleAt(Qtotal);
    if (cycleFeasible(cyc, props)) {
      const loop = cyc.loops[COLD_LOOP_INDEX];
      const flooded = floodedFromLoop(loop, commandedChargeKg);
      const { Tj, over } = probePlate(Qdes, flooded, run.table(flooded));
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
    // `loField`, NOT `warmField` (v0.7.2 remediation A): this solve must REPRODUCE the probe that
    // accepted `power`, and the warm start is the only remaining input that could differ.
    const { result, cyc, poolSource } = forwardAt(
      input, run, commandedChargeKg, props, power + sumOthers, Qref, getSeed, loField, onProgress, index, power,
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
      input, run, commandedChargeKg, props, totalInput, Qref, getSeed, warmField, onProgress,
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
    // The ceiling probe IS the accepted point (v0.7.2 remediation A). `probeField` is undefined here —
    // cCeil is the run's FIRST plate solve — which is exactly the field it ran with, so finish
    // reproduces it by cold-bootstrapping, as the probe did.
    loField = probeField;
    return finish(xDes, true, undefined, 'loop', capacity, tf);
  }

  // The plate is infeasible at the ceiling ⇒ junction/chf binds BELOW it. Confirm the lowest
  // cycle-convergent designated power is plate-feasible (else even the min sustainable load overheats).
  const loDes = Math.max(0, tf - sumOthers);
  const cLo = evaluate(loDes);
  // The cLo probe seeds the bracket's feasible side (and, on the !acceptFeasible branch below, IS the
  // reported landing) — capture the field it ran with (v0.7.2 remediation A).
  loField = probeField;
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
  // `loTj` tracks the junction temperature AT `lo` for the v0.7 secant probe below: it starts as the
  // cLo probe's Tj (finite — plateDegenerate was checked) and follows every lo update.
  let lo = loDes;
  let loTj = cLo.Tj;
  let hi = Math.min(rect.power > 0 ? rect.power : SOLVEFOR_DEFAULT_HI_W, xDes);
  if (hi <= lo) hi = xDes;
  let th = evaluate(hi);
  if (plateDegenerate(th)) return notConverged(`the probe at ${hi.toFixed(1)} W is not finite`);
  while (bracketFeasible(th) && hi < xDes) {
    lo = hi;
    loTj = th.Tj;
    loField = probeField; // `th` becomes the accepted lo — take its INPUT field (remediation A)
    hi = Math.min(hi * 2, xDes);
    th = evaluate(hi);
    if (plateDegenerate(th)) return notConverged(`the probe at ${hi.toFixed(1)} W is not finite`);
  }
  if (bracketFeasible(th)) {
    // Feasible all the way up to the loop ceiling xDes — the LOOP binds (equivalently, the ceiling
    // check above should have caught it; this covers the bracket reaching xDes from below).
    loField = probeField; // the landing is `hi` = th's probe (remediation A)
    return finish(hi, true, undefined, 'loop', capacity, tf);
  }
  // Bracketed: feasible(lo), infeasible(hi ≤ xDes). Retain the infeasible upper bracket to classify.
  let hiC = th;
  let iter = 0;
  const width = (): number => Math.max(SOLVEFOR_INTERVAL_REL * hi, SOLVEFOR_INTERVAL_ABS_W);
  /**
   * v0.7 item 1 — HYBRID SECANT probe selection. This is the ONLY thing that changed in the stage-2
   * root-find: the bracket invariant (feasible lo, infeasible hi), the two feasibility boundaries, the
   * width() exit, the SOLVEFOR_MAX_BISECTIONS cap and the lo=feasible-side landing are all untouched,
   * so a probe policy change can never alter WHICH answer is admissible — only how fast it is found.
   *
   * WHY: on the junction-bound branch, Tj(Q_des) is very nearly AFFINE (conduction is linear in the
   * load; the Cooper pool closure adds mild curvature through h ∝ q″^0.67), so the root of
   * Tj(Q) = Tlimit is what the bracket is actually hunting. Bisection ignores the two junction
   * temperatures it already paid for and needs log2(span/width) ≈ 14 probes; the secant through
   * (lo, loTj)–(hi, hiTj) lands near the root immediately. Each probe is a cycle solve + sat table +
   * FLOODED plate solve, so this is the most expensive place in the run to throw information away.
   *
   * WHEN (all four conditions, else plain midpoint — the conservative default):
   *   - both endpoints have FINITE Tj (a loop-infeasible endpoint carries NaN, and `lo` may never have
   *     been probed with a finite Tj at all);
   *   - lo is genuinely under the limit (loTj < Tlimit);
   *   - hi's INFEASIBILITY IS THE JUNCTION (hiTj > Tlimit). When hi is infeasible on CHF or the loop
   *     instead, Tj is not the binding function there and its secant would extrapolate the wrong curve
   *     entirely — midpoint is the honest choice.
   * The clamp to [lo + 0.1·span, hi − 0.1·span] is what makes this SAFE rather than merely fast: a pure
   * secant can propose a point arbitrarily close to an endpoint and stall forever, so the guard band
   * forces every probe to remove ≥10 % of the bracket. That is a WEAKER per-step guarantee than
   * bisection's 50 % (0.9^n vs 0.5^n), so a hypothetical rig that clamped on every single probe AND
   * landed feasible every time could reach SOLVEFOR_MAX_BISECTIONS with the bracket still ≈1.5 % of its
   * initial span — which is not a correctness hole: that path already exists, reports the best FEASIBLE
   * iterate, and says so with SOLVEFOR_NOT_CONVERGED. It also needs Tj to be strongly CONVEX near the
   * root, and pool boiling is the opposite (h rises with flux, so ΔT ∝ q″^0.33 makes Tj concave) — on a
   * concave Tj the chord root sits at or above the true root, every clamped probe lands infeasible, and
   * the bracket collapses by 90 % per step instead.
   *
   * DETERMINISM: a pure, closed-form function of two already-computed probe values and the bracket —
   * no adaptivity, no history, no tolerance-dependent branching, and every guard is a total comparison
   * (the NaN cases fall through to midpoint rather than propagating).
   */
  const nextProbe = (): number => {
    const span = hi - lo;
    const mid = 0.5 * (lo + hi);
    const hiTj = hiC.Tj;
    if (!Number.isFinite(loTj) || !Number.isFinite(hiTj)) return mid;
    if (!(loTj < Tlimit) || !(hiTj > Tlimit)) return mid;
    const secant = lo + ((Tlimit - loTj) * span) / (hiTj - loTj);
    if (!Number.isFinite(secant)) return mid;
    const guard = SECANT_GUARD_FRACTION * span;
    const qLo = lo + guard;
    const qHi = hi - guard;
    if (secant < qLo) return qLo;
    if (secant > qHi) return qHi;
    return secant;
  };
  /**
   * v0.7 amendment 1 — the SECOND stage-2 termination condition, sitting alongside (never replacing)
   * the width() power tolerance: the bracket is DONE once its two endpoints are indistinguishable to
   * the pool solve, i.e. the Tj SPAN across it is inside STAGE2_TJ_RESOLUTION_K. See that constant for
   * the full rationale (width() asks for ≈1e-3 K on a 0.25 K/W rig, ~50× under the closure's 0.05 K
   * wall tolerance, so the tail of the search bisects the closure's own noise).
   *
   * GUARDED to junction-bound brackets only — hi NOT over on CHF, both endpoints finite, AND hi
   * infeasible ON THE JUNCTION (hiTj > Tlimit). A CHF-bound or loop-bound upper endpoint carries a Tj
   * that is not the binding signal (it can even be far BELOW the limit), so its Tj span says nothing
   * about how resolved the answer is; those brackets keep the pure width() rule exactly as before.
   * The `over` test is explicit (v0.7.2 remediation B, 2026-08-12 review finding 1): testing hiTj
   * ALONE excluded the CHF-only and loop-bound endpoints but NOT the both-infeasible one (over===true
   * AND Tj>Tlimit), which is reachable whenever the CHF crossing lies below the junction crossing
   * inside the bracket. There the true boundary is the CHF crossing — a signal that is ~linear in
   * power and NOT subject to the 0.05 K Picard resolution this exit is sized against — so firing would
   * abandon a well-resolved bound, leave a bracket up to 0.05 K/slope wide (≫ width()), and let
   * classify(hiC) mislabel a CHF-bound answer as 'junction'.
   *
   * This is a CONVERGED exit, not a give-up: the landing is unchanged (`lo`, the feasible side, which
   * satisfies cycle feasibility ∧ Tj ≤ Tlimit ∧ !over), and `classify(hiC)` necessarily reads
   * 'junction' here. Only the SOLVEFOR_MAX_BISECTIONS cap still produces SOLVEFOR_NOT_CONVERGED.
   */
  const tjResolved = (): boolean => {
    // CHF-infeasible upper endpoint ⇒ pure width() rule (the documented "cannot be reached on a CHF-
    // or loop-bound bracket" invariant at STAGE2_TJ_RESOLUTION_K's doc — this is what enforces it).
    if (hiC.over) return false;
    const hiTj = hiC.Tj;
    if (!Number.isFinite(loTj) || !Number.isFinite(hiTj)) return false;
    if (!(hiTj > Tlimit)) return false; // CHF/loop-bound upper endpoint: Tj is not the signal
    return hiTj - loTj < STAGE2_TJ_RESOLUTION_K;
  };
  while (hi - lo > width() && !tjResolved() && iter < SOLVEFOR_MAX_BISECTIONS) {
    const mid = nextProbe();
    const tm = evaluate(mid);
    if (plateDegenerate(tm)) return notConverged(`the probe at ${mid.toFixed(3)} W is not finite`);
    if (acceptFeasible(tm)) {
      lo = mid;
      loTj = tm.Tj;
      loField = probeField; // remediation A: finish must reproduce THIS probe
    } else {
      hi = mid;
      hiC = tm;
    }
    iter++;
  }
  if (hi - lo > width() && !tjResolved()) {
    return finish(lo, false, {
      code: 'SOLVEFOR_NOT_CONVERGED',
      severity: 'warning',
      message: `solveFor("${label}"): the bisection iteration cap was reached; the reported allowable power is the best feasible iterate.`,
    }, classify(hiC), capacity, tf);
  }
  // P* = lo, the FEASIBLE side: the returned solve satisfies the cycle feasibility, the junction limit,
  // and the pool CHF bound — reached either because the POWER bracket closed (width()) or because the
  // Tj span closed (tjResolved, v0.7 amendment 1). The plate (junction/chf) binds below the loop ceiling.
  return finish(lo, true, undefined, classify(hiC), capacity, tf);
}

/**
 * Stage-1 loop capacity ceiling x (D-V6-1). Seed feasible; bracket UPWARD to the pin, then bisect on
 * the BOOLEAN cycleFeasible predicate to a width of max(STAGE1_ABS_W, STAGE1_CAPACITY_REL·hi) (v0.7 —
 * relative, floored at the old absolute). `bounded` false ⇒ the loop is feasible even at the search cap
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
  // v0.7 item 2: RELATIVE exit — width ≤ max(STAGE1_ABS_W, STAGE1_CAPACITY_REL·hi), i.e. 0.05 % of the
  // current bracket top, floored at the pre-v0.7 absolute 0.5 W. The ceiling spans three decades across
  // rigs, so a fixed 0.5 W over-resolves a high ceiling by ~4 bisections for no physical gain (see the
  // constant's doc). Same predicate, same bracket, same feasible-side landing — only the exit width.
  while (hi - lo > Math.max(STAGE1_ABS_W, STAGE1_CAPACITY_REL * hi)) {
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
 *
 * Keeps the ABSOLUTE STAGE1_ABS_W exit (v0.7 made only the CAPACITY tolerance relative): the floor is a
 * small number — single-digit watts on the reference rigs, and the downward expansion itself stops at
 * STAGE1_ABS_W — so 0.5 W is already ~20 % of it and a relative rule would both resolve it far past any
 * physical meaning and interact with that expansion guard.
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
 *
 * `warmStart` (v0.7) is the previous plate solve's field, threaded in explicitly (never defaulted) so
 * every call site states whether one exists — the returned solve is the expensive one, and it re-solves
 * a state the search already visited.
 */
function forwardAt(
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
): { result: PlateSimResult; cyc: SystemResult; poolSource: 'loop' | 'seed' } {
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
  const cand: PlateSimInput = flooded ? { ...base, flooded, solveFor: undefined } : { ...base, solveFor: undefined };
  if (warmStart !== undefined) cand.warmStart = { T: warmStart };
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
