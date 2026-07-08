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
 * Determinism: fixed safeguard rule, fixed evaluation cap, no Math.random /
 * Date; tolerance exits are data-deterministic (rulebook, ARCHITECTURE-v2 §8).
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
import type { PlateSimInput, SatTable, SimWarning } from '../../types';
import type { ConductionSolution, NeumannSource, RobinFace } from '../fdm';
import { solveConduction } from '../fdm';
import type { BoundaryFaces, VoxelGrid } from '../voxelize';
import { cooperPoolH, zuberCHF } from '../channels/correlations';
import { makeSatInterp } from '../channels/satTable';
import { buildFloodedRobin, classifySubmerged, floodedZLevel } from './robin';
import {
  cooperRange,
  floodedChfMargin,
  floodedNoSubmerged,
  floodedNoWetted,
  floodedOuterNotConverged,
  floodLevelClamped,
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

export function runFloodedPool(args: FloodedArgs): FloodedOutcome {
  const { input, grid, table, faces } = args;
  const flooded = input.flooded;
  const warnings: SimWarning[] = [];
  const progress = (pct: number, note: string): void => {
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

  // --- level + vapor-space inputs ----------------------------------------------
  const rawLevel = input.floodLevel ?? 0.5;
  let floodLevel = rawLevel;
  if (!(rawLevel >= 0)) floodLevel = 0;
  else if (!(rawLevel <= 1)) floodLevel = 1;
  if (floodLevel !== rawLevel || !Number.isFinite(rawLevel)) {
    warnings.push(floodLevelClamped(rawLevel, floodLevel));
  }
  const floodVaporH = input.floodVaporH !== undefined && input.floodVaporH > 0 ? input.floodVaporH : 0;

  // --- geometry: solid z-extent + submerged classification ----------------------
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

  const wetted = faces.wetted;
  const nFaces = wetted.length;
  const zLevel = floodedZLevel(kminSolid, kmaxSolid, dx, floodLevel);
  const sub = classifySubmerged(nx, ny, dx, wetted, zLevel);
  let nSubmerged = 0;
  for (let i = 0; i < nFaces; i++) {
    if (sub[i] === 1) nSubmerged++;
  }

  const buildRobin = (hFace: Float64Array): RobinFace[] =>
    buildFloodedRobin({ nx, ny, dx, wetted, kminSolid, kmaxSolid, floodLevel, floodVaporH, Tsat, hFace });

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

  // --- degenerate cases (evaluated BEFORE the loop) ------------------------------
  if (nSubmerged === 0 && floodVaporH === 0) {
    const w = floodedNoWetted();
    warnings.push(w);
    return { ok: false, error: w.message, warnings };
  }
  if (nSubmerged === 0) {
    // Vapor-only: h is level-independent, one solve at final tolerance suffices.
    warnings.push(floodedNoSubmerged());
    progress(30, 'vapor-space conduction solve');
    const robin = buildRobin(new Float64Array(nFaces));
    const sol = solve(robin, Math.min(FINAL_TOL, input.tolerance ?? FINAL_TOL));
    return { ok: true, sol, robin, Tsat, warnings };
  }

  // Cooper envelope check — pushed once per solve, only when the pool closure
  // actually runs (the vapor-only path above never evaluates Cooper).
  if (pr < COOPER_PR_LO || pr > COOPER_PR_HI || molarG < COOPER_M_LO || molarG > COOPER_M_HI) {
    warnings.push(cooperRange());
  }

  // --- one evaluation of G (w = null ⇒ bootstrap at uniform flux) ---------------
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
    const wNext = new Float64Array(nFaces);
    for (let i = 0; i < nFaces; i++) {
      if (sub[i] === 1) {
        const v = sol.T[wetted[i]];
        wNext[i] = Number.isFinite(v) ? v : Tsat;
      } else {
        wNext[i] = Tsat;
      }
    }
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
  progress(26, 'bootstrap conduction solve');
  let evals = 0;
  const boot = evalG(null);
  evals++;
  if (!boot.sol.ok && boot.sol.error) {
    // Hard solver failure (e.g. singular system): no wall field to iterate on.
    // Hand the failed solution to the caller's post-processing (ok stays false
    // there; floodedPool never falls back to another mode).
    return { ok: true, sol: boot.sol, robin: boot.robin, Tsat, warnings };
  }
  let w = boot.wNext;

  let accepted: Evaluation | null = null;
  let best: Evaluation | null = null;
  let growthStreak = 0;
  let prevFNorm = Number.POSITIVE_INFINITY;

  while (evals < FLOODED_MAX_OUTER) {
    progress(30 + Math.round((55 * evals) / FLOODED_MAX_OUTER), `outer evaluation ${evals + 1}/${FLOODED_MAX_OUTER}`);
    const ev = evalG(w);
    evals++;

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
    warnings.push(floodedOuterNotConverged(accepted.fNorm, evals));
  }

  // --- final polish solve at 1e-6 with the accepted robin set --------------------
  progress(90, 'final conduction solve');
  const solF = solve(accepted.robin, Math.min(FINAL_TOL, input.tolerance ?? FINAL_TOL), accepted.sol.T);

  // --- post-solve diagnostics: peak pool flux vs Zuber CHF ------------------------
  let peakQpp = 0;
  for (let i = 0; i < nFaces; i++) {
    if (sub[i] !== 1) continue;
    const Tc = solF.T[wetted[i]];
    if (!Number.isFinite(Tc)) continue;
    const qpp = accepted.h[i] * (Tc - Tsat);
    if (qpp > peakQpp) peakQpp = qpp;
  }
  const qCHF = zuberCHF(sat.rhoF, sat.rhoG, sat.hfg, sat.sigma);
  if (Number.isFinite(qCHF) && qCHF > 0) {
    const ratio = peakQpp / qCHF;
    if (ratio >= CHF_WARN_RATIO) warnings.push(floodedChfMargin(ratio));
  }

  return { ok: true, sol: solF, robin: accepted.robin, Tsat, warnings };
}
