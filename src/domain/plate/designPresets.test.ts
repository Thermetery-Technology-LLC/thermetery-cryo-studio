import { readFileSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { beforeAll, describe, expect, it } from 'vitest';
import { classifyVoidsSealed, labelComponents } from '../../engine/plate/channels/label';
import { buildSatTable } from '../../engine/plate/channels/satTable';
import { runPlateSim, runPlateSimForward, type ForwardPlateDiagnostics } from '../../engine/plate/index';
import { generateBathPot, generateBathPotMesh, generateWaterblockMesh } from '../../engine/plate/sample';
import { buildLiquidPropTable } from '../../engine/plate/channels/singlePhase/liquidTable';
import { VOID_INTERNAL, VOID_OUTSIDE, voxelize } from '../../engine/plate/voxelize';
import { getProps } from '../../engine/props';
import type { PropsAPI } from '../../engine/props/api';
import type {
  BathSpec,
  LiquidPropTable,
  PlateSimInput,
  PlateSimResult,
  SatTable,
  SupercriticalPropTable,
  TriangleMesh,
} from '../../engine/types';
import { useAppStore } from '../../store/appStore';
import { derivePlateInput } from '../../store/plateInput';
import {
  prepareBathRun,
  prepareFloodedRun,
  prepareSinglePhaseRun,
  prepareSupercriticalRun,
} from '../../engine/worker/channelsPrep';
import {
  JET_AREA_RATIO_MAX,
  JET_AREA_RATIO_MIN,
  JET_CELL_MISMATCH_TOLERANCE,
  JET_COUNT_MAX,
  JET_COUNT_MIN,
  JET_NOZZLE_DIAMETER_MAX,
  JET_NOZZLE_DIAMETER_MIN,
  JET_PITCH_MAX,
  JET_PITCH_MIN,
  JET_POTENTIAL_CORE_DIAMETERS,
  JET_STANDOFF_RATIO_MAX,
  JET_STANDOFF_RATIO_MIN,
  JET_VELOCITY_CEILING,
  JET_VELOCITY_FLOOR,
  jetArrayShape,
} from '../../engine/plate/channels/jetChf';
import { bathPotSeal, plateDesignPresets } from './designPresets';

const HERE = path.dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = path.resolve(HERE, '..', '..', '..');

/** Exact positions-array equality — a TriangleMesh is only its positions (types.ts). */
function meshEq(a: TriangleMesh, b: TriangleMesh): boolean {
  if (a.positions.length !== b.positions.length) return false;
  for (let i = 0; i < a.positions.length; i += 1) {
    if (a.positions[i] !== b.positions[i]) return false;
  }
  return true;
}

function preset(id: string) {
  const p = plateDesignPresets.find((x) => x.id === id);
  if (!p) throw new Error(`no preset ${id}`);
  return p;
}

/** Voxelize + seal-classify a preset, then count cavities / interior / exterior void cells. */
function voidClassification(id: string, voxelSize: number) {
  const p = preset(id);
  const vox = voxelize(p.buildMesh(), voxelSize);
  if (!vox.ok) throw new Error(`voxelize failed for ${id}`);
  const cls = classifyVoidsSealed(vox.grid, p.bath!.seal, p.bath!.seal);
  const { count } = labelComponents(vox.grid, cls);
  let internal = 0;
  let outside = 0;
  for (const c of cls) {
    if (c === VOID_INTERNAL) internal += 1;
    else if (c === VOID_OUTSIDE) outside += 1;
  }
  return { count, internal, outside };
}

// ---------------------------------------------------------------------------------------------
// CROSS-MACHINE CRITERION for CoolProp-derived scalars (retired the bitwise form 2026-09-27).
//
// These solve outputs reach the assertions through CoolProp-WASM property evaluation, so their
// last digits belong to the property build and the host's libm, not to the solver. They used to
// be pinned with toBe(), i.e. bitwise, against 17 digits minted on ONE machine. That is the
// "every machine reproduces the reference box" rule the owner retired alongside the two-engine
// mirror; what the 2026-08-04 policy keeps is per-engine determinism, which means this engine
// reproducing ITSELF on a given machine, not every machine agreeing to the ulp.
//
// Measured spread for the E12beta pool ratio, same code, same inputs:
//   minted reference (x86-64 Windows dev box) 1.0572662907569492
//   x86-64 Linux CI runner                    1.0572662907569268   (2.1e-14 relative)
//   arm64 Linux dev box                       1.0572662894911433   (1.2e-09 relative)
// So a bitwise pin is green on exactly one machine. 1e-7 sits two decades above the widest
// observed spread and many decades below the ~50 % move a real regression makes (a jet credit
// that stops firing, a boil-off closure that breaks). Geometric and pure-arithmetic scalars are
// NOT loosened: submerged face counts, areas and the jet multiplier stay bitwise.
const CROSS_MACHINE_REL = 1e-7;

/** |actual − reference| ≤ rel·|reference|, reporting the realized value so drift is diagnosable. */
function expectRel(actual: number | undefined, reference: number, label: string): void {
  expect(actual, `${label}: missing`).toBeTypeOf('number');
  const rel = Math.abs((actual as number) - reference) / Math.abs(reference);
  expect(
    rel,
    `${label}: realized ${actual} vs reference ${reference} (rel ${rel.toExponential(3)})`,
  ).toBeLessThanOrEqual(CROSS_MACHINE_REL);
}

describe('E7δ plate design presets — void-classification invariant (D-E7-18 / F10)', () => {
  it.each(['ln2-pot', 'dry-ice-pot', 'novec-immersion', 'water-vacuum-bath', 'tec-cold-plate'])(
    '%s: exactly one enclosed interior cavity and no exterior void (both voxel sizes)',
    (id) => {
      // Only the SUPPORTED voxel range (dx ≤ 2 mm; default 1 mm). dx ≳ 2.5 mm is a genuine
      // discretization knife-edge where the seal classification leaks (both pots fail at
      // {2.5, 2.9, 3.0} mm) — documented on bathPotSeal (ui F6); coarser voxels degrade loudly via
      // BATH_NO_INTERIOR_VOID rather than being asserted here.
      for (const voxelSize of [0.001, 0.002]) {
        const { count, internal, outside } = voidClassification(id, voxelSize);
        // F10: a wrong seal would leave 0 cavities (cavity floods to VOID_OUTSIDE) or >1 —
        // either fails loudly here, before any solve.
        expect(count, `${id} @ ${voxelSize} m: exactly one enclosed cavity`).toBe(1);
        expect(internal, `${id} @ ${voxelSize} m: interior cells present`).toBeGreaterThan(0);
        expect(outside, `${id} @ ${voxelSize} m: sealed pot has no reachable exterior void`).toBe(0);
      }
    },
  );

  it('the LN2 pot preset reproduces the α-golden rim seal exactly', () => {
    const golden = {
      shape: 'box' as const,
      min: [0.006, 0.006, 0.0225] as [number, number, number],
      max: [0.034, 0.034, 0.05] as [number, number, number],
    };
    expect(bathPotSeal(0.04, 0.04, 0.024, 0.006)).toEqual(golden);
    expect(preset('ln2-pot').bath!.seal).toEqual(golden);
  });

  it('both pots are the bath family with a top-seal and a die on the exterior base', () => {
    for (const id of ['ln2-pot', 'dry-ice-pot']) {
      const p = preset(id);
      expect(p.wettedMode).toBe('bath');
      expect(p.bath!.seal.shape).toBe('box');
      expect(p.load.sources).toHaveLength(1);
      expect(p.load.sources[0].power).toBeGreaterThan(0);
    }
  });
});

describe('E7δ LN2 pot preset ↔ α golden mesh pin (regress#1 / ui F5)', () => {
  // The LN2 preset builds its mesh with generateBathPotMesh(0.04, 0.04, 0.024, 0.006, 0.006); the
  // `plate-bath-ln2-pot` golden builds ITS mesh with the byte-frozen generateBathPot(). The
  // coverage argument ("the LN2 preset solve IS the golden") only holds while the two are
  // byte-identical — nothing enforced that until now, so an ε/δ.4 edit to generateBathPotMesh
  // could silently break the shipped preset with every gate still green. Pin it so drift is loud.
  it('generateBathPotMesh(LN2 params) is byte-identical to the frozen generateBathPot()', () => {
    expect(meshEq(generateBathPotMesh(0.04, 0.04, 0.024, 0.006, 0.006), generateBathPot())).toBe(
      true,
    );
  });

  it('the shipped LN2 preset mesh is byte-identical to the golden generator', () => {
    const ln2 = plateDesignPresets.find((p) => p.id === 'ln2-pot')!;
    expect(meshEq(ln2.buildMesh(), generateBathPot())).toBe(true);
  });
});

describe('E7δ LN2 pot preset — fresh end-to-end nucleate-pool solve vs the α golden (regress#1 / ui F5)', () => {
  let props: PropsAPI;
  beforeAll(async () => {
    props = await getProps();
  });

  it('solves the shipped preset and reproduces the golden boil-off / time-to-dry / peak-superheat', () => {
    // The golden expected numbers ARE the reference (auto-syncs on any legitimate regen). The LN2
    // preset is never solved elsewhere in δ — the LN2-only readout rows (boil-off / time-to-dry /
    // peak wall superheat) had no test that drives them present (self-flag 5). This is a fresh
    // delta solve of the SHIPPED preset (buildMesh + re-derived bath spec), not a transitive claim.
    const expected = JSON.parse(
      readFileSync(
        path.join(REPO_ROOT, 'validation', 'golden', 'expected', 'wasm-cpu', 'plate-bath-ln2-pot.json'),
        'utf8',
      ),
    ).result.bath as Record<string, number>;

    const p = preset('ln2-pot');
    const input: PlateSimInput = {
      mesh: p.buildMesh(),
      voxelSize: 0.002, // the golden case's voxel size (plate-bath-ln2-pot.json)
      material: p.material,
      hCoolant: 0,
      Tcoolant: 77.4, // Nitrogen Tsat at 101325 Pa (the golden case's Tcoolant)
      wettedMode: 'bath',
      load: p.load,
    };
    const bath: BathSpec = {
      family: 'nucleatePool',
      fluid: p.bath!.fluid,
      pressure: p.bath!.pressure,
      poured: { massKg: p.bath!.pouredValue },
      seal: p.bath!.seal,
    };
    input.bath = bath;

    // The Nitrogen pool saturation table over the golden case's [pLo, pHi] band.
    const { table } = buildSatTable(props, 'Nitrogen', 40530, 162120);
    expect(table, 'Nitrogen sat table built').not.toBeNull();

    const result = runPlateSim(input, undefined, table);
    expect(result.ok, result.error ?? 'solve failed').toBe(true);
    expect(result.warnings.map((w) => w.code)).toContain('BATH_OPEN_ATMOSPHERE');

    const b = result.bath!;
    expect(b, 'bath result present').toBeDefined();
    expect(b.family).toBe('nucleatePool');
    // The three LN2-only presentation rows must be present AND reproduce the golden. Held to
    // CROSS_MACHINE_REL, not bitwise: the old comment here said "byte-identical solve on this
    // platform", which is exactly the problem — it was only ever true on the platform that minted
    // the golden. The golden file itself is unchanged and still the reference.
    expectRel(b.boiloffLh, expected.boiloffLh, 'boiloffLh');
    expectRel(b.boiloffKgS, expected.boiloffKgS, 'boiloffKgS');
    expectRel(b.timeToDryS, expected.timeToDryS, 'timeToDryS');
    expectRel(b.peakWallSuperheat, expected.peakWallSuperheat, 'peakWallSuperheat');
    expectRel(b.chfRatio, expected.chfRatio, 'chfRatio');
    expectRel(b.poolDuty, expected.poolDuty, 'poolDuty');
    // ui F4 / regress#4: exact interior-face-count (α style) for the LN2 preset too — the pot wets
    // exactly 476 interior faces at dx = 2 mm (submergedArea = 476·dx² = 0.001904 m²).
    expect(Math.round(b.submergedArea / (0.002 * 0.002))).toBe(476);
    // Geometric, not property-derived (476 interior faces × dx²) — stays BITWISE by decision.
    expect(b.submergedArea).toBe(expected.submergedArea);
    expect(b.levelFraction).toBe(expected.levelFraction);
  });
});

describe('E7δ dry-ice pot preset — end-to-end natural-convection solve (no CoolProp)', () => {
  it('solves interior-only and convects to a sane die temperature above the bath', () => {
    const p = preset('dry-ice-pot');
    const input: PlateSimInput = {
      mesh: p.buildMesh(),
      voxelSize: 0.002,
      material: p.material,
      hCoolant: 0,
      Tcoolant: p.bath!.bathTemp,
      wettedMode: 'bath',
      load: p.load,
    };
    const bath: BathSpec = {
      family: 'naturalConvection',
      fluid: p.bath!.fluid,
      bathTemp: p.bath!.bathTemp,
      poured: { volumeM3: p.bath!.pouredValue },
      seal: p.bath!.seal,
    };
    input.bath = bath;

    const result = runPlateSim(input);
    expect(result.ok, result.error ?? 'solve failed').toBe(true);
    expect(result.bath).toBeDefined();
    const b = result.bath!;
    expect(b.family).toBe('naturalConvection');
    expect(b.Tbath).toBe(194.7);
    expect(b.boiloffLh).toBeUndefined(); // dry-ice does not boil off
    expect(Number.isFinite(b.poolDuty)).toBe(true);
    // ui F4 / regress#4: an EXACT interior-face-count assertion (the α face-count style), not the
    // old `< 0.01` ceiling that carried ~3× headroom. The dry-ice pot wets exactly 864 interior
    // faces at dx = 2 mm (submergedArea = 864·dx² = 0.003456 m²). A wetted-set regression — the
    // D-E7-18 exterior-wetting blocker, ~2× area — changes this count and fails loudly here.
    const dx = 0.002;
    expect(Math.round(b.submergedArea / (dx * dx))).toBe(864);
    expect(b.submergedArea).toBe(0.003456);
    // Heat flows die → bath, so the die runs above the bath.
    expect(result.Tmax).toBeGreaterThan(194.7);
    // SMOKE ONLY (not the wetting gate): poolDuty ≈ ΣQ_die is the steady-state energy-closure
    // identity (Q_liq = die load for ANY wetted set — Gate α physics#6 flags it circular). The
    // face-count assertion above is the wetted-set gate; this just checks the solve converged.
    expect(Math.abs(b.poolDuty - 30)).toBeLessThan(3);
  });
});

describe('E7δ waterblock preset — F10 ported-channel invariant (Q-E7-3 v1)', () => {
  it('classifies EXACTLY one enclosed VOID_INTERNAL channel with the two ports as seals', () => {
    const p = preset('waterblock');
    expect(p.wettedMode).toBe('internalChannels');
    expect(p.channels).toBeDefined();
    for (const voxelSize of [0.001, 0.002]) {
      const vox = voxelize(p.buildMesh(), voxelSize);
      expect(vox.ok, `voxelize waterblock @ ${voxelSize}`).toBe(true);
      if (!vox.ok) continue;
      // The ported channel: the two PortRegions seal it from the outside flood fill, so the
      // enclosed channel classifies VOID_INTERNAL. A generator that broke the channel through an
      // end face (or a missing port) would leave 0 internal cavities (channel floods to
      // VOID_OUTSIDE) — this fails loudly before any solve (the F10 waterblock invariant).
      const cls = classifyVoidsSealed(vox.grid, p.channels!.inlet, p.channels!.outlet);
      const { count } = labelComponents(vox.grid, cls);
      let internal = 0;
      for (const c of cls) if (c === VOID_INTERNAL) internal += 1;
      expect(count, `waterblock @ ${voxelSize} m: exactly one ported channel cavity`).toBe(1);
      expect(internal, `waterblock @ ${voxelSize} m: channel interior cells present`).toBeGreaterThan(0);
    }
  });

  it('the shipped waterblock mesh is byte-identical to generateWaterblockMesh(its params)', () => {
    const wb = preset('waterblock');
    expect(
      meshEq(
        wb.buildMesh(),
        generateWaterblockMesh(0.06, 0.02, 0.008, 0.005, 0.002, 0.058, 0.002, 0.006),
      ),
    ).toBe(true);
  });
});

describe('E7δ waterblock preset — fresh single-phase solve vs the sp-golden physics (Q-E7-3)', () => {
  let props: PropsAPI;
  beforeAll(async () => {
    props = await getProps();
  });

  it('loads → single-phase solve → sensible sub-boiling ΔT (mixed exit T = inlet + Q/(ṁ·cp))', () => {
    const p = preset('waterblock');
    const c = p.channels!;
    const inletT = c.inletTemperature; // 300 K
    // The worker RANGE policy band [Tin, Tin + max(10, 1.5·ΣP/(ṁ·cp))]; for 200 W / 0.02 kg/s ⇒ 10 K.
    const { table } = buildLiquidPropTable(props, 'Water', inletT, inletT + 10, c.inletPressure);
    expect(table, 'Water LiquidPropTable built').not.toBeNull();
    if (!table) return;

    const input: PlateSimInput = {
      mesh: p.buildMesh(),
      voxelSize: 0.002,
      material: p.material,
      hCoolant: 5000, // exterior uniform-h BC (the sp-golden value); the channel carries the duty
      Tcoolant: inletT,
      wettedMode: 'internalChannels',
      load: p.load,
      channels: {
        refrigerant: 'Water',
        mdotTotal: c.mdot,
        inletPressure: c.inletPressure,
        inletEnthalpy: table.h[0], // = h(inletTemperature) — the table's low knot (prep behavior)
        phase: 'singlePhase',
        inletTemperature: inletT,
        inlet: c.inlet,
        outlet: c.outlet,
      },
    };

    const result = runPlateSim(input, undefined, null, table);
    expect(result.ok, result.error ?? 'solve failed').toBe(true);
    const ch = result.channels!;
    expect(ch, 'channels result present').toBeDefined();
    expect(ch.phase).toBe('singlePhase');

    // The single-phase output is the mixed exit TEMPERATURE. Energy conservation pins it to
    // inlet + duty/(ṁ·cp) regardless of channel count, so a fresh single-channel solve tracks the
    // 5-bore sp-golden physics (302.4 K at 200 W / 0.02 kg/s from 300 K). NOT a byte claim.
    const cpWater = 4180; // ~J/(kg·K), for the sanity band only (not used in the solve)
    const analyticExit = inletT + p.load.sources[0].power / (c.mdot * cpWater);
    expect(ch.mixedExitTemperature).toBeDefined();
    expect(Math.abs(ch.mixedExitTemperature! - analyticExit)).toBeLessThan(0.5);
    expect(ch.mixedExitTemperature!).toBeGreaterThan(inletT); // sensible rise
    // No boiling: the water stays below Tsat(2 bar) ≈ 393 K, so SP_BOILING_ONSET never fires.
    expect(result.warnings.map((w) => w.code)).not.toContain('SP_BOILING_ONSET');
    expect(result.Tmax).toBeGreaterThan(inletT); // the die runs above the coolant inlet
    expect(result.Tmax).toBeLessThan(table.Tsat); // and below saturation (single-phase valid)
  });
});

// ---------------------------------------------------------------------------------------------
// E7 mode-showcase presets (this lane): four new presets exercising the E7 modes that shipped
// without a preset. Physics parameters are sourced verbatim from the VALIDATED golden case inputs
// (novec-closed / water-vac / tec-flooded / sc-sco2-mild). Each must SOLVE through the REAL app
// path (store.loadPlateDesignPreset → derivePlateInput → the worker's per-phase prep dispatch →
// runPlateSim), the same seam engine.worker.ts drives.
// ---------------------------------------------------------------------------------------------

/** Replica of engine.worker.ts's runPlate table-prep dispatch (bath / single-phase / supercritical). */
function solveViaAppPath(
  props: PropsAPI,
  input: PlateSimInput,
  diagnostics?: ForwardPlateDiagnostics,
): PlateSimResult {
  let satTable: SatTable | null = null;
  let liquidTable: LiquidPropTable | null = null;
  let scTable: SupercriticalPropTable | null = null;
  let prepWarnings: PlateSimResult['warnings'] = [];
  let prepInput = input;
  const channels = input.channels;
  if (channels) {
    const phase = channels.phase ?? 'twoPhase';
    if (phase === 'singlePhase') {
      const prep = prepareSinglePhaseRun(props, input);
      prepInput = prep.input;
      liquidTable = prep.liquidTable;
      prepWarnings = prep.warnings;
    } else if (phase === 'supercritical') {
      const prep = prepareSupercriticalRun(props, input);
      prepInput = prep.input;
      scTable = prep.scTable;
      prepWarnings = prep.warnings;
    }
  } else if (input.wettedMode === 'bath') {
    const prep = prepareBathRun(props, input);
    prepInput = prep.input;
    satTable = prep.table;
    prepWarnings = prep.warnings;
  } else if (input.wettedMode === 'floodedPool') {
    // E12beta: the pool presets take the flooded prep (the pool SatTable), exactly as the worker
    // dispatch does — so these solves ARE the app path, jet array included.
    const prep = prepareFloodedRun(props, input);
    prepInput = prep.input;
    satTable = prep.table;
    prepWarnings = prep.warnings;
  }
  // Every shipped preset is a forward solve. Let the CHF-specific assertion request the same
  // non-serialized diagnostic side channel the solve-for controller consumes; all other callers
  // stay on the public worker entry point.
  const result = diagnostics
    ? runPlateSimForward(prepInput, undefined, satTable, liquidTable, scTable, diagnostics)
    : runPlateSim(prepInput, undefined, satTable, liquidTable, scTable);
  result.warnings.push(...prepWarnings);
  return result;
}

/** Load a preset into the store, pin the voxel, and derive the runtime input (the real app seam). */
function loadAndDerive(id: string, voxelSize: number): PlateSimInput {
  useAppStore.getState().loadPlateDesignPreset(id);
  useAppStore.getState().setPlate({ voxelSize });
  const input = derivePlateInput(useAppStore.getState());
  if (!input) throw new Error(`preset ${id} produced no runnable input`);
  return input;
}

function criticalCodes(result: PlateSimResult): string[] {
  return result.warnings.filter((w) => w.severity === 'critical').map((w) => w.code);
}

describe('E7 mode-showcase presets — registry + config (sourced from golden cases)', () => {
  it('registers nine presets, the four E7 ones with the expected ids/labels/config', () => {
    expect(plateDesignPresets).toHaveLength(9); // + the E12beta flooded-pool pair (below)
    const byId = new Map(plateDesignPresets.map((p) => [p.id, p]));

    expect(byId.get('novec-immersion')?.name).toBe('Novec immersion');
    expect(byId.get('novec-immersion')?.bath).toMatchObject({
      family: 'nucleatePool',
      fluid: 'Novec649',
      pressure: 101325,
      pouredBasis: 'mass',
      pouredValue: 0.012,
      loop: 'closed',
    });

    expect(byId.get('water-vacuum-bath')?.name).toBe('Water vacuum bath');
    expect(byId.get('water-vacuum-bath')?.bath).toMatchObject({
      family: 'nucleatePool',
      fluid: 'Water',
      pressure: 5000,
      pouredBasis: 'mass',
      pouredValue: 0.007,
    });
    expect(byId.get('water-vacuum-bath')?.bath?.loop).toBeUndefined(); // open loop

    expect(byId.get('tec-cold-plate')?.name).toBe('TEC cold plate');
    expect(byId.get('tec-cold-plate')?.bath).toMatchObject({
      family: 'naturalConvection',
      fluid: 'IPA',
      bathTemp: 194.7,
      pouredBasis: 'volume',
      pouredValue: 7e-6,
    });
    expect(byId.get('tec-cold-plate')?.load.sources[0].tec).toEqual({
      qMax: 57,
      dtMax: 66,
      iMax: 6.4,
      vMax: 14.4,
      thRef: 300,
      current: 2,
    });

    expect(byId.get('sco2-block')?.name).toBe('Supercritical CO₂ block (EXPERIMENTAL)');
    expect(byId.get('sco2-block')?.wettedMode).toBe('internalChannels');
    expect(byId.get('sco2-block')?.channels).toMatchObject({
      phase: 'supercritical',
      inletTemperature: 305,
      mdot: 0.06,
      inletPressure: 8e6,
    });
  });

  it('loading a closed-loop preset then an open-loop preset does not carry the closed loop over', () => {
    // The bathLoop determinism guard (plateSlice.loadPlateDesignPreset): every bath preset sets
    // bathLoop unconditionally, so a stale 'closed' from a prior load never leaks.
    useAppStore.getState().loadPlateDesignPreset('novec-immersion');
    expect(useAppStore.getState().plate.channels.bathLoop).toBe('closed');
    useAppStore.getState().loadPlateDesignPreset('water-vacuum-bath');
    expect(useAppStore.getState().plate.channels.bathLoop).toBe('open');
  });
});

describe('E7 mode-showcase presets — app-path solve (real CoolProp)', () => {
  let props: PropsAPI;
  beforeAll(async () => {
    props = await getProps();
  }, 60_000);

  it('novec-immersion: closed-loop nucleate-pool Novec 649 solves (BATH_CONDENSER_ASSUMED, no critical)', () => {
    const input = loadAndDerive('novec-immersion', 0.002);
    expect(input.wettedMode).toBe('bath');
    expect(input.bath?.fluid).toBe('Novec649');
    expect(input.bath?.loop).toBe('closed'); // the closed-loop derive (nucleatePool only)
    const r = solveViaAppPath(props, input);
    expect(r.ok, r.error ?? 'solve failed').toBe(true);
    expect(r.bath?.family).toBe('nucleatePool');
    expect(r.bath?.poolDuty).toBeCloseTo(20, 0); // = die load (energy closure)
    expect(r.warnings.map((w) => w.code)).toContain('BATH_CONDENSER_ASSUMED');
    expect(criticalCodes(r), JSON.stringify(criticalCodes(r))).toEqual([]);
    expect(r.Tmax).toBeGreaterThan(0);
  });

  it('water-vacuum-bath: ≈5 kPa water pool solves and surfaces the accepted BATH_LOWPR_COOPER caveat', () => {
    const input = loadAndDerive('water-vacuum-bath', 0.002);
    expect(input.bath?.fluid).toBe('Water');
    expect(input.bath?.pressure).toBe(5000);
    expect(input.bath?.loop).toBeUndefined(); // open loop
    const r = solveViaAppPath(props, input);
    expect(r.ok, r.error ?? 'solve failed').toBe(true);
    expect(r.bath?.poolDuty).toBeCloseTo(40, 0);
    // the expected + accepted sub-atmospheric Cooper-extrapolation caveat
    expect(r.warnings.map((w) => w.code)).toContain('BATH_LOWPR_COOPER');
    expect(r.warnings.map((w) => w.code)).not.toContain('BATH_CONDENSER_ASSUMED'); // open loop
    expect(criticalCodes(r), JSON.stringify(criticalCodes(r))).toEqual([]);
  });

  it('tec-cold-plate: a TEC stage composes with a natural-convection bath (no TEC_UNSUPPORTED_MODE)', () => {
    const input = loadAndDerive('tec-cold-plate', 0.002);
    expect(input.wettedMode).toBe('bath');
    expect(input.bath?.family).toBe('naturalConvection');
    expect(input.load.sources[0].tec?.current).toBe(2);
    const r = solveViaAppPath(props, input);
    expect(r.ok, r.error ?? 'solve failed').toBe(true);
    expect(r.warnings.map((w) => w.code)).not.toContain('TEC_UNSUPPORTED_MODE');
    expect(r.tecStages, 'a TEC stage landed').toBeDefined();
    expect(r.tecStages).toHaveLength(1);
    const stage = r.tecStages![0];
    expect(stage.Qc).toBeCloseTo(4, 5); // die power pumped from the cold side
    expect(stage.Tc).toBeLessThan(stage.Th); // the TEC lifts heat: cold side below hot side
    expect(stage.Th).toBeGreaterThan(194.7); // hot side above the bath
    expect(criticalCodes(r), JSON.stringify(criticalCodes(r))).toEqual([]);
  });

  it('sco2-block: supercritical R744 through the waterblock channel solves (EXPERIMENTAL, no critical)', () => {
    const input = loadAndDerive('sco2-block', 0.001);
    expect(input.wettedMode).toBe('internalChannels');
    expect(input.channels?.phase).toBe('supercritical');
    expect(input.channels?.refrigerant).toBe('R744'); // fluid hardcoded by the derive
    expect(input.channels?.inletPressure).toBe(8e6);
    const r = solveViaAppPath(props, input);
    expect(r.ok, r.error ?? 'solve failed').toBe(true);
    expect(r.channels?.phase).toBe('supercritical');
    // loudly EXPERIMENTAL (the intended framing), single dense phase — no boiling
    expect(r.warnings.map((w) => w.code)).toContain('SC_EXPERIMENTAL');
    expect(r.channels?.mixedExitTemperature).toBeGreaterThan(305);
    expect(Number.isFinite(r.channels!.duty)).toBe(true);
    expect(criticalCodes(r), JSON.stringify(criticalCodes(r))).toEqual([]);
  });
});
// -----------------------------------------------------------------------------------------------
// E12beta FLOODED-POOL pair (the jet UI arc's shipped demo). SHARED-CONTENT CONTRACT: these
// entries must carry the SAME content as the native cryo::app::plateDesignPresets pair — same ids,
// same fully flooded rig, same array — because the two products share design FILES and the demo is
// the same demo. That is design-file compatibility, which the 2026-08-04 policy explicitly keeps,
// and it is a claim about the PRESET CONTENT only.
//
// It is NOT a claim that the two engines produce the same numbers: cross-engine parity was retired
// on 2026-08-04, and the two engines' realized ratios for this rig differ at the 8th digit
// (native 1.0572663089928529, web 1.0572662907569492). The solve test below pins the WEB engine's
// own values, to a stated cross-machine criterion rather than bitwise.
// -----------------------------------------------------------------------------------------------
describe('E12beta pool presets — registry, cross-entry rig identity, and A-2 well-posedness', () => {
  const PLAIN = 'thermetery-2hp-404a-14900k';
  const JET = 'thermetery-2hp-404a-14900k-jet';

  it('registers the pair with the native ids/names and the R404A pool config', () => {
    expect(preset(PLAIN).name).toBe('2hp single-stage 404A + 14900K die');
    expect(preset(JET).name).toBe('2hp single-stage 404A + 14900K die (jet array)');
    for (const id of [PLAIN, JET]) {
      const p = preset(id);
      expect(p.wettedMode).toBe('floodedPool');
      expect(p.meshName).toBe('Sample cold plate (procedural)');
      expect(p.material).toEqual({ name: 'Copper', k: 390 });
      expect(p.pool).toEqual({
        refrigerant: 'R404A',
        pressure: 1.2e5,
        floodLevel: 1,
        floodVaporH: 40,
      });
      // The centred 12 x 24 mm 14900K die at 253 W (PL2/MTP).
      expect(p.load.sources).toEqual([
        { x: 0.024, y: 0.018, w: 0.012, d: 0.024, power: 253, label: 'die' },
      ]);
      expect(p.bath).toBeUndefined();
      expect(p.channels).toBeUndefined();
    }
  });

  it('the two entries are the SAME RIG modulo the jet (compared between themselves, not asserted about)', () => {
    const a = preset(PLAIN);
    const b = preset(JET);
    expect(a.material).toEqual(b.material);
    expect(a.wettedMode).toEqual(b.wettedMode);
    expect(a.meshName).toEqual(b.meshName);
    expect(a.load).toEqual(b.load);
    expect(a.pool).toEqual(b.pool);
    expect(meshEq(a.buildMesh(), b.buildMesh())).toBe(true);
    // ... and exactly ONE of them carries an array.
    expect(a.jet).toBeUndefined();
    expect(b.jet).toEqual({
      jets: 36,
      nozzleDiameter: 2e-3,
      pitch: 10e-3,
      standoff: 8e-3,
      target: { x: 0, y: 0, w: 0.06, d: 0.06 },
      drive: 'nozzleVelocity',
      nozzleVelocity: 1,
      volumetricFlow: 1e-5,
    });
  });

  it('the array is A-2 WELL-POSED — checked against the engine constants, not retyped literals', () => {
    const jet = preset(JET).jet!;
    const target = jet.target;
    // (ii) the array FITS: nearest-square shape spans (n-1)*pitch <= the footprint side.
    const shape = jetArrayShape(jet.jets);
    expect(shape.rows * shape.cols).toBe(jet.jets);
    expect((shape.cols - 1) * jet.pitch).toBeLessThanOrEqual(target.w);
    expect((shape.rows - 1) * jet.pitch).toBeLessThanOrEqual(target.d);
    // (iii) cell consistency: N*pitch^2 == the footprint area EXACTLY (mismatch 0, well inside the
    // tolerance that would otherwise raise the transfer disclosure).
    const cellArea = jet.jets * jet.pitch * jet.pitch;
    const targetArea = target.w * target.d;
    expect(cellArea).toBeCloseTo(targetArea, 12);
    expect(Math.abs(cellArea / targetArea - 1)).toBeLessThan(JET_CELL_MISMATCH_TOLERANCE);
    // Every fitted-database band the correlation declares.
    expect(jet.jets).toBeGreaterThanOrEqual(JET_COUNT_MIN);
    expect(jet.jets).toBeLessThanOrEqual(JET_COUNT_MAX);
    expect(jet.nozzleDiameter).toBeGreaterThanOrEqual(JET_NOZZLE_DIAMETER_MIN);
    expect(jet.nozzleDiameter).toBeLessThanOrEqual(JET_NOZZLE_DIAMETER_MAX);
    expect(jet.pitch).toBeGreaterThanOrEqual(JET_PITCH_MIN);
    expect(jet.pitch).toBeLessThanOrEqual(JET_PITCH_MAX);
    expect(jet.nozzleVelocity).toBeGreaterThanOrEqual(JET_VELOCITY_FLOOR);
    expect(jet.nozzleVelocity).toBeLessThanOrEqual(JET_VELOCITY_CEILING);
    const areaRatio =
      (jet.jets * Math.PI * jet.nozzleDiameter * jet.nozzleDiameter) / 4 / targetArea;
    expect(areaRatio).toBeGreaterThanOrEqual(JET_AREA_RATIO_MIN);
    expect(areaRatio).toBeLessThanOrEqual(JET_AREA_RATIO_MAX);
    const standoffRatio = jet.standoff / jet.nozzleDiameter;
    expect(standoffRatio).toBeGreaterThanOrEqual(JET_STANDOFF_RATIO_MIN);
    expect(standoffRatio).toBeLessThanOrEqual(JET_STANDOFF_RATIO_MAX);
    // Inside the potential core (H <= 6.2*d) so f_arr = 1 exactly: this preset demonstrates the
    // correlation, not the standoff derate.
    expect(jet.standoff).toBeLessThanOrEqual(JET_POTENTIAL_CORE_DIAMETERS * jet.nozzleDiameter);
  });

  it('loading seeds the manual pool source + level keys and the array; a jet-less preset CLEARS it', () => {
    useAppStore.getState().loadPlateDesignPreset(JET);
    let plate = useAppStore.getState().plate;
    expect(plate.wettedMode).toBe('floodedPool');
    expect(plate.channels.source).toBe('manual');
    expect(plate.channels.refrigerantManual).toBe('R404A');
    expect(plate.channels.inletPressureManual).toBe(1.2e5);
    expect(plate.floodLevel).toBe(1);
    expect(plate.floodVaporH).toBe(40);
    expect(plate.jet).toEqual(preset(JET).jet);
    // No load-time refusal: the F10 sealed-cavity guard is EXEMPT for pool presets (the coolant is
    // outside the solid), so a correct rig is not failed by a test about sealed cavities.
    expect(plate.result).toBeNull();

    // The unconditional-seed discipline, both directions.
    useAppStore.getState().loadPlateDesignPreset(PLAIN);
    plate = useAppStore.getState().plate;
    expect(plate.jet).toBeUndefined();
    expect(plate.channels.refrigerantManual).toBe('R404A');

    useAppStore.getState().loadPlateDesignPreset(JET);
    expect(useAppStore.getState().plate.jet).toBeDefined();
    useAppStore.getState().loadPlateDesignPreset('ln2-pot'); // pool -> bath
    expect(useAppStore.getState().plate.jet).toBeUndefined();
  });
});

describe('E12beta pool presets — app-path solve (real CoolProp): the demo, and the values the web engine itself realizes', () => {
  let props: PropsAPI;
  beforeAll(async () => {
    props = await getProps();
  }, 60_000);

  // The stacked +z-only footprint contract requires a submerged top face, so the shipped pair is
  // fully flooded. At voxel 2 mm the plain rig is 105.73 % of Zuber CHF; the same field is
  // 54.47266661915164 % of the jet-informed ceiling at an applied multiplier of
  // 1.9409115734114488 (uncapped, unfloored). The credited result is below the 70 % margin-warning
  // threshold, so the non-serialized diagnostic side channel pins the outcome directly.
  it('the same 253 W die moves from OVER Zuber CHF to below the jet-margin warning threshold', () => {
    const plainDiagnostics: ForwardPlateDiagnostics = {};
    const plain = solveViaAppPath(
      props,
      loadAndDerive('thermetery-2hp-404a-14900k', 0.002),
      plainDiagnostics,
    );
    expect(plain.ok, plain.error ?? 'solve failed').toBe(true);
    const plainMargin = plain.warnings.find((w) => w.code === 'FLOODED_CHF_MARGIN');
    expect(plainMargin?.severity).toBe('critical');
    expect(plainMargin?.message).toContain('105.73% of Zuber CHF');
    expectRel(plainDiagnostics.floodedChf?.ratio, 1.0572662907569492, 'plain floodedChf.ratio');
    expect(plainDiagnostics.floodedChf?.jetApplied).toBe(false);
    expect(plain.warnings.map((w) => w.code)).not.toContain('JET_CHF_TRANSFER');

    const jetDiagnostics: ForwardPlateDiagnostics = {};
    const jet = solveViaAppPath(
      props,
      loadAndDerive('thermetery-2hp-404a-14900k-jet', 0.002),
      jetDiagnostics,
    );
    expect(jet.ok, jet.error ?? 'solve failed').toBe(true);
    const jetMargin = jet.warnings.find((w) => w.code === 'FLOODED_CHF_MARGIN');
    expect(jetMargin).toBeUndefined();
    // Booleans and the multiplier stay BITWISE — the multiplier is pure arithmetic and is the one
    // app-path scalar that is bit-equal across both engines AND machines. Only `ratio` is
    // property-derived, so only `ratio` gets the criterion.
    expect(jetDiagnostics.floodedChf).toMatchObject({
      evaluable: true,
      jetApplied: true,
      jetMultiplier: 1.9409115734114488,
      jetCapped: false,
      jetFloored: false,
    });
    expectRel(jetDiagnostics.floodedChf?.ratio, 0.5447266661915164, 'jet floodedChf.ratio');

    // D-E12-2: the jet moves the CEILING, not the closure. What is MEASURED is the four closure
    // scalars, bit-for-bit; the field arrays are not compared (review UB-5 — do not claim a
    // byte-identity nobody ran).
    expect(jet.Tmax).toBe(plain.Tmax);
    expect(jet.TbaseAvg).toBe(plain.TbaseAvg);
    expect(jet.Rjc).toBe(plain.Rjc);
    expect(jet.totalPower).toBe(plain.totalPower);
  });

  it('discloses what it must and nothing it must not (transfer fires; cap/floor/drop do not)', () => {
    const jet = solveViaAppPath(props, loadAndDerive('thermetery-2hp-404a-14900k-jet', 0.002));
    const codes = jet.warnings.map((w) => w.code);
    // The two transfers no geometry can remove at this product's pool pressures: the standing
    // confined->unconfined configuration transfer (A-1) and rhoF/rhoG ~ 201 vs the fitted 28.7-96.
    //
    // E12ε F2 SPLIT THEM INTO TWO ROWS, and this pin was left behind by that change: it read the
    // FIRST JET_CHF_TRANSFER row and asserted BOTH reasons were inside it, which after the split
    // is only ever true of the merged sentence the split exists to retire. (RED since 32efde4 —
    // neither FY1's nor FY2's battery segment reached src/domain/, which is why the full-suite
    // run at the FY3 tip is what caught it.) The pin now says what the product actually ships,
    // and says it in a form that still fails if the rows are re-merged: the configuration claim
    // is its own row and carries NO numeric range, the quantified row keeps the +/-30-50 % band
    // and no longer names configurationTransfer.
    expect(codes).toContain('JET_CHF_TRANSFER');
    const transfers = jet.warnings.filter((w) => w.code === 'JET_CHF_TRANSFER');
    expect(transfers.length).toBe(2);
    expect(transfers.every((w) => w.severity === 'info')).toBe(true);
    const [standing, quantified] = transfers;
    // Standing row FIRST — the unquantified, direction-only claim.
    expect(standing.message).toContain('configurationTransfer');
    expect(standing.message).toContain('UNQUANTIFIED');
    expect(standing.message).toContain('OPTIMISTIC');
    expect(standing.message).not.toContain('%');
    // …then the quantified envelope row, which no longer carries the configuration claim.
    expect(quantified.message).toContain('densityRatioTransfer');
    expect(quantified.message).toContain('+/-30-50%');
    expect(quantified.message).not.toContain('configurationTransfer');
    // A preset that looked clean would be lying — but it must not claim problems it does not have.
    expect(codes).not.toContain('JET_CHF_CAPPED');
    expect(codes).not.toContain('JET_CHF_FLOORED');
    expect(codes).not.toContain('JET_CHF_DROPPED');
    expect(codes).not.toContain('JET_CHF_OVERRIDE');
    expect(criticalCodes(jet), JSON.stringify(criticalCodes(jet))).toEqual([]);
  });
});
