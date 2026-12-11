/**
 * E7β — single-phase (waterblock) outer coupling orchestrator ([F]-tier, D-E7-8). The
 * single-phase twin of channels/couple.ts (runCoupledChannels): it REUSES the sealed-port
 * classification + labelling (label.ts), geodesic binning (geodesic.ts), the parallel-channel
 * flow split (flowSplit.ts, generalized over the march-result type), the conduction solve, and
 * the same damped-Picard outer loop — and SWAPS the two-phase march/h-field for the
 * sensible-enthalpy march (march.ts) and the single-phase liquid h-field (hField.ts). The boiling
 * closure (gungorWinterton / kandlikar / cooperPoolH / zuberCHF / wallFlux) is NEVER reached.
 *
 * Why the two-phase couple.ts is duplicated rather than shared: couple.ts is a byte-frozen
 * two-phase file (the two plate-e1-* goldens gate it), so the geometry scaffolding is
 * re-expressed here rather than extracted from it (byte-freeze safety over DRY — recorded).
 *
 * Coupling: the single-phase h is WALL-INDEPENDENT (h = singlePhaseNu(Re,Pr)·k/Dh at the local
 * liquid state), so the fixed point is really on the DUTY state (Q → split/march → Tf → Robin →
 * conduction → extractDuty → Q). The wall field is carried as the convergence gauge exactly as
 * the two-phase loop does (the outer-wall-loop reuse the spec mandates); the damped-Picard step
 * and growth safeguard are unchanged. LEDINEGG_RISK is NOT emitted (single-phase ΔP(ṁ) is
 * monotone — review physics#9). Determinism: fixed caps, fixed ω, ascending scans, tolerance
 * exits only.
 */
import type {
  ChannelResult,
  LiquidPropTable,
  PlateChannelsResult,
  PlateSimInput,
  ResultProvenance,
  SimWarning,
  SolveAudit,
} from '../../../types';
import type { ConductionSolution, NeumannSource, RobinFace } from '../../fdm';
import { solveConduction } from '../../fdm';
import type { VoxelGrid } from '../../voxelize';
import { collectBoundaryFaces } from '../../voxelize';
import { channelGeodesic, type ChannelBins } from '../geodesic';
import { resolveChannelPorts } from '../label';
import { meshBounds } from '../../stl';
import { splitFlow, type SplitResult } from '../flowSplit';
import {
  flowMaldistribution,
  marchPressureFloor,
  outerNotConverged,
  resolutionLow,
  splitNotConverged,
  topologyBranched,
} from '../warnings';
import { makeLiquidInterp } from './liquidTable';
import { marchSinglePhaseChannel, type SinglePhaseMarchResult } from './march';
import { evaluateSinglePhaseHField, type SinglePhaseFieldPack, type SinglePhaseHFieldResult } from './hField';
import { spBoilingOnset, spHighExitDt, spPropsRangeClamp } from './warnings';
import { E7_SP_ENGINE_VERSION } from './version';

/** Under-relaxation of the duty state (cross-channel redistribution mode) — the couple.ts value. */
const OMEGA_Q = 0.5;
/** Fixed Picard step on the wall field (the couple.ts value). */
const PICARD_OMEGA = 1.0;
/** Extra-damped step after two consecutive residual growths (the couple.ts value). */
const SAFEGUARD_OMEGA = 0.25;
/** Wall-field convergence: ‖G(w) − w‖∞ below this, K (the couple.ts value). */
const W_TOL_K = 0.05;
/** Duty convergence: relative change of the per-channel duty totals (the couple.ts value). */
const Q_TOL_REL = 0.01;
const LADDER_TOL = 1e-5;
const FINAL_TOL = 1e-6;
/** Pressure floor as a fraction of the inlet pressure (liquid ΔP is tiny; this rarely fires). */
const P_FLOOR_FRACTION = 0.5;
/** SP_HIGH_EXIT_DT fires when the exit ΔT reaches this fraction of the available subcooling. */
const HIGH_EXIT_DT_FRACTION = 0.5;

export interface SinglePhaseCoupleArgs {
  /** PlateSimInput with `channels` present AND channels.phase === 'singlePhase' (caller-checked). */
  input: PlateSimInput;
  grid: VoxelGrid;
  table: LiquidPropTable;
  /** Neumann loads built by the caller exactly as in the E0 path. */
  neumann: NeumannSource[];
  /** Total applied load power, W. */
  appliedPower: number;
  onProgress?: (pct: number | null, note: string) => void;
}

export type SinglePhaseCoupleOutcome =
  | {
      ok: true;
      sol: ConductionSolution;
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
  faceOffset: number;
}

interface Evaluation {
  wNext: Float64Array;
  sol: ConductionSolution;
  robin: RobinFace[];
  split: SplitResult<SinglePhaseMarchResult>;
  hf: SinglePhaseHFieldResult;
  Qraw: Float64Array[];
  qRes: number;
  fNorm: number;
}

export function runSinglePhaseChannels(args: SinglePhaseCoupleArgs): SinglePhaseCoupleOutcome {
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
  if (
    !(spec.mdotTotal > 0) ||
    !Number.isFinite(spec.inletPressure) ||
    !Number.isFinite(spec.inletEnthalpy) ||
    !Number.isFinite(spec.inletTemperature ?? Number.NaN)
  ) {
    return {
      ok: false,
      warnings: [
        fatal(
          'CHANNEL_SPEC_INVALID',
          `Invalid single-phase channel-flow spec (mdot=${spec.mdotTotal} kg/s, P=${spec.inletPressure} Pa, ` +
            `Tin=${spec.inletTemperature} K) — fell back to the uniform-h solve.`,
        ),
      ],
    };
  }
  const inletTemperature = spec.inletTemperature as number;

  // --- geometry: sealed classification, labels, ports, faces (the couple.ts scaffolding) -----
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
  const interp = makeLiquidInterp(table);
  const pFloor = P_FLOOR_FRACTION * spec.inletPressure;
  const maxOuter = Math.min(30, Math.max(2, spec.maxOuterIterations ?? 12));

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
  const runSplit = (): SplitResult<SinglePhaseMarchResult> => {
    const r = splitFlow<SinglePhaseMarchResult>(
      spec.mdotTotal,
      meanAreas,
      (i, m) =>
        marchSinglePhaseChannel({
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

  const buildRobin = (hf: SinglePhaseHFieldResult): RobinFace[] => {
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

  const extractDuty = (T: Float64Array, hf: SinglePhaseHFieldResult): { Qraw: Float64Array[]; duty: number } => {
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

  const evalG = (w: Float64Array | null): Evaluation => {
    const split = runSplit();
    const packs: SinglePhaseFieldPack[] = geoms.map((g, i) => ({
      bins: g.bins,
      march: split.results[i],
      faceSolidCell: g.faceSolidCell,
      binOfFace: g.binOfFace,
    }));
    const hf = evaluateSinglePhaseHField(packs, { interp });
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

  // --- bootstrap + damped-Picard fixed point (the couple.ts loop) ---------------------------
  progress(26, 'bootstrap conduction solve');
  let evals = 0;
  const boot = evalG(null);
  evals++;
  if (!boot.sol.ok && boot.sol.error) {
    warnings.push(fatal('CHANNEL_CONDUCTION_FAILED', `Single-phase conduction solve failed (${boot.sol.error}) — uniform-h fallback.`));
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
    evals++;
    const f = new Float64Array(nFacesTotal);
    for (let i = 0; i < nFacesTotal; i++) f[i] = ev.wNext[i] - w[i];

    if (best === null || ev.fNorm < best.fNorm) best = ev;
    if (ev.fNorm < W_TOL_K && ev.qRes < Q_TOL_REL) {
      accepted = ev;
      converged = true;
      break;
    }

    if (ev.fNorm > prevFNorm) growthStreak++;
    else growthStreak = 0;
    prevFNorm = ev.fNorm;

    w = axpy(w, f, growthStreak >= 2 ? SAFEGUARD_OMEGA : PICARD_OMEGA);
    if (growthStreak >= 2) growthStreak = 0;
  }

  if (!accepted) {
    accepted = best as Evaluation;
    warnings.push(outerNotConverged(accepted.fNorm, evals));
  }

  // --- final polish solve at 1e-6 with the accepted robin set -------------------------------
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

  // --- warnings from the accepted hydraulics (NO Ledinegg on this path) ----------------------
  const aSplit = accepted.split;
  const aHf = accepted.hf;
  if (!aSplit.converged) warnings.push(splitNotConverged(aSplit.spread));
  if (aSplit.ratio > 1.5) warnings.push(flowMaldistribution(aSplit.ratio));
  for (let i = 0; i < nCh; i++) {
    if (aSplit.results[i].pressureFloored) warnings.push(marchPressureFloor(i));
  }

  // --- assemble PlateChannelsResult ----------------------------------------------------------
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
    // x is meaningless on the single-phase path (no quality) — zeros; exitQuality=null is the
    // contract signal (phase='singlePhase'). Tf carries the sensible temperature rise.
    const x = new Float64Array(nB);
    for (let j = 0; j < nB; j++) {
      s[j] = (j + 0.5) * g.bins.ds;
      qpp[j] = g.binFaceCount[j] > 0 ? QF[i][j] / (g.binFaceCount[j] * faceArea) : 0;
    }
    let hSum = 0;
    for (let f = 0; f < ch.h.length; f++) hSum += ch.h[f];
    const cr: ChannelResult = {
      id: i,
      cellCount: g.cells.length,
      length: g.bins.L,
      volume: g.bins.volume,
      avgHydraulicDiameter: g.bins.avgDh,
      mdot: aSplit.mdot[i],
      dP: m.dP,
      exitQuality: null,
      exitSuperheat: 0,
      dryout: false,
      dryoutS: null,
      dryoutMarginK: 0,
      hMean: ch.h.length > 0 ? hSum / ch.h.length : 0,
      charge: m.charge,
      s,
      h: Float64Array.from(ch.hBinMean),
      x,
      P: Float64Array.from(m.P),
      Tf: Float64Array.from(m.T),
      qpp,
    };
    cr.phase = 'singlePhase';
    return cr;
  });

  let mh = 0;
  for (let i = 0; i < nCh; i++) {
    mh += aSplit.mdot[i] * aSplit.results[i].exit.h;
  }
  const hMix = mh / spec.mdotTotal;
  // Enthalpy-conserving mixed exit temperature: stream mixing conserves ENTHALPY, so the mixed T
  // is T(hMix) via the inverted h column — NOT a flow-weighted mean of per-channel exit T (which
  // equals T(hMix) only at constant cp OR identical channel exits). Review physics#2 / D-E7-10.
  const mixedExitTemperature = interp.TfromH(hMix);

  // --- honesty warnings: boiling onset + high exit ΔT ----------------------------------------
  let peakWallT = Number.NEGATIVE_INFINITY;
  for (let i = 0; i < nCh; i++) {
    const g = geoms[i];
    for (let f = 0; f < g.faceSolidCell.length; f++) {
      const v = solF.T[g.faceSolidCell[f]];
      if (Number.isFinite(v) && v > peakWallT) peakWallT = v;
    }
  }
  if (peakWallT > table.Tsat) warnings.push(spBoilingOnset(peakWallT, table.Tsat));
  const subcooling = table.Tsat - inletTemperature;
  const exitDt = mixedExitTemperature - inletTemperature;
  if (subcooling > 0 && exitDt >= HIGH_EXIT_DT_FRACTION * subcooling) warnings.push(spHighExitDt(exitDt, subcooling));

  // Props-range honesty flag (review physics#1 / parity#4): if ANY liquid-property lookup left the
  // tabulated band during the solve, the sticky LiquidInterp clamp flags are set. Mirror the
  // two-phase PROPS_TABLE_CLAMP pattern (couple.ts:543) — one emission per solve, deduplicated with
  // the build-failure SP_PROPS_RANGE (which only the dispatch emits, on a null table).
  if (interp.clampedLow || interp.clampedHigh) warnings.push(spPropsRangeClamp(table.fluid));

  let maxNBins = 0;
  for (const g of geoms) maxNBins = Math.max(maxNBins, g.bins.nBins);

  const channels: PlateChannelsResult = {
    channels: channelResults,
    nBins: maxNBins,
    totalDP: aSplit.dPCommon,
    mixedExitEnthalpy: hMix,
    mixedExitSuperheat: 0,
    duty: finalDuty.duty,
    outerIterations: evals,
    converged,
    channelId,
    sBin,
  };
  channels.phase = 'singlePhase';
  channels.mixedExitTemperature = mixedExitTemperature;

  const audits: SolveAudit[] = [
    { level: 'outerCHT', iterations: evals, cap: maxOuter, residual: accepted.fNorm, converged },
    { level: 'flowSplit', iterations: aSplit.iterations, cap: 12, residual: aSplit.spread, converged: aSplit.converged },
    { level: 'channelMarch', iterations: maxNBins, cap: 200, residual: 0, converged: true },
    { level: 'wallFlux', iterations: 0, cap: 0, residual: 0, converged: true },
    { level: 'cg', iterations: solF.iterations, cap: input.maxIterations ?? 5000, residual: solF.residual, converged: solF.ok },
  ];
  const provenance: ResultProvenance = {
    backend: 'wasm-cpu',
    precision: 'f64',
    deterministic: 'byte',
    engineVersion: E7_SP_ENGINE_VERSION,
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
