/**
 * E7ζ — supercritical (sCO2) outer coupling orchestrator ([F]-tier, D-E7-27/28 — EXPERIMENTAL). The
 * supercritical twin of `singlePhase/couple.ts`: it REUSES the sealed-port classification + labelling
 * (label.ts), geodesic binning (geodesic.ts), the parallel-channel flow split (flowSplit.ts), the
 * conduction solve, and the same damped-Picard outer loop — and SWAPS the property source for the
 * dense deterministic SupercriticalPropTable and the h-field for the WALL-DEPENDENT Jackson closure.
 * The boiling closure (gungorWinterton / kandlikar / cooperPoolH / zuberCHF / wallFlux) is NEVER
 * reached — sCO2 above the critical point is single-phase thermodynamically.
 *
 * The one structural difference from the β single-phase orchestrator: the Jackson h is WALL-DEPENDENT
 * (it reads ρ_w and c̄p at the wall), so the outer fixed point is a genuine wall-field iteration (like
 * two-phase), not merely a duty redistribution over a wall-independent field. Each outer evaluation
 * threads the LAGGED wall-temperature iterate per face into the h-field, then conduction returns the
 * next wall field. The damped-Picard step, growth safeguard, best-iterate fallback, and final polish
 * solve are all inherited from the β loop (determinism §8: fixed caps, fixed ω, tolerance exits).
 *
 * Warnings: SC_EXPERIMENTAL is ALWAYS emitted (this path produced a result). SC_PSEUDOCRITICAL_CROSSED
 * fires when any channel's bulk T crosses Tpc; SC_DETERIORATION_RISK when the peak supercritical
 * boiling number SBO = q″_w/(G·i_pc) exceeds the published CO2 onset 5.126e-4 (Zhu et al. 2019);
 * SC_LOW_RE when any face ran Re_b < 4000; SC_PROPS_RANGE (info) when a table lookup clamped.
 */
import type {
  ChannelResult,
  PlateChannelsResult,
  PlateSimInput,
  ResultProvenance,
  SimWarning,
  SolveAudit,
  SupercriticalPropTable,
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
import { makeSupercriticalInterp } from './propTable';
import { marchSupercriticalChannel, type SupercriticalMarchResult } from './march';
import {
  evaluateSupercriticalHField,
  type SupercriticalFieldPack,
  type SupercriticalHFieldResult,
} from './hField';
import {
  scDeteriorationRisk,
  scExperimental,
  scLowRe,
  scPropsRangeClamp,
  scPseudocriticalCrossed,
} from './warnings';
import { E7_SC_ENGINE_VERSION } from './version';

/** Under-relaxation of the duty state (the couple.ts value). */
const OMEGA_Q = 0.5;
/** Fixed Picard step on the wall field. */
const PICARD_OMEGA = 1.0;
/** Extra-damped step after two consecutive residual growths. */
const SAFEGUARD_OMEGA = 0.25;
/** Wall-field convergence: ‖G(w) − w‖∞ below this, K. */
const W_TOL_K = 0.05;
/** Duty convergence: relative change of the per-channel duty totals. */
const Q_TOL_REL = 0.01;
const LADDER_TOL = 1e-5;
const FINAL_TOL = 1e-6;
/** Pressure floor as a fraction of the inlet pressure. */
const P_FLOOR_FRACTION = 0.5;
/**
 * Published CO2 onset of heat-transfer deterioration: critical supercritical boiling number.
 * SBO = q″_w/(G·i_pc); SBO_cr = 5.126e-4 for CO2 (Zhu, Xu, Sun, Yang, Yan, "Supercritical 'boiling'
 * number, a new parameter to distinguish two regimes of carbon dioxide heat transfer in tubes,"
 * Int. J. Thermal Sciences 136 (2019) 254-266; onset value confirmed in the companion critical-SBO
 * study, Solar Energy 2019). NOT the supercritical-WATER 0.2·G^1.2 form (D-E7-28 rev).
 *
 * i_pc DEFINITION (review physics#2 / contracts#6 resolution): Zhu defines `SBO = q_w/(G·i_pc)` with
 * `i_pc` the CO2 *absolute* specific enthalpy AT Tpc (`q_CHF = 5.126e-4·G·i_pc`) — an absolute h,
 * NOT a pseudo-latent DIFFERENCE (verified against the paper's own definition; the subcritical
 * `Bo = q/(G·h_fg)` analogy tempts a difference, but Zhu's i_pc is the enthalpy at the pseudo-
 * critical point). We therefore keep the absolute `table.ipc = h(Tpc, P)` rather than re-deriving a
 * reference-independent form (which would no longer be gated by the published 5.126e-4 constant).
 *
 * REFERENCE-STATE ASSUMPTION: an absolute enthalpy carries the fluid model's reference offset. Zhu's
 * CO2 work uses the Span–Wagner (1996) R744 EOS; CoolProp's HEOS R744 is the SAME Span–Wagner EOS on
 * the SAME reference state, so `table.ipc` matches Zhu's i_pc and the 5.126e-4 constant applies as
 * published (the physics review's magnitude sanity-check corroborates: onset ≈25 kW/m² at G≈145).
 * This assumption is PINNED by a reference-state test (propTable.test.ts / supercritical_golden_test)
 * that asserts h(Tpc, P) ≈ its expected value to a parity tolerance on BOTH engines — so a future
 * CoolProp bump that changed R744's reference (a shift of 100s of kJ/kg) fails loudly rather than
 * silently mis-scaling the deterioration threshold.
 */
const SBO_CRIT_CO2 = 5.126e-4;

export interface SupercriticalCoupleArgs {
  /** PlateSimInput with `channels` present AND channels.phase === 'supercritical' (caller-checked). */
  input: PlateSimInput;
  grid: VoxelGrid;
  table: SupercriticalPropTable;
  /** Neumann loads built by the caller exactly as in the E0 path. */
  neumann: NeumannSource[];
  /** Total applied load power, W. */
  appliedPower: number;
  onProgress?: (pct: number | null, note: string) => void;
}

export type SupercriticalCoupleOutcome =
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
  split: SplitResult<SupercriticalMarchResult>;
  hf: SupercriticalHFieldResult;
  Qraw: Float64Array[];
  qRes: number;
  fNorm: number;
}

export function runSupercriticalChannels(args: SupercriticalCoupleArgs): SupercriticalCoupleOutcome {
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
          `Invalid supercritical channel-flow spec (mdot=${spec.mdotTotal} kg/s, P=${spec.inletPressure} Pa, ` +
            `Tin=${spec.inletTemperature} K) — fell back to the uniform-h solve.`,
        ),
      ],
    };
  }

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
  const interp = makeSupercriticalInterp(table);
  const Tpc = table.Tpc;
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
  const runSplit = (): SplitResult<SupercriticalMarchResult> => {
    const r = splitFlow<SupercriticalMarchResult>(
      spec.mdotTotal,
      meanAreas,
      (i, m) =>
        marchSupercriticalChannel({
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

  // Sample per-face wall temperatures from a global wall field (bootstrap: bulk T_b per face, so the
  // first Jackson evaluation has ρ_w/ρ_b = 1 and c̄p = cp_b — the no-property-ratio turbulent baseline).
  const buildWallT = (
    split: SplitResult<SupercriticalMarchResult>,
    w: Float64Array | null,
  ): Float64Array[] =>
    geoms.map((g) => {
      const nf = g.faceSolidCell.length;
      const wt = new Float64Array(nf);
      const m = split.results[g.id];
      for (let f = 0; f < nf; f++) {
        if (w) {
          wt[f] = w[g.faceOffset + f];
        } else {
          const j0 = g.binOfFace[f];
          wt[f] = m.T[j0 < 0 ? g.bins.nBins - 1 : j0];
        }
      }
      return wt;
    });

  const buildRobin = (hf: SupercriticalHFieldResult): RobinFace[] => {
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

  const extractDuty = (T: Float64Array, hf: SupercriticalHFieldResult): { Qraw: Float64Array[]; duty: number } => {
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
    const wallT = buildWallT(split, w);
    const packs: SupercriticalFieldPack[] = geoms.map((g, i) => ({
      bins: g.bins,
      march: split.results[i],
      faceSolidCell: g.faceSolidCell,
      binOfFace: g.binOfFace,
      wallT: wallT[i],
    }));
    const hf = evaluateSupercriticalHField(packs, { interp, Tpc });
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
    warnings.push(fatal('CHANNEL_CONDUCTION_FAILED', `Supercritical conduction solve failed (${boot.sol.error}) — uniform-h fallback.`));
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

  // --- warnings from the accepted hydraulics (NO Ledinegg — single-phase ΔP(ṁ) monotone) ----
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
    // x is meaningless on the supercritical path (no quality) — zeros; exitQuality=null + phase are
    // the contract signals. Tf carries the supercritical temperature profile.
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
    cr.phase = 'supercritical';
    return cr;
  });

  let mh = 0;
  for (let i = 0; i < nCh; i++) {
    mh += aSplit.mdot[i] * aSplit.results[i].exit.h;
  }
  const hMix = mh / spec.mdotTotal;
  // Enthalpy-conserving mixed exit temperature (stream mixing conserves enthalpy — the β physics#2
  // rule): T(hMix) via the inverted h column, NOT a flow-weighted mean of per-channel exit T.
  const mixedExitTemperature = interp.TfromH(hMix);

  // --- SC honesty warnings ------------------------------------------------------------------
  // (1) SC_EXPERIMENTAL — ALWAYS, first, on any result this path produced.
  warnings.push(scExperimental());

  // (2) SC_PSEUDOCRITICAL_CROSSED — any channel whose bulk T range straddles Tpc.
  let crossed = false;
  for (let i = 0; i < nCh; i++) {
    const m = aSplit.results[i];
    if (m.Tmin <= Tpc && Tpc <= m.Tmax) {
      crossed = true;
      break;
    }
  }
  if (crossed) warnings.push(scPseudocriticalCrossed(Tpc));

  // (3) SC_DETERIORATION_RISK — peak SBO = q″_w/(G·i_pc) over faces vs the CO2 onset (final field).
  // Gate on a FINITE i_pc, not `ipc > 0` (review physics#2): i_pc is an absolute enthalpy, so keying
  // the deterioration check on its SIGN is reference-fragile (at another reference i_pc could be ≤ 0
  // and silently disable the check). CoolProp R744 gives i_pc ≈ 341.7 kJ/kg here; only a NaN (build
  // failure, already caught upstream) should skip the check.
  let peakSbo = 0;
  const ipc = table.ipc;
  if (Number.isFinite(ipc)) {
    for (let i = 0; i < nCh; i++) {
      const g = geoms[i];
      const c = aHf.channels[i];
      const m = aSplit.results[i];
      for (let f = 0; f < g.faceSolidCell.length; f++) {
        const Tw = solF.T[g.faceSolidCell[f]];
        if (!Number.isFinite(Tw)) continue;
        const qpp = c.h[f] * (Tw - c.Tf[f]); // W/m²
        const j0 = g.binOfFace[f];
        const G = m.G[j0 < 0 ? g.bins.nBins - 1 : j0];
        if (!(G > 0)) continue;
        const sbo = qpp / (G * ipc);
        if (sbo > peakSbo) peakSbo = sbo;
      }
    }
  }
  if (peakSbo > SBO_CRIT_CO2) warnings.push(scDeteriorationRisk(peakSbo, SBO_CRIT_CO2));

  // (4) SC_LOW_RE — any face below the turbulent threshold.
  if (aHf.lowRe) warnings.push(scLowRe(aHf.reMin));

  // (5) SC_PROPS_RANGE (info) — a table lookup clamped outside the band during the solve.
  if (interp.clampedLow || interp.clampedHigh) warnings.push(scPropsRangeClamp(table.fluid));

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
  channels.phase = 'supercritical';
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
    engineVersion: E7_SC_ENGINE_VERSION,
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
