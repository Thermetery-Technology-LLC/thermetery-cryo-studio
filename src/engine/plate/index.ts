/**
 * Cold-plate thermal solver (plate module entry point).
 *
 * Pipeline: TriangleMesh → voxelize (z-column ray parity) → void classification
 * (flood fill from the domain boundary) → wetted/ambient face enumeration →
 * heat-load placement on the lowest solid voxel per column → 7-point
 * finite-volume steady conduction solved with Jacobi-preconditioned CG.
 *
 * See voxelize.ts / fdm.ts for the numerical details and documented
 * approximations (no half-cell Robin correction, edge-hit jitter, etc.).
 *
 * Conventions adopted where the contract leaves latitude:
 *  - `totalPower` in the result is the power actually APPLIED to solved cells:
 *    rects that cover no solid column are dropped with a LOAD_OUTSIDE_PLATE
 *    warning, and load landing on solid islands with no wetted face is dropped
 *    with an ISOLATED_SOLID warning. Rjc and the energy balance use this
 *    applied power so they stay physically meaningful.
 *  - The ambient Robin BC requires BOTH hAmbient and Tambient; if only one is
 *    given it is ignored with an AMBIENT_BC_INCOMPLETE warning.
 */
import type {
  BindingConstraint,
  ContactSourceResult,
  HeatSourceRect,
  LiquidPropTable,
  PlateSimInput,
  PlateSimResult,
  SatTable,
  SimWarning,
  SolveForResult,
  SupercriticalPropTable,
  TecStageResult,
  WettedMode,
} from '../types';
import { runCoupledChannels } from './channels/couple';
import { runSinglePhaseChannels } from './channels/singlePhase/couple';
import { spPropsRange } from './channels/singlePhase/warnings';
import { runSupercriticalChannels } from './channels/supercritical/couple';
import { classifyVoidsSealed } from './channels/label';
import { runFloodedPool } from './flooded';
import { floodedSourceMissing, floodedTableMissing } from './flooded/warnings';
import { runBath } from './bath/couple';
import { decorateBathResult, BATH_FILM_BOILING_SUPERHEAT_K } from './bath/outputs';
import { bathFilmBoilingSuperheatK } from './bath/fluids';
import { IPA_LIQUID_PROPS } from './bath/ipaProps';
import { bathSatTableFor } from './bath/bathSatTable';
import { bathNoInteriorVoid, bathSourceMissing } from './bath/warnings';
import { solveConduction, type ConductionSolution, type NeumannSource, type RobinFace } from './fdm';
import { moduleFor, runTecE0, type TecTrack } from './tec/couple';
import { makeTecFold } from './tec/fold';
import { tecSpecUsable } from './tec/model';
import { tecDatasheetUnusable, tecUnsupportedMode } from './tec/warnings';
import { E7_TEC_ENGINE_VERSION } from './tec/version';
import {
  augmentGridForIhs,
  classifyVoids,
  collectBoundaryFaces,
  findLoadedCells,
  ihsLandingContained,
  ihsSpreadRatio,
  rectSlabCoverage,
  voxelize,
  type VoxelGrid,
} from './voxelize';
import {
  ihsPartialOverlap,
  ihsPartialOverlapVoxel,
  ihsThinGrid,
  ihsTimSplitIgnored,
} from './ihs/warnings';
import { E8_IHS_ENGINE_VERSION } from './ihs/version';

export { loadFaceRotation, parseSTL, rotateMesh90, scaleMesh, splitComponents, translateMesh } from './stl';
export type { RotAxis } from './stl';
export { generateBathPot, generateSamplePlate, generateSamplePlateDetached, generateThreadripperPlate } from './sample';
export { loadPresets } from './presets';

/**
 * Compile-time exhaustiveness guard (E7α, review F5): a `WettedMode` string union has no
 * `never`-exhaustiveness, so a new mode added without a matching branch here would silently
 * take a default path. Routing the switch's default through `assertNever` makes TS flag the
 * unhandled case at compile time (and throws at runtime as a last resort).
 */
export function assertNever(value: never, context = 'value'): never {
  throw new Error(`assertNever: unexpected ${context}: ${String(value)}`);
}

/**
 * Face-collection mode for `collectBoundaryFaces` per WettedMode — the web mirror of the
 * native exhaustive switch (simulate.cpp). `floodedPool` wets every exterior face except the
 * base (a plate IMMERSED in a pool), so it collects like `allExceptBase`; `bath` wets the
 * ENCLOSED interior cavity (D-E7-18), so it collects like `internalChannels`. The switch is
 * exhaustive so a future mode fails to compile until handled.
 */
function faceCollectionMode(mode: WettedMode): WettedMode {
  switch (mode) {
    case 'internalChannels':
      return 'internalChannels';
    case 'allExceptBase':
      return 'allExceptBase';
    case 'floodedPool':
      return 'allExceptBase';
    case 'bath':
      return 'internalChannels';
    default:
      return assertNever(mode, 'wettedMode');
  }
}

function emptyResult(error: string, warnings: SimWarning[]): PlateSimResult {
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

function gridResult(grid: VoxelGrid, warnings: SimWarning[], error: string): PlateSimResult {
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
type ContactTrack = {
  rect: HeatSourceRect;
  cells: number[];
  meshed?: { spreadRatio: number; tim1R: number; tim2R: number };
};

function finalizeResult(args: {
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

/**
 * E5γ (D-E5-6): the FORWARD solve — the whole pre-γ dispatcher body, unchanged. `runPlateSim`
 * below delegates here directly when `solveFor` is absent (byte-identical fast path) and
 * orchestrates probe/verification calls into it when present. This function never reads
 * `input.solveFor`. Exported (D-V5-1) so the coupled module runs each candidate's forward E4
 * solve directly (bypassing solve-for, which it re-implements around the cycle oracle).
 */
export function runPlateSimForward(
  input: PlateSimInput,
  onProgress?: (pct: number | null, note: string) => void,
  satTable?: SatTable | null,
  liquidTable?: LiquidPropTable | null,
  scTable?: SupercriticalPropTable | null,
): PlateSimResult {
  const progress = (pct: number | null, note: string): void => {
    if (onProgress) onProgress(pct, note);
  };
  const warnings: SimWarning[] = [];

  if (!input.mesh || input.mesh.positions.length === 0) {
    warnings.push({ code: 'EMPTY_MESH', severity: 'critical', message: 'The mesh has no triangles.' });
    return emptyResult('Empty mesh', warnings);
  }
  // hCoolant/Tcoolant are unused in floodedPool and bath (the pool state comes from
  // input.flooded / input.bath); validate them only for the modes that consume them.
  if (
    input.wettedMode !== 'floodedPool' &&
    input.wettedMode !== 'bath' &&
    (!(input.hCoolant > 0) || !Number.isFinite(input.Tcoolant))
  ) {
    warnings.push({
      code: 'BAD_COOLANT_BC',
      severity: 'critical',
      message: `Invalid coolant boundary condition (h=${input.hCoolant} W/m²K, T=${input.Tcoolant} K).`,
    });
    return emptyResult('Invalid coolant boundary condition', warnings);
  }

  // --- voxelize ---------------------------------------------------------------
  progress(2, 'voxelizing mesh');
  // D-V4-2/D-V4-7: pass the optional total- and solid-cell cap overrides through (both absent ⇒
  // MAX_TOTAL_CELLS / MAX_SOLID_CELLS, byte-identical).
  const vox = voxelize(input.mesh, input.voxelSize, input.maxTotalCells, input.maxSolidCells);
  warnings.push(...vox.warnings);
  if (!vox.ok) return emptyResult(vox.error, warnings);
  let grid = vox.grid;
  if (vox.solidCount === 0) {
    warnings.push({
      code: 'NO_SOLID_VOXELS',
      severity: 'critical',
      message: 'Voxelization produced no solid voxels — check units (mm vs m) and voxel size.',
    });
    return gridResult(grid, warnings, 'No solid voxels');
  }

  // E8/α (D-E8-1/2): meshed-IHS pre-placement check + voxel augmentation, AFTER voxelization and
  // BEFORE void classification (the slab is fused onto the loaded face and re-homes the z-min).
  // Absent ⇒ none of this runs and the grid is byte-identical.
  const ihs = input.ihsBlock;
  const ihsActive = ihs !== undefined;
  let ihsT = 0;
  // D-E8γ-1/2: slab layers below the plate (0 when no slab). Drives the collectBoundaryFaces
  // load-face-region exclusion and the flooded level datum. Hoisted so both consumers see it.
  let addedLayers = 0;
  if (ihs) {
    // D-E8γ-3: the D-E8-2 wetted-mode guard is DELETED — all four wetted modes now support a
    // meshed slab, the slab and mounting annulus being adiabatic load-face-region faces
    // (collectBoundaryFaces baseLayers, D-E8γ-1). The coverage / thin-grid guards below stand.
    // D-E8-2 coverage guard — a DEDICATED geometric pre-placement check (NOT findLoadedCells):
    // every heat source must lie fully inside or fully outside the slab footprint. A partial
    // overlap emits IHS_PARTIAL_OVERLAP once per offending source, then the solve refuses.
    // VOXEL resolution (review engine MINOR-1): a continuously-'inside' source must ALSO land
    // every eps-inclusive loaded column on an eps-exclusive slab-fill column — an edge-flush
    // source whose shared edge sits on a column center would otherwise load the lifted plate base
    // (z-level mixing, anti-conservative). Column geometry (nx/ny/dx) is identical before and
    // after augmentation, so the check runs here with the pre-augmentation grid.
    let anyPartial = false;
    for (const rect of input.load.sources) {
      if (!(rect.w > 0) || !(rect.d > 0)) continue; // invalid geometry handled in the load loop
      const coverage = rectSlabCoverage(rect, ihs);
      if (coverage === 'partial') {
        warnings.push(ihsPartialOverlap(rect.label));
        anyPartial = true;
      } else if (coverage === 'inside' && !ihsLandingContained(grid, rect, ihs)) {
        warnings.push(ihsPartialOverlapVoxel(rect.label));
        anyPartial = true;
      }
    }
    if (anyPartial) return gridResult(grid, warnings, 'Heat source partially overlaps the IHS slab');
    // Augment: extend the grid downward, shift origin.z, fill the slab under the footprint.
    ihsT = ihs.thicknessMm * 1e-3;
    const aug = augmentGridForIhs(grid, ihs);
    grid = aug.grid;
    addedLayers = aug.addedLayers;
    // D-E8-2 thin-grid guard (once per solve, non-refusing): the slab must be ≥ 2 voxel layers.
    if (aug.addedLayers < 2) warnings.push(ihsThinGrid(aug.addedLayers));
  }
  /**
   * E8/α (D-E8-4, review engine MAJOR-1): stamp `e8-ihs-0.2.0` present-IFF-ihsBlock-active on
   * EVERY solved path. When another block owns the top level (bath / E1 / sp / sc bases, or
   * TEC-on-E0), the IHS version rides the `ihsEngineVersion` sub-field — the D-E7-15
   * `tecEngineVersion` precedent. The plain-E0 standalone creation (below, the α-golden shape)
   * stays byte-identical. Called at each composed branch's return; a no-slab solve is a no-op.
   */
  const stampIhsProvenance = (result: PlateSimResult): void => {
    if (ihsActive && result.provenance) {
      result.provenance = { ...result.provenance, ihsEngineVersion: E8_IHS_ENGINE_VERSION };
    }
  };

  // E7α bath source guard — like the floodedPool guards below, checked before the mode does
  // any classification so it never falls back to another wetted mode. Placed early because the
  // bath interior-cavity classification needs the seal from input.bath.
  const bathSpec = input.wettedMode === 'bath' ? input.bath : undefined;
  if (input.wettedMode === 'bath' && !bathSpec) {
    const w = bathSourceMissing();
    warnings.push(w);
    return gridResult(grid, warnings, w.message);
  }

  // --- classify voids & enumerate boundary faces -------------------------------
  progress(15, 'classifying voids');
  // E7α bath (D-E7-18): seal the pot rim so the interior cavity classifies VOID_INTERNAL (the
  // E1 seal mechanism, classifyVoidsSealed). The single logical top-seal is passed for both
  // port slots (the seal mask ORs them). Every other mode uses the plain boundary flood fill.
  const cls = bathSpec ? classifyVoidsSealed(grid, bathSpec.seal, bathSpec.seal) : classifyVoids(grid);
  progress(22, 'detecting wetted surfaces');
  const faces = collectBoundaryFaces(grid, cls, faceCollectionMode(input.wettedMode), addedLayers);
  const faceArea = grid.dx * grid.dx;
  const wettedArea = faces.wetted.length * faceArea;
  // E7α bath (D-E7-18): no enclosed interior cavity ⇒ BATH_NO_INTERIOR_VOID (critical) and a
  // bare grid result — NO bath solve, and NO silent immersion fallback (that would reintroduce
  // the exterior-wetting bug). Checked before the generic PLATE_NOT_WETTED so bath gets its own
  // honest message rather than the internalChannels hint.
  if (input.wettedMode === 'bath' && faces.wetted.length === 0) {
    const w = bathNoInteriorVoid();
    warnings.push(w);
    return gridResult(grid, warnings, w.message);
  }
  if (faces.wetted.length === 0) {
    warnings.push({
      code: 'PLATE_NOT_WETTED',
      severity: 'critical',
      message:
        input.wettedMode === 'internalChannels'
          ? 'No internal channels found — the mesh has no enclosed cavities. Check the geometry or use the allExceptBase wetted mode.'
          : 'No wetted faces found.',
    });
    return gridResult(grid, warnings, 'Plate is not wetted');
  }

  // E4/P2 floodedPool guards — checked at the Robin-build site so the mode
  // NEVER falls back to another wetted mode (and never builds the uniform-h
  // Robin set below, which reads the unused hCoolant/Tcoolant).
  if (input.wettedMode === 'floodedPool' && !input.flooded) {
    const w = floodedSourceMissing();
    warnings.push(w);
    return gridResult(grid, warnings, w.message);
  }
  if (input.wettedMode === 'floodedPool' && !satTable) {
    const w = floodedTableMissing();
    warnings.push(w);
    return gridResult(grid, warnings, w.message);
  }

  const robin: RobinFace[] = [];
  if (input.wettedMode !== 'floodedPool' && input.wettedMode !== 'bath') {
    for (const cell of faces.wetted) robin.push({ cell, h: input.hCoolant, Tf: input.Tcoolant });
    const hasAmbient = input.hAmbient !== undefined || input.Tambient !== undefined;
    const ambientValid =
      input.hAmbient !== undefined &&
      input.Tambient !== undefined &&
      input.hAmbient > 0 &&
      Number.isFinite(input.Tambient);
    if (hasAmbient && !ambientValid) {
      warnings.push({
        code: 'AMBIENT_BC_INCOMPLETE',
        severity: 'info',
        message: 'Ambient convection ignored: both hAmbient (> 0) and Tambient must be provided.',
      });
    }
    if (ambientValid) {
      const hA = input.hAmbient as number;
      const TA = input.Tambient as number;
      for (const cell of faces.exteriorUnwetted) robin.push({ cell, h: hA, Tf: TA });
    }
  }

  // --- heat loads ---------------------------------------------------------------
  progress(26, 'applying heat loads');
  const neumann: NeumannSource[] = [];
  const loadedCellPower = new Map<number, number>(); // cell → W (dedup for TbaseAvg)
  // E5/α: per-rect cell lists for rects carrying contactResistance — tracked
  // ALONGSIDE the aggregate dedup map above, O(loaded cells) like it (D-E5-4).
  const contactTracks: ContactTrack[] = [];
  // E7γ: rects carrying a usable `tec` (driven by the solved Qh, not their die power) and the
  // Neumann loads from the NON-TEC rects only — the TEC E0 direct solve needs the non-TEC baseline
  // field separately from the TEC rects. `neumann` (below) still carries every rect at its die
  // power so the non-TEC modes and the aggregate accounting are byte-unchanged.
  //
  // TEC composition is wired for the LINEAR E0 path (the DIRECT affine solve, runTecE0) and the
  // dry-ice/LN2 BATH base (the folded seam, makeTecFold). Composition with E1 channels, E7β
  // single-phase channels (integration β+γ), E7ζ supercritical channels (integration ζ), and E4
  // flooded is DEFERRED (recorded, accepted): E4-flooded is a plate IMMERSED in a pool, so a die
  // on it would be submerged (geometrically degenerate); E1/sp/sc folding is a clean analog of the
  // bath seam left to a follow-up. On those modes a `tec` rect is applied as its plain die load and
  // no tecStages are emitted (present-IFF a TEC solve ran) — the generic fold plugs in later.
  const tecTracks: TecTrack[] = [];
  const nonTecNeumann: NeumannSource[] = [];
  let appliedPower = 0;
  let droppedPower = 0;
  for (const rect of input.load.sources) {
    if (!(rect.power >= 0) || !(rect.w > 0) || !(rect.d > 0)) {
      warnings.push({
        code: 'BAD_LOAD_RECT',
        severity: 'warning',
        message: `Heat source "${rect.label ?? '?'}" has invalid geometry/power and was skipped.`,
      });
      continue;
    }
    const cells = findLoadedCells(grid, rect);
    if (cells.length === 0) {
      droppedPower += rect.power;
      warnings.push({
        code: 'LOAD_OUTSIDE_PLATE',
        severity: 'warning',
        message:
          `Heat source "${rect.label ?? 'unnamed'}" (${rect.power.toFixed(1)} W) covers no solid ` +
          `column of the plate — its power was dropped from the simulation.`,
      });
      continue;
    }
    const perCell = rect.power / cells.length;
    for (const cell of cells) {
      neumann.push({ cell, Q: perCell });
      loadedCellPower.set(cell, (loadedCellPower.get(cell) ?? 0) + perCell);
    }
    appliedPower += rect.power;
    // E7γ: a rect carrying a usable `tec` becomes a TEC track (the Qh it applies is solved, not
    // its die power); an unusable spec is applied as a plain load with a TEC_DATASHEET_INCONSISTENT
    // info. Non-TEC rects (and unusable-TEC rects) also populate nonTecNeumann for the direct solve.
    if (rect.tec != null && tecSpecUsable(rect.tec)) {
      tecTracks.push({ rect, cells, Qdie: rect.power, mod: moduleFor(rect) });
    } else {
      if (rect.tec != null) warnings.push(tecDatasheetUnusable(rect.label));
      for (const cell of cells) nonTecNeumann.push({ cell, Q: perCell });
    }
    // E8/α (D-E8-3): meshed split-TIM (on-slab) vs E5α lumped R″ (off-slab / no slab). The two
    // representations never mix on one source. `onSlab` is the dedicated coverage classification
    // (partial overlaps were already refused above, so a rect is inside-or-outside here).
    // != null: a JSON-authored literal `null` means absent (the native readOpt rule treats
    // present-but-null keys as absent — same file, same silence on both sides).
    const onSlab = ihsActive && rectSlabCoverage(rect, ihs!) === 'inside';
    const hasSplit = rect.tim1R != null || rect.tim2R != null;
    if (onSlab) {
      // On-slab: the split TIMs replace the lumped R″. A lumped R″ here is ignored + warned once.
      if (rect.contactResistance != null) warnings.push(ihsTimSplitIgnored(rect.label));
      const tim1 =
        rect.tim1R != null && Number.isFinite(rect.tim1R) && rect.tim1R >= 0 ? rect.tim1R : 0;
      const tim2 =
        rect.tim2R != null && Number.isFinite(rect.tim2R) && rect.tim2R >= 0 ? rect.tim2R : 0;
      const spreadRatio = ihsSpreadRatio(rect, ihs!, ihsT);
      contactTracks.push({ rect, cells, meshed: { spreadRatio, tim1R: tim1, tim2R: tim2 } });
    } else {
      // Off-slab or no active slab: split TIMs are meaningless — ignore + warn once per source.
      if (hasSplit) warnings.push(ihsTimSplitIgnored(rect.label));
      if (rect.contactResistance != null) {
        if (Number.isFinite(rect.contactResistance) && rect.contactResistance >= 0) {
          contactTracks.push({ rect, cells });
        } else {
          warnings.push({
            code: 'BAD_CONTACT_RESISTANCE',
            severity: 'warning',
            message:
              `Heat source "${rect.label ?? 'unnamed'}" has an invalid contact resistance ` +
              `(${rect.contactResistance} K·mm²/W, must be a finite number ≥ 0) — ignored.`,
          });
        }
      }
    }
  }
  if (appliedPower <= 0) {
    warnings.push({
      code: 'NO_LOAD',
      severity: 'info',
      message: 'No heat load applied — the temperature field will be uniform at the fluid temperature.',
    });
  }

  // --- E7α bath branch (LN2 pot / dry-ice bath) --------------------------------------------
  // The interior-cavity wetted set was collected above (faceCollectionMode maps 'bath' ->
  // internalChannels; BATH_NO_INTERIOR_VOID already refused the empty-cavity case). Heat loads
  // were built exactly as for E0/flooded. The bath family owns its Robin sets + closure-
  // pluggable outer loop; the SOLVER (bath/couple.ts) + finalize (TfluidRef = Tbath) land in
  // E7α.1 — this branch intercepts 'bath' so it never falls through to the uniform-h path.
  if (input.wettedMode === 'bath' && bathSpec) {
    // The bath family owns its Robin sets + closure-pluggable outer loop (bath/couple.ts). Loads
    // were built above exactly as for E0/flooded; the interior-cavity wetted set + BATH_NO_
    // INTERIOR_VOID were handled above. nucleatePool consumes the Nitrogen SatTable (satTable);
    // naturalConvection consumes the IPA liquid table (ipaProps.ts, wired in E7α.3 — until then
    // its props are absent and runBath returns BATH_TABLE_MISSING). This mode never falls back.
    // E7γ (D-E7-13): TEC composes with the bath via the FOLDED nonlinear seam — the TEC rects'
    // Qh load is re-solved from the latest base temps inside the bath outer Picard (one loop).
    const bathTecFold = tecTracks.length > 0 ? makeTecFold(tecTracks, nonTecNeumann) : undefined;
    const outcome = runBath({
      input,
      grid,
      cls,
      faces,
      // E7ε: a table-source nucleatePool fluid (e.g. Novec 649) rides an embedded BathSatTable
      // supplied here (CoolProp-free, like IPA for naturalConvection); a CoolProp fluid rides the
      // worker-built satTable. Table source overrides so an embedded fluid never touches CoolProp.
      table: bathSatTableFor(bathSpec.fluid) ?? satTable ?? null,
      // E7α.3: naturalConvection consumes the hardcoded IPA liquid table (CoolProp has no
      // isopropanol); nucleatePool ignores it (uses the Nitrogen SatTable). Present-IFF the
      // family that reads it, so a nucleatePool run never drags the table in.
      naturalProps: bathSpec.family === 'naturalConvection' ? IPA_LIQUID_PROPS : null,
      neumann,
      appliedPower,
      tecFold: bathTecFold,
      onProgress,
    });
    warnings.push(...outcome.warnings);
    if (!outcome.ok) return gridResult(grid, warnings, outcome.error);
    // E7γ: fold decoration from the converged field (stages/coldByRect/honesty warnings + the
    // Qh-based applied power the plate actually rejects). TEC_NOT_CONVERGED rides the bath's own
    // BATH_OUTER_NOT_CONVERGED (already pushed above) when the folded loop caps.
    let bathTecStages: TecStageResult[] | null = null;
    let bathTecCold: Map<HeatSourceRect, number> | undefined;
    if (bathTecFold) {
      const tf = bathTecFold.finalize(outcome.sol.T);
      warnings.push(...tf.warnings);
      bathTecStages = tf.stages;
      bathTecCold = tf.coldByRect;
      appliedPower = tf.appliedPower;
    }
    if (outcome.sol.excludedSolidCells > 0) {
      warnings.push({
        code: 'ISOLATED_SOLID',
        severity: 'warning',
        message:
          `${outcome.sol.excludedSolidCells} solid voxel(s) belong to island(s) with no wetted face and were ` +
          `excluded from the solve` +
          (outcome.sol.excludedPower > 0
            ? ` (${outcome.sol.excludedPower.toFixed(1)} W of load dropped with them).`
            : '.'),
      });
      appliedPower -= outcome.sol.excludedPower;
      droppedPower += outcome.sol.excludedPower;
    }
    if (!outcome.sol.ok) {
      warnings.push({
        code: 'NO_CONVERGENCE',
        severity: 'critical',
        message: outcome.sol.error ?? 'Conduction solve did not converge.',
      });
    }
    // E7α.2 bath decoration: the finite-guarded BathResult + family caveat/honesty warnings
    // (boil-off, time-to-dry, CHF margin, film-boiling / open-atmosphere / slurry). Pushed BEFORE
    // finalizeResult so the bath caveats precede the energy-balance warnings in result.warnings.
    const { result: bathResult, warnings: bathWarnings } = decorateBathResult(outcome.readouts);
    warnings.push(...bathWarnings);
    progress(99, 'post-processing');
    const result = finalizeResult({
      input,
      grid,
      sol: outcome.sol,
      robin: outcome.robin,
      loadedCellPower,
      contactTracks,
      tecColdByRect: bathTecCold,
      appliedPower,
      droppedPower,
      wettedArea,
      faceArea,
      warnings,
      TfluidRef: outcome.TfluidRef,
    });
    // Present IFF a bath solve produced a result (post-assigned, the channels/flooded presence
    // rule — early-error bath paths returned above and set nothing here).
    result.bath = bathResult;
    // D-E7-15: stamp the bath engine version onto result.provenance ONLY when the bath path ran
    // (present-IFF-bath-solved). The shared golden `engine` block stays frozen at {cycle, e1}.
    result.provenance = outcome.provenance;
    // E7γ: TEC composed over the bath base — the bath keeps its engineVersion, the TEC version
    // rides tecEngineVersion (D-E7-15/contracts#7), and tecStages is present-IFF a TEC solve ran.
    if (bathTecStages) {
      result.tecStages = bathTecStages;
      result.provenance = { ...outcome.provenance, tecEngineVersion: E7_TEC_ENGINE_VERSION };
    }
    // E8/α: an active slab on the bath base rides ihsEngineVersion (review engine MAJOR-1).
    stampIhsProvenance(result);
    progress(100, 'done');
    return result;
  }

  // --- E4/P2 flooded-pool branch ------------------------------------------------------
  // The pool closure owns the Robin sets and the outer Picard loop; loads were
  // built above exactly as for E0. Guards (missing flooded spec / table) were
  // handled at the Robin-build site — this mode never falls back to E0.
  if (input.wettedMode === 'floodedPool' && input.flooded && satTable) {
    // BLOCKER 1 (γ-review contracts#1 / math F3 / parity#3): TEC does not compose with E4 flooded
    // yet — the rects ride their plain die power (collected into `neumann` above). Emit a critical
    // TEC_UNSUPPORTED_MODE per rect so the ignored cooler is never silent, and DO NOT pass
    // tecColdByRect to finalizeResult so the E5 contactSources decoration stays plain-anchored
    // (junctionTemp off the plate base + Q_die, not the TEC cold side).
    for (const t of tecTracks) warnings.push(tecUnsupportedMode(t.rect.label, 'flooded pool (E4)'));
    const outcome = runFloodedPool({
      input,
      grid,
      cls,
      faces,
      table: satTable,
      neumann,
      appliedPower,
      baseLayers: addedLayers,
      onProgress,
    });
    warnings.push(...outcome.warnings);
    if (!outcome.ok) return gridResult(grid, warnings, outcome.error);
    if (outcome.sol.excludedSolidCells > 0) {
      warnings.push({
        code: 'ISOLATED_SOLID',
        severity: 'warning',
        message:
          `${outcome.sol.excludedSolidCells} solid voxel(s) belong to island(s) with no wetted face and were ` +
          `excluded from the solve` +
          (outcome.sol.excludedPower > 0
            ? ` (${outcome.sol.excludedPower.toFixed(1)} W of load dropped with them).`
            : '.'),
      });
      appliedPower -= outcome.sol.excludedPower;
      droppedPower += outcome.sol.excludedPower;
    }
    if (!outcome.sol.ok) {
      warnings.push({
        code: 'NO_CONVERGENCE',
        severity: 'critical',
        message: outcome.sol.error ?? 'Conduction solve did not converge.',
      });
    }
    progress(99, 'post-processing');
    const result = finalizeResult({
      input,
      grid,
      sol: outcome.sol,
      robin: outcome.robin,
      loadedCellPower,
      contactTracks,
      appliedPower,
      droppedPower,
      wettedArea,
      faceArea,
      warnings,
      TfluidRef: outcome.Tsat,
    });
    // E4/P3 M2: level-from-charge readouts — present IFF the input carried
    // flooded.chargeInverse (mirrors the result.channels presence rule; the
    // M1 user-set-level path never sets outcome.charge, keeping P2 results
    // byte-identical).
    if (outcome.charge) result.flooded = outcome.charge;
    // D-V4-8: stash the accepted solve's CHF feasibility for the solve-for orchestrator (NON-enumerable
    // ⇒ never serialized; the M1 flooded goldens carry no `flooded` field and stay byte-frozen).
    stashFloodedChf(result, { evaluable: outcome.chfEvaluable, ratio: outcome.chfRatio });
    // E8/γ (D-E8γ-3, review engine MAJOR-1): flooded now supports a meshed slab. Flooded carries
    // no base provenance of its own, so an active slab CREATES the standalone e8-ihs block (the
    // E0-base shape) — present-IFF-ihsBlock-active on this solved path too. Absent ⇒ byte-identical.
    if (ihsActive && !result.provenance) {
      result.provenance = {
        backend: 'wasm-cpu',
        precision: 'f64',
        deterministic: 'byte',
        engineVersion: E8_IHS_ENGINE_VERSION,
        audits: [
          {
            level: 'cg',
            iterations: outcome.sol.iterations,
            cap: input.maxIterations ?? 5000,
            residual: Number.isFinite(outcome.sol.residual) ? outcome.sol.residual : 0,
            converged: outcome.sol.ok,
          },
        ],
      };
    }
    progress(100, 'done');
    return result;
  }

  // --- E1 coupled-channels branch ---------------------------------------------------
  // Present `channels` + a usable saturation table ⇒ the per-channel two-phase
  // march replaces the uniform hCoolant/Tcoolant BC on the fed channels. couple.ts
  // owns void classification (sealed ports), face collection, the Robin sets and
  // the outer CHT loop — so we do NOT reuse the E0 robin here. On any fatal
  // geometry/spec problem it returns ok:false and we fall through to E0 (E1 must
  // never produce a dead result); a missing table degrades with one warning.
  if (input.channels) {
    // Exhaustive phase dispatch (review contracts#2): a future ChannelPhase (ζ 'supercritical')
    // fails CLOSED here — assertNever fails to type-check AND throws — instead of silently falling
    // to the two-phase branch and running the boiling closure. The guard is BEFORE the dispatch so
    // an unknown phase never reaches the satTable check.
    const phase = input.channels.phase ?? 'twoPhase';
    if (phase !== 'singlePhase' && phase !== 'twoPhase' && phase !== 'supercritical')
      assertNever(phase, 'channels.phase');
    // E7β single-phase (waterblock) branch (D-E7-8). Present phase 'singlePhase' + a usable
    // LiquidPropTable ⇒ the sensible-enthalpy march replaces the two-phase march; the boiling
    // closure is never reached. Absent/'twoPhase' falls to the E1 branch below (byte-identical — the
    // plate-e1-* goldens are frozen). On a fatal geometry/spec problem it returns ok:false and we
    // fall through to E0; a missing table degrades with SP_PROPS_RANGE.
    if (phase === 'singlePhase') {
      if (liquidTable) {
        const outcome = runSinglePhaseChannels({
          input,
          grid,
          table: liquidTable,
          neumann,
          appliedPower,
          onProgress,
        });
        if (outcome.ok) {
          warnings.push(...outcome.warnings);
          // BLOCKER-1 analogue (integration β+γ): TEC does not compose with the E7β single-phase
          // march yet — the third deferred composition beside E1/E4 (D-E7-14 rev.). The rects rode
          // their plain die power (`neumann` carries every rect); emit a critical
          // TEC_UNSUPPORTED_MODE per rect so the ignored cooler is never silent, no tecStages, and
          // finalizeResult gets no tecColdByRect (the E5 contactSources decoration stays
          // plain-anchored). The fatal-sp fall-through to E0 below legitimately runs the full TEC
          // solve — only the sp-SUCCESS path defers, which is exactly where this fires.
          for (const t of tecTracks) warnings.push(tecUnsupportedMode(t.rect.label, 'single-phase channels (E7β)'));
          if (outcome.sol.excludedSolidCells > 0) {
            warnings.push({
              code: 'ISOLATED_SOLID',
              severity: 'warning',
              message:
                `${outcome.sol.excludedSolidCells} solid voxel(s) belong to island(s) with no wetted face and were ` +
                `excluded from the solve` +
                (outcome.sol.excludedPower > 0
                  ? ` (${outcome.sol.excludedPower.toFixed(1)} W of load dropped with them).`
                  : '.'),
            });
            appliedPower -= outcome.sol.excludedPower;
            droppedPower += outcome.sol.excludedPower;
          }
          if (!outcome.sol.ok) {
            warnings.push({
              code: 'NO_CONVERGENCE',
              severity: 'critical',
              message: outcome.sol.error ?? 'Conduction solve did not converge.',
            });
          }
          const result = finalizeResult({
            input,
            grid,
            sol: outcome.sol,
            robin: outcome.robin,
            loadedCellPower,
            contactTracks,
            appliedPower,
            droppedPower,
            wettedArea: outcome.wettedArea,
            faceArea,
            warnings,
            // Rjc against the coolant INLET temperature (the meaningful single-phase reference —
            // hCoolant/Tcoolant are the fallback-face uniform BC, not the channel drive).
            TfluidRef: input.channels.inletTemperature,
          });
          progress(100, 'done');
          result.channels = outcome.channels;
          result.provenance = outcome.provenance;
          stampIhsProvenance(result); // E8/α: slab on a coupled base rides ihsEngineVersion
          return result;
        }
        // Fatal single-phase problem: keep its warnings and fall through to the E0 solve.
        warnings.push(...outcome.warnings);
      } else {
        warnings.push(spPropsRange(input.channels.refrigerant, 'liquid-property table unavailable'));
      }
    } else if (phase === 'supercritical') {
      // E7ζ supercritical (sCO2) branch (D-E7-25/27 — EXPERIMENTAL). A present scTable means the
      // props-holding prep validated P > Pcrit AND built the dense CO2 table ⇒ run the Jackson march.
      // A null scTable means the prep already emitted the honest cause — SC_SUBCRITICAL_PRESSURE
      // (P ≤ Pcrit refusal) or SC_PROPS_RANGE (build failure) — so we fall through to the bare E0
      // result carrying NEITHER e7-sc provenance NOR SC_EXPERIMENTAL (the BATH_NO_INTERIOR_VOID
      // precedent). The pressure check lives in the prep because the plate module is CoolProp-free.
      if (scTable) {
        const outcome = runSupercriticalChannels({
          input,
          grid,
          table: scTable,
          neumann,
          appliedPower,
          onProgress,
        });
        if (outcome.ok) {
          warnings.push(...outcome.warnings);
          // BLOCKER-1 analogue (integration ζ): TEC does not compose with the E7ζ supercritical
          // march yet — the fourth deferred composition beside E1/sp/E4 (D-E7-14 rev.). The rects
          // rode their plain die power (`neumann` carries every rect); emit a critical
          // TEC_UNSUPPORTED_MODE per rect so the ignored cooler is never silent, no tecStages, and
          // finalizeResult gets no tecColdByRect (the E5 contactSources decoration stays
          // plain-anchored). The fatal-sc fall-through to E0 below legitimately runs the full TEC
          // solve — only the sc-SUCCESS path defers, which is exactly where this fires.
          for (const t of tecTracks) warnings.push(tecUnsupportedMode(t.rect.label, 'supercritical channels (E7ζ)'));
          if (outcome.sol.excludedSolidCells > 0) {
            warnings.push({
              code: 'ISOLATED_SOLID',
              severity: 'warning',
              message:
                `${outcome.sol.excludedSolidCells} solid voxel(s) belong to island(s) with no wetted face and were ` +
                `excluded from the solve` +
                (outcome.sol.excludedPower > 0
                  ? ` (${outcome.sol.excludedPower.toFixed(1)} W of load dropped with them).`
                  : '.'),
            });
            appliedPower -= outcome.sol.excludedPower;
            droppedPower += outcome.sol.excludedPower;
          }
          if (!outcome.sol.ok) {
            warnings.push({
              code: 'NO_CONVERGENCE',
              severity: 'critical',
              message: outcome.sol.error ?? 'Conduction solve did not converge.',
            });
          }
          const result = finalizeResult({
            input,
            grid,
            sol: outcome.sol,
            robin: outcome.robin,
            loadedCellPower,
            contactTracks,
            appliedPower,
            droppedPower,
            wettedArea: outcome.wettedArea,
            faceArea,
            warnings,
            // Rjc against the coolant INLET temperature (the meaningful supercritical reference).
            TfluidRef: input.channels.inletTemperature,
          });
          progress(100, 'done');
          result.channels = outcome.channels;
          result.provenance = outcome.provenance;
          stampIhsProvenance(result); // E8/α: slab on a coupled base rides ihsEngineVersion
          return result;
        }
        // Fatal supercritical problem: keep its warnings and fall through to the E0 solve.
        warnings.push(...outcome.warnings);
      }
    } else if (satTable) {
      const outcome = runCoupledChannels({
        input,
        grid,
        table: satTable,
        neumann,
        appliedPower,
        onProgress,
      });
      if (outcome.ok) {
        warnings.push(...outcome.warnings);
        // BLOCKER 1 (γ-review contracts#1 / math F3 / parity#3): TEC does not compose with E1
        // coupled channels yet — the rects ride their plain die power. Emit a critical
        // TEC_UNSUPPORTED_MODE per rect (the folded E1 seam is a follow-up); the E5 contactSources
        // decoration below stays plain-anchored (finalizeResult gets no tecColdByRect). NOTE the
        // degraded E1 fall-through (fatal E1 → E0 below) legitimately runs the full TEC solve —
        // only the E1-SUCCESS path defers, which is exactly where this fires.
        for (const t of tecTracks) warnings.push(tecUnsupportedMode(t.rect.label, 'coupled channels (E1)'));
        // Isolated-solid reconciliation, identical to the E0/flooded branches:
        // couple.ts owns its own conduction solves and returns outcome.sol with
        // the excluded-island accounting, but never adjusts the caller's applied
        // power — a detached solid island (no wetted face) would otherwise leave
        // its dropped load in Qin/Rjc/totalPower and silence the warnings. Same
        // ISOLATED_SOLID/NO_CONVERGENCE codes and message text as E0 (520-537).
        if (outcome.sol.excludedSolidCells > 0) {
          warnings.push({
            code: 'ISOLATED_SOLID',
            severity: 'warning',
            message:
              `${outcome.sol.excludedSolidCells} solid voxel(s) belong to island(s) with no wetted face and were ` +
              `excluded from the solve` +
              (outcome.sol.excludedPower > 0
                ? ` (${outcome.sol.excludedPower.toFixed(1)} W of load dropped with them).`
                : '.'),
          });
          appliedPower -= outcome.sol.excludedPower;
          droppedPower += outcome.sol.excludedPower;
        }
        if (!outcome.sol.ok) {
          warnings.push({
            code: 'NO_CONVERGENCE',
            severity: 'critical',
            message: outcome.sol.error ?? 'Conduction solve did not converge.',
          });
        }
        const result = finalizeResult({
          input,
          grid,
          sol: outcome.sol,
          robin: outcome.robin,
          loadedCellPower,
          contactTracks,
          appliedPower,
          droppedPower,
          wettedArea: outcome.wettedArea,
          faceArea,
          warnings,
        });
        progress(100, 'done');
        result.channels = outcome.channels;
        result.provenance = outcome.provenance;
        stampIhsProvenance(result); // E8/α: slab on the E1 coupled base rides ihsEngineVersion
        return result;
      }
      // Fatal E1 problem: keep its warnings and fall through to the E0 solve.
      warnings.push(...outcome.warnings);
    } else {
      warnings.push({
        code: 'CHANNEL_TABLE_MISSING',
        severity: 'critical',
        message:
          'Per-channel simulation requested but the saturation table is unavailable — fell back to the uniform-h solve.',
      });
    }
  }

  // --- solve (E0 uniform-h; TEC composes here via the DIRECT affine solve, D-E7-20) --------
  let sol: ConductionSolution;
  let tecStages: TecStageResult[] | null = null;
  let tecColdByRect: Map<HeatSourceRect, number> | undefined;
  let tecProvenanceBlock: PlateSimResult['provenance'];
  if (tecTracks.length > 0) {
    progress(30, 'solving conduction (TEC direct affine solve)');
    const outcome = runTecE0({
      grid,
      k: input.material.k,
      robin,
      Tcoolant: input.Tcoolant,
      tolerance: input.tolerance,
      maxIterations: input.maxIterations,
      nonTecNeumann,
      tecTracks,
      onProgress,
    });
    sol = outcome.sol;
    warnings.push(...outcome.warnings);
    tecStages = outcome.stages;
    tecColdByRect = outcome.coldByRect;
    tecProvenanceBlock = outcome.provenance;
    // The plate rejects Qh (die power + electrical), not the die power — use the Qh-based applied
    // power for the energy balance / Rjc / totalPower (the load loop accumulated Q_die).
    appliedPower = outcome.appliedPower;
  } else {
    progress(30, 'solving conduction (CG)');
    sol = solveConduction({
      nx: grid.nx,
      ny: grid.ny,
      nz: grid.nz,
      dx: grid.dx,
      solid: grid.solid,
      k: input.material.k,
      robin,
      neumann,
      tolerance: input.tolerance,
      maxIterations: input.maxIterations,
      onProgress: (p, it, res) =>
        progress(30 + 69 * p, `CG iteration ${it}, residual ${res.toExponential(1)}`),
    });
  }

  if (sol.excludedSolidCells > 0) {
    warnings.push({
      code: 'ISOLATED_SOLID',
      severity: 'warning',
      message:
        `${sol.excludedSolidCells} solid voxel(s) belong to island(s) with no wetted face and were ` +
        `excluded from the solve` +
        (sol.excludedPower > 0 ? ` (${sol.excludedPower.toFixed(1)} W of load dropped with them).` : '.'),
    });
    appliedPower -= sol.excludedPower;
    droppedPower += sol.excludedPower;
  }
  if (!sol.ok) {
    warnings.push({
      code: 'NO_CONVERGENCE',
      severity: 'critical',
      message: sol.error ?? 'Conduction solve did not converge.',
    });
  }

  // --- post-process -----------------------------------------------------------------
  progress(99, 'post-processing');
  const result = finalizeResult({
    input,
    grid,
    sol,
    robin,
    loadedCellPower,
    contactTracks,
    tecColdByRect,
    appliedPower,
    droppedPower,
    wettedArea,
    faceArea,
    warnings,
  });
  // E7γ: present IFF a TEC solve produced valid stages (post-assigned; absent on runaway — no
  // steady state, no valid stage — and on the non-TEC E0 path). TEC provenance is present-IFF-tec.
  if (tecStages) result.tecStages = tecStages;
  if (tecProvenanceBlock) result.provenance = tecProvenanceBlock;
  // E8/α (D-E8-4, rev. review engine MAJOR-1): on the plain E0 base an active IHS slab CREATES
  // the provenance block with engineVersion = E8_IHS_ENGINE_VERSION and NO ihsEngineVersion (the
  // standalone shape the α goldens byte-pin). When TEC-on-E0 already owns the block (above), the
  // IHS version rides the ihsEngineVersion sub-field instead (stampIhsProvenance — the
  // tecEngineVersion precedent), so present-IFF-ihsBlock-active holds on EVERY solved path.
  if (ihsActive && !result.provenance) {
    result.provenance = {
      backend: 'wasm-cpu',
      precision: 'f64',
      deterministic: 'byte',
      engineVersion: E8_IHS_ENGINE_VERSION,
      audits: [
        {
          level: 'cg',
          iterations: sol.iterations,
          cap: input.maxIterations ?? 5000,
          residual: Number.isFinite(sol.residual) ? sol.residual : 0,
          converged: sol.ok,
        },
      ],
    };
  } else {
    stampIhsProvenance(result); // TEC-on-E0: the TEC block keeps engineVersion, IHS rides the sub-field
  }
  progress(100, 'done');
  return result;
}

// ---------------------------------------------------------------------------
// E5γ (D-E5-6): solve-for-power orchestrator — a thin wrapper ABOVE the whole
// post-E7 dispatcher. Absent `solveFor` delegates to the forward solve directly
// (byte-identical fast path); present orchestrates probe forward solves that
// differ from the input only in the designated rect's power, then returns the
// forward solve AT the found allowable power (+ a post-assigned solveForResult).
// ---------------------------------------------------------------------------

/**
 * Fixed root-find policy (D-E5-6) — never adaptive, no wall clock, no randomness. Exported
 * (D-V5-1) so the coupled solve-for-power module (src/engine/coupled/) reuses the SAME numeric
 * policy for its per-candidate bracket + bisection — single-sourced, no second copy to drift.
 */
export const SOLVEFOR_DEFAULT_HI_W = 100;
export const SOLVEFOR_POWER_CAP_W = 1e6;
export const SOLVEFOR_INTERVAL_REL = 1e-4;
export const SOLVEFOR_INTERVAL_ABS_W = 1e-4;
export const SOLVEFOR_MAX_BISECTIONS = 40;

/** Clone the input with the designated rect's power replaced (all other rects shared).
 *  Exported (D-V5-1) — the coupled module builds each candidate plate input with it. */
export function withDesignatedPower(input: PlateSimInput, index: number, power: number): PlateSimInput {
  return {
    ...input,
    load: { sources: input.load.sources.map((r, i) => (i === index ? { ...r, power } : r)) },
  };
}

/**
 * Measure the designated source's junction temperature from a FORWARD result at probe power
 * `power`. A junction-bearing rect (lumped R″ or on-slab) reads the α decoration's own
 * label-matched `contactSources.junctionTempPeak` — the FULL-PRECISION f64 PEAK objective
 * (D-V4-1), bit-equal to what the returned result reports, with the D-E7-13 TEC cold-side
 * anchoring already applied by the decoration. A rect WITHOUT a decoration entry: R″ = 0
 * (D-E5-6, a base-temperature limit) and the objective is the rect's PEAK base temperature
 * over its loaded cells (v0.4 gate review MAJOR-1 — the "Max junction temperature" label
 * demands the max here too) recomputed from the PUBLISHED f32 field (`result.T` rounds on
 * publish by contract — the ≤ 1e-5 K rounding is documented and identical in both engines;
 * the tecStages Tc anchor mirrors the decoration for a usable-`tec` rect). A failed/empty
 * forward result yields NaN, which the orchestrator maps to SOLVEFOR_NOT_CONVERGED.
 */
export function measureJunction(result: PlateSimResult, rect: HeatSourceRect): number {
  // E8/α (D-E8-7 / D-E5-6 addendum): the source is JUNCTION-BEARING ⇔ it carries a lumped R″
  // (E5α) OR it is on-slab (E8α meshed) — BOTH cases produce a label-matched contactSources entry
  // whose junctionTemp is the full-precision f64 objective (with TEC cold-side anchoring already
  // applied). A meshed source (tim splits only, contactResistance absent) would formerly have
  // fallen through to the base-temperature objective (plan-review B2), silently reverting the
  // solve to the wrong limit; matching by the entry — not by `contactResistance != null` — fixes
  // it. An R″-absent off-slab source has no entry and correctly falls through to the base limit.
  if (result.contactSources) {
    for (const e of result.contactSources) {
      // D-V4-1: the objective is the PEAK junction temperature — the UI limit is "Max junction
      // temperature", and pre-V4 this fed the MEAN-anchored junctionTemp (the reported bug: a die
      // "achieved" 85 °C while the true peak was 118.7 °C). junctionTempPeak is the same f64 stack
      // value the returned result reports, so achievedJunctionTemp is bit-equal to the die's peak.
      if (e.label === rect.label) return e.junctionTempPeak;
    }
  }
  // R″-absent designated source: Tj ≡ the anchor (the R″ = 0 flux term vanishes, D-E5-6). This is a
  // BASE-temperature limit (no die stack above the plate) — and per the v0.4 gate review (lens 1
  // MAJOR-1 + lens 2 concurrence) it is PEAK-anchored too: the UI limit says "Max junction
  // temperature", and a mean-anchored bare-base limit would be the D-V4-1 bug class surviving in
  // the one path the fix did not touch (converged solve, hotspot over the limit). The peak is read
  // from the PUBLISHED f32 field over the same loaded cells (max-over-finite, the finalizeResult
  // TbasePeak seam: -Infinity seed, n === 0 ⇒ NaN). Affine compatibility is unchanged — a bare
  // SINGLE source has the uniform P = 0 field, so its peak is affine (same shared-intercept proof);
  // multi-source bare inputs already route to bisection via otherPoweredSource.
  if (rect.tec != null && tecSpecUsable(rect.tec) && result.tecStages) {
    for (const s of result.tecStages) {
      if (s.label === rect.label) return s.Tc;
    }
  }
  const grid = { ...result.grid, solid: result.solid };
  const cells = findLoadedCells(grid, rect);
  let maxT = -Infinity;
  let n = 0;
  for (const cell of cells) {
    const v = result.T[cell];
    if (Number.isFinite(v)) {
      if (v > maxT) maxT = v;
      n++;
    }
  }
  return n > 0 ? maxT : NaN;
}

// ---------------------------------------------------------------------------
// D-V4-8: pool-boiling FEASIBILITY for solve-for-power. The Cooper/nucleate closures have
// h ∝ q″^0.67 with no dryout physics, so solve-for's Tj-only bisection can climb far past the
// closure's validity envelope (the reported 7,983 W absurdity, ~19× Zuber CHF). A candidate
// power is now infeasible when the pool burns out even if the junction is under the limit:
//  - floodedPool: chfRatio ≥ 1 (peak submerged-face flux ≥ Zuber CHF) — the SAME quantity the
//    FLOODED_CHF_MARGIN 'critical' threshold uses; read from a non-serialized scratch (the M1
//    flooded goldens are byte-frozen, so it cannot ride PlateSimResult).
//  - nucleatePool bath: peakWallSuperheat > the per-fluid film-boiling ceiling — the EXACT
//    predicate/registry BATH_FILM_BOILING_RISK fires on (bath/outputs.ts); read from result.bath.
// Both terms are monotone in power, so combined feasible(P) = (Tj ≤ L) ∧ (below burnout) bisects
// with the existing machinery. Pool modes never classify affine (they route to bisection).
// ---------------------------------------------------------------------------

/** D-V4-8 non-serialized flooded-CHF scratch (see the flooded-branch stash). */
interface FloodedChfScratch {
  /** qCHF finite & positive AND at least one submerged face ⇒ the burnout bound is enforceable. */
  evaluable: boolean;
  /** Peak submerged-face flux / Zuber CHF at the accepted solve (0 when not evaluable). */
  ratio: number;
}
const SOLVEFOR_FLOODED_CHF_KEY = '__solveForFloodedChf';
/** Attach the flooded CHF feasibility as a NON-ENUMERABLE property — invisible to
 *  canonicalize()'s Object.keys walk, so it never touches golden bytes (native mirror: a plain
 *  PlateSimResult field that canonicalPlateResultJson does not write). */
function stashFloodedChf(result: PlateSimResult, scratch: FloodedChfScratch): void {
  Object.defineProperty(result, SOLVEFOR_FLOODED_CHF_KEY, {
    value: scratch,
    enumerable: false,
    writable: true,
    configurable: true,
  });
}
function readFloodedChf(result: PlateSimResult): FloodedChfScratch | undefined {
  return (result as unknown as Record<string, unknown>)[SOLVEFOR_FLOODED_CHF_KEY] as
    | FloodedChfScratch
    | undefined;
}

/** The pool-boiling burnout kind for this input's wetted mode, or undefined for a non-pool mode
 *  (no burnout constraint ⇒ solve-for stays Tj-only and no bindingConstraint is post-assigned).
 *  STATIC / input-determined, identical both engines (like the affine classification). */
export function poolBurnoutKind(input: PlateSimInput): 'chf' | 'filmBoiling' | undefined {
  if (input.wettedMode === 'floodedPool') return 'chf';
  if (input.wettedMode === 'bath' && input.bath?.family === 'nucleatePool') return 'filmBoiling';
  return undefined;
}

/** Read the burnout state of a forward result for a pool mode. `over` ⇒ infeasible (burnt out);
 *  `evaluable` ⇒ the bound could be computed (false ⇒ solve-for warns SOLVEFOR_BURNOUT_UNBOUNDED
 *  and stays Tj-only rather than silently enforcing a bogus bound). IDENTICAL expressions to the
 *  native twin (simulate.cpp). */
export function measureBurnout(
  result: PlateSimResult,
  input: PlateSimInput,
  kind: 'chf' | 'filmBoiling',
): { over: boolean; evaluable: boolean } {
  if (kind === 'chf') {
    const chf = readFloodedChf(result);
    if (chf === undefined || !chf.evaluable || !Number.isFinite(chf.ratio)) return { over: false, evaluable: false };
    return { over: chf.ratio >= 1, evaluable: true };
  }
  // filmBoiling (nucleatePool bath): the same peakWallSuperheat > per-fluid ceiling BATH_FILM_BOILING_RISK uses.
  const sh = result.bath?.peakWallSuperheat;
  if (sh === undefined || !Number.isFinite(sh)) return { over: false, evaluable: false };
  const ceilingK = bathFilmBoilingSuperheatK(input.bath?.fluid, BATH_FILM_BOILING_SUPERHEAT_K);
  return { over: sh > ceilingK, evaluable: true };
}

/**
 * E5γ (D-E5-6): the public plate-solve entry. `solveFor` absent ⇒ the untouched forward
 * dispatcher (byte-identical). Present ⇒ solve for the designated source's allowable power
 * under `maxJunctionTemp`, returning the forward solve at that power. Probe solves run with
 * NO progress callback; only the final (returned) forward solve reports progress.
 */
export function runPlateSim(
  input: PlateSimInput,
  onProgress?: (pct: number | null, note: string) => void,
  satTable?: SatTable | null,
  liquidTable?: LiquidPropTable | null,
  scTable?: SupercriticalPropTable | null,
): PlateSimResult {
  const spec = input.solveFor;
  if (!spec) return runPlateSimForward(input, onProgress, satTable, liquidTable, scTable);

  // --- designation validation: the label must match EXACTLY ONE source ------------------
  const matches: number[] = [];
  input.load.sources.forEach((r, i) => {
    if (r.label === spec.label) matches.push(i);
  });
  if (matches.length !== 1 || !Number.isFinite(spec.maxJunctionTemp)) {
    const result = runPlateSimForward(input, onProgress, satTable, liquidTable, scTable);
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

  // --- mode classification (STATIC, input-determined — D-E5-6 / D-V4-1) -----------------
  // The affine closed form applies only when the forward solve is guaranteed to be the pure
  // linear E0 CG (fact #5): a uniform-h wetted mode, no channels (a channels-present input
  // uses bisection even if it degrades to E0 at runtime — the fallback is data-dependent),
  // and no usable TEC (a TEC load is solved nonlinearly from the field, D-E7-20).
  const pureE0 =
    (input.wettedMode === 'internalChannels' || input.wettedMode === 'allExceptBase') &&
    input.channels === undefined &&
    !input.load.sources.some((r) => r.tec != null && tecSpecUsable(r.tec));
  // D-V4-1: with the PEAK objective the affine two-probe is EXACT only when the argmax cell of the
  // designated rect is P-invariant, which holds iff the P = 0 field is UNIFORM over that rect
  // (then the max is simply the max-slope cell for all P > 0). That uniformity holds iff the
  // designated source is the ONLY heat entering the plate at P = 0 — no other powered source and no
  // ambient gradient — so the P = 0 field is uniformly Tcoolant. With multiple powered sources (or
  // an ambient gradient) the intercept field is non-uniform, TbasePeak(P) = max_c[a_c + s_c·P] is
  // convex piecewise-linear, the argmax can switch, and the secant is inexact — conservative on
  // interpolation, UNSAFE (overshoots the limit) on extrapolation (observed: a multi-source meshed
  // die 7.3 K over its limit). Those inputs take the EXACT bisection instead. The conditions are
  // STATIC (input-determined, identical both engines) — no runtime tolerance boundary that could
  // classify differently across engines and break the ±2-solve gate. `power > 0` on a dropped rect
  // is a SAFE over-approximation (bisection when affine would also have been exact). NOTE: the OLD
  // mean objective (junctionTemp) was affine even multi-source — averaging is linear — so this
  // narrowing is specific to the peak objective this decision introduced.
  const otherPoweredSource = input.load.sources.some((r, i) => i !== index && r.power > 0);
  const ambientGradient = input.hAmbient !== undefined && input.hAmbient > 0;
  const affineExact = pureE0 && !otherPoweredSource && !ambientGradient;
  const method: SolveForResult['method'] = affineExact ? 'affine' : 'bisection';

  // D-V4-8: the pool-boiling burnout kind (undefined ⇒ non-pool ⇒ Tj-only, no bindingConstraint).
  // STATIC / input-determined (identical both engines) — pool modes never take the affine path.
  const poolKind = poolBurnoutKind(input);

  let solves = 0;
  /** A probe's junction objective + its pool-burnout state (`over` ⇒ burnt out; `evaluable` ⇒ the
   *  burnout bound could be computed). Non-pool probes are `{ over: false, evaluable: true }`. */
  const probe = (power: number): { Tj: number; over: boolean; evaluable: boolean; result: PlateSimResult } => {
    const result = runPlateSimForward(
      withDesignatedPower(input, index, power),
      undefined,
      satTable,
      liquidTable,
      scTable,
    );
    solves++;
    const Tj = measureJunction(result, rect);
    const b = poolKind === undefined ? { over: false, evaluable: true } : measureBurnout(result, input, poolKind);
    return { Tj, over: b.over, evaluable: b.evaluable, result };
  };
  // feasible(P) = (Tj ≤ L) ∧ (below burnout). Bracketing keeps the strict Tj<L / bisection the ≤L
  // boundary the pre-V4.2 Tj-only paths used, AND-ing `!over`, so every non-pool (over===false) path
  // is byte-identical. Two helpers keep the two boundaries explicit.
  const bracketFeasible = (p: { Tj: number; over: boolean }): boolean => p.Tj < Tlimit && !p.over;

  /** Final verification forward solve at `power` — the RETURNED result (warnings ride through). D-V4-8:
   *  `bindingConstraint` is post-assigned (present-IFF a pool mode ran); an inevaluable pool burnout
   *  bound (all-invalid σ) appends SOLVEFOR_BURNOUT_UNBOUNDED so the Tj-only fallback is never silent. */
  const finish = (
    power: number,
    converged: boolean,
    extra?: SimWarning,
    bindingConstraint?: BindingConstraint,
  ): PlateSimResult => {
    const result = runPlateSimForward(
      withDesignatedPower(input, index, power),
      onProgress,
      satTable,
      liquidTable,
      scTable,
    );
    solves++;
    const achieved = measureJunction(result, rect);
    // The burnout bound was requested (pool mode) but could not be evaluated at the returned solve
    // (qCHF non-finite / nothing submerged): the reported allowable is Tj-only — say so.
    if (poolKind !== undefined && Number.isFinite(achieved) && !measureBurnout(result, input, poolKind).evaluable) {
      result.warnings.push({
        code: 'SOLVEFOR_BURNOUT_UNBOUNDED',
        severity: 'warning',
        message:
          `solveFor("${spec.label}"): the pool-boiling burnout bound could not be evaluated ` +
          `(critical heat flux unavailable at the pool state) — the allowable power is limited by the ` +
          `junction temperature ONLY; verify it against the pool's dryout limit separately.`,
      });
    }
    if (extra) result.warnings.push(extra);
    const sfr: SolveForResult = { label: spec.label, method, solves, converged };
    // Finite-guarded post-assigns (D-E7-21: the golden canonicalizer throws on non-finite).
    if (Number.isFinite(power)) sfr.allowablePower = power;
    if (Number.isFinite(achieved)) sfr.achievedJunctionTemp = achieved;
    // Present-IFF a pool mode ran solve-for (the presence rule — non-pool solve-for stays byte-frozen).
    if (bindingConstraint !== undefined) sfr.bindingConstraint = bindingConstraint;
    result.solveForResult = sfr;
    return result;
  };

  /** Degenerate designation (non-finite probe / slope): forward at the INPUT powers. */
  const notConverged = (why: string): PlateSimResult => {
    const result = runPlateSimForward(input, onProgress, satTable, liquidTable, scTable);
    solves++;
    result.warnings.push({
      code: 'SOLVEFOR_NOT_CONVERGED',
      severity: 'warning',
      message: `solveFor("${spec.label}") could not determine an allowable power (${why}) — solved forward at the input powers instead.`,
    });
    result.solveForResult = { label: spec.label, method, solves, converged: false };
    return result;
  };

  const unreachable = (Tj0: number): PlateSimResult =>
    finish(
      0,
      true,
      {
        code: 'SOLVEFOR_LIMIT_UNREACHABLE',
        severity: 'warning',
        message:
          `solveFor("${spec.label}"): the junction limit ${Tlimit.toFixed(2)} K is below the ` +
          `zero-power junction temperature ${Tj0.toFixed(2)} K — no positive power satisfies it; ` +
          `the allowable power is 0 W.`,
      },
      // The junction limit itself is unreachable ⇒ the junction binds (pool modes only).
      poolKind === undefined ? undefined : 'junction',
    );

  // --- shared leading probe at P = 0 -----------------------------------------------------
  // A NON-finite zero-probe does NOT fail the solve on the bisection path: a closure-driven
  // mode whose h scales with q″ (the bath's nucleate pool) has no Robin anchor at exactly
  // 0 W and legitimately cannot solve there — feasibility at 0 stays UNKNOWN and the
  // bracketing below detects unreachability as "no probe was ever feasible" instead.
  const t0 = probe(0);
  const zeroKnown = Number.isFinite(t0.Tj);
  if (zeroKnown && t0.Tj > Tlimit) return unreachable(t0.Tj);

  if (method === 'affine') {
    // The pure-E0 forward is well-posed at 0 W (the uniform-h Robin set always anchors), so a
    // non-finite zero probe here is a genuine degeneracy (dropped/excluded designated rect).
    if (!zeroKnown) return notConverged('the zero-power junction temperature is not finite');
    // Two probes + superposition (fact #5): junctionTempPeak(P) is affine on THIS classified path.
    // D-V4-1: the classification above admits `affine` only when the designated rect is the sole
    // heat entering the plate at P = 0 (no other powered source, no ambient gradient), so the P = 0
    // field is uniformly Tcoolant, the argmax cell is the max-slope cell for all P > 0 (P-invariant),
    // and the peak IS affine — the two-probe secant is exact. Multi-source / ambient-gradient inputs
    // were routed to the exact bisection below, so the convex-secant overshoot cannot occur here.
    const P1 = rect.power > 0 ? rect.power : SOLVEFOR_DEFAULT_HI_W;
    const t1 = probe(P1);
    if (!Number.isFinite(t1.Tj)) return notConverged(`the probe at ${P1.toFixed(1)} W is not finite`);
    const slope = (t1.Tj - t0.Tj) / (P1 - 0);
    if (!Number.isFinite(slope) || slope <= 0)
      return notConverged(`the junction temperature does not increase with power (slope ${slope} K/W)`);
    const pStar = (Tlimit - t0.Tj) / slope;
    if (!Number.isFinite(pStar)) return notConverged('the closed-form power is not finite');
    if (pStar > SOLVEFOR_POWER_CAP_W) {
      // Review NOTE-2 (γ adversarial review): the SAME over-range semantics as the bisection
      // bracket cap — an over-range limit reports the cap as a LOWER BOUND, not converged,
      // instead of a physically absurd "converged" closed-form power.
      return finish(SOLVEFOR_POWER_CAP_W, false, {
        code: 'SOLVEFOR_NOT_CONVERGED',
        severity: 'warning',
        message:
          `solveFor("${spec.label}"): the closed-form allowable power exceeds the ` +
          `${SOLVEFOR_POWER_CAP_W.toExponential(0)} W cap — the reported allowable power is a lower bound.`,
      });
    }
    return finish(pStar, true);
  }

  // --- generic deterministic bisection (every non-pure-E0 path) --------------------------
  // D-V4-8: feasibility is (Tj ≤ L) ∧ (below burnout). For a pool mode `bindingConstraint` is
  // classified from the FINAL infeasible upper bracket `hiProbe`: junction over ⇒ 'junction',
  // else the pool-burnout kind ('chf'/'filmBoiling'). junction-first tie-break is deterministic.
  const classify = (hiP: { Tj: number; over: boolean }): BindingConstraint | undefined =>
    poolKind === undefined ? undefined : hiP.Tj > Tlimit ? 'junction' : poolKind;

  let lo = 0; // invariant once loFeasible: feasible(lo) (Tj ≤ Tlimit ∧ below burnout)
  let loFeasible = zeroKnown; // zeroKnown ⇒ Tj(0) ≤ Tlimit ∧ (0 W never burns out) — feasible
  // Review NOTE-3 (γ adversarial review): the initial bracket is clamped to the cap so the
  // 1e6 W invariant holds even when the authored power exceeds it (and the cap-reached
  // NOT_CONVERGED message stays accurate — it reports the cap, never the authored power).
  let hi = Math.min(rect.power > 0 ? rect.power : SOLVEFOR_DEFAULT_HI_W, SOLVEFOR_POWER_CAP_W);
  let th = probe(hi);
  if (!Number.isFinite(th.Tj)) return notConverged(`the probe at ${hi.toFixed(1)} W is not finite`);
  while (bracketFeasible(th) && hi < SOLVEFOR_POWER_CAP_W) {
    lo = hi;
    loFeasible = true;
    hi = Math.min(hi * 2, SOLVEFOR_POWER_CAP_W);
    th = probe(hi);
    if (!Number.isFinite(th.Tj)) return notConverged(`the probe at ${hi.toFixed(1)} W is not finite`);
  }
  if (bracketFeasible(th)) {
    // Even the 1e6 W cap stays feasible: report the cap as a LOWER BOUND, not converged.
    return finish(
      hi,
      false,
      {
        code: 'SOLVEFOR_NOT_CONVERGED',
        severity: 'warning',
        message:
          `solveFor("${spec.label}"): the junction limit is not reached even at the ` +
          `${SOLVEFOR_POWER_CAP_W.toExponential(0)} W bracketing cap — the reported allowable ` +
          `power is a lower bound.`,
      },
      // Feasible all the way to the cap ⇒ nothing bound within range; the junction was the target.
      poolKind === undefined ? undefined : 'junction',
    );
  }
  // Bracketed: feasible(lo) and infeasible(hi). Retain the infeasible upper probe for the
  // bindingConstraint classification (no extra solve). Pure interval bisection; termination SOLELY
  // on the interval width (count-stable across engines — no function-value early exit).
  let hiProbe: { Tj: number; over: boolean } = th;
  let iter = 0;
  const width = (): number => Math.max(SOLVEFOR_INTERVAL_REL * hi, SOLVEFOR_INTERVAL_ABS_W);
  while (hi - lo > width() && iter < SOLVEFOR_MAX_BISECTIONS) {
    const mid = 0.5 * (lo + hi);
    const tm = probe(mid);
    if (!Number.isFinite(tm.Tj)) return notConverged(`the probe at ${mid.toFixed(3)} W is not finite`);
    if (tm.Tj <= Tlimit && !tm.over) {
      lo = mid;
      loFeasible = true;
    } else {
      hi = mid;
      hiProbe = tm;
    }
    iter++;
  }
  if (!loFeasible) {
    // lo never left 0 and Tj(0) was unknowable (the zero-flux closure refusal above): no probe
    // above 0 W ever met the limit — the allowable power is 0, the definite infimum answer.
    // The returned solve at 0 W may itself refuse (the same zero-flux degeneracy); the
    // finite-guarded achievedJunctionTemp is then absent.
    return finish(
      0,
      true,
      {
        code: 'SOLVEFOR_LIMIT_UNREACHABLE',
        severity: 'warning',
        message:
          `solveFor("${spec.label}"): no probed power above 0 W keeps the junction under ` +
          `${Tlimit.toFixed(2)} K — no positive power satisfies it; the allowable power is 0 W.`,
      },
      classify(hiProbe),
    );
  }
  if (hi - lo > width()) {
    // Unreachable with the fixed policy (<= 34 halvings from the 1e6 W cap to the 1e-4 W
    // floor) — kept as a hard determinism guard.
    return finish(
      lo,
      false,
      {
        code: 'SOLVEFOR_NOT_CONVERGED',
        severity: 'warning',
        message: `solveFor("${spec.label}"): the bisection iteration cap was reached; the reported allowable power is the best feasible iterate.`,
      },
      classify(hiProbe),
    );
  }
  // P* = lo, the FEASIBLE side: the returned solve satisfies BOTH the limit and the burnout bound.
  return finish(lo, true, undefined, classify(hiProbe));
}
