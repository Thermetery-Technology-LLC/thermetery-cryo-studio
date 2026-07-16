/**
 * E7α.1 — bath family outer loop (LN2 pot / dry-ice bath). A CONTROLLED DUPLICATE of the flooded
 * wall-field solve (flooded/index.ts:255-421, D-E7-2) with the per-face closure INJECTED and the
 * liquid level taken from the POURED amount (bath/fill.ts) instead of a user-set level or the E4
 * charge inverse. The E4 flooded solver is NOT refactored — deliberate local duplication of a
 * small, well-specified loop is cheaper and safer than a shared-outer-loop refactor that would
 * risk drift on the two byte-frozen flooded goldens.
 *
 * Structure (mirrored from flooded, both engines):
 *   fill level → classifySubmerged (interior wetted faces) → damped Picard on the wall field
 *   (bootstrap uniform seed, per-family ω, the couple.ts growth safeguard) → best-iterate
 *   fallback + BATH_OUTER_NOT_CONVERGED → final polish solve at 1e-6 → Zuber-CHF diagnostic.
 * Per-family relaxation (D-E7-2): nucleatePool (Cooper h ∝ ΔT², Picard gain ≈ −2) uses ω = 0.4
 * exactly as flooded; naturalConvection (h ∝ ΔT^{1/4}, self-contractive) uses ω = 1.0 exactly as
 * the E1 wall loop. Both share the SAFEGUARD_OMEGA = 0.25 two-growth safeguard.
 *
 * Robin/level/submerged reuse flooded/robin.ts + flooded/level.ts READ-ONLY (D-E7-2): the vapor
 * space is adiabatic (floodVaporH = 0 — the pot is open, D-E7-4), and the Robin Tf is TfluidRef
 * (Tsat for nucleate, Tbath for natural). Determinism: fixed caps, no Date.now / Math.random,
 * tolerance exits data-deterministic (rulebook §8 outer-CHT row).
 */
import type {
  BathFamily,
  PlateSimInput,
  ResultProvenance,
  SatTable,
  SimWarning,
  SolveAudit,
} from '../../types';
import type { ConductionSolution, NeumannSource, RobinFace } from '../fdm';
import { solveConduction } from '../fdm';
import type { BoundaryFaces, VoxelGrid } from '../voxelize';
import { VOID_INTERNAL } from '../voxelize';
import { zuberCHF } from '../channels/correlations';
import { makeSatInterp } from '../channels/satTable';
import { buildFloodedRobin, classifySubmerged, floodedZLevel } from '../flooded/robin';
import { E7_BATH_ENGINE_VERSION } from './version';
import {
  makeNaturalConvectionClosure,
  makeNucleatePoolClosure,
  type BathClosure,
  type BathLiquidProps,
} from './closures';
import { buildCavityFreeVolumeProfile, resolvePouredVolume, solveBathLevel } from './fill';
import type { TecFold } from '../tec/fold';
import { bathFluidFloorPa, bathFluidUsesTable, bathPressureFloorVerdict } from './fluids';
import {
  bathBelowFluidFloor,
  bathEmpty,
  bathLoopInvalid,
  bathNearFluidFloor,
  bathNoSubmerged,
  bathOuterNotConverged,
  bathOverfilled,
  bathPouredAmbiguous,
  bathTableMissing,
} from './warnings';

const PICARD_OMEGA_NUCLEATE = 0.4;
const PICARD_OMEGA_NATURAL = 1.0;
const SAFEGUARD_OMEGA = 0.25;
const W_TOL_K = 0.05;
const Q_TOL_REL = 0.01;
const LADDER_TOL = 1e-5;
const FINAL_TOL = 1e-6;
/** Outer-evaluation cap (bootstrap counts as evaluation 1), mirrored from flooded. */
export const BATH_MAX_OUTER = 12;

/** Default open-pot pressure (nucleatePool), Pa — open atmosphere (D-E7-4). */
export const BATH_DEFAULT_PRESSURE = 101325;
/** Default bath bulk temperature (naturalConvection), K — CO₂ sublimation at 1 atm (D-E7-5). */
export const BATH_DEFAULT_TBATH = 194.7;

/** Cooper (1984) fitted envelope (reused from flooded for the LN2 pool). The LOW-pr bound moved
 *  to COOPER_PR_FLOOR (bath/fluids.ts) + BATH_LOWPR_COOPER at ε; the HIGH-pr + molar-mass bounds
 *  stay here as the generic COOPER_RANGE advisory (D-E7-24 rev). */
const COOPER_PR_HI = 0.9;
const COOPER_M_LO = 2;
const COOPER_M_HI = 200;

export interface BathArgs {
  /** PlateSimInput with `bath` present (caller-checked). */
  input: PlateSimInput;
  grid: VoxelGrid;
  /** Sealed classification (classifyVoidsSealed with the pot rim seal, D-E7-18). */
  cls: Uint8Array;
  /** Interior-cavity wetted faces (collectBoundaryFaces internalChannels-style + dir). */
  faces: BoundaryFaces;
  /** Nitrogen SatTable for nucleatePool (prepareBathRun, E7α.3). */
  table: SatTable | null;
  /** IPA liquid props for naturalConvection (ipaProps.ts, E7α.3). */
  naturalProps: BathLiquidProps | null;
  /** Neumann loads built by the caller exactly as in the E0 path. */
  neumann: NeumannSource[];
  /** Total applied load power, W (bootstrap flux guess). */
  appliedPower: number;
  /**
   * E7γ (D-E7-13): optional folded-TEC helper. When present, the TEC-carrying rects' Neumann load
   * is re-solved from the latest base temperatures at each outer iterate (the fold seam) instead of
   * the fixed `neumann`. Absent ⇒ `neumann` is used unchanged and the bath solve is byte-identical.
   */
  tecFold?: TecFold;
  onProgress?: (pct: number | null, note: string) => void;
}

/** Primary bath readouts the caller (α.1 finalize) + the α.2 decoration consume. */
export interface BathSolveReadouts {
  family: BathFamily;
  levelFraction: number;
  levelHeightM: number;
  submergedArea: number;
  /** Polished pool duty at the converged field, W (QFinal — the boil-off anchor, D-E7-7). */
  poolDuty: number;
  /** Poured mass, kg (boil-off / time-to-dry anchor, D-E7-3). */
  mPoured: number;
  /** Liquid density, kg/m³ (boil-off L/h conversion). */
  rhoLiq: number;
  /** BathSpec.fluid — drives the per-fluid family-caveat label + film-boiling threshold (E7ε). */
  fluid?: string;
  /** Pool saturation temperature, K (nucleatePool). */
  Tsat?: number;
  /** Latent heat, J/kg (nucleatePool). */
  hfg?: number;
  /** E7ε: pool pressure, Pa (nucleatePool) — drives the D-E7-24-rev decoration matrix. */
  pressurePa?: number;
  /** E7ε: reduced pressure P/Pcrit (nucleatePool) — drives BATH_LOWPR_COOPER. */
  pr?: number;
  /** E7ε: loop === 'closed' (nucleatePool) — condenser decoration + timeToDry suppression (D-E7-22). */
  loopClosed?: boolean;
  /** Peak wall superheat max(Tw − Tsat), K (nucleatePool). */
  peakWallSuperheat?: number;
  /** Peak submerged pool flux, W/m² (nucleatePool). */
  peakQpp?: number;
  /** Zuber CHF, W/m² (nucleatePool; 0/absent when unavailable). */
  qCHF?: number;
  /** Bath bulk temperature, K (naturalConvection). */
  Tbath?: number;
  /**
   * naturalConvection only: a submerged-face film temperature T_f = (Tw + Tbath)/2 left the
   * tabulated IPA band (props.inBand false). Transient (NOT a BathResult field) — the α.2
   * decoration turns it into BATH_IPA_PROPS_RANGE (D-E7-5).
   */
  ipaFilmTOutOfBand?: boolean;
}

export type BathOutcome =
  | {
      ok: true;
      sol: ConductionSolution;
      robin: RobinFace[];
      /** Fluid reference temperature for Rjc (Tsat or Tbath), K. */
      TfluidRef: number;
      readouts: BathSolveReadouts;
      /** Stamped IFF the bath path ran (engineVersion = E7_BATH_ENGINE_VERSION, D-E7-15). */
      provenance: ResultProvenance;
      warnings: SimWarning[];
    }
  | { ok: false; error: string; warnings: SimWarning[] };

/**
 * Bath provenance (D-E7-15): the E7 bath engine versions ITSELF here (result.provenance),
 * NEVER in the shared golden `engine` block. The outer-CHT + cg audits mirror the flooded/E1
 * provenance shape.
 */
function bathProvenance(evals: number, converged: boolean, accepted: Evaluation, sol: ConductionSolution, input: PlateSimInput): ResultProvenance {
  // Residuals must be finite (they serialize into the golden — the canonicalizer throws on
  // non-finite): a bootstrap-only iterate has fNorm = ∞, clamped to 0.
  const outerRes = Number.isFinite(accepted.fNorm) ? accepted.fNorm : 0;
  const cgRes = Number.isFinite(sol.residual) ? sol.residual : 0;
  const audits: SolveAudit[] = [
    { level: 'outerCHT', iterations: evals, cap: BATH_MAX_OUTER, residual: outerRes, converged },
    { level: 'cg', iterations: sol.iterations, cap: input.maxIterations ?? 5000, residual: cgRes, converged: sol.ok },
  ];
  return { backend: 'wasm-cpu', precision: 'f64', deterministic: 'byte', engineVersion: E7_BATH_ENGINE_VERSION, audits };
}

/** One evaluation of the fixed-point map G at the fixed poured level. */
interface Evaluation {
  wNext: Float64Array;
  sol: ConductionSolution;
  robin: RobinFace[];
  h: Float64Array;
  Q: number;
  qRes: number;
  fNorm: number;
}

/**
 * Horizontal characteristic length A_s/P (D-E7-6) from the submerged HORIZONTAL faces (dir 4/5):
 * A_s = |footprint|·dx², P = (boundary-edge count)·dx, so L_c = A_s/P = (|footprint|/edges)·dx —
 * plate-scale (independent of dx for a filled footprint), NOT a per-voxel dx² face. Returns 0
 * when there is no horizontal submerged footprint.
 */
function horizontalCharacteristicLength(
  nx: number,
  ny: number,
  dx: number,
  wetted: number[],
  dir: number[],
  sub: Uint8Array,
): number {
  const nxny = nx * ny;
  const footprint = new Set<number>();
  for (let i = 0; i < wetted.length; i++) {
    if (sub[i] !== 1) continue;
    if (dir[i] !== 4 && dir[i] !== 5) continue;
    const c = wetted[i];
    const col = c % nxny; // i + nx*j (z-independent column index)
    footprint.add(col);
  }
  if (footprint.size === 0) return 0;
  let edges = 0;
  for (const col of footprint) {
    const ci = col % nx;
    const cj = (col - ci) / nx;
    // A footprint cell contributes a boundary edge for each 4-neighbor not in the footprint.
    if (ci === 0 || !footprint.has(col - 1)) edges++;
    if (ci === nx - 1 || !footprint.has(col + 1)) edges++;
    if (cj === 0 || !footprint.has(col - nx)) edges++;
    if (cj === ny - 1 || !footprint.has(col + nx)) edges++;
  }
  if (edges === 0) return 0;
  return (footprint.size * dx * dx) / (edges * dx);
}

export function runBath(args: BathArgs): BathOutcome {
  const { input, grid, cls, faces } = args;
  const bath = input.bath;
  const warnings: SimWarning[] = [];
  const progress = (pct: number | null, note: string): void => {
    if (args.onProgress) args.onProgress(pct, note);
  };
  if (!bath) return { ok: false, error: 'bath spec absent', warnings };

  // E7ε (D-E7-22): a closed vapor loop is valid ONLY for a nucleate-pool (boiling) bath — a
  // natural-convection slurry has no vapor loop to close. Refuse rather than silently ignoring
  // the discriminant (BATH_LOOP_INVALID, critical). Absent loop ⇒ 'open' ⇒ never trips this.
  const loop = bath.loop ?? 'open';
  if (loop === 'closed' && bath.family !== 'nucleatePool') {
    const w = bathLoopInvalid();
    warnings.push(w);
    return { ok: false, error: w.message, warnings };
  }

  const { nx, ny, nz, dx, solid } = grid;
  const nxny = nx * ny;
  const faceArea = dx * dx;
  const wetted = faces.wetted;
  const nFaces = wetted.length;

  // --- solid z-extent (mirrors flooded/index.ts) ------------------------------------------------
  const layerHasSolid = (k: number): boolean => {
    for (let c = k * nxny; c < (k + 1) * nxny; c++) if (solid[c] === 1) return true;
    return false;
  };
  let kminSolid = 0;
  for (let k = 0; k < nz; k++) {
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

  // --- pool state + liquid density (family-specific) --------------------------------------------
  const family = bath.family;
  let TfluidRef: number;
  let rhoLiq: number;
  // nucleatePool raw data:
  let Tsat = 0;
  let hfg = 0;
  let pr = 0;
  let molarG = 0;
  let satRhoF = 0;
  let satRhoG = 0;
  let satSigma = 0;
  let poolPressurePa = 0; // E7ε: nucleatePool pool pressure (decoration matrix input)
  // naturalConvection:
  let Tbath = 0;
  let naturalProps: BathLiquidProps | null = null;

  if (family === 'nucleatePool') {
    if (!args.table) {
      const w = bathTableMissing(bath.fluid);
      warnings.push(w);
      return { ok: false, error: w.message, warnings };
    }
    const P = bath.pressure ?? BATH_DEFAULT_PRESSURE;
    poolPressurePa = P;
    // E7ε (D-E7-24 rev): per-fluid pressure floor. Below the triple-point / cited-band floor the
    // liquid would freeze / the data ends — REFUSE with BATH_BELOW_FLUID_FLOOR (critical) rather
    // than emitting a generic props error. Within a named margin above it, caveat (info).
    const floorVerdict = bathPressureFloorVerdict(bath.fluid, P);
    if (floorVerdict === 'below') {
      const w = bathBelowFluidFloor(bath.fluid, P, bathFluidFloorPa(bath.fluid));
      warnings.push(w);
      return { ok: false, error: w.message, warnings };
    }
    if (floorVerdict === 'near') {
      warnings.push(
        bathNearFluidFloor(bath.fluid, P, bathFluidFloorPa(bath.fluid), bathFluidUsesTable(bath.fluid)),
      );
    }
    const interp = makeSatInterp(args.table);
    const sat = interp.at(P);
    Tsat = sat.Tdew;
    hfg = sat.hfg;
    pr = P / args.table.Pcrit;
    molarG = args.table.molarMass * 1000; // SatTable stores kg/mol; Cooper needs g/mol.
    satRhoF = sat.rhoF;
    satRhoG = sat.rhoG;
    satSigma = sat.sigma;
    rhoLiq = sat.rhoF;
    TfluidRef = Tsat;
  } else {
    if (!args.naturalProps) {
      // The IPA liquid-property table lands in E7α.3; until then naturalConvection cannot solve.
      const w = bathTableMissing(bath.fluid);
      warnings.push(w);
      return { ok: false, error: w.message, warnings };
    }
    naturalProps = args.naturalProps;
    Tbath = bath.bathTemp ?? BATH_DEFAULT_TBATH;
    rhoLiq = naturalProps.at(Tbath).rho;
    TfluidRef = Tbath;
  }
  // BathSpec.fluid drives the per-fluid family-caveat label + film-boiling threshold in the
  // decoration (E7ε review physics#1/#2). Family-independent — set once here.
  const fluid = bath.fluid;

  // --- poured amount → fill level on the interior-cavity profile (D-E7-3) ------------------------
  const poured = resolvePouredVolume(bath.poured, rhoLiq);
  if (poured.ambiguous) warnings.push(bathPouredAmbiguous());
  const profile = buildCavityFreeVolumeProfile({ nx, ny, dx }, cls, kminSolid, kmaxSolid);
  const level = solveBathLevel(profile, poured.volumeM3);
  if (level.edge === 'empty') warnings.push(bathEmpty());
  else if (level.edge === 'overfilled') warnings.push(bathOverfilled());
  const levelFraction = level.levelFraction;
  const zLevel = floodedZLevel(kminSolid, kmaxSolid, dx, levelFraction);
  const levelHeightM = zLevel;

  // --- submerged interior faces -----------------------------------------------------------------
  const sub = classifySubmerged(nx, ny, dx, wetted, zLevel);
  let nSubmerged = 0;
  for (let i = 0; i < nFaces; i++) if (sub[i] === 1) nSubmerged++;
  const submergedArea = nSubmerged * faceArea;
  const mPoured = poured.massKg;

  if (nSubmerged === 0) {
    // Adiabatic vapor space (D-E7-4) + no submerged face ⇒ no heat-rejection path (like flooded
    // NO_WETTED). BATH_NO_SUBMERGED (critical) — nothing to solve.
    const w = bathNoSubmerged();
    warnings.push(w);
    return { ok: false, error: w.message, warnings };
  }

  // --- Cooper-envelope advisory (nucleatePool only, reused code) ---------------------------------
  // E7ε (D-E7-24 rev): the LOW-pr branch is now owned by BATH_LOWPR_COOPER (warning, in the
  // decoration) so a deep-pumped / sub-ambient pool gets a single bath-namespaced envelope signal.
  // The generic COOPER_RANGE info retains the HIGH-pr and molar-mass branches — the latter is the
  // dielectric molar-mass extrapolation caveat (Novec 649 M ≈ 316 g/mol > 200, review physics#4).
  if (family === 'nucleatePool' && (pr > COOPER_PR_HI || molarG < COOPER_M_LO || molarG > COOPER_M_HI)) {
    warnings.push({
      code: 'COOPER_RANGE',
      // ε dropped the pr < 0.001 branch (now BATH_LOWPR_COOPER), so this advisory no longer owns a
      // low-pr floor — the message must not advertise the removed "0.001-" bound (review parity#3).
      severity: 'info',
      message:
        'pool state outside the Cooper envelope (pr up to 0.9, M 2-200 g/mol — a low-pr pool is ' +
        'flagged separately as BATH_LOWPR_COOPER) — extrapolated',
    });
  }

  // --- closure (per-family, D-E7-2/D-E7-6) ------------------------------------------------------
  let closure: BathClosure;
  if (family === 'nucleatePool') {
    closure = makeNucleatePoolClosure({
      pr,
      molarG,
      Tsat,
      sub,
      nSubmerged,
      faceArea,
      appliedPower: args.appliedPower,
    });
  } else {
    // Vertical Churchill-Chu L_c origins at the CAVITY FLOOR — the interior void's lowest wetted z
    // — NOT the pot's exterior base (kminSolid·dx). The solid below the cavity floor is not a
    // wetted vertical plate, so seating L there overstates the vertical L_c and biases Rjc high
    // (rev. 2026-07-16 post-α-review, physics#1 / D-E7-6). kFloorCavity = the lowest layer holding
    // an interior VOID_INTERNAL cell (same interior-cavity scan as bath/fill.ts).
    let kFloorCavity = kmaxSolid;
    for (let k = kminSolid; k <= kmaxSolid; k++) {
      let hasInternal = false;
      for (let c = k * nxny; c < (k + 1) * nxny; c++) {
        if (cls[c] === VOID_INTERNAL) {
          hasInternal = true;
          break;
        }
      }
      if (hasInternal) {
        kFloorCavity = k;
        break;
      }
    }
    const zBottom = kFloorCavity * dx;
    const Lvertical = zLevel - zBottom;
    const Lhorizontal = horizontalCharacteristicLength(nx, ny, dx, wetted, faces.dir, sub);
    closure = makeNaturalConvectionClosure({
      Tbath,
      props: naturalProps as BathLiquidProps,
      sub,
      dir: faces.dir,
      Lvertical,
      Lhorizontal,
    });
  }
  const picardOmega = family === 'nucleatePool' ? PICARD_OMEGA_NUCLEATE : PICARD_OMEGA_NATURAL;

  // --- conduction solve helper ------------------------------------------------------------------
  // E7γ folded TEC (D-E7-13): when args.tecFold is present the TEC rects' Neumann load is re-solved
  // from the latest field each iterate (tecNeumann below), folded into THIS outer loop (no nested
  // loop). Absent ⇒ tecNeumann === args.neumann and the solve is byte-identical.
  let tecNeumann: NeumannSource[] = args.tecFold ? args.tecFold.neumannFor(null) : args.neumann;
  const solve = (robin: RobinFace[], tolerance: number, initialT?: Float64Array): ConductionSolution =>
    solveConduction({
      nx,
      ny,
      nz,
      dx,
      solid,
      k: input.material.k,
      robin,
      neumann: tecNeumann,
      tolerance,
      maxIterations: input.maxIterations,
      initialT,
    });

  const buildRobin = (hFace: Float64Array): RobinFace[] =>
    buildFloodedRobin({
      nx,
      ny,
      dx,
      wetted,
      kminSolid,
      kmaxSolid,
      floodLevel: levelFraction,
      floodVaporH: 0, // open pot: vapor space adiabatic (D-E7-4)
      Tsat: TfluidRef,
      hFace,
    });

  // --- one evaluation of G (w = null ⇒ bootstrap) -----------------------------------------------
  let prevT: Float64Array | undefined;
  let prevQ: number | null = null;
  const evalG = (w: Float64Array | null): Evaluation => {
    // E7γ folded TEC: advance the relaxed Qh from the PREVIOUS field before this solve, so the wall
    // fNorm (below) reflects the combined wall + TEC-load convergence (one loop). Bootstrap
    // (prevT undefined) keeps the die-power Qh initialised above.
    if (args.tecFold && prevT) tecNeumann = args.tecFold.neumannFor(prevT);
    const h = closure.h(w);
    const robin = buildRobin(h);
    const sol = solve(robin, LADDER_TOL, prevT);
    prevT = sol.T;
    const wNext = new Float64Array(nFaces);
    for (let i = 0; i < nFaces; i++) {
      if (sub[i] === 1) {
        const v = sol.T[wetted[i]];
        wNext[i] = Number.isFinite(v) ? v : TfluidRef;
      } else {
        wNext[i] = TfluidRef;
      }
    }
    let Q = 0;
    for (let i = 0; i < nFaces; i++) if (sub[i] === 1) Q += h[i] * faceArea * (wNext[i] - TfluidRef);
    const qRes = prevQ === null ? Number.POSITIVE_INFINITY : Math.abs(Q - prevQ) / Math.max(Math.abs(Q), 1e-12);
    prevQ = Q;
    let fNorm = Number.POSITIVE_INFINITY;
    if (w) {
      fNorm = 0;
      for (let i = 0; i < nFaces; i++) if (sub[i] === 1) fNorm = Math.max(fNorm, Math.abs(wNext[i] - w[i]));
    }
    return { wNext, sol, robin, h, Q, qRes, fNorm };
  };

  // --- bootstrap + damped Picard fixed point ----------------------------------------------------
  progress(26, 'bath bootstrap conduction solve');
  let evals = 0;
  const boot = evalG(null);
  evals++;
  if (!boot.sol.ok && boot.sol.error) {
    return {
      ok: true,
      sol: boot.sol,
      robin: boot.robin,
      TfluidRef,
      readouts: baseReadouts(),
      provenance: bathProvenance(evals, false, boot, boot.sol, input),
      warnings,
    };
  }
  let w = boot.wNext;
  let accepted: Evaluation | null = null;
  let best: Evaluation | null = null;
  let growthStreak = 0;
  let prevFNorm = Number.POSITIVE_INFINITY;

  while (evals < BATH_MAX_OUTER) {
    progress(30 + Math.round((55 * evals) / BATH_MAX_OUTER), `bath outer evaluation ${evals + 1}/${BATH_MAX_OUTER}`);
    const ev = evalG(w);
    evals++;
    if (best === null || ev.fNorm < best.fNorm) best = ev;
    if (ev.fNorm < W_TOL_K && ev.qRes < Q_TOL_REL) {
      accepted = ev;
      break;
    }
    if (ev.fNorm > prevFNorm) growthStreak++;
    else growthStreak = 0;
    prevFNorm = ev.fNorm;
    const omega = growthStreak >= 2 ? SAFEGUARD_OMEGA : picardOmega;
    const wNew = new Float64Array(nFaces);
    for (let i = 0; i < nFaces; i++) wNew[i] = w[i] + omega * (ev.wNext[i] - w[i]);
    w = wNew;
    if (growthStreak >= 2) growthStreak = 0;
  }

  const converged = accepted !== null;
  if (!accepted) {
    accepted = best as Evaluation;
    warnings.push(bathOuterNotConverged(accepted.fNorm, evals));
    // E7γ contracts MINOR 3 (γ-review): when the outer loop CAPS with the TEC load folded in, emit
    // TEC_NOT_CONVERGED alongside BATH_OUTER_NOT_CONVERGED — the honest signal that the reported Qh
    // (recomputed fresh from the capped field by finalize) may lag the load actually applied.
    // Distinct from the E0 algebraic TEC_THERMAL_RUNAWAY. When the loop CONVERGES this never fires:
    // the exit gate requires qRes < Q_TOL_REL, which (by pool-duty ≈ Σ applied Neumann) bounds the
    // per-iterate Qh step, so a converged exit is not Qh-lagged (γ-review folded-exit reconcile).
    if (args.tecFold) warnings.push(...args.tecFold.notConvergedWarnings());
  }

  // --- final polish solve at 1e-6 with the accepted robin set -----------------------------------
  progress(90, 'bath final conduction solve');
  const solF = solve(accepted.robin, Math.min(FINAL_TOL, input.tolerance ?? FINAL_TOL), accepted.sol.T);

  // --- post-solve diagnostics: pool duty, peak flux/superheat, Zuber CHF ------------------------
  let peakQpp = 0;
  let QFinal = 0;
  let peakSuperheat = 0;
  // naturalConvection: does any submerged-face film-T leave the IPA band? (D-E7-5). Checked on
  // the converged field so the honesty warning reflects the reported solution.
  let ipaFilmTOutOfBand = false;
  const bandCheck = family === 'naturalConvection' && naturalProps?.inBand ? naturalProps.inBand.bind(naturalProps) : null;
  for (let i = 0; i < nFaces; i++) {
    if (sub[i] !== 1) continue;
    const Tc = solF.T[wetted[i]];
    if (!Number.isFinite(Tc)) continue;
    const qpp = accepted.h[i] * (Tc - TfluidRef);
    QFinal += qpp * faceArea;
    if (qpp > peakQpp) peakQpp = qpp;
    const superheat = Tc - TfluidRef;
    if (superheat > peakSuperheat) peakSuperheat = superheat;
    if (bandCheck) {
      const filmT = 0.5 * (Tc + TfluidRef); // TfluidRef = Tbath for naturalConvection
      if (!bandCheck(filmT)) ipaFilmTOutOfBand = true;
    }
  }

  const readouts: BathSolveReadouts = {
    family,
    levelFraction,
    levelHeightM,
    submergedArea,
    poolDuty: QFinal,
    mPoured,
    rhoLiq,
    fluid,
  };
  if (family === 'nucleatePool') {
    readouts.Tsat = Tsat;
    readouts.hfg = hfg;
    readouts.peakWallSuperheat = peakSuperheat;
    readouts.peakQpp = peakQpp;
    const qCHF = zuberCHF(satRhoF, satRhoG, hfg, satSigma);
    readouts.qCHF = Number.isFinite(qCHF) && qCHF > 0 ? qCHF : 0;
    // E7ε: pressure-semantics + loop decoration inputs (D-E7-22/24 rev).
    readouts.pressurePa = poolPressurePa;
    readouts.pr = pr;
    readouts.loopClosed = loop === 'closed';
  } else {
    readouts.Tbath = Tbath;
    if (ipaFilmTOutOfBand) readouts.ipaFilmTOutOfBand = true;
  }

  return {
    ok: true,
    sol: solF,
    robin: accepted.robin,
    TfluidRef,
    readouts,
    provenance: bathProvenance(evals, converged, accepted, solF, input),
    warnings,
  };

  // Minimal readouts for a hard-failed bootstrap solve (no usable field to diagnose).
  function baseReadouts(): BathSolveReadouts {
    const r: BathSolveReadouts = { family, levelFraction, levelHeightM, submergedArea, poolDuty: 0, mPoured, rhoLiq, fluid };
    if (family === 'nucleatePool') {
      r.Tsat = Tsat;
      r.hfg = hfg;
    } else {
      r.Tbath = Tbath;
    }
    return r;
  }
}
