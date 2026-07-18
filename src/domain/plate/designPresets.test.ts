import { readFileSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { beforeAll, describe, expect, it } from 'vitest';
import { classifyVoidsSealed, labelComponents } from '../../engine/plate/channels/label';
import { buildSatTable } from '../../engine/plate/channels/satTable';
import { runPlateSim } from '../../engine/plate/index';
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
  prepareSinglePhaseRun,
  prepareSupercriticalRun,
} from '../../engine/worker/channelsPrep';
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
    // The three LN2-only presentation rows must be present AND match the golden (same mesh —
    // pinned above — same inputs ⇒ byte-identical solve on this platform).
    expect(b.boiloffLh).toBe(expected.boiloffLh);
    expect(b.boiloffKgS).toBe(expected.boiloffKgS);
    expect(b.timeToDryS).toBe(expected.timeToDryS);
    expect(b.peakWallSuperheat).toBe(expected.peakWallSuperheat);
    expect(b.chfRatio).toBe(expected.chfRatio);
    expect(b.poolDuty).toBe(expected.poolDuty);
    // ui F4 / regress#4: exact interior-face-count (α style) for the LN2 preset too — the pot wets
    // exactly 476 interior faces at dx = 2 mm (submergedArea = 476·dx² = 0.001904 m²).
    expect(Math.round(b.submergedArea / (0.002 * 0.002))).toBe(476);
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
function solveViaAppPath(props: PropsAPI, input: PlateSimInput): PlateSimResult {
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
  }
  const result = runPlateSim(prepInput, undefined, satTable, liquidTable, scTable);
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
  it('registers seven presets, the four new ones with the expected ids/labels/config', () => {
    expect(plateDesignPresets).toHaveLength(7);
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
