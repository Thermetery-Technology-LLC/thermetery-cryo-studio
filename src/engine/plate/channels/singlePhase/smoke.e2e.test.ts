/**
 * E7β end-to-end smoke with REAL CoolProp Water (Node WASM) — de-risks the full path:
 * prepareSinglePhaseRun (build LiquidPropTable from Water) → runPlateSim (single-phase dispatch)
 * → runSinglePhaseChannels. NOT a golden; a sanity gate that the real props path is sound.
 * (This file is a temporary de-risk smoke; the authoritative gate is the plate-sp-waterblock
 * golden in β.4.)
 */
import { describe, expect, it } from 'vitest';
import { getProps } from '../../../props';
import type { PropsAPI } from '../../../props/api';
import type { PlateSimInput } from '../../../types';
import { generateSamplePlate } from '../../sample';
import { runPlateSim } from '../../index';
import { prepareSinglePhaseRun } from '../../../worker/channelsPrep';
import { E7_SP_ENGINE_VERSION } from './version';

let props: PropsAPI;

describe('E7β single-phase e2e (real CoolProp Water)', () => {
  it('prep + runPlateSim on the sample plate: sensible waterblock result', { timeout: 120_000 }, async () => {
    props = await getProps();
    const input: PlateSimInput = {
      mesh: generateSamplePlate(),
      voxelSize: 0.001,
      material: { name: 'copper', k: 390 },
      hCoolant: 5000,
      Tcoolant: 300,
      wettedMode: 'internalChannels',
      load: { sources: [{ x: 0.01, y: 0.01, w: 0.04, d: 0.04, power: 200, label: 'die' }] },
      channels: {
        refrigerant: 'Water',
        mdotTotal: 0.02,
        inletPressure: 2e5,
        inletEnthalpy: 0,
        phase: 'singlePhase',
        inletTemperature: 300,
        inlet: { shape: 'box', min: [0.0015, 0, 0], max: [0.004, 0.06, 0.008] },
        outlet: { shape: 'box', min: [0.056, 0, 0], max: [0.0585, 0.06, 0.008] },
      },
    };

    const prep = prepareSinglePhaseRun(props, input);
    expect(prep.liquidTable).not.toBeNull();
    if (!prep.liquidTable) return;
    // Real water at 300 K, 2 bar: cp ≈ 4180, μ ≈ 8.5e-4, k ≈ 0.61, ρ ≈ 996.
    expect(prep.liquidTable.cp[0]).toBeGreaterThan(4000);
    expect(prep.liquidTable.cp[0]).toBeLessThan(4300);
    expect(prep.liquidTable.Tsat).toBeGreaterThan(390); // Tsat(2 bar) ≈ 393 K

    const result = runPlateSim(prep.input, undefined, null, prep.liquidTable);
    expect(result.ok).toBe(true);
    expect(result.channels).toBeDefined();
    expect(result.channels?.phase).toBe('singlePhase');
    const met = result.channels?.mixedExitTemperature as number;
    // Exit T rise ≈ 200/(0.02·4180) ≈ 2.4 K above the 300 K inlet.
    expect(met).toBeGreaterThan(301);
    expect(met).toBeLessThan(304);
    // Peak solid temperature above the coolant, finite, no boiling at these conditions.
    expect(result.Tmax).toBeGreaterThan(met);
    expect(Number.isFinite(result.Rjc)).toBe(true);
    expect(result.warnings.map((w) => w.code)).not.toContain('SP_BOILING_ONSET');
    // Provenance stamped with the sp engine version (present-IFF-single-phase).
    expect(result.provenance?.engineVersion).toBe(E7_SP_ENGINE_VERSION);
    // eslint-disable-next-line no-console
    console.log(
      `[sp-smoke] mixedExitT=${met.toFixed(3)}K Tmax=${result.Tmax.toFixed(3)}K Rjc=${result.Rjc.toFixed(4)} ` +
        `dP=${result.channels?.totalDP.toFixed(1)}Pa duty=${result.channels?.duty.toFixed(1)}W`,
    );
  });
});
