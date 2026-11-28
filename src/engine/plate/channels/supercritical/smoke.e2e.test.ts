/**
 * E7ζ end-to-end smoke with REAL CoolProp CO2 (R744, Node WASM) — de-risks the full supercritical
 * path: prepareSupercriticalRun (build the dense CO2 table) → runPlateSim (supercritical dispatch) →
 * runSupercriticalChannels (Jackson march). Plus the P ≤ Pcrit REFUSAL. NOT a golden; the
 * authoritative gate is the plate-sc-sco2 golden (ζ.3).
 */
import { describe, expect, it } from 'vitest';
import { getProps } from '../../../props';
import type { PropsAPI } from '../../../props/api';
import type { PlateSimInput } from '../../../types';
import { generateSamplePlate } from '../../sample';
import { runPlateSim } from '../../index';
import { prepareSupercriticalRun } from '../../../worker/channelsPrep';
import { E7_SC_ENGINE_VERSION } from './version';

function scInput(overrides: Partial<PlateSimInput['channels']> = {}): PlateSimInput {
  return {
    mesh: generateSamplePlate(),
    voxelSize: 0.001,
    material: { name: 'copper', k: 390 },
    hCoolant: 5000,
    Tcoolant: 305,
    wettedMode: 'internalChannels',
    load: { sources: [{ x: 0.01, y: 0.01, w: 0.04, d: 0.04, power: 750, label: 'die' }] },
    channels: {
      refrigerant: 'R744',
      mdotTotal: 0.01,
      inletPressure: 8e6,
      inletEnthalpy: 0,
      phase: 'supercritical',
      inletTemperature: 305,
      inlet: { shape: 'box', min: [0.0015, 0, 0], max: [0.004, 0.06, 0.008] },
      outlet: { shape: 'box', min: [0.056, 0, 0], max: [0.0585, 0.06, 0.008] },
      ...overrides,
    },
  };
}

describe('E7ζ supercritical e2e (real CoolProp CO2)', () => {
  // NOTE the physics of this condition: crossing Tpc from 305 K within a 60 mm plate requires
  // q″/G ≈ Δh_crossing·Dh/(4L) ≈ 4-6× the published deterioration onset (SBO_cr, Zhu et al. 2019)
  // — intrinsic to the geometry, not a tuning accident. The Jackson h therefore falls as the wall
  // heats (the HTD positive feedback), and the converged wall is deterioration-hot with the h
  // pinned at the band-edge state by the clamp-consistent closure (hField.ts). Every honesty code
  // fires: EXPERIMENTAL + CROSSED + DETERIORATION_RISK + PROPS_RANGE(clamp info). Deterministic.
  it('prep + runPlateSim on the sample plate: sCO2 crosses Tpc, EXPERIMENTAL badge', { timeout: 120_000 }, async () => {
    const props: PropsAPI = await getProps();
    const input = scInput();

    const prep = prepareSupercriticalRun(props, input);
    expect(prep.scTable).not.toBeNull();
    if (!prep.scTable) return;
    // Real CO2 at 8 MPa: Tpc ≈ 307.82 K, cp spike ~35 kJ/kgK captured, Pcrit ≈ 7.377 MPa.
    expect(prep.scTable.Tpc).toBeGreaterThan(307.5);
    expect(prep.scTable.Tpc).toBeLessThan(308.2);
    expect(prep.scTable.cpMax).toBeGreaterThan(3e4);
    expect(prep.scTable.Pcrit).toBeGreaterThan(7.3e6);

    const result = runPlateSim(prep.input, undefined, null, null, prep.scTable);
    expect(result.ok).toBe(true);
    expect(result.channels?.phase).toBe('supercritical');
    const codes = result.warnings.map((w) => w.code);
    // Always-on EXPERIMENTAL badge; the fluid heats from 305 K through Tpc ⇒ crossing; the
    // geometry-intrinsic q″/G ≈ 4.6× the Zhu onset ⇒ the deterioration honesty warning.
    expect(codes).toContain('SC_EXPERIMENTAL');
    expect(codes).toContain('SC_PSEUDOCRITICAL_CROSSED');
    expect(codes).toContain('SC_DETERIORATION_RISK');
    // Provenance stamped with the sc engine version (present-IFF-supercritical-solve).
    expect(result.provenance?.engineVersion).toBe(E7_SC_ENGINE_VERSION);

    const met = result.channels?.mixedExitTemperature as number;
    expect(met).toBeGreaterThan(305); // heated
    expect(met).toBeGreaterThan(prep.scTable.Tpc); // exit above Tpc (crossed)
    // Energy conservation: duty ≈ applied power (750 W; the sample plate has no detached island).
    expect(result.channels?.duty).toBeGreaterThan(700);
    expect(result.channels?.duty).toBeLessThan(770);
    expect(Number.isFinite(result.Rjc)).toBe(true);
    // eslint-disable-next-line no-console
    console.log(
      `[sc-smoke] Tpc=${prep.scTable.Tpc.toFixed(3)}K nodes=${prep.scTable.T.length} mixedExitT=${met.toFixed(3)}K ` +
        `Tmax=${result.Tmax.toFixed(2)}K Rjc=${result.Rjc.toFixed(4)} dP=${result.channels?.totalDP.toFixed(1)}Pa ` +
        `duty=${result.channels?.duty.toFixed(1)}W codes=[${codes.join(',')}]`,
    );
  });

  // review contracts#2: the SC_LOW_RE push (couple.ts, `if (aHf.lowRe) warnings.push(scLowRe(...))`)
  // had no test asserting the CODE is EMITTED — the golden/smoke turbulent cases (Re≈21k) cannot
  // fire it, and hField.test.ts asserts only the `lowRe` FLAG. A very low mass flow drops the bulk
  // Reynolds number below the 4000 turbulent threshold, so the h-field takes the laminar fallback
  // (no property-ratio factors) and the couple emits SC_LOW_RE. This drives the real couple path.
  it('emits SC_LOW_RE when the flow is laminar (Re_b < 4000)', { timeout: 120_000 }, async () => {
    const props: PropsAPI = await getProps();
    const input = scInput({ mdotTotal: 0.001 }); // ~50× below the turbulent smoke case ⇒ laminar
    input.load = { sources: [{ x: 0.01, y: 0.01, w: 0.04, d: 0.04, power: 50, label: 'die' }] };

    const prep = prepareSupercriticalRun(props, input);
    expect(prep.scTable).not.toBeNull();
    if (!prep.scTable) return;
    const result = runPlateSim(prep.input, undefined, null, null, prep.scTable);
    expect(result.ok).toBe(true);
    const codes = result.warnings.map((w) => w.code);
    expect(codes).toContain('SC_LOW_RE'); // the laminar fallback code, emitted through the couple
    expect(codes).toContain('SC_EXPERIMENTAL');
  });

  it('REFUSES a sub-critical pressure (P ≤ Pcrit): SC_SUBCRITICAL_PRESSURE, bare result, no badge', { timeout: 120_000 }, async () => {
    const props: PropsAPI = await getProps();
    // 6 MPa < Pcrit(CO2) = 7.377 MPa ⇒ the fluid is NOT supercritical.
    const input = scInput({ inletPressure: 6e6 });

    const prep = prepareSupercriticalRun(props, input);
    expect(prep.scTable).toBeNull();
    const prepCodes = prep.warnings.map((w) => w.code);
    expect(prepCodes).toContain('SC_SUBCRITICAL_PRESSURE');
    expect(prep.warnings.find((w) => w.code === 'SC_SUBCRITICAL_PRESSURE')?.severity).toBe('critical');

    // The dispatch falls through to the BARE E0 result: no e7-sc provenance, no SC_EXPERIMENTAL.
    const result = runPlateSim(prep.input, undefined, null, null, prep.scTable);
    result.warnings.push(...prep.warnings); // the worker attaches prep warnings
    expect(result.ok).toBe(true);
    expect(result.channels?.phase).not.toBe('supercritical');
    const codes = result.warnings.map((w) => w.code);
    expect(codes).toContain('SC_SUBCRITICAL_PRESSURE');
    expect(codes).not.toContain('SC_EXPERIMENTAL');
    expect(result.provenance?.engineVersion).not.toBe(E7_SC_ENGINE_VERSION);
  });
});
