/**
 * Result construction and deterministic post-processing for the plate solver.
 *
 * Kept separate from mode dispatch so result-shape, warning-order, and optional-field
 * invariants have one reviewable home.
 */
import type {
  ContactSourceResult,
  HeatSourceRect,
  PlateSimInput,
  PlateSimResult,
  SimWarning,
} from '../types';
import type { ConductionSolution, RobinFace } from './fdm';
import type { VoxelGrid } from './voxelize';

export function emptyResult(error: string, warnings: SimWarning[]): PlateSimResult {
  return {
    ok: false,
    grid: { nx: 0, ny: 0, nz: 0, dx: 0, origin: [0, 0, 0] },
    solid: new Uint8Array(0),
    T: new Float32Array(0),
    Tmax: NaN,
    TmaxLocation: [0, 0, 0],
    TbaseAvg: NaN,
    Rjc: NaN,
    totalPower: 0,
    wettedArea: 0,
    energyBalance: { Qin: 0, Qout: 0, relError: NaN },
    iterations: 0,
    residual: NaN,
    warnings,
    error,
  };
}

export function gridResult(grid: VoxelGrid, warnings: SimWarning[], error: string): PlateSimResult {
  const total = grid.nx * grid.ny * grid.nz;
  return {
    ...emptyResult(error, warnings),
    grid: { nx: grid.nx, ny: grid.ny, nz: grid.nz, dx: grid.dx, origin: grid.origin },
    solid: grid.solid,
    T: new Float32Array(total).fill(NaN),
  };
}

/**
 * Shared post-processing for both the E0 (uniform-h) and E1 (coupled-channels)
 * solves: Tmax/TmaxLocation, TbaseAvg over loaded base cells, Rjc, and the
 * energy balance (Qout = Σ h·A·(T − Tf) over the accepted robin set). Pushes the
 * ENERGY_IMBALANCE and POWER_DROPPED warnings onto `warnings` in the same order
 * the original E0 body did, then returns the E0-shaped result literal. Callers
 * layer `channels`/`provenance` on top for E1 — the E0 literal itself is left
 * byte-identical (same fields, same order).
 */
/**
 * E5α lumped / E8α meshed contact track. `meshed` present ⇒ the source is fully inside an active
 * IHS slab: finalizeResult uses the D-E8-4 split-TIM decoration (anchor = slab-underside T, q″
 * spread through spreadRatio). Absent ⇒ the E5α lumped R″ decoration.
 */
export type ContactTrack = {
  rect: HeatSourceRect;
  cells: number[];
  meshed?: { spreadRatio: number; tim1R: number; tim2R: number };
};

export function finalizeResult(args: {
  input: PlateSimInput;
  grid: VoxelGrid;
  sol: ConductionSolution;
  robin: RobinFace[];
  loadedCellPower: Map<number, number>;
  /**
   * E5/α: rects that carry contactResistance (lumped), with their loaded cells. Empty ⇒ no
   * contactSources field on the result (the channels/flooded presence rule). E8/α: an ON-SLAB
   * source instead carries `meshed` (spreadRatio + split TIMs); finalizeResult decorates it with
   * the D-E8-4 split-TIM formula and the presence-gated onIhs/spreadRatio/tim extras.
   */
  contactTracks: ContactTrack[];
  /**
   * E7γ (D-E7-13/contracts#5): rect → solved cold-side Tc for rects carrying `tec`. When a rect
   * carries BOTH `tec` and `contactResistance`, the contact stack sits above the TEC COLD face, so
   * the junction anchors on Tc (+ the Q_die flux rise), NOT the plate-base TbaseSrc (≈ Th, hot).
   * Absent/empty ⇒ the E5 behavior is byte-identical.
   */
  tecColdByRect?: Map<HeatSourceRect, number>;
  appliedPower: number;
  droppedPower: number;
  wettedArea: number;
  faceArea: number;
  warnings: SimWarning[];
  /**
   * Fluid reference temperature for Rjc, K. Defaults to input.Tcoolant (E0/E1);
   * the floodedPool branch passes the pool Tsat instead — hCoolant/Tcoolant
   * are unused (and unvalidated) in that mode.
   */
  TfluidRef?: number;
}): PlateSimResult {
  const { input, grid, sol, robin, loadedCellPower, appliedPower, droppedPower, wettedArea, faceArea, warnings } = args;
  const TfluidRef = args.TfluidRef ?? input.Tcoolant;

  const total = grid.nx * grid.ny * grid.nz;
  const T = new Float32Array(total);
  for (let idx = 0; idx < total; idx++) T[idx] = sol.T[idx]; // NaN preserved for voids
  let Tmax = -Infinity;
  let TmaxIdx = -1;
  for (let idx = 0; idx < total; idx++) {
    const v = sol.T[idx];
    if (Number.isFinite(v) && v > Tmax) {
      Tmax = v;
      TmaxIdx = idx;
    }
  }
  let TmaxLocation: [number, number, number] = [0, 0, 0];
  if (TmaxIdx >= 0) {
    const i = TmaxIdx % grid.nx;
    const j = ((TmaxIdx - i) / grid.nx) % grid.ny;
    const k = (TmaxIdx - i - grid.nx * j) / (grid.nx * grid.ny);
    TmaxLocation = [
      grid.origin[0] + (i + 0.5) * grid.dx,
      grid.origin[1] + (j + 0.5) * grid.dx,
      grid.origin[2] + (k + 0.5) * grid.dx,
    ];
  } else {
    Tmax = NaN;
  }

  // Area-weighted mean over loaded base cells — all faces share area dx², so
  // this is a plain mean over the distinct loaded cells (finite T only).
  let baseSum = 0;
  let baseN = 0;
  for (const cell of loadedCellPower.keys()) {
    const v = sol.T[cell];
    if (Number.isFinite(v)) {
      baseSum += v;
      baseN++;
    }
  }
  const TbaseAvg = baseN > 0 ? baseSum / baseN : NaN;
  const Rjc = appliedPower > 0 ? (TbaseAvg - TfluidRef) / appliedPower : NaN;

  // Energy balance: Qin = applied Neumann power; Qout = Σ h·A·(T − Tf) over all
  // Robin faces (coolant + ambient).
  let Qout = 0;
  for (const f of robin) {
    const v = sol.T[f.cell];
    if (Number.isFinite(v)) Qout += f.h * faceArea * (v - f.Tf);
  }
  const Qin = appliedPower;
  const relError = Math.abs(Qin - Qout) / Math.max(Qin, 1e-9);
  if (sol.ok && appliedPower > 0 && relError > 0.01) {
    warnings.push({
      code: 'ENERGY_IMBALANCE',
      severity: 'warning',
      message: `Energy balance error ${(relError * 100).toFixed(2)}% (in ${Qin.toFixed(2)} W, out ${Qout.toFixed(2)} W).`,
    });
  }
  if (droppedPower > 0) {
    // Reflected in the balance report: dropped power is absent from Qin.
    warnings.push({
      code: 'POWER_DROPPED',
      severity: 'info',
      message: `${droppedPower.toFixed(1)} W of the requested load was not applied (see warnings above); Qin/Rjc use the applied ${appliedPower.toFixed(1)} W.`,
    });
  }

  const result: PlateSimResult = {
    ok: sol.ok,
    grid: { nx: grid.nx, ny: grid.ny, nz: grid.nz, dx: grid.dx, origin: grid.origin },
    solid: grid.solid,
    T,
    Tmax,
    TmaxLocation,
    TbaseAvg,
    Rjc,
    totalPower: appliedPower,
    wettedArea,
    energyBalance: { Qin, Qout, relError },
    iterations: sol.iterations,
    residual: sol.residual,
    warnings,
    error: sol.ok ? undefined : (sol.error ?? 'Solve failed'),
  };

  // E5/α decoration: per-source base temperature + implied junction temperature
  // above the lumped TIM/IHS stack. Post-assigned (never in the literal) so the
  // key is ABSENT — not undefined — when no rect carries contactResistance,
  // keeping pre-E5 results byte-identical (the channels/flooded presence rule).
  // Recorded α limits (both engines identical, parity treats both-NaN as agreement):
  // a rect whose cells were ALL excluded by ISOLATED_SOLID emits NaN TbaseAvg/
  // junctionTemp and appliedPower echoes the rect's REQUESTED power (per-rect
  // exclusion accounting doesn't exist — the aggregate only knows the total);
  // a partially-clipped rect keeps the nominal w·d flux area (the physical TIM
  // footprint) even though the solve crams full power into the surviving columns.
  if (args.contactTracks.length > 0) {
    result.contactSources = args.contactTracks.map(({ rect, cells, meshed }): ContactSourceResult => {
      let sum = 0;
      let n = 0;
      // D-V4-1: TbasePeak = the PEAK finite base T over the SAME anchor cells (max, not mean).
      // Seeded to -Infinity so the first finite cell wins; the n === 0 guard below maps the
      // all-excluded case to NaN exactly as TbaseAvg does (peak/mean share the finite-count `n`).
      let maxT = -Infinity;
      for (const cell of cells) {
        const v = sol.T[cell];
        if (Number.isFinite(v)) {
          sum += v;
          n++;
          if (v > maxT) maxT = v;
        }
      }
      const TbaseSrc = n > 0 ? sum / n : NaN;
      const TbasePeak = n > 0 ? maxT : NaN;
      // E7γ (D-E7-13): a rect carrying `tec` anchors the junction on the TEC COLD side Tc, not the
      // plate-base TbaseSrc — the die → TIM → TEC-cold stack sits above Tc (the cells carry Qh, so
      // TbaseSrc ≈ the HOT side Th). Q_die = rect.power is unchanged (Qc = Q_die).
      const tecTc = args.tecColdByRect?.get(rect);
      const anchor = tecTc !== undefined ? tecTc : TbaseSrc;
      // D-V4-1: the PEAK anchor. A TEC rect anchors on the SCALAR cold-side Tc (no spatial field),
      // so its peak anchor IS the same scalar bit-for-bit ⇒ junctionTempPeak === junctionTemp; a
      // plain rect uses TbasePeak (the max base T over its loaded cells).
      const anchorPeak = tecTc !== undefined ? tecTc : TbasePeak;
      // E8/α (D-E8-4): meshed-IHS split-TIM decoration for an ON-SLAB source. The IHS through-
      // thickness resistance now lives in the mesh (anchor = slab-underside T); the die stack
      // splits into TIM1 at die flux and TIM2 at the post-spread flux. q″ = power/(w·d) in W/m²
      // exactly as E5α; 1e-6 converts each K·mm²/W split mm²→m². Same arithmetic both engines.
      if (meshed) {
        const qFlux = rect.power / (rect.w * rect.d);
        const junctionTemp =
          anchor + qFlux * meshed.tim1R * 1e-6 + (qFlux / meshed.spreadRatio) * meshed.tim2R * 1e-6;
        // D-V4-1: identical split-TIM stack arithmetic on the PEAK anchor (byte-equal to
        // junctionTemp for a TEC-anchored on-slab source, since anchorPeak === anchor there).
        const junctionTempPeak =
          anchorPeak + qFlux * meshed.tim1R * 1e-6 + (qFlux / meshed.spreadRatio) * meshed.tim2R * 1e-6;
        return {
          label: rect.label,
          TbaseAvg: anchor,
          appliedPower: rect.power,
          contactResistance: 0, // the lumped R″ is ignored on-slab — the split TIMs replace it (D-E8-3)
          junctionTemp,
          junctionTempPeak,
          onIhs: true,
          spreadRatio: meshed.spreadRatio,
          tim1R: meshed.tim1R,
          tim2R: meshed.tim2R,
        };
      }
      const R = rect.contactResistance as number; // K·mm²/W, validated at load placement
      // (power / rect area)·R″·1e-6 — flux over the physical interface footprint
      // w·d (not the voxelized cell area); 1e-6 converts R″ mm²→m².
      const junctionTemp = anchor + (rect.power / (rect.w * rect.d)) * R * 1e-6;
      // D-V4-1: same lumped expression on the PEAK anchor (byte-equal to junctionTemp for a
      // TEC-anchored rect, since anchorPeak === anchor there).
      const junctionTempPeak = anchorPeak + (rect.power / (rect.w * rect.d)) * R * 1e-6;
      return {
        label: rect.label,
        TbaseAvg: anchor,
        appliedPower: rect.power,
        contactResistance: R,
        junctionTemp,
        junctionTempPeak,
      };
    });
  }

  return result;
}
