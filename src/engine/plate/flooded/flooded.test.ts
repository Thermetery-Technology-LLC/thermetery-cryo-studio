/**
 * E4/P2 M1 — flooded-pool closure integration tests, driven through
 * runPlateSim (which also pins the dispatch: the E4/P1 FLOODED_POOL_UNAVAILABLE
 * guard is gone). CoolProp WASM is not available under vitest, so the tests
 * use a synthetic constant-property SatTable exactly the way couple.test.ts
 * does; the pool state it encodes (pr = 3e5/4e6 = 0.075, M = 102 g/mol,
 * Tsat = Tdew = 250 K) sits inside the Cooper envelope.
 *
 * The full sample plate exercises the real geometry once; the cheaper cases
 * run on a small solid box (makeBoxMesh) to keep the suite fast.
 */
import { describe, expect, it } from 'vitest';
import type { PlateSimInput, SatTable } from '../../types';
import { generateSamplePlate, runPlateSim } from '../index';
import { makeBoxMesh } from '../sample';

const TSAT = 250;
const POOL_P = 3e5;

function syntheticTable(overrides?: Partial<SatTable>): SatTable {
  const n = 16;
  const P = new Float64Array(n);
  const pLo = 5e4;
  const pHi = 5e5;
  for (let i = 0; i < n; i++) P[i] = Math.exp(Math.log(pLo) + ((Math.log(pHi) - Math.log(pLo)) * i) / (n - 1));
  const c = (v: number) => {
    const a = new Float64Array(n);
    a.fill(v);
    return a;
  };
  return {
    fluid: 'TESTFLUID',
    Pcrit: 4e6,
    Tcrit: 374,
    molarMass: 0.102,
    P,
    Tbubble: c(TSAT),
    Tdew: c(TSAT),
    hF: c(200_000),
    hG: c(400_000),
    rhoF: c(1200),
    rhoG: c(10),
    muF: c(2e-4),
    muG: c(1e-5),
    kF: c(0.09),
    kG: c(0.012),
    cpF: c(1400),
    cpG: c(900),
    sigma: c(0.01),
    ...overrides,
  };
}

/**
 * Base flooded input on a 20×20×10 mm solid box. hCoolant/Tcoolant are set to
 * INVALID values on purpose: floodedPool must not read (or validate) them.
 */
function boxInput(overrides?: Partial<PlateSimInput>): PlateSimInput {
  return {
    mesh: makeBoxMesh([0, 0, 0], [0.02, 0.02, 0.01]),
    voxelSize: 1e-3,
    material: { name: 'copper', k: 390 },
    hCoolant: 0,
    Tcoolant: Number.NaN,
    wettedMode: 'floodedPool',
    floodLevel: 0.5,
    floodVaporH: 40,
    flooded: { refrigerant: 'TESTFLUID', pressure: POOL_P },
    load: { sources: [{ x: 0.005, y: 0.005, w: 0.01, d: 0.01, power: 100 }] },
    ...overrides,
  };
}

function hasCode(result: { warnings: { code: string }[] }, code: string): boolean {
  return result.warnings.some((w) => w.code === code);
}

describe('runFloodedPool via runPlateSim — sample plate closure', () => {
  it('converges within the outer cap at level 0.5 / vaporH 40 and closes the energy balance', { timeout: 120_000 }, () => {
    const input: PlateSimInput = {
      ...boxInput(),
      mesh: generateSamplePlate(),
      load: { sources: [{ x: 0.01, y: 0.01, w: 0.04, d: 0.04, power: 200 }] },
    };
    const result = runPlateSim(input, () => {}, syntheticTable());

    expect(result.ok).toBe(true);
    expect(result.error).toBeUndefined();
    // Converged: the best-iterate fallback warning must NOT be present.
    expect(hasCode(result, 'FLOODED_OUTER_NOT_CONVERGED')).toBe(false);
    // The E4/P1 guard is gone and the invalid hCoolant/Tcoolant were ignored.
    expect(hasCode(result, 'FLOODED_POOL_UNAVAILABLE')).toBe(false);
    expect(hasCode(result, 'BAD_COOLANT_BC')).toBe(false);
    // Pool state is inside the Cooper envelope.
    expect(hasCode(result, 'COOPER_RANGE')).toBe(false);

    // Physics sanity: the plate runs above Tsat and heat leaves at Tsat.
    expect(result.Tmax).toBeGreaterThan(TSAT);
    expect(result.TbaseAvg).toBeGreaterThan(TSAT);
    expect(result.totalPower).toBeCloseTo(200, 6);
    expect(result.energyBalance.relError).toBeLessThan(0.05);
    // Rjc is referenced to the pool Tsat (NOT the NaN Tcoolant).
    expect(Number.isFinite(result.Rjc)).toBe(true);
    expect(result.Rjc).toBeGreaterThan(0);
  });
});

describe('runFloodedPool via runPlateSim — box cases', () => {
  it('is deterministic: two identical runs give identical fields', { timeout: 60_000 }, () => {
    const a = runPlateSim(boxInput(), () => {}, syntheticTable());
    const b = runPlateSim(boxInput(), () => {}, syntheticTable());
    expect(a.ok).toBe(true);
    expect(b.Tmax).toBe(a.Tmax);
    expect(Array.from(b.T)).toEqual(Array.from(a.T));
  });

  it('monotone sanity: a higher flood level lowers the peak temperature at the same load', { timeout: 60_000 }, () => {
    const low = runPlateSim(boxInput({ floodLevel: 0.3, floodVaporH: 0 }), () => {}, syntheticTable());
    const high = runPlateSim(boxInput({ floodLevel: 0.9, floodVaporH: 0 }), () => {}, syntheticTable());
    expect(low.ok).toBe(true);
    expect(high.ok).toBe(true);
    expect(high.Tmax).toBeLessThan(low.Tmax);
  });

  it('out-of-range floodLevel is clamped (warning + same field as the clamped value)', { timeout: 60_000 }, () => {
    const clamped = runPlateSim(boxInput({ floodLevel: 1.5 }), () => {}, syntheticTable());
    const unit = runPlateSim(boxInput({ floodLevel: 1 }), () => {}, syntheticTable());
    expect(clamped.ok).toBe(true);
    const w = clamped.warnings.find((x) => x.code === 'FLOOD_LEVEL_CLAMPED');
    expect(w).toBeDefined();
    expect(w!.severity).toBe('warning');
    expect(w!.message).toBe('flood level 1.50 is outside 0..1 — clamped to 1.00');
    expect(hasCode(unit, 'FLOOD_LEVEL_CLAMPED')).toBe(false);
    expect(clamped.Tmax).toBe(unit.Tmax);
  });

  it('level 0 + adiabatic vapor space → critical FLOODED_NO_WETTED, no solve', () => {
    const result = runPlateSim(boxInput({ floodLevel: 0, floodVaporH: 0 }), () => {}, syntheticTable());
    expect(result.ok).toBe(false);
    const w = result.warnings.find((x) => x.code === 'FLOODED_NO_WETTED');
    expect(w).toBeDefined();
    expect(w!.severity).toBe('critical');
    expect(w!.message).toBe(
      'flood level leaves no submerged faces and the vapor space is adiabatic (floodVaporH = 0) — nothing to solve',
    );
    expect(result.error).toBe(w!.message);
  });

  it('level 0 + vaporH > 0 → vapor-only solve with FLOODED_NO_SUBMERGED warning', { timeout: 60_000 }, () => {
    const result = runPlateSim(boxInput({ floodLevel: 0, floodVaporH: 50 }), () => {}, syntheticTable());
    expect(result.ok).toBe(true);
    const w = result.warnings.find((x) => x.code === 'FLOODED_NO_SUBMERGED');
    expect(w).toBeDefined();
    expect(w!.severity).toBe('warning');
    expect(w!.message).toBe('flood level leaves no submerged faces — solving vapor-space convection only');
    expect(result.Tmax).toBeGreaterThan(TSAT);
    // No Picard loop ran, so it can never report a non-converged outer loop.
    expect(hasCode(result, 'FLOODED_OUTER_NOT_CONVERGED')).toBe(false);
  });

  it('missing flooded spec → critical FLOODED_SOURCE_MISSING (even with a table supplied)', () => {
    const result = runPlateSim(boxInput({ flooded: undefined }), () => {}, syntheticTable());
    expect(result.ok).toBe(false);
    const w = result.warnings.find((x) => x.code === 'FLOODED_SOURCE_MISSING');
    expect(w).toBeDefined();
    expect(w!.severity).toBe('critical');
    expect(w!.message).toBe(
      'floodedPool pool source unresolved — set manual refrigerant + pressure or solve the cycle first',
    );
  });

  it('missing saturation table → critical FLOODED_TABLE_MISSING', () => {
    const result = runPlateSim(boxInput(), () => {});
    expect(result.ok).toBe(false);
    const w = result.warnings.find((x) => x.code === 'FLOODED_TABLE_MISSING');
    expect(w).toBeDefined();
    expect(w!.severity).toBe('critical');
    expect(w!.message).toBe('floodedPool needs a pool refrigerant and pressure — saturation table unavailable');
  });

  it('a load far above Zuber CHF fires a critical FLOODED_CHF_MARGIN', { timeout: 60_000 }, () => {
    // Fully flooded box, 2 kW on a 4 cm² footprint: average pool flux ≈ 1.7 MW/m²
    // vs q_CHF ≈ 0.27 MW/m² for the synthetic fluid — ratio far above 1.
    const result = runPlateSim(
      boxInput({
        floodLevel: 1,
        floodVaporH: 0,
        load: { sources: [{ x: 0.005, y: 0.005, w: 0.01, d: 0.01, power: 2000 }] },
      }),
      () => {},
      syntheticTable(),
    );
    const w = result.warnings.find((x) => x.code === 'FLOODED_CHF_MARGIN');
    expect(w).toBeDefined();
    expect(w!.severity).toBe('critical');
    expect(w!.message).toContain('% of Zuber CHF — fin-tip dryout risk (threshold check, not a prediction)');
  });

  it('pool state outside the Cooper envelope → COOPER_RANGE info, once', { timeout: 60_000 }, () => {
    // molarMass 0.001 kg/mol → 1 g/mol, below the M ∈ [2, 200] envelope.
    const result = runPlateSim(boxInput(), () => {}, syntheticTable({ molarMass: 0.001 }));
    const hits = result.warnings.filter((x) => x.code === 'COOPER_RANGE');
    expect(hits).toHaveLength(1);
    expect(hits[0].severity).toBe('info');
    expect(hits[0].message).toBe(
      'pool state outside the Cooper envelope (pr 0.001-0.9, M 2-200 g/mol) — extrapolated',
    );
  });
});

// Gate-P2 review fixes: the message-template pins the NATIVE formatterParity ctest
// byte-compares against (flooded_test.cpp). The tie values (1.125 etc.) are the JS-vs-printf
// half-rounding divergence the native tie-aware toFixed closes; on this side they are
// trivially JS, but the literals pin the templates against refactors and give the cross-side
// comparison a single source of truth.
describe('warning-message formatter pins (native byte-parity)', () => {
  it('FLOOD_LEVEL_CLAMPED template incl. decimal-tie values', async () => {
    const { floodLevelClamped } = await import('./warnings');
    expect(floodLevelClamped(1.125, 1).message).toBe(
      'flood level 1.13 is outside 0..1 — clamped to 1.00',
    );
    expect(floodLevelClamped(78.125, 1).message).toBe(
      'flood level 78.13 is outside 0..1 — clamped to 1.00',
    );
    expect(floodLevelClamped(-0.125, 0).message).toBe(
      'flood level -0.13 is outside 0..1 — clamped to 0.00',
    );
    expect(floodLevelClamped(1.375, 1).message).toBe(
      'flood level 1.38 is outside 0..1 — clamped to 1.00',
    );
    expect(floodLevelClamped(2.675, 1).message).toBe(
      'flood level 2.67 is outside 0..1 — clamped to 1.00',
    );
    expect(floodLevelClamped(1.005, 1).message).toBe(
      'flood level 1.00 is outside 0..1 — clamped to 1.00',
    );
  });

  it('FLOODED_OUTER_NOT_CONVERGED reports the wall-field residual in kelvin', async () => {
    const { floodedOuterNotConverged } = await import('./warnings');
    expect(floodedOuterNotConverged(0.23, 12).message).toBe(
      'flooded pool: Outer CHT loop did not converge after 12 iterations (wall-field ' +
        'residual 2.30e-1 K) — reporting the best-iterate fallback rather than a converged ' +
        'solution.',
    );
  });
});
