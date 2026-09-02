/**
 * E4/P2 M1 — flooded pool-boiling evaporator closure (wettedMode 'floodedPool').
 *
 * The outer problem mirrors ../channels/couple.ts, drastically simplified:
 * there is no hydraulics (no split, no march — the pool is one saturated
 * reservoir at fixed pressure), so the fixed point is on the wall-temperature
 * field at the SUBMERGED wetted faces only:
 *   G(w) = wall temps of the conduction solve whose submerged Robin pairs come
 *          from the EXACT Cooper closure evaluated AT w (lagged wall-flux
 *          Picard: the flux is evaluated from the LAGGED wall field).
 *
 * Per-face exact Cooper closure, given lagged wall temp w_i:
 *   dT_i = max(w_i − Tsat, 0)
 *   Cooper h(q) = K·q^0.67 with K = 55·pr^0.12·(−log10 pr)^−0.55·M^−0.5
 *   (K reused from cooperPoolH at q = 1 — never re-derived), and q = h·dT
 *   solves EXACTLY: q_i = (K·dT_i)^(1/0.33); h_i = q_i / dT_i when dT_i > 0,
 *   else h_i = 0 (subcooled face → no Robin entry, see robin.ts).
 *
 * Scheme: damped Picard on the wall field, ω = 0.4 (Cooper-dominated h ∝ ΔT²
 * makes the raw Picard gain ≈ −2; at ω = 0.4 that mode contracts at
 * |1 − ω + ω·(−2)| = 0.2), with the couple.ts growth safeguard (2 consecutive
 * ‖f‖∞ increases → one 0.25·f step). Bootstrap (evaluation 1) uses a uniform
 * flux guess qpp0 = max(0, appliedPower)/(nSubmerged·dx²). Non-convergence
 * keeps the best-fNorm iterate + FLOODED_OUTER_NOT_CONVERGED; the accepted
 * Robin set gets a final polish solve at 1e-6.
 *
 * E4/P3 M2 — level-from-charge inverse (input.flooded.chargeInverse present):
 * the P2 solve above becomes the inner stage of a quasi-static outer loop
 *   level_i → P2 flooded solve at level_i → Q_liq (pool duty) → x_char →
 *   Zivi α → re-solve the level equation (level.ts) → level_{i+1}
 * capped at FLOODED_CHARGE_MAX_OUTER = 6, converged when |Δlevel| < 0.005;
 * on cap the best iterate (smallest Δlevel) is reported with
 * FLOODED_LEVEL_NOT_CONVERGED. The bootstrap α uses Q_liq = total applied
 * load. input.floodLevel is IGNORED on this path (the inverse owns the
 * level), and the outcome carries a FloodedChargeResult the caller surfaces
 * as PlateSimResult.flooded — ONLY on the chargeInverse path, keeping the M1
 * result byte-stable. Warnings from intermediate P2 solves are discarded; the
 * accepted iterate's solve contributes its warnings exactly once.
 *
 * v0.7 (coupled probe-efficiency change set) — CROSS-SOLVE WARM START
 * (`input.warmStart`, runtime-only, see types.ts): when a previous solve's
 * full-grid field is supplied and its length matches the grid total, (a) the
 * FIRST ladder conduction solve starts from it instead of the constant-field
 * guess, and (b) the Picard wall field is bootstrapped by SAMPLING that field at
 * the wetted faces INSTEAD of running the uniform-flux bootstrap evaluation —
 * which is what the bootstrap evaluation exists to produce, so this REPLACES a
 * whole conduction solve rather than adding one. The coupled orchestrator's
 * candidates differ by a few percent of load, so the sampled field is a far
 * better starting wall than the uniform-flux guess. The fixed point, the
 * convergence tests (W_TOL_K / Q_TOL_REL), the safeguard rule and the evaluation
 * cap are ALL unchanged.
 *
 * v0.7.2 (2026-08-12 adversarial review, finding 4 — MAJOR): the header used to
 * claim a warm start "can only change how many evaluations the fixed point
 * costs". That was FALSE in one narrow band, and two layers now make it true:
 *   (1) ADEQUACY — a sampled field is rejected unless the Cooper conductance it
 *       seeds can plausibly carry the applied load (warmWallUsable /
 *       WARMSTART_MAX_IMPLIED_SUPERHEAT_K). The old test was "at least one
 *       submerged face above Tsat", which accepts a field whose faces sit
 *       fractions of a K above the new Tsat: Cooper h = (K·dT)^(1/0.33)/dT → 0
 *       as dT → 0, so the seeded Robin set is orders of magnitude too weak and
 *       the first iterate's wall blows up to ~1e3–1e5 K.
 *   (2) DIVERGENCE RESTART — if the FIRST warm evaluation lands further than
 *       WARMSTART_DIVERGENCE_FNORM_K from its own image, the warm start is
 *       discarded mid-loop and the cold uniform-flux bootstrap runs instead.
 * Neither can fire on the cold path, which stays byte-identical.
 * A field that fails (1) — including one that seeds zero Robin faces at all — or
 * (2) falls back to the exact cold bootstrap. Both are pure deterministic
 * functions of the sampled field, Tsat and the applied load.
 * Absent (or length-mismatched, or unusable) ⇒ byte-identical to pre-v0.7. On the
 * chargeInverse quasi-static path the warm start applies to the FIRST level
 * iterate only — later iterates start from their own level's neighborhood, which
 * the level loop already tracks.
 *
 * Determinism: fixed safeguard rule, fixed evaluation cap, no Math.random /
 * Date; tolerance exits are data-deterministic (rulebook, ARCHITECTURE-v2 §8).
 * The warm start is DATA (a starting guess), not a schedule — and the caller's
 * choice of field is itself a deterministic function of its input.
 *
 * Integration seam (plate/index.ts): the caller voxelizes, classifies voids,
 * collects faces with the mode passed through (collectBoundaryFaces lands
 * 'floodedPool' in the allExceptBase branch), and builds the Neumann loads
 * exactly as E0 does; this module owns the Robin sets and the outer loop. The
 * returned { sol, robin, Tsat } slot into index.ts's existing post-processing
 * (finalizeResult) with Tsat as the fluid reference for Rjc — hCoolant /
 * Tcoolant are unused in this mode. { ok: false } means there is no solution
 * to post-process (the caller returns an error result — floodedPool NEVER
 * falls back to another wetted mode).
 */
import type { FloodedChargeResult, PlateSimInput, SatTable, SimWarning } from '../../types';
import type { ConductionSolution, NeumannSource, RobinFace } from '../fdm';
import { solveConduction } from '../fdm';
import type { BoundaryFaces, VoxelGrid } from '../voxelize';
import { cooperPoolH, zuberCHF } from '../channels/correlations';
import { isJetChfHardDrop, jetChfMultiplier, type JetChfResult } from '../channels/jetChf';
import { makeSatInterp } from '../channels/satTable';
import { buildFloodedRobin, clampFloodLevel, classifyJetFootprint, classifySubmerged, floodedZLevel } from './robin';
import {
  buildFreeVolumeProfile,
  characteristicQuality,
  mixtureDensity,
  solveLevelFromCharge,
  ziviVoidFraction,
  type LevelEdge,
  type LevelSolveResult,
} from './level';
import {
  cooperRange,
  floodedChargeInsufficient,
  floodedChfMargin,
  floodedLevelNotConverged,
  floodedNoSubmerged,
  floodedNoWetted,
  floodedOuterNotConverged,
  floodedOvercharged,
  floodLevelClamped,
  jetChfCapped,
  jetChfDropped,
  jetChfFloored,
  jetChfOverride,
  jetChfOverrideCapped,
  jetChfOverrideFloored,
  jetChfConfigurationTransfer,
  jetChfTransfer,
} from './warnings';

/**
 * Fixed Picard step on the wall field. Cooper-dominated pool boiling has
 * h ∝ ΔT² ⇒ raw Picard gain ≈ −2 on the global-superheat mode; ω = 0.4
 * contracts it at 0.2 (couple.ts uses ω = 1.0 only because its E/S lag makes
 * the channel map self-contractive — the pool closure has no such lag).
 */
const PICARD_OMEGA = 0.4;
/** Extra-damped step after two consecutive residual growths. */
const SAFEGUARD_OMEGA = 0.25;
/** Wall-field convergence: ‖G(w) − w‖∞ below this, K. */
const W_TOL_K = 0.05;
/** Pool-duty convergence: relative change of the total submerged duty. */
const Q_TOL_REL = 0.01;
const LADDER_TOL = 1e-5;
const FINAL_TOL = 1e-6;
/** Outer-evaluation cap (bootstrap counts as evaluation 1). */
export const FLOODED_MAX_OUTER = 12;

/**
 * v0.7.2 warm-start ADEQUACY bound, K (2026-08-12 review finding 4, layer 1). A sampled warm field is
 * rejected when the IMPLIED wall superheat of the conductance it seeds —
 * appliedPower / Σ h(dT_i)·A_face over the submerged faces — exceeds this.
 *
 * WHY 100 K. The quantity is the uniform superheat the seeded Robin set would need to carry the whole
 * applied load, so the bound only has to separate "a plausible pool-boiling wall" from "this field
 * seeds a conductance that is physically incapable of the job". Nucleate pool boiling never gets near
 * 100 K: the film-boiling ceilings this codebase already ships are 10 K (Nitrogen), 25 K (Novec 649)
 * and 30 K (Water) — plate/bath/fluids.ts, calibrated on the Nukiyama curve — and CHF itself arrives
 * at ΔT ≈ 20–30 K on plain surfaces. 100 K is therefore ≳3× past the hottest ceiling in the model and
 * cannot reject a field any real candidate produces, while the failure mode it catches is 1–5 ORDERS
 * of magnitude worse (measured on the box rig: implied superheats of 1e3–1e5 K in the marginal band,
 * shipping Tmax up to 4629 K against a true 291.6 K). A round number is deliberate: nothing in the
 * closure is tuned to it, and any value in ~[50, 1e3] separates the two populations identically.
 *
 * NOT a physics threshold — a REFUSAL threshold on a starting guess. Crossing it costs one cold
 * bootstrap evaluation (the exact pre-v0.7 path); it can never change which iterate the fixed point
 * accepts, only where the iteration starts.
 */
const WARMSTART_MAX_IMPLIED_SUPERHEAT_K = 100;
/**
 * v0.7.2 warm-start DIVERGENCE bound, K (finding 4, layer 2) — the belt to layer 1's braces. If the
 * FIRST evaluation off a warm start moves the wall field by more than this, the warm start is
 * discarded and the cold bootstrap runs.
 *
 * WHY 1e3 K. ‖G(w) − w‖∞ on a healthy start is at most tens of K (the whole superheat band of the
 * plate, bounded by the film-boiling scale above); the pathological trajectory overshoots to 1e3–1e5 K
 * and then recovers only ~0.6× per evaluation, so the 12-evaluation cap ships a best-fNorm iterate
 * thousands of K off. 1e3 K sits an order of magnitude above any legitimate first step and an order
 * below the observed blow-ups — it separates the populations without touching either.
 *
 * WHY IT IS NEEDED at all when layer 1 exists: layer 1 reasons about the TOTAL conductance, which is a
 * sufficient statistic for the uniform case but not for every field (a locally hot patch can seed
 * enough Σh while leaving the load's own footprint bare). Layer 2 needs no model of the field — it
 * observes the actual first step. Cost in the pathological case: one extra conduction solve. Cost
 * otherwise: zero (the test runs once, on the warm path only, against a value already computed).
 */
const WARMSTART_DIVERGENCE_FNORM_K = 1e3;

/** E4/P3 M2: quasi-static level-from-charge outer-iteration cap. */
export const FLOODED_CHARGE_MAX_OUTER = 6;
/** E4/P3 M2: outer convergence tolerance on |level_{i+1} − level_i|. */
const LEVEL_OUTER_TOL = 0.005;

/** Cooper (1984) fitted envelope: reduced pressure. */
const COOPER_PR_LO = 0.001;
const COOPER_PR_HI = 0.9;
/** Cooper (1984) fitted envelope: molar mass, g/mol. */
const COOPER_M_LO = 2;
const COOPER_M_HI = 200;

/** Zuber-CHF margin warning threshold (peak qpp / q_CHF). */
const CHF_WARN_RATIO = 0.7;

export interface FloodedArgs {
  /** PlateSimInput with `flooded` present (caller-checked). */
  input: PlateSimInput;
  grid: VoxelGrid;
  /** Void classification from classifyVoids(grid) (mode passthrough). */
  cls: Uint8Array;
  /** Boundary faces from collectBoundaryFaces(grid, cls, 'floodedPool'). */
  faces: BoundaryFaces;
  table: SatTable;
  /** Neumann loads built by the caller exactly as in the E0 path. */
  neumann: NeumannSource[];
  /** Total applied load power, W (bootstrap flux guess). */
  appliedPower: number;
  /**
   * E8/γ (D-E8γ-2): meshed-IHS slab layers below the plate (0 when no slab). The pool floods
   * the PLATE, so the level datum (`kminSolid` scan) and the charge free-volume profile start at
   * `k = baseLayers`, NOT 0 — the slab must not lower the level datum by the IHS thickness nor
   * donate the socket gap to the free-volume inventory. baseLayers = 0 ⇒ byte-identical.
   */
  baseLayers?: number;
  onProgress?: (pct: number | null, note: string) => void;
}

export type FloodedOutcome =
  | {
      ok: true;
      /** Final conduction solution (tol 1e-6, accepted robin set). */
      sol: ConductionSolution;
      /** Robin faces of the accepted iterate (for energy balance). */
      robin: RobinFace[];
      /** Pool saturation temperature (fluid reference for Rjc), K. */
      Tsat: number;
      warnings: SimWarning[];
      /**
       * E4/P3 M2 level-from-charge readouts. Present IFF the input carried
       * `flooded.chargeInverse` AND the inverse reached a usable iterate; the
       * caller copies it onto PlateSimResult.flooded (never set on the M1
       * user-set-level path — the P2 byte-stability rule).
       */
      charge?: FloodedChargeResult;
      /**
       * D-V4-8: the accepted solve's peak-flux / Zuber-CHF ratio and whether that bound is
       * ENFORCEABLE. NOT serialized onto PlateSimResult (the M1 flooded goldens are byte-frozen and
       * carry no `flooded` field) — the caller stashes it on a non-enumerable scratch the solve-for
       * orchestrator reads for its CHF feasibility test (index.ts). Present on every ok outcome.
       */
      chfRatio: number;
      chfEvaluable: boolean;
      /**
       * E12 (D-E12-1) jet diagnostics for the accepted solve, carried NEXT TO chfEvaluable and
       * stashed alongside it (forward.ts → ForwardPlateDiagnostics.floodedChf).
       * `jetChfApplied` is the HARD-DROP-class flag (false ⇒ no credit granted, chfRatio is
       * against the plain Zuber ceiling everywhere and every byte matches the pre-E12 path).
       * `jetChfMultiplier` is the applied multiplier — exactly 1 when not applied — and
       * `jetChfCapped` records that the 3.0 cap bound, so the printed claim can be "capped at
       * 3.0x Zuber" rather than a correlation value the model did not use.
       */
      jetChfApplied: boolean;
      jetChfMultiplier: number;
      jetChfCapped: boolean;
      jetChfFloored: boolean;
    }
  | { ok: false; error: string; warnings: SimWarning[] };

/** One evaluation of the fixed-point map G. */
interface Evaluation {
  wNext: Float64Array;
  sol: ConductionSolution;
  robin: RobinFace[];
  /** Per-face h snapshot used for this solve (parallel to faces.wetted). */
  h: Float64Array;
  /** Total submerged pool duty Σ h·A·(w − Tsat), W. */
  Q: number;
  qRes: number;
  fNorm: number;
}

/**
 * One full P2 flooded solve at a FIXED level. Warnings go into the returned
 * array only (the charge path keeps just the accepted iterate's).
 */
type CoreOutcome =
  | { kind: 'error'; error: string; warnings: SimWarning[] }
  | {
      kind: 'ok';
      sol: ConductionSolution;
      robin: RobinFace[];
      warnings: SimWarning[];
      /** Total submerged pool duty at the FINAL (polished) field, W; 0 on the vapor-only path. */
      Q: number;
      /** Peak pool flux / Zuber CHF (0 when CHF is unavailable or nothing is submerged). */
      chfRatio: number;
      /**
       * D-V4-8: whether chfRatio is an ENFORCEABLE Zuber-CHF bound — Number.isFinite(qCHF) && qCHF>0
       * AND at least one face submerged. False ⇒ the burnout bound could not be evaluated (all-invalid
       * σ ⇒ qCHF non-finite, or a vapor-only solve): solve-for must WARN rather than silently enforce
       * a bogus bound. Distinguishes "evaluable, ratio 0" from "unavailable" (both carry chfRatio 0).
       */
      chfEvaluable: boolean;
      /**
       * E12: the jet diagnostics for THIS solve (see FloodedOutcome). Level-independent by
       * construction — the multiplier is resolved once per run — but carried per-core so the
       * charge loop's accepted-iterate selection propagates them exactly like chfRatio.
       */
      jetApplied: boolean;
      jetMultiplier: number;
      jetCapped: boolean;
      jetFloored: boolean;
      /** True ⇒ the bootstrap conduction solve hard-failed (sol.ok is false). */
      hardFailed: boolean;
    };

export function runFloodedPool(args: FloodedArgs): FloodedOutcome {
  const { input, grid, table, faces } = args;
  const flooded = input.flooded;
  const warnings: SimWarning[] = [];
  const progress = (pct: number | null, note: string): void => {
    if (args.onProgress) args.onProgress(pct, note);
  };

  if (!flooded) {
    // Caller-checked; kept as a hard invariant rather than a warning path.
    return { ok: false, error: 'floodedPool spec absent', warnings };
  }

  // --- pool state -------------------------------------------------------------
  const interp = makeSatInterp(table);
  const P = flooded.pressure;
  const sat = interp.at(P);
  const Tsat = sat.Tdew;
  const pr = P / table.Pcrit;
  // SatTable stores kg/mol; cooperPoolH takes GRAMS PER MOLE — the trap.
  const molarG = table.molarMass * 1000;
  // Cooper prefactor K = 55·pr^0.12·(−log10 pr)^−0.55·M^−0.5, reused from
  // cooperPoolH at q = 1 (1^0.67 = 1) — constants never re-derived here.
  const K = cooperPoolH(pr, molarG, 1);

  // --- vapor-space h ------------------------------------------------------------
  const floodVaporH = input.floodVaporH !== undefined && input.floodVaporH > 0 ? input.floodVaporH : 0;

  // --- geometry: solid z-extent -------------------------------------------------
  const { nx, ny, nz, dx, solid } = grid;
  const nxny = nx * ny;
  const faceArea = dx * dx;
  const layerHasSolid = (k: number): boolean => {
    for (let c = k * nxny; c < (k + 1) * nxny; c++) {
      if (solid[c] === 1) return true;
    }
    return false;
  };
  // Caller guarantees solidCount > 0 (NO_SOLID_VOXELS is checked upstream).
  // D-E8γ-2: the level datum is pinned to the PLATE — scan from k = baseLayers so a meshed-IHS
  // slab (k < baseLayers) never lowers the datum. baseLayers = 0 ⇒ scan from 0 (byte-identical).
  const baseLayers = args.baseLayers ?? 0;
  let kminSolid = baseLayers;
  for (let k = baseLayers; k < nz; k++) {
    if (layerHasSolid(k)) {
      kminSolid = k;
      break;
    }
  }
  let kmaxSolid = nz - 1;
  for (let k = nz - 1; k >= 0; k--) {
    if (layerHasSolid(k)) {
      kmaxSolid = k;
      break;
    }
  }

  const wetted = faces.wetted;
  const nFaces = wetted.length;

  // --- E12 (D-E12-1/3): the jet-impingement effective-CHF multiplier + its footprint ------------
  // Resolved ONCE per run: the multiplier depends only on the jet spec and the pool saturation
  // state, neither of which varies with the liquid level, and the footprint is pure geometry.
  // ABSENT SPEC ⇒ every value below stays at its identity (mask null, multiplier 1, applied
  // false, no warnings), and the seam's per-face divisor is exactly qCHF — bit-for-bit the
  // pre-E12 path. That is the byte-frozen guarantee, and it is structural, not incidental.
  // What is resolved here is only what is LEVEL-INDEPENDENT: the multiplier (a function of the jet
  // spec and the pool saturation state) and the candidate footprint (pure geometry). ELIGIBILITY —
  // whether any candidate face is actually submerged, and therefore whether the credit is applied
  // at all — is NOT resolved here; it belongs to a level, and it is decided inside solveAtLevel.
  let jetResolved: JetChfResult = {
    multiplier: 1,
    applied: false,
    capped: false,
    floored: false,
    nozzleVelocity: 0,
    evaluatedVelocity: 0,
    arrivalFraction: 0,
    arrivalVelocity: 0,
    rawMultiplier: 0,
    reasons: [],
  };
  let jetCandidate: Uint8Array | null = null;
  if (flooded.jet) {
    jetResolved = jetChfMultiplier(flooded.jet, { rhoF: sat.rhoF, rhoG: sat.rhoG, hfg: sat.hfg, sigma: sat.sigma });
    if (jetResolved.applied) {
      jetCandidate = classifyJetFootprint(nx, ny, dx, wetted, faces.dir, flooded.jet.target);
    }
  }
  // Warning surface (D-E12-5/6): hard-drop reasons are collected into ONE dropped warning
  // naming the first (they are mutually exclusive by construction — the resolver returns at
  // the first one); transfer reasons are collected into ONE transfer warning listing all of
  // them; cap, floor and override get their own advisory rows.
  //
  // OVERRIDE vs CORRELATION (review C-3). On the override path there is no correlation value at
  // all, so the clamp and the floor must quote the USER'S OWN authored number and must not use
  // the word "correlation": jetChfOverrideCapped / jetChfOverrideFloored do exactly that. The
  // previous code did the opposite of what its comment claimed — it fed the authored value into
  // a "correlation gave Nx" sentence, which is the one thing the comment said to avoid.
  //
  // Built from the LEVEL'S OWN verdict (E12δ), so a withdrawn credit publishes the withdrawal and
  // a standing one publishes its advisories, on the same iterate that produced the ratio.
  const buildJetWarnings = (jr: JetChfResult): SimWarning[] => {
    const out: SimWarning[] = [];
    const authored = flooded.jet?.chfMultiplier;
    let transfer = '';
    let configuration = false; // E12ε F2: its own row, never folded into the quantified one
    for (const r of jr.reasons) {
      if (isJetChfHardDrop(r)) {
        out.push(jetChfDropped(r));
      } else if (r === 'configurationTransfer') {
        configuration = true;
      } else if (r === 'override') {
        out.push(jetChfOverride(authored ?? 0));
      } else if (r === 'capped') {
        out.push(
          authored !== undefined ? jetChfOverrideCapped(authored) : jetChfCapped(jr.rawMultiplier),
        );
      } else if (r === 'floored') {
        out.push(
          authored !== undefined
            ? jetChfOverrideFloored(authored)
            : jetChfFloored(jr.rawMultiplier),
        );
      } else {
        if (transfer !== '') transfer += ', ';
        transfer += r;
      }
    }
    // Standing claim first, quantified claim second — the reading order the banner uses, and the
    // order the resolver pushes the reasons in.
    if (configuration) out.push(jetChfConfigurationTransfer());
    if (transfer !== '') out.push(jetChfTransfer(transfer));
    return out;
  };

  // v0.7 cross-solve warm start. The length check is the whole geometry guard: a field from a
  // different grid is silently ignored (a wrong-length field cannot be sampled at all, and a
  // starting guess is never worth a refusal). Absent/mismatched ⇒ null ⇒ the pre-v0.7 cold path.
  const warmT =
    input.warmStart && input.warmStart.T.length === nx * ny * nz ? input.warmStart.T : null;

  const solve = (robin: RobinFace[], tolerance: number, initialT?: Float64Array): ConductionSolution =>
    solveConduction({
      nx,
      ny,
      nz,
      dx,
      solid,
      k: input.material.k,
      robin,
      neumann: args.neumann,
      tolerance,
      maxIterations: input.maxIterations,
      initialT,
    });

  // --- one full P2 flooded solve at a fixed level ---------------------------------
  // `useWarmStart` gates input.warmStart for THIS level solve (v0.7): true on the M1 path and on the
  // chargeInverse loop's FIRST level iterate only.
  const solveAtLevel = (floodLevel: number, useWarmStart: boolean): CoreOutcome => {
    const coreWarnings: SimWarning[] = [];
    const zLevel = floodedZLevel(kminSolid, kmaxSolid, dx, floodLevel);
    const sub = classifySubmerged(nx, ny, dx, wetted, zLevel);
    let nSubmerged = 0;
    for (let i = 0; i < nFaces; i++) {
      if (sub[i] === 1) nSubmerged++;
    }

    /**
     * Sample a full-grid temperature field at the wetted faces → a Picard wall field. Submerged faces
     * take their cell temperature (non-finite ⇒ Tsat, so a void/excluded cell cannot poison the
     * closure); non-submerged faces are pinned at Tsat because the Cooper closure and every
     * fNorm/duty sum below skip them. Extracted (v0.7) so the fixed-point map's own wall extraction
     * and the warm-start bootstrap use ONE expression — no second copy to drift.
     */
    const sampleWall = (T: ArrayLike<number>): Float64Array => {
      const out = new Float64Array(nFaces);
      for (let i = 0; i < nFaces; i++) {
        if (sub[i] === 1) {
          const v = T[wetted[i]];
          out[i] = Number.isFinite(v) ? v : Tsat;
        } else {
          out[i] = Tsat;
        }
      }
      return out;
    };

    const buildRobin = (hFace: Float64Array): RobinFace[] =>
      buildFloodedRobin({ nx, ny, dx, wetted, kminSolid, kmaxSolid, floodLevel, floodVaporH, Tsat, hFace });

    // --- degenerate cases (evaluated BEFORE the loop) ----------------------------
    if (nSubmerged === 0 && floodVaporH === 0) {
      const w = floodedNoWetted();
      coreWarnings.push(w);
      return { kind: 'error', error: w.message, warnings: coreWarnings };
    }
    if (nSubmerged === 0) {
      // Vapor-only: h is level-independent, one solve at final tolerance suffices.
      coreWarnings.push(floodedNoSubmerged());
      progress(30, 'vapor-space conduction solve');
      const robin = buildRobin(new Float64Array(nFaces));
      const sol = solve(robin, Math.min(FINAL_TOL, input.tolerance ?? FINAL_TOL));
      // A hard-failed vapor-only solve is no more usable than a hard-failed submerged
      // bootstrap: flag it so the charge loop never attaches readouts to a failed
      // iterate (Gate-P3 finding — the presence rule must not depend on which branch
      // the failure happened in).
      return {
        kind: 'ok',
        sol,
        robin,
        warnings: coreWarnings,
        Q: 0,
        chfRatio: 0,
        chfEvaluable: false, // D-V4-8: nothing submerged ⇒ no pool-boiling CHF bound to enforce
        // E12: the vapor-only path runs NO CHF check at all, so it stays silent about the jet
        // too — identities only (mirror of the native early return).
        jetApplied: false,
        jetMultiplier: 1,
        jetCapped: false,
        jetFloored: false,
        hardFailed: !sol.ok,
      };
    }

    // Cooper envelope check — pushed once per solve, only when the pool closure
    // actually runs (the vapor-only path above never evaluates Cooper).
    if (pr < COOPER_PR_LO || pr > COOPER_PR_HI || molarG < COOPER_M_LO || molarG > COOPER_M_HI) {
      coreWarnings.push(cooperRange());
    }

    // --- E12δ (#57): THE ELIGIBILITY VERDICT IS THIS ITERATE'S OWN ------------------------------
    // The guard tests the ELIGIBLE set, not the footprint: the seam below walks SUBMERGED faces
    // only (`if (sub[i] !== 1) continue`), so the set that can actually receive the credit is
    // footprint ∧ submerged. Testing the footprint alone let a jet aimed at a DRY top face
    // report `applied` with a full transfer/cap/override advisory surface while no face received
    // anything — on a solid plate every `+z` face lives in the top layer, so ANY floodLevel < 1
    // made the credit structurally impossible.
    //
    // WHICH LEVEL — the DIRECTION GUARANTEE. The verdict is computed here, from THIS solve's own
    // `sub`, i.e. at exactly the level whose faces the seam is about to divide. That makes the
    // guarantee two-sided and unconditional on every arm, M1 and chargeInverse alike:
    // `applied` is true if and only if at least one face receives the credit at the level the run
    // reports. No credit that could have landed is dropped, AND no credit is reported that landed
    // on nothing. The charge loop's accepted iterate carries its own verdict out through
    // CoreOutcome, exactly as it carries its own chfRatio, so the accepted iterate's verdict is
    // the run's verdict. (The multiplier itself is still resolved once per run and is genuinely
    // level-independent; only eligibility moves.) On the M1 arm this is the same mask at the same
    // level as before — byte-identical.
    let levelJet = jetResolved;
    let jetFace: Uint8Array | null = null;
    if (levelJet.applied && jetCandidate !== null) {
      const candidate = Uint8Array.from(jetCandidate);
      let eligible = false;
      for (let f = 0; f < candidate.length; f++) {
        if (sub[f] !== 1) candidate[f] = 0;
        else if (candidate[f] === 1) eligible = true;
      }
      if (eligible) {
        jetFace = candidate;
      } else {
        // A syntactically valid rect can still miss the physical top-facing surface entirely, or
        // hit one that is above the liquid line. Withdraw the credit before publishing
        // diagnostics so no override/transfer/cap advisory can claim an effective ceiling that
        // lands on no face.
        levelJet = {
          ...levelJet,
          multiplier: 1,
          applied: false,
          capped: false,
          floored: false,
          reasons: ['targetNoOverlap'],
        };
      }
    }
    // The per-face divisor scale. `applied` false ⇒ 1.0 exactly ⇒ q/1.0 === q in IEEE-754, so
    // the walk below is byte-identical to the pre-E12 walk on every jet-absent run.
    const jetM = levelJet.applied ? levelJet.multiplier : 1;

    // E12: the jet warnings ride the SAME emission point as cooperRange — once per solve that
    // actually runs the pool closure, never on the vapor-only path above (no CHF check runs
    // there), so the charge loop's keep-only-the-accepted-iterate rule applies to them unchanged.
    if (flooded.jet) {
      for (const jw of buildJetWarnings(levelJet)) coreWarnings.push(jw);
    }

    // --- one evaluation of G (w = null ⇒ bootstrap at uniform flux) --------------
    let prevT: Float64Array | undefined;
    let prevQ: number | null = null;

    const evalG = (w: Float64Array | null): Evaluation => {
      const h = new Float64Array(nFaces);
      if (w === null) {
        // Bootstrap: uniform flux guess over the submerged faces.
        const qpp0 = Math.max(0, args.appliedPower) / (nSubmerged * faceArea);
        const h0 = cooperPoolH(pr, molarG, qpp0);
        for (let i = 0; i < nFaces; i++) {
          if (sub[i] === 1) h[i] = h0;
        }
      } else {
        // Exact Cooper closure at the LAGGED wall field (lagged wall-flux Picard).
        for (let i = 0; i < nFaces; i++) {
          if (sub[i] !== 1) continue;
          const dT = w[i] - Tsat;
          if (dT > 0) {
            const q = Math.pow(K * dT, 1 / 0.33);
            h[i] = q / dT;
          }
          // dT <= 0 ⇒ h stays 0: subcooled face, no Robin entry (robin.ts skip).
        }
      }
      const robin = buildRobin(h);
      const sol = solve(robin, LADDER_TOL, prevT);
      prevT = sol.T;
      const wNext = sampleWall(sol.T);
      let Q = 0;
      for (let i = 0; i < nFaces; i++) {
        if (sub[i] === 1) Q += h[i] * faceArea * (wNext[i] - Tsat);
      }
      const qRes = prevQ === null ? Number.POSITIVE_INFINITY : Math.abs(Q - prevQ) / Math.max(Math.abs(Q), 1e-12);
      prevQ = Q;
      let fNorm = Number.POSITIVE_INFINITY;
      if (w) {
        fNorm = 0;
        for (let i = 0; i < nFaces; i++) {
          if (sub[i] === 1) fNorm = Math.max(fNorm, Math.abs(wNext[i] - w[i]));
        }
      }
      return { wNext, sol, robin, h, Q, qRes, fNorm };
    };

    // --- bootstrap + damped Picard fixed point ------------------------------------
    /** Hard solver failure (e.g. singular system): no wall field to iterate on. Hand the failed
     *  solution to the caller's post-processing (ok stays false there; floodedPool never falls back
     *  to another mode). Checked on the FIRST evaluation of whichever bootstrap ran. */
    const hardFailOutcome = (ev: Evaluation): CoreOutcome => ({
      kind: 'ok', sol: ev.sol, robin: ev.robin, warnings: coreWarnings, Q: ev.Q, chfRatio: 0, chfEvaluable: false,
      jetApplied: levelJet.applied, jetMultiplier: jetM, jetCapped: levelJet.capped,
      jetFloored: levelJet.floored, hardFailed: true,
    });
    /**
     * Is a sampled warm wall field USABLE as a Picard bootstrap? ONE predicate, two conditions, both
     * expressed through the CONDUCTANCE the field would seed:
     *
     *   hSum = Σ h(dT_i)·A_face over submerged faces, with the SAME exact Cooper closure evalG runs
     *          below (dT = w_i − Tsat; q = (K·dT)^(1/0.33); h = q/dT for dT > 0, else 0)
     *
     *   (a) hSum > 0 — the ORIGINAL v0.7.1 singularity guard, restated. hSum is zero exactly when no
     *       submerged face is above the new Tsat, i.e. the Cooper closure yields h = 0 everywhere and
     *       buildFloodedRobin emits no submerged entry at all. A warm field sampled from a COLDER pool
     *       state does this (dT ≤ 0 everywhere): with floodVaporH = 0 the conduction system is then
     *       provably singular; with floodVaporH > 0 it is merely strictly worse than the uniform-flux
     *       guess. Found by the native transliteration lane, 2026-08-12.
     *   (b) appliedPower / hSum ≤ WARMSTART_MAX_IMPLIED_SUPERHEAT_K — the v0.7.2 ADEQUACY condition
     *       (2026-08-12 review finding 4). (a) alone is a BOOLEAN edge of a CONTINUOUS quantity, so it
     *       leaves a marginal band open: cut the new Tsat just under the previous candidate's PEAK
     *       wall temperature and a handful of faces survive at dT ~ 0.1 K, where h ∝ dT^2.03 → ~1 W/m²K
     *       against the thousands the load needs. The guard passed, the first iterate's wall blew up to
     *       1e3–1e5 K, recovery is only ~0.6× per evaluation, and the 12-evaluation cap shipped the
     *       best-fNorm garbage iterate with ok:true — while the coupled orchestrator's probePlate reads
     *       Tj/over off it and DISCARDS the FLOODED_OUTER_NOT_CONVERGED tell. Measured on the box rig:
     *       shipped Tmax 4629.41 K against a true 291.58 K. The quotient is exactly the uniform
     *       superheat the seeded set would need to carry the load, so the bound reads as physics.
     *
     * The coupled search steps its candidates in LOAD, and each candidate re-solves the cycle for its
     * own pool pressure, so a low-load → high-load step raises Tsat through (and eventually above) the
     * previous candidate's wall field — the inversion is a NORMAL move in the search, not a pathology,
     * and the marginal band is the boundary layer the old boolean left open.
     *
     * Determinism: a pure function of the sampled field, Tsat and args.appliedPower — no history, no
     * tolerance-dependent branching — and the fallback reduces to the cold bootstrap EXACTLY.
     */
    const warmWallUsable = (wWarm: Float64Array): boolean => {
      let hSum = 0;
      for (let i = 0; i < nFaces; i++) {
        if (sub[i] !== 1) continue;
        const dT = wWarm[i] - Tsat;
        if (dT > 0) {
          const q = Math.pow(K * dT, 1 / 0.33);
          hSum += (q / dT) * faceArea;
        }
      }
      if (!(hSum > 0)) return false; // (a) zero seeded pool conductance ⇒ zero Robin entries
      return Math.max(0, args.appliedPower) / hSum <= WARMSTART_MAX_IMPLIED_SUPERHEAT_K; // (b)
    };

    let evals = 0;
    let w: Float64Array;
    /** True until the first fixed-point evaluation has been hard-failure-checked. */
    let firstEvalUnchecked = false;
    const wWarm = useWarmStart && warmT ? sampleWall(warmT) : null;
    if (warmT !== null && wWarm !== null && warmWallUsable(wWarm)) {
      // v0.7 warm start: SAMPLING replaces the uniform-flux bootstrap EVALUATION (its only product is
      // the initial wall field), and the warm field also seeds the first ladder solve via prevT. So
      // `evals` legitimately starts at 0 — one fewer conduction solve, not one more.
      progress(26, 'warm-start wall field');
      prevT = warmT;
      w = wWarm;
      firstEvalUnchecked = true;
    } else {
      // Cold uniform-flux bootstrap — the EXACT pre-v0.7 path, reached when no warm field was offered
      // OR when the offered one is unusable (see warmWallUsable). `prevT` is deliberately left
      // untouched here so the first ladder solve starts from the constant-field guess, byte-identically.
      progress(26, 'bootstrap conduction solve');
      const boot = evalG(null);
      evals++;
      if (!boot.sol.ok && boot.sol.error) return hardFailOutcome(boot);
      w = boot.wNext;
    }

    let accepted: Evaluation | null = null;
    let best: Evaluation | null = null;
    let growthStreak = 0;
    let prevFNorm = Number.POSITIVE_INFINITY;

    while (evals < FLOODED_MAX_OUTER) {
      progress(30 + Math.round((55 * evals) / FLOODED_MAX_OUTER), `outer evaluation ${evals + 1}/${FLOODED_MAX_OUTER}`);
      const ev = evalG(w);
      evals++;
      if (firstEvalUnchecked) {
        // Warm path only (the cold path cleared this flag): give the warm start's first solve the SAME
        // hard-failure guard the uniform-flux bootstrap gets, so a singular system still bails at once
        // instead of burning the whole evaluation cap. Never taken on the cold path ⇒ byte-identical.
        firstEvalUnchecked = false;
        if (!ev.sol.ok && ev.sol.error) return hardFailOutcome(ev);
        // v0.7.2 layer 2 (finding 4): DIVERGENCE RESTART. A first step this large is not a slow start,
        // it is a blow-up — the seeded Robin set cannot carry the load, the wall overshoots by orders
        // of magnitude, and the ~0.6×-per-evaluation recovery cannot get back inside W_TOL_K before the
        // cap. Discard the warm start and rerun from the cold uniform-flux bootstrap: `prevT`/`prevQ`
        // are reset so that bootstrap is the EXACT pre-v0.7 one (constant-field ladder start,
        // qRes = ∞), and `best`/`prevFNorm`/`growthStreak` are still untouched at this point, so the
        // continuation is the cold trajectory — one extra conduction solve, pathological case only.
        if (ev.fNorm > WARMSTART_DIVERGENCE_FNORM_K) {
          prevT = undefined;
          prevQ = null;
          const reboot = evalG(null);
          // The rejected warm evaluation is EXTRA work, not one of the cold trajectory's capped
          // evaluations. Reset to the exact post-bootstrap cold state so the remaining budget and
          // every subsequent acceptance decision are byte-identical to a cold-started run.
          evals = 1;
          if (!reboot.sol.ok && reboot.sol.error) return hardFailOutcome(reboot);
          w = reboot.wNext;
          continue;
        }
      }

      if (best === null || ev.fNorm < best.fNorm) best = ev;
      if (ev.fNorm < W_TOL_K && ev.qRes < Q_TOL_REL) {
        accepted = ev;
        break;
      }

      // Growth safeguard: two consecutive residual increases → one damped step.
      if (ev.fNorm > prevFNorm) growthStreak++;
      else growthStreak = 0;
      prevFNorm = ev.fNorm;

      const omega = growthStreak >= 2 ? SAFEGUARD_OMEGA : PICARD_OMEGA;
      const wNew = new Float64Array(nFaces);
      for (let i = 0; i < nFaces; i++) wNew[i] = w[i] + omega * (ev.wNext[i] - w[i]);
      w = wNew;
      if (growthStreak >= 2) growthStreak = 0;
    }

    if (!accepted) {
      accepted = best as Evaluation;
      coreWarnings.push(floodedOuterNotConverged(accepted.fNorm, evals));
    }

    // --- final polish solve at 1e-6 with the accepted robin set --------------------
    progress(90, 'final conduction solve');
    const solF = solve(accepted.robin, Math.min(FINAL_TOL, input.tolerance ?? FINAL_TOL), accepted.sol.T);

    // --- post-solve diagnostics: peak pool flux vs the EFFECTIVE CHF ceiling ---------
    // E12 (D-E12-1) THE ONE SEAM. Each submerged face is ratioed against ITS OWN ceiling —
    // M_face·qCHF, with M_face the jet multiplier inside the jet footprint and 1 outside — which
    // is algebraically the peak of (qpp_i / M_face) over one qCHF, the form used here so the
    // jet-absent path keeps the pre-E12 expression exactly. With no jet, M_face is 1.0 for every
    // face, `peakEffQpp` takes the identical branch sequence `peakQpp` did, and `chfRatio` below
    // is bit-for-bit the pre-E12 value.
    //
    // NOTE what is NOT here: no feedback into `accepted.h` (the Cooper closure is untouched,
    // D-E12-2), no second scalar (chfRatio remains THE stashed value every downstream consumer
    // reads), and no change to QFinal — the jet moves a CEILING, never a duty.
    let peakEffQpp = 0;
    let QFinal = 0;
    for (let i = 0; i < nFaces; i++) {
      if (sub[i] !== 1) continue;
      const Tc = solF.T[wetted[i]];
      if (!Number.isFinite(Tc)) continue;
      const qpp = accepted.h[i] * (Tc - Tsat);
      QFinal += qpp * faceArea;
      const mFace = jetFace !== null && jetFace[i] === 1 ? jetM : 1;
      const effQpp = mFace === 1 ? qpp : qpp / mFace;
      if (effQpp > peakEffQpp) peakEffQpp = effQpp;
    }
    const qCHF = zuberCHF(sat.rhoF, sat.rhoG, sat.hfg, sat.sigma);
    let chfRatio = 0;
    // D-V4-8: qCHF finite & positive ⇒ the Zuber-CHF bound is enforceable (solve-for's feasibility
    // test); the all-invalid-σ case (qCHF non-finite) leaves it UNenforceable and chfRatio at 0.
    // E12 composes with this rather than around it: an inevaluable bound stays inevaluable, and
    // the jet resolver independently withdraws its credit when the Zuber ceiling is unavailable,
    // so there is no state where a jet-scaled bogus bound could be enforced.
    const chfEvaluable = Number.isFinite(qCHF) && qCHF > 0;
    if (chfEvaluable) {
      chfRatio = peakEffQpp / qCHF;
      if (chfRatio >= CHF_WARN_RATIO)
        coreWarnings.push(floodedChfMargin(chfRatio, levelJet.applied, jetM));
    }

    return {
      kind: 'ok', sol: solF, robin: accepted.robin, warnings: coreWarnings, Q: QFinal, chfRatio, chfEvaluable,
      jetApplied: levelJet.applied, jetMultiplier: jetM, jetCapped: levelJet.capped,
      jetFloored: levelJet.floored, hardFailed: false,
    };
  };

  // --- E4/P3 M2: level-from-charge quasi-static outer loop --------------------------
  const chargeSpec = flooded.chargeInverse;
  if (chargeSpec) {
    // input.floodLevel is IGNORED on this path — the inverse owns the level
    // (no FLOOD_LEVEL_CLAMPED warning either; the key is never read).
    const profile = buildFreeVolumeProfile(grid, kminSolid, kmaxSolid);
    const rhoF = sat.rhoF;
    const rhoG = sat.rhoG;
    // hfg = hG − hF at the pool pressure (SatSample precomputes exactly that).
    const hfg = sat.hfg;

    const alphaAt = (qLiq: number): number =>
      ziviVoidFraction(characteristicQuality(qLiq, chargeSpec.mdotTotal, hfg), rhoG, rhoF);
    const levelAt = (alpha: number): LevelSolveResult =>
      solveLevelFromCharge({
        profile,
        rhoMix: mixtureDensity(alpha, rhoF, rhoG),
        rhoG,
        commandedKg: chargeSpec.commandedKg,
        externalInventoryKg: chargeSpec.externalInventoryKg,
      });
    const pushEdge = (edge: LevelEdge): void => {
      if (edge === 'insufficient') warnings.push(floodedChargeInsufficient());
      else if (edge === 'overcharged') warnings.push(floodedOvercharged());
    };

    // Bootstrap: α from x_char at Q_liq = total applied load.
    let cur = levelAt(alphaAt(Math.max(0, args.appliedPower)));
    let iter = 0;
    let best: { delta: number; core: Extract<CoreOutcome, { kind: 'ok' }>; next: LevelSolveResult; alpha: number } | null =
      null;
    let converged = false;

    while (iter < FLOODED_CHARGE_MAX_OUTER) {
      progress(null, `level-from-charge outer ${iter + 1}/${FLOODED_CHARGE_MAX_OUTER}`);
      // v0.7: the warm start is a field from a solve at a DIFFERENT load (and therefore a different
      // level), so it earns its keep on the FIRST level iterate only; later iterates are already in
      // the neighborhood the previous iterate left behind.
      const core = solveAtLevel(cur.levelFraction, iter === 0);
      iter++;

      if (core.kind === 'error') {
        // Degenerate level with no heat path (e.g. insufficient charge + adiabatic
        // vapor space): surface the edge that drove the level, then the P2 error.
        pushEdge(cur.edge);
        warnings.push(...core.warnings);
        return { ok: false, error: core.error, warnings };
      }
      if (core.hardFailed) {
        // Conduction hard failure: propagate the P2 behavior (the caller posts
        // NO_CONVERGENCE on !sol.ok). No charge readouts — the inverse never
        // reached a usable iterate. Still surface the edge that drove the level
        // (as the error branch above does), so an insufficient/overcharged
        // level is not silently dropped when the solve also hard-fails.
        pushEdge(cur.edge);
        warnings.push(...core.warnings);
        return {
          ok: true, sol: core.sol, robin: core.robin, Tsat, warnings,
          chfRatio: core.chfRatio, chfEvaluable: core.chfEvaluable,
          jetChfApplied: core.jetApplied, jetChfMultiplier: core.jetMultiplier,
          jetChfCapped: core.jetCapped, jetChfFloored: core.jetFloored,
        };
      }

      const alphaNext = alphaAt(core.Q);
      const next = levelAt(alphaNext);
      const delta = Math.abs(next.levelFraction - cur.levelFraction);
      if (best === null || delta < best.delta) best = { delta, core, next, alpha: alphaNext };
      if (delta < LEVEL_OUTER_TOL) {
        converged = true;
        break;
      }
      cur = next;
    }

    // best is non-null: the loop body ran at least once (cap ≥ 1) and every
    // continue-path iteration sets it.
    const acc = best as NonNullable<typeof best>;
    pushEdge(acc.next.edge);
    warnings.push(...acc.core.warnings);
    if (!converged) warnings.push(floodedLevelNotConverged(iter, acc.delta));
    // (chfRatio/chfEvaluable ride the FloodedOutcome below — D-V4-8, from the accepted iterate.)

    // Readouts describe the accepted level-equation solve (charge balance closes
    // exactly at next.levelFraction with the accepted α); the temperature field
    // is the P2 solve at the PREVIOUS iterate's level, within LEVEL_OUTER_TOL of
    // the reported level when converged. levelHeightM is in grid-local z
    // (origin-relative, like floodedZLevel): kminSolid·dx + level·(solid z-extent),
    // i.e. the solid z-min offset plus the level fraction of the solid z-extent.
    const charge: FloodedChargeResult = {
      levelFraction: acc.next.levelFraction,
      levelHeightM: floodedZLevel(kminSolid, kmaxSolid, dx, acc.next.levelFraction),
      swellFraction: acc.alpha,
      liquidMassKg: acc.next.liquidMassKg,
      vaporMassKg: acc.next.vaporMassKg,
      chfRatio: acc.core.chfRatio,
      outerIterations: iter,
      converged,
    };
    return {
      ok: true, sol: acc.core.sol, robin: acc.core.robin, Tsat, warnings, charge,
      chfRatio: acc.core.chfRatio, chfEvaluable: acc.core.chfEvaluable,
      jetChfApplied: acc.core.jetApplied, jetChfMultiplier: acc.core.jetMultiplier,
      jetChfCapped: acc.core.jetCapped, jetChfFloored: acc.core.jetFloored,
    };
  }

  // --- M1: user-set level (P2 behavior, byte-stable) ---------------------------------
  const rawLevel = input.floodLevel ?? 0.5;
  const floodLevel = clampFloodLevel(rawLevel);
  if (floodLevel !== rawLevel || !Number.isFinite(rawLevel)) {
    warnings.push(floodLevelClamped(rawLevel, floodLevel));
  }

  const core = solveAtLevel(floodLevel, true);
  warnings.push(...core.warnings);
  if (core.kind === 'error') {
    return { ok: false, error: core.error, warnings };
  }
  return {
    ok: true, sol: core.sol, robin: core.robin, Tsat, warnings,
    chfRatio: core.chfRatio, chfEvaluable: core.chfEvaluable,
    jetChfApplied: core.jetApplied, jetChfMultiplier: core.jetMultiplier,
    jetChfCapped: core.jetCapped, jetChfFloored: core.jetFloored,
  };
}
