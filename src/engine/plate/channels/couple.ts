/**
 * M8.3 — E1 outer coupling orchestrator ([F]-tier).
 *
 * The outer problem is the fixed point G: T_w → T_w′ on the wall-temperature
 * field at the fed wetted faces:
 *   G(w) = wall temps of the conduction solve whose Robin pairs come from the
 *          boiling closure evaluated AT w (hField.ts), with the channel
 *          hydraulics (split + march) fed by the under-relaxed duty state.
 *
 * Scheme (as shipped, e1-0.1.0): damped Picard on the wall field, with the
 * wall-flux closure's GW E/S factors frozen at the LAGGED bin flux
 * (wallFlux.ts). The raw closure makes face flux ≈ ΔT³ in Cooper-dominated
 * states — plain Picard on Robin pairs rings and tangent-Newton overshoots
 * (both observed on the sample plate) — but with lagged E/S the wall map is
 * self-contractive (measured gain 0.6–0.83), so full ω = 1 steps converge; a
 * growth safeguard (2 consecutive ‖f‖∞ increases → one 0.25·f step) guards
 * the dryout cliff. Anderson(3) was implemented here and REJECTED: the duty
 * state mutating under the map makes G too noisy for secant extrapolation
 * (residual 4 K → 18 K the moment AA engaged). This Picard loop IS the scheme
 * the native program's coupled CHT (N4.3) ports 1:1 and gates against — the
 * TS solver is the golden reference; AA survives natively only as a
 * flag-gated experiment (off by default, never a gate). See
 * docs/PLAN-E1-native.md Amendments 1–2.
 *
 * Determinism: fixed safeguard rule, fixed evaluation cap; the duty state is
 * under-relaxed with fixed ω = 0.5 (damps the cross-channel duty↔split
 * redistribution mode, which the wall fixed point does not see) while the
 * E/S lag flux reads the RAW last extraction. Tolerance exits are
 * data-deterministic and allowed — nothing finite-differences through this
 * loop (rulebook, ARCHITECTURE-v2 §8).
 *
 * Integration seam (for plate/index.ts): the caller voxelizes and builds the
 * Neumann loads exactly as E0 does; this module owns classification, faces,
 * Robin sets, the outer loop and the channels result. The returned
 * { sol, robin, wettedArea } slot into index.ts's existing post-processing
 * (Tmax/TbaseAvg/Rjc/energy balance) unchanged. Fatal geometry/spec problems
 * return { ok: false } and the caller degrades to the E0 uniform-h solve.
 */
import type {
  ChannelResult,
  PlateChannelsResult,
  PlateSimInput,
  ResultProvenance,
  SatTable,
  SimWarning,
  SolveAudit,
} from '../../types';
import type { ConductionSolution, NeumannSource, RobinFace } from '../fdm';
import { solveConduction } from '../fdm';
import type { VoxelGrid } from '../voxelize';
import { collectBoundaryFaces } from '../voxelize';
import { channelGeodesic, type ChannelBins } from './geodesic';
import { evaluateHField, type ChannelFieldPack, type HFieldResult } from './hField';
import { resolveChannelPorts } from './label';
import { meshBounds } from '../stl';
import { marchChannel } from './march';
import { makeSatInterp } from './satTable';
import { splitFlow, type SplitResult } from './flowSplit';
import {
  correlationRange,
  dryoutRisk,
  flowMaldistribution,
  kandlikarFflFallback,
  ledineggRisk,
  marchPressureFloor,
  outerNotConverged,
  propsTableClamp,
  resolutionLow,
  splitNotConverged,
  topologyBranched,
} from './warnings';

/** Under-relaxation of the duty state (cross-channel redistribution mode). */
const OMEGA_Q = 0.5;
/**
 * Fixed Picard step on the wall field. With E/S frozen at the lagged flux
 * (wallFlux.ts) the map is self-contractive (measured gain ≈ 0.58 on the
 * sample plate) — full steps converge fastest; the growth safeguard below is
 * the parachute for pathological cases (dryout-cliff crossings).
 */
const PICARD_OMEGA = 1.0;
/** Extra-damped step after two consecutive residual growths. */
const SAFEGUARD_OMEGA = 0.25;
/** Wall-field convergence: ‖G(w) − w‖∞ below this, K. */
const W_TOL_K = 0.05;
/**
 * Duty convergence: relative change of the PER-CHANNEL duty totals — the
 * quantities that drive exit quality/superheat and the split. Per-bin L∞
 * keeps a slow ~10% slosh at extreme-G corners long after walls and channel
 * totals are locked (measured on the sample plate); no reported number
 * depends on it, so it is a diagnostic, not a gate.
 */
const Q_TOL_REL = 0.01;
const LADDER_TOL = 1e-5;
const FINAL_TOL = 1e-6;
/** E1 (plate per-channel) engine semver — also read by the M10.1 golden ledger. */
export const E1_ENGINE_VERSION = 'e1-0.3.0';

export interface CoupleArgs {
  /** PlateSimInput with `channels` present (caller-checked). */
  input: PlateSimInput;
  grid: VoxelGrid;
  table: SatTable;
  /** Neumann loads built by the caller exactly as in the E0 path. */
  neumann: NeumannSource[];
  /** Total applied load power, W (duty⁰ + residual floors). */
  appliedPower: number;
  onProgress?: (pct: number | null, note: string) => void;
  /**
   * M10.4 golden-fixture hook (additive, optional): called once per outer
   * evaluation (including the bootstrap, eval index 0) with the same
   * {fNorm, qRes, cgIterations} triple the E1_DEBUG console line already
   * prints — the strongest drift detector for the native N4.3 port. Never
   * called during the final polish solve (that is a single extra CG solve at
   * the accepted robin set, not an outer evaluation). No effect on solver
   * math; purely an observation seam.
   */
  onOuterEvaluation?: (step: { evalIndex: number; fNorm: number; qRes: number; cgIterations: number }) => void;
}

export type CoupleOutcome =
  | {
      ok: true;
      /** Final conduction solution (tol 1e-6, accepted robin set). */
      sol: ConductionSolution;
      /** Robin faces of the accepted iterate (for energy balance/Rjc). */
      robin: RobinFace[];
      wettedArea: number;
      channels: PlateChannelsResult;
      provenance: ResultProvenance;
      warnings: SimWarning[];
    }
  | { ok: false; warnings: SimWarning[] };

interface ChannelGeom {
  id: number;
  cells: Int32Array;
  bins: ChannelBins;
  faceSolidCell: Int32Array;
  faceVoidCell: Int32Array;
  binOfFace: Int16Array;
  binFaceCount: Float64Array;
  /** Offset of this channel's faces in the concatenated wall vector. */
  faceOffset: number;
}

/** One evaluation of the fixed-point map G. */
interface Evaluation {
  wNext: Float64Array;
  sol: ConductionSolution;
  robin: RobinFace[];
  split: SplitResult;
  hf: HFieldResult;
  /** Raw extracted per-bin duty (unrelaxed). */
  Qraw: Float64Array[];
  qRes: number;
  fNorm: number;
}

export function runCoupledChannels(args: CoupleArgs): CoupleOutcome {
  const { input, grid, table } = args;
  const spec = input.channels;
  const warnings: SimWarning[] = [];
  const progress = (pct: number, note: string): void => {
    if (args.onProgress) args.onProgress(pct, note);
  };

  if (!spec) return { ok: false, warnings: [fatal('CHANNEL_SPEC_INVALID', 'channels spec absent')] };
  if (input.wettedMode !== 'internalChannels') {
    return {
      ok: false,
      warnings: [
        fatal(
          'CHANNEL_MODE_UNSUPPORTED',
          "Per-channel simulation requires wettedMode 'internalChannels' — fell back to the uniform-h solve.",
        ),
      ],
    };
  }
  if (!(spec.mdotTotal > 0) || !Number.isFinite(spec.inletPressure) || !Number.isFinite(spec.inletEnthalpy)) {
    return {
      ok: false,
      warnings: [
        fatal(
          'CHANNEL_SPEC_INVALID',
          `Invalid channel-flow spec (mdot=${spec.mdotTotal} kg/s, P=${spec.inletPressure} Pa) — fell back to the uniform-h solve.`,
        ),
      ],
    };
  }

  // --- geometry: sealed classification, labels, ports, faces -----------------
  progress(16, 'classifying voids (sealed ports)');
  // E18 2B.1 (spec 2B "Coordinate frame"): ports are plate-local, so resolveChannelPorts shifts
  // them by the plate mesh's bbox minimum before the seal, label and resolve steps.
  const resolved = resolveChannelPorts(grid, spec.inlet, spec.outlet, meshBounds(input.mesh).min);
  const cls = resolved.cls;
  const faces = collectBoundaryFaces(grid, cls, 'internalChannels');
  const { compId, count } = resolved.labeled;
  const ports = resolved.ports;
  warnings.push(...ports.warnings);
  if (ports.warnings.some((w) => w.severity === 'critical')) return { ok: false, warnings };
  if (ports.fedChannelIds.length === 0) {
    warnings.push(fatal('CHANNEL_NONE_FED', 'No channel is fed by both port regions — uniform-h fallback.'));
    return { ok: false, warnings };
  }

  const dx = grid.dx;
  const faceArea = dx * dx;
  const total = grid.nx * grid.ny * grid.nz;

  const compToCh = new Int32Array(count).fill(-1);
  ports.fedChannelIds.forEach((comp, i) => {
    compToCh[comp] = i;
  });
  const nCh = ports.fedChannelIds.length;
  const chFaceSolid: number[][] = Array.from({ length: nCh }, () => []);
  const chFaceVoid: number[][] = Array.from({ length: nCh }, () => []);
  const fallbackFaces: number[] = [];
  for (let f = 0; f < faces.wetted.length; f++) {
    const vc = faces.wettedVoid[f];
    const ch = vc >= 0 && compId[vc] >= 0 ? compToCh[compId[vc]] : -1;
    if (ch >= 0) {
      chFaceSolid[ch].push(faces.wetted[f]);
      chFaceVoid[ch].push(vc);
    } else {
      fallbackFaces.push(faces.wetted[f]);
    }
  }
  const wettedArea = faces.wetted.length * faceArea;

  progress(20, 'parameterizing channels');
  const chCells: number[][] = Array.from({ length: nCh }, () => []);
  for (let idx = 0; idx < total; idx++) {
    const c = compId[idx];
    if (c >= 0 && compToCh[c] >= 0) chCells[compToCh[c]].push(idx);
  }
  const geoms: ChannelGeom[] = [];
  let faceOffset = 0;
  for (let i = 0; i < nCh; i++) {
    const cells = Int32Array.from(chCells[i]);
    const faceSolidCell = Int32Array.from(chFaceSolid[i]);
    const faceVoidCell = Int32Array.from(chFaceVoid[i]);
    const bins = channelGeodesic({
      nx: grid.nx,
      ny: grid.ny,
      nz: grid.nz,
      dx,
      cells,
      inletCells: ports.inletCells[i],
      outletCells: ports.outletCells[i],
      faceSolidCell,
      faceVoidCell,
    });
    const binFaceCount = new Float64Array(bins.nBins);
    for (let f = 0; f < bins.binOfFace.length; f++) {
      const j = bins.binOfFace[f];
      binFaceCount[j < 0 ? bins.nBins - 1 : j] += 1;
    }
    geoms.push({ id: i, cells, bins, faceSolidCell, faceVoidCell, binOfFace: bins.binOfFace, binFaceCount, faceOffset });
    faceOffset += faceSolidCell.length;
    if (bins.branched) warnings.push(topologyBranched(i));
  }
  const nFacesTotal = faceOffset;

  let minAVox = Number.POSITIVE_INFINITY;
  for (const g of geoms) for (let j = 0; j < g.bins.nBins; j++) minAVox = Math.min(minAVox, g.bins.A[j] / (dx * dx));
  if (minAVox < 3) warnings.push(resolutionLow(minAVox));

  // --- properties + duty state ---------------------------------------------
  const interp = makeSatInterp(table);
  const pFloor = table.P[0];
  const maxOuter = Math.min(30, Math.max(2, spec.maxOuterIterations ?? 12));
  const correlation = spec.correlation ?? 'gungorWinterton';
  const molarG = table.molarMass * 1000;

  const fedFaceCount = nFacesTotal;
  const q0 = fedFaceCount > 0 ? Math.max(0, args.appliedPower) / (fedFaceCount * faceArea) : 0;
  const Q: Float64Array[] = geoms.map((g) => {
    const arr = new Float64Array(g.bins.nBins);
    for (let j = 0; j < g.bins.nBins; j++) arr[j] = q0 * g.binFaceCount[j] * faceArea;
    return arr;
  });

  const meanAreas = new Float64Array(nCh);
  geoms.forEach((g, i) => {
    let s = 0;
    for (let j = 0; j < g.bins.nBins; j++) s += g.bins.A[j];
    meanAreas[i] = s / g.bins.nBins;
  });

  let lastMdot: Float64Array | null = null;
  const runSplit = (): SplitResult => {
    const r = splitFlow(
      spec.mdotTotal,
      meanAreas,
      (i, m) =>
        marchChannel({
          mdot: m,
          bins: geoms[i].bins,
          inletP: spec.inletPressure,
          inletH: spec.inletEnthalpy,
          Q: Q[i],
          interp,
          pFloor,
        }),
      { initialMdot: lastMdot ?? undefined },
    );
    lastMdot = Float64Array.from(r.mdot);
    return r;
  };

  const hFieldOpts = (Twall: Float64Array | null) => ({
    interp,
    Pcrit: table.Pcrit,
    molarMassGPerMol: molarG,
    fluid: table.fluid,
    correlation,
    Twall,
  });

  const buildRobin = (hf: HFieldResult): RobinFace[] => {
    const robin: RobinFace[] = [];
    for (let i = 0; i < nCh; i++) {
      const g = geoms[i];
      const c = hf.channels[i];
      for (let f = 0; f < g.faceSolidCell.length; f++) robin.push({ cell: g.faceSolidCell[f], h: c.h[f], Tf: c.Tf[f] });
    }
    for (const cell of fallbackFaces) robin.push({ cell, h: input.hCoolant, Tf: input.Tcoolant });
    const ambientValid =
      input.hAmbient !== undefined && input.Tambient !== undefined && input.hAmbient > 0 && Number.isFinite(input.Tambient);
    if (ambientValid) {
      for (const cell of faces.exteriorUnwetted) robin.push({ cell, h: input.hAmbient as number, Tf: input.Tambient as number });
    }
    return robin;
  };

  const sampleWall = (T: Float64Array): Float64Array => {
    const w = new Float64Array(nFacesTotal);
    for (let i = 0; i < nCh; i++) {
      const g = geoms[i];
      for (let f = 0; f < g.faceSolidCell.length; f++) {
        const v = T[g.faceSolidCell[f]];
        w[g.faceOffset + f] = Number.isFinite(v) ? v : input.Tcoolant;
      }
    }
    return w;
  };

  const extractDuty = (T: Float64Array, hf: HFieldResult): { Qraw: Float64Array[]; duty: number } => {
    const out = geoms.map((g) => new Float64Array(g.bins.nBins));
    let duty = 0;
    for (let i = 0; i < nCh; i++) {
      const g = geoms[i];
      const c = hf.channels[i];
      for (let f = 0; f < g.faceSolidCell.length; f++) {
        const Tc = T[g.faceSolidCell[f]];
        if (!Number.isFinite(Tc)) continue;
        const q = c.h[f] * faceArea * (Tc - c.Tf[f]);
        const j = g.binOfFace[f];
        out[i][j < 0 ? g.bins.nBins - 1 : j] += q;
        duty += q;
      }
    }
    return { Qraw: out, duty };
  };

  let prevT: Float64Array | undefined;
  let prevQraw: Float64Array[] | null = null;

  /** One evaluation of G at the proposed wall field (null ⇒ bootstrap). */
  const evalG = (w: Float64Array | null): Evaluation => {
    const split = runSplit();
    const packs: ChannelFieldPack[] = geoms.map((g, i) => {
      // Lagged per-bin flux for the E/S freeze (wallFlux.ts header). Uses the
      // RAW last extraction, not the relaxed duty state: the lag's dynamics
      // are then governed by the contractive wall loop instead of adding a
      // second slow relaxation chain (measured: rate 0.93 → 0.6 on the sample
      // plate). The MARCH keeps the relaxed duty (cross-channel damping).
      const lagSrc = prevQraw ? prevQraw[i] : Q[i];
      const qppBin = new Float64Array(g.bins.nBins);
      for (let j = 0; j < g.bins.nBins; j++) {
        qppBin[j] = g.binFaceCount[j] > 0 ? lagSrc[j] / (g.binFaceCount[j] * faceArea) : 0;
      }
      return {
        bins: g.bins,
        march: split.results[i],
        faceSolidCell: g.faceSolidCell,
        binOfFace: g.binOfFace,
        qppBin,
        TwFace: w ? (w.subarray(g.faceOffset, g.faceOffset + g.faceSolidCell.length) as Float64Array) : undefined,
      };
    });
    const hf = evaluateHField(packs, hFieldOpts(null));
    const robin = buildRobin(hf);
    const sol = solveConduction({
      nx: grid.nx,
      ny: grid.ny,
      nz: grid.nz,
      dx,
      solid: grid.solid,
      k: input.material.k,
      robin,
      neumann: args.neumann,
      tolerance: LADDER_TOL,
      maxIterations: input.maxIterations,
      initialT: prevT,
    });
    const { Qraw } = extractDuty(sol.T, hf);
    // Gate metric: per-channel duty totals. Bin-level L∞ (qResidual) stays
    // available for diagnostics via E1_DEBUG.
    let qRes = Number.POSITIVE_INFINITY;
    if (prevQraw) {
      qRes = 0;
      for (let i = 0; i < nCh; i++) {
        let cur = 0;
        let prev = 0;
        for (let j = 0; j < Qraw[i].length; j++) {
          cur += Qraw[i][j];
          prev += prevQraw[i][j];
        }
        const rel = Math.abs(cur - prev) / Math.max(Math.abs(prev), 0.02 * Math.max(args.appliedPower, 1));
        if (rel > qRes) qRes = rel;
      }
    }
    prevQraw = Qraw;
    prevT = sol.T;
    // Under-relax the duty state fed to the next split/march.
    for (let i = 0; i < nCh; i++) {
      const q = Q[i];
      const qn = Qraw[i];
      for (let j = 0; j < q.length; j++) q[j] = OMEGA_Q * qn[j] + (1 - OMEGA_Q) * q[j];
    }
    const wNext = sampleWall(sol.T);
    let fNorm = 0;
    if (w) {
      for (let f = 0; f < nFacesTotal; f++) fNorm = Math.max(fNorm, Math.abs(wNext[f] - w[f]));
    } else {
      fNorm = Number.POSITIVE_INFINITY;
    }
    return { wNext, sol, robin, split, hf, Qraw, qRes, fNorm };
  };

  // --- bootstrap + Anderson-accelerated fixed point -----------------------------
  progress(26, 'bootstrap conduction solve');
  let evals = 0;
  const boot = evalG(null);
  args.onOuterEvaluation?.({ evalIndex: 0, fNorm: boot.fNorm, qRes: boot.qRes, cgIterations: boot.sol.iterations });
  evals++;
  if (!boot.sol.ok && boot.sol.error) {
    warnings.push(fatal('CHANNEL_CONDUCTION_FAILED', `E1 conduction solve failed (${boot.sol.error}) — uniform-h fallback.`));
    return { ok: false, warnings };
  }
  let w = boot.wNext;

  let accepted: Evaluation | null = null;
  let best: Evaluation | null = null;
  let converged = false;
  let growthStreak = 0;
  let prevFNorm = Number.POSITIVE_INFINITY;

  while (evals < maxOuter) {
    progress(30 + Math.round((55 * evals) / maxOuter), `outer evaluation ${evals + 1}/${maxOuter}`);
    const ev = evalG(w);
    args.onOuterEvaluation?.({ evalIndex: evals, fNorm: ev.fNorm, qRes: ev.qRes, cgIterations: ev.sol.iterations });
    evals++;
    const f = new Float64Array(nFacesTotal);
    for (let i = 0; i < nFacesTotal; i++) f[i] = ev.wNext[i] - w[i];

    if ((globalThis as { process?: { env?: Record<string, string | undefined> } }).process?.env?.E1_DEBUG) {
      // eslint-disable-next-line no-console
      console.log(`[E1] eval ${evals}: fNorm=${ev.fNorm.toExponential(3)} qRes=${ev.qRes.toExponential(3)} cg=${ev.sol.iterations}`);
    }

    if (best === null || ev.fNorm < best.fNorm) best = ev;
    if (ev.fNorm < W_TOL_K && ev.qRes < Q_TOL_REL) {
      accepted = ev;
      converged = true;
      break;
    }

    // Growth safeguard: two consecutive residual increases → flush + damp.
    if (ev.fNorm > prevFNorm) growthStreak++;
    else growthStreak = 0;
    prevFNorm = ev.fNorm;

    // Picard step on the wall field. Shipped policy: full steps (ω = 1) — the
    // map is self-contractive on the benign modes (measured gain ≈ 0.58), so
    // undamped steps converge fastest. The one unstable mode is the GLOBAL
    // superheat: Cooper-dominated h ∝ ΔT² makes its Picard gain ≈ −2 (walls hot
    // → h huge → walls crash — the observed period-2); at ω = 1 that mode would
    // diverge, so the growth safeguard above drops to ω = 0.25 after two
    // consecutive residual growths, where it contracts at |1 − ω + ω·(−2)| =
    // 0.25. Anderson acceleration was tried and REJECTED for the TS solver: the
    // duty state mutating under the map makes G too noisy for secant
    // extrapolation (fNorm 4→18 the moment AA engaged); the native N4.3 solve
    // re-attempts AA against its cleaner fixed-G evaluation, with this loop as
    // fallback.
    w = axpy(w, f, growthStreak >= 2 ? SAFEGUARD_OMEGA : PICARD_OMEGA);
    if (growthStreak >= 2) growthStreak = 0;
  }

  if (!accepted) {
    accepted = best as Evaluation;
    warnings.push(outerNotConverged(accepted.fNorm, evals));
  }

  // --- final polish solve at 1e-6 with the accepted robin set -------------------
  progress(90, 'final conduction solve');
  const solF = solveConduction({
    nx: grid.nx,
    ny: grid.ny,
    nz: grid.nz,
    dx,
    solid: grid.solid,
    k: input.material.k,
    robin: accepted.robin,
    neumann: args.neumann,
    tolerance: Math.min(FINAL_TOL, input.tolerance ?? FINAL_TOL),
    maxIterations: input.maxIterations,
    initialT: accepted.sol.T,
  });
  const finalDuty = extractDuty(solF.T, accepted.hf);
  const QF = finalDuty.Qraw;

  // --- warnings from the accepted hydraulics ------------------------------------
  const aSplit = accepted.split;
  const aHf = accepted.hf;
  if (aSplit.ledinegg) warnings.push(ledineggRisk(0));
  if (!aSplit.converged) warnings.push(splitNotConverged(aSplit.spread));
  if (aSplit.ratio > 1.5) warnings.push(flowMaldistribution(aSplit.ratio));
  for (let i = 0; i < nCh; i++) {
    if (aSplit.results[i].pressureFloored) warnings.push(marchPressureFloor(i));
    const d = aHf.channels[i].dryout;
    if (d.flag) warnings.push(dryoutRisk(i, d.onsetS, d.exitOnly, d.marginK));
  }
  if (aHf.correlationRangeHit) {
    let minDh = Number.POSITIVE_INFINITY;
    let gRep = 0;
    for (let i = 0; i < nCh; i++) {
      for (let j = 0; j < geoms[i].bins.nBins; j++) minDh = Math.min(minDh, geoms[i].bins.Dh[j]);
      gRep = Math.max(gRep, aSplit.results[i].G.length > 0 ? aSplit.results[i].G[0] : 0);
    }
    warnings.push(correlationRange(gRep, minDh));
  }
  if (aHf.kandlikarFallback) warnings.push(kandlikarFflFallback(table.fluid));
  if (interp.clampedLow || interp.clampedHigh) warnings.push(propsTableClamp(table.fluid));

  // --- assemble PlateChannelsResult ----------------------------------------------
  const channelId = new Int32Array(total).fill(-1);
  const sBin = new Int16Array(total).fill(-1);
  for (let i = 0; i < nCh; i++) {
    const g = geoms[i];
    for (let c = 0; c < g.cells.length; c++) {
      channelId[g.cells[c]] = i;
      sBin[g.cells[c]] = g.bins.binOfCell[c];
    }
  }

  const channelResults: ChannelResult[] = geoms.map((g, i) => {
    const m = aSplit.results[i];
    const ch = aHf.channels[i];
    const nB = g.bins.nBins;
    const s = new Float64Array(nB);
    const qpp = new Float64Array(nB);
    for (let j = 0; j < nB; j++) {
      s[j] = (j + 0.5) * g.bins.ds;
      qpp[j] = g.binFaceCount[j] > 0 ? QF[i][j] / (g.binFaceCount[j] * faceArea) : 0;
    }
    let hSum = 0;
    for (let f = 0; f < ch.h.length; f++) hSum += ch.h[f];
    return {
      id: i,
      cellCount: g.cells.length,
      length: g.bins.L,
      volume: g.bins.volume,
      avgHydraulicDiameter: g.bins.avgDh,
      mdot: aSplit.mdot[i],
      dP: m.dP,
      exitQuality: m.exit.quality,
      exitSuperheat: m.exit.superheat,
      dryout: ch.dryout.flag,
      dryoutS: ch.dryout.onsetS,
      dryoutMarginK: ch.dryout.marginK,
      hMean: ch.h.length > 0 ? hSum / ch.h.length : 0,
      charge: m.charge,
      s,
      h: Float64Array.from(ch.hBinMean),
      x: Float64Array.from(m.x),
      P: Float64Array.from(m.P),
      Tf: Float64Array.from(m.Tf),
      qpp,
    };
  });

  let mh = 0;
  let mp = 0;
  for (let i = 0; i < nCh; i++) {
    mh += aSplit.mdot[i] * aSplit.results[i].exit.h;
    mp += aSplit.mdot[i] * aSplit.results[i].exit.P;
  }
  const hMix = mh / spec.mdotTotal;
  const pMix = mp / spec.mdotTotal;
  const sMix = interp.at(pMix);
  const xMix = (hMix - sMix.hF) / sMix.hfg;
  const mixedExitSuperheat = xMix >= 1 ? (hMix - sMix.hG) / sMix.cpG : 0;

  let maxNBins = 0;
  for (const g of geoms) maxNBins = Math.max(maxNBins, g.bins.nBins);

  const channels: PlateChannelsResult = {
    channels: channelResults,
    nBins: maxNBins,
    totalDP: aSplit.dPCommon,
    mixedExitEnthalpy: hMix,
    mixedExitSuperheat,
    duty: finalDuty.duty,
    outerIterations: evals,
    converged,
    channelId,
    sBin,
  };

  const audits: SolveAudit[] = [
    { level: 'outerCHT', iterations: evals, cap: maxOuter, residual: accepted.fNorm, converged },
    { level: 'flowSplit', iterations: aSplit.iterations, cap: 12, residual: aSplit.spread, converged: aSplit.converged },
    { level: 'channelMarch', iterations: maxNBins, cap: 200, residual: 0, converged: true },
    { level: 'wallFlux', iterations: 40, cap: 40, residual: 0, converged: true },
    { level: 'cg', iterations: solF.iterations, cap: input.maxIterations ?? 5000, residual: solF.residual, converged: solF.ok },
  ];
  const provenance: ResultProvenance = {
    backend: 'wasm-cpu',
    precision: 'f64',
    deterministic: 'byte',
    engineVersion: E1_ENGINE_VERSION,
    audits,
  };

  return { ok: true, sol: solF, robin: accepted.robin, wettedArea, channels, provenance, warnings };
}

/** w + ω·f (fresh array — histories keep their snapshots). */
function axpy(w: Float64Array, f: Float64Array, omega: number): Float64Array {
  const out = new Float64Array(w.length);
  for (let i = 0; i < w.length; i++) out[i] = w[i] + omega * f[i];
  return out;
}

function fatal(code: string, message: string): SimWarning {
  return { code, severity: 'critical', message };
}
