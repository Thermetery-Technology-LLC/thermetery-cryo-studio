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
import type { IhsBlockSpec, PlateSimInput, SatTable } from '../../types';
import { generateSamplePlate, runPlateSim } from '../index';
import { makeBoxMesh } from '../sample';
import { augmentGridForIhs, voxelize, type VoxelGrid } from '../voxelize';
import { buildFreeVolumeProfile } from './level';
import { classifySubmerged, floodedZLevel } from './robin';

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

// ---------------------------------------------------------------------------
// D-E8γ: flooded pool + meshed IHS slab (guard retired; level datum pinned to the plate)
// ---------------------------------------------------------------------------

/** Scan the solid z-extent of a grid, the way runFloodedPool does. */
function solidZRange(g: VoxelGrid): [number, number] {
  const nxny = g.nx * g.ny;
  let kmin = -1;
  let kmax = -1;
  for (let k = 0; k < g.nz; k++) {
    let has = false;
    for (let c = k * nxny; c < (k + 1) * nxny; c++) {
      if (g.solid[c] === 1) {
        has = true;
        break;
      }
    }
    if (has) {
      if (kmin < 0) kmin = k;
      kmax = k;
    }
  }
  return [kmin, kmax];
}

describe('D-E8γ-3/2 flooded pool + meshed IHS slab', () => {
  // A 3 mm slab covering the die on the 20 mm box (die 0.005–0.015 fully inside slab 0.004–0.016).
  const SLAB: IhsBlockSpec = { x: 0.004, y: 0.004, w: 0.012, d: 0.012, thicknessMm: 3 };

  it('D-E8γ-3: floodedPool + ihsBlock SOLVES (no refusal) with meshed junction present', { timeout: 60_000 }, () => {
    const r = runPlateSim(boxInput({ ihsBlock: SLAB }), () => {}, syntheticTable());
    expect(r.ok).toBe(true);
    // The retired base-wetting refusal must never fire.
    expect(hasCode(r, 'IHS_WETTED_MODE_UNSUPPORTED')).toBe(false);
    // The on-slab die carries the meshed decoration (Tj through the slab), presence-gated.
    const cs = r.contactSources![0];
    expect(cs.onIhs).toBe(true);
    expect(cs.spreadRatio).toBeGreaterThan(1);
    expect(Number.isFinite(cs.junctionTemp as number)).toBe(true);
    // Flooded carries no base provenance, so the slab CREATES the standalone e8-ihs block
    // (engineVersion = e8-ihs-0.2.0, no ihsEngineVersion sub-field) — the E0-base shape.
    expect(r.provenance?.engineVersion).toBe('e8-ihs-0.2.0');
    expect('ihsEngineVersion' in (r.provenance as object)).toBe(false);
  });

  it('D-E8γ-1: the slab adds NO wetted plate face (wettedArea unchanged vs no slab)', { timeout: 60_000 }, () => {
    // Off-slab die so both runs have an identical loaded footprint; only the slab differs.
    const off = { x: 0.002, y: 0.002, w: 0.004, d: 0.004, power: 100, label: 'off' };
    const cornerSlab: IhsBlockSpec = { x: 0.012, y: 0.012, w: 0.006, d: 0.006, thicknessMm: 3 };
    const noSlab = runPlateSim(boxInput({ load: { sources: [off] } }), () => {}, syntheticTable());
    const withSlab = runPlateSim(
      boxInput({ load: { sources: [off] }, ihsBlock: cornerSlab }),
      () => {},
      syntheticTable(),
    );
    expect(noSlab.ok && withSlab.ok).toBe(true);
    expect(withSlab.wettedArea).toBe(noSlab.wettedArea);
  });

  it('D-E8γ-2 level datum: floodedZLevel shifts by baseLayers·dx ⇒ classifySubmerged unmoved', () => {
    const dx = 1e-3;
    const L = 0.5;
    const baseLayers = 3;
    const zNo = floodedZLevel(0, 7, dx, L);
    const zSlab = floodedZLevel(baseLayers, 7 + baseLayers, dx, L);
    expect(zSlab).toBeCloseTo(zNo + baseLayers * dx, 15);
    // The same plate faces (shifted by baseLayers layers) classify identically.
    const wettedNo = Array.from({ length: 8 }, (_, k) => k * 16); // nxny = 16, one face per layer
    const wettedSlab = Array.from({ length: 8 }, (_, k) => (k + baseLayers) * 16);
    const subNo = classifySubmerged(4, 4, dx, wettedNo, zNo);
    const subSlab = classifySubmerged(4, 4, dx, wettedSlab, zSlab);
    expect(Array.from(subSlab)).toEqual(Array.from(subNo));
  });

  it('D-E8γ-2 charge datum: the free-volume profile from k = baseLayers excludes the slab socket gap', () => {
    const boxVox = voxelize(makeBoxMesh([0, 0, 0], [0.02, 0.02, 0.01]), 1e-3);
    if (!boxVox.ok) throw new Error('box failed to voxelize');
    const boxGrid = boxVox.grid;
    const [kmin0, kmax0] = solidZRange(boxGrid);
    const { grid: augGrid, addedLayers } = augmentGridForIhs(boxGrid, SLAB);
    // Pinned to the plate: profile from k = kmin0 + addedLayers equals the no-slab profile exactly.
    const pinned = buildFreeVolumeProfile(augGrid, kmin0 + addedLayers, kmax0 + addedLayers);
    const noSlab = buildFreeVolumeProfile(boxGrid, kmin0, kmax0);
    expect(pinned.totalFreeVolume).toBe(noSlab.totalFreeVolume);
    expect(Array.from(pinned.layerFreeVolume)).toEqual(Array.from(noSlab.layerFreeVolume));
    // A datum that scanned from k = 0 would wrongly donate the slab-layer socket gap to inventory.
    const wrong = buildFreeVolumeProfile(augGrid, 0, kmax0 + addedLayers);
    expect(wrong.totalFreeVolume).toBeGreaterThan(pinned.totalFreeVolume);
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

// ---------------------------------------------------------------------------
// E4/P3 M2 — level-from-charge inverse (flooded.chargeInverse)
// ---------------------------------------------------------------------------

/**
 * Composite "finned" geometry with real free volume in its bounding box: a
 * 20×20×2 mm base plate plus an 8×8×8 mm pillar. At voxelSize 1 mm the grid
 * is 20×20×10; layers k = 0..1 are fully solid (zero free volume) and layers
 * k = 2..9 hold (400 − 64)·1e-9 = 3.36e-7 m³ each ⇒ V_total = 2.688e-6 m³.
 * With ρf = 1200 / ρg = 10 the interior-level target window is roughly
 * (2.7e-5, 1.4e-3) kg depending on the swell.
 */
function makeFinMesh(): { positions: Float32Array } {
  const base = makeBoxMesh([0, 0, 0], [0.02, 0.02, 0.002]);
  const pillar = makeBoxMesh([0.006, 0.006, 0.002], [0.014, 0.014, 0.01]);
  const positions = new Float32Array(base.positions.length + pillar.positions.length);
  positions.set(base.positions, 0);
  positions.set(pillar.positions, base.positions.length);
  return { positions };
}

/** Thin/wide fully flooded rig for top-face jet seam coverage. The one-voxel centre pad leaves
 * free volume for chargeInverse while keeping the hottest cell away from any uncredited side. */
function makeJetTopMesh(): { positions: Float32Array } {
  const base = makeBoxMesh([0, 0, 0], [0.04, 0.04, 0.003]);
  const pad = makeBoxMesh([0.01, 0.01, 0.003], [0.03, 0.03, 0.004]);
  const positions = new Float32Array(base.positions.length + pad.positions.length);
  positions.set(base.positions, 0);
  positions.set(pad.positions, base.positions.length);
  return { positions };
}

/** External inventory used by every charge case, kg. */
const EXTERNAL_KG = 1e-3;

/**
 * chargeInverse input on the finned geometry. floodVaporH 0 keeps the pool
 * duty equal to the applied load (no vapor-space leak), and floodLevel is set
 * to a decoy value the inverse must IGNORE.
 */
function chargeInput(commandedKg: number, power: number, overrides?: Partial<PlateSimInput>): PlateSimInput {
  return {
    ...boxInput(),
    mesh: makeFinMesh(),
    floodLevel: 0.2,
    floodVaporH: 0,
    load: { sources: [{ x: 0.005, y: 0.005, w: 0.01, d: 0.01, power }] },
    flooded: {
      refrigerant: 'TESTFLUID',
      pressure: POOL_P,
      chargeInverse: { commandedKg, externalInventoryKg: EXTERNAL_KG, mdotTotal: 0.005 },
    },
    ...overrides,
  };
}

describe('level-from-charge inverse via runPlateSim — E4/P3 M2', () => {
  it('result.flooded is ABSENT on the M1 user-set-level path (P2 byte-stability rule)', { timeout: 60_000 }, () => {
    const result = runPlateSim(boxInput(), () => {}, syntheticTable());
    expect(result.ok).toBe(true);
    expect(result.flooded).toBeUndefined();
    expect('flooded' in result).toBe(false);
  });

  it('interior charge lands a level in (0, 1) with converged readouts and exact charge closure', { timeout: 120_000 }, () => {
    // Target ≈ 5.5e-4 kg ⇒ level ≈ 0.5 at the ~0.56 swell of a 100 W pool.
    const commanded = EXTERNAL_KG + 5.5e-4;
    const result = runPlateSim(chargeInput(commanded, 100), () => {}, syntheticTable());

    expect(result.ok).toBe(true);
    expect(result.error).toBeUndefined();
    const fl = result.flooded;
    expect(fl).toBeDefined();
    expect(fl!.converged).toBe(true);
    expect(hasCode(result, 'FLOODED_LEVEL_NOT_CONVERGED')).toBe(false);
    expect(hasCode(result, 'FLOODED_CHARGE_INSUFFICIENT')).toBe(false);
    expect(hasCode(result, 'FLOODED_OVERCHARGED')).toBe(false);

    expect(fl!.levelFraction).toBeGreaterThan(0.35);
    expect(fl!.levelFraction).toBeLessThan(0.65);
    expect(fl!.outerIterations).toBeGreaterThanOrEqual(1);
    expect(fl!.outerIterations).toBeLessThanOrEqual(6);
    expect(fl!.swellFraction).toBeGreaterThan(0.3);
    expect(fl!.swellFraction).toBeLessThan(0.8);

    // Charge balance closes exactly at the reported level (bisection resolution).
    expect(Math.abs(fl!.liquidMassKg + fl!.vaporMassKg - (commanded - EXTERNAL_KG))).toBeLessThan(1e-8);
    expect(fl!.liquidMassKg).toBeGreaterThan(0);
    expect(fl!.vaporMassKg).toBeGreaterThan(0);

    // levelHeightM reference: kminSolid·dx + level·(solid z-extent); kminSolid = 0
    // here, so it is levelFraction × 10 mm.
    expect(fl!.levelHeightM).toBeCloseTo(fl!.levelFraction * 0.01, 12);
    expect(fl!.chfRatio).toBeGreaterThanOrEqual(0);
    expect(Number.isFinite(fl!.chfRatio)).toBe(true);

    // Physics sanity: the plate still runs above Tsat and closes the balance.
    expect(result.Tmax).toBeGreaterThan(TSAT);
    expect(result.energyBalance.relError).toBeLessThan(0.05);
  });

  it('IGNORES input.floodLevel when chargeInverse is present (the inverse owns the level)', { timeout: 120_000 }, () => {
    const commanded = EXTERNAL_KG + 5.5e-4;
    const a = runPlateSim(chargeInput(commanded, 100, { floodLevel: 0.05 }), () => {}, syntheticTable());
    const b = runPlateSim(chargeInput(commanded, 100, { floodLevel: 0.95 }), () => {}, syntheticTable());
    expect(a.ok).toBe(true);
    expect(b.ok).toBe(true);
    expect(b.flooded!.levelFraction).toBe(a.flooded!.levelFraction);
    expect(b.Tmax).toBe(a.Tmax);
    // And an out-of-range decoy level must NOT produce the clamp warning.
    const c = runPlateSim(chargeInput(commanded, 100, { floodLevel: 7 }), () => {}, syntheticTable());
    expect(hasCode(c, 'FLOOD_LEVEL_CLAMPED')).toBe(false);
    expect(c.flooded!.levelFraction).toBe(a.flooded!.levelFraction);
  });

  it('MONOTONICITY: commandedKg up ⇒ levelFraction up (3 charges, fixed load)', { timeout: 180_000 }, () => {
    const targets = [2e-4, 5.5e-4, 1e-3];
    const levels = targets.map((t) => {
      const r = runPlateSim(chargeInput(EXTERNAL_KG + t, 100), () => {}, syntheticTable());
      expect(r.ok).toBe(true);
      expect(r.flooded).toBeDefined();
      expect(hasCode(r, 'FLOODED_OVERCHARGED')).toBe(false);
      expect(hasCode(r, 'FLOODED_CHARGE_INSUFFICIENT')).toBe(false);
      return r.flooded!.levelFraction;
    });
    expect(levels[0]).toBeGreaterThan(0);
    expect(levels[1]).toBeGreaterThan(levels[0]);
    expect(levels[2]).toBeGreaterThan(levels[1]);
    expect(levels[2]).toBeLessThan(1);
  });

  it('MONOTONICITY: applied load up ⇒ levelFraction up at fixed charge (Zivi swell)', { timeout: 180_000 }, () => {
    // More duty → higher x_char → more void → lower ρ_mix → the same liquid
    // mass needs a taller column. Verified sign of THIS implementation.
    const commanded = EXTERNAL_KG + 5.5e-4;
    const loads = [60, 150, 250];
    const out = loads.map((p) => {
      const r = runPlateSim(chargeInput(commanded, p), () => {}, syntheticTable());
      expect(r.ok).toBe(true);
      expect(r.flooded).toBeDefined();
      expect(hasCode(r, 'FLOODED_OVERCHARGED')).toBe(false);
      return { level: r.flooded!.levelFraction, swell: r.flooded!.swellFraction };
    });
    expect(out[1].level).toBeGreaterThan(out[0].level);
    expect(out[2].level).toBeGreaterThan(out[1].level);
    // The driver is the swell itself — it must rise with the load too.
    expect(out[1].swell).toBeGreaterThan(out[0].swell);
    expect(out[2].swell).toBeGreaterThan(out[1].swell);
  });

  it('insufficient charge + vapor-space h: level 0, pinned critical warning, vapor-only solve', { timeout: 60_000 }, () => {
    // external (1e-3) exceeds commanded (5e-4) ⇒ no liquid left for the pool.
    const result = runPlateSim(chargeInput(5e-4, 100, { floodVaporH: 40 }), () => {}, syntheticTable());
    expect(result.ok).toBe(true);
    const w = result.warnings.filter((x) => x.code === 'FLOODED_CHARGE_INSUFFICIENT');
    expect(w).toHaveLength(1);
    expect(w[0].severity).toBe('critical');
    expect(w[0].message).toBe(
      'commanded charge leaves no liquid in the evaporator (external inventory exceeds the commanded total) — flood level 0',
    );
    // The P2 degenerate path took over (vapor-only conduction solve).
    expect(hasCode(result, 'FLOODED_NO_SUBMERGED')).toBe(true);
    const fl = result.flooded!;
    expect(fl.levelFraction).toBe(0);
    expect(fl.converged).toBe(true);
    expect(fl.liquidMassKg).toBe(0);
    expect(fl.vaporMassKg).toBeGreaterThan(0);
    expect(fl.swellFraction).toBe(0);
    expect(fl.chfRatio).toBe(0);
  });

  it('insufficient charge + adiabatic vapor space: pinned warning then the P2 no-wetted failure', () => {
    const result = runPlateSim(chargeInput(5e-4, 100, { floodVaporH: 0 }), () => {}, syntheticTable());
    expect(result.ok).toBe(false);
    expect(hasCode(result, 'FLOODED_CHARGE_INSUFFICIENT')).toBe(true);
    expect(hasCode(result, 'FLOODED_NO_WETTED')).toBe(true);
    expect(result.error).toBe(
      'flood level leaves no submerged faces and the vapor space is adiabatic (floodVaporH = 0) — nothing to solve',
    );
    // No usable iterate ⇒ no charge readouts on the error result.
    expect(result.flooded).toBeUndefined();
  });

  it('overcharged: level pins to 1 with the pinned warning and a full liquid column', { timeout: 60_000 }, () => {
    const result = runPlateSim(chargeInput(0.05, 100), () => {}, syntheticTable());
    expect(result.ok).toBe(true);
    const w = result.warnings.filter((x) => x.code === 'FLOODED_OVERCHARGED');
    expect(w).toHaveLength(1);
    expect(w[0].severity).toBe('warning');
    expect(w[0].message).toBe(
      'commanded charge exceeds the evaporator free volume — flood level 1 (liquid backing up the suction line is not modeled)',
    );
    const fl = result.flooded!;
    expect(fl.levelFraction).toBe(1);
    expect(fl.converged).toBe(true);
    expect(fl.vaporMassKg).toBe(0);
    expect(fl.liquidMassKg).toBeGreaterThan(0);
    expect(fl.levelHeightM).toBeCloseTo(0.01, 12);
  });

  it('is deterministic: two identical chargeInverse runs give identical readouts and fields', { timeout: 120_000 }, () => {
    const commanded = EXTERNAL_KG + 5.5e-4;
    const a = runPlateSim(chargeInput(commanded, 100), () => {}, syntheticTable());
    const b = runPlateSim(chargeInput(commanded, 100), () => {}, syntheticTable());
    expect(a.ok).toBe(true);
    expect(b.flooded).toEqual(a.flooded);
    expect(b.Tmax).toBe(a.Tmax);
    expect(Array.from(b.T)).toEqual(Array.from(a.T));
  });

  // E12 review B-4 / MINOR-4. `FloodedChargeResult.chfRatio` is a SERIALIZED M2 output and it is
  // the SECOND carrier of the effective-CHF ratio, next to the (never-serialized)
  // FloodedChfDiagnostics side channel that the arc documented. No fixture combines `jet` with
  // `chargeInverse`, so nothing on disk exercised the combination at all — this is that pin.
  //
  // The escape hatch is used deliberately: it fixes M at exactly 2.0 with no correlation, no
  // envelope band and no footprint arithmetic in the way, so the claim under test is purely "the
  // serialized ratio is the EFFECTIVE one". A whole-domain target guarantees the peak face is
  // inside the footprint whatever the fin mesh's extent.
  it('E12: a jet + chargeInverse run serializes the EFFECTIVE chfRatio, and moves nothing else', { timeout: 120_000 }, () => {
    const commanded = 0.05; // overcharged ⇒ level 1, so the targeted +z faces are submerged
    const baseIn = chargeInput(commanded, 100);
    baseIn.mesh = makeJetTopMesh();
    baseIn.load = { sources: [{ x: 0.015, y: 0.015, w: 0.01, d: 0.01, power: 100 }] };
    const base = runPlateSim(baseIn, () => {}, syntheticTable());
    const jetIn = chargeInput(commanded, 100);
    jetIn.mesh = makeJetTopMesh();
    jetIn.load = { sources: [{ x: 0.015, y: 0.015, w: 0.01, d: 0.01, power: 100 }] };
    jetIn.flooded = {
      ...jetIn.flooded!,
      jet: {
        jets: 1,
        nozzleDiameter: 1e-3,
        nozzleVelocity: 1.0,
        pitch: 5e-3,
        standoff: 4e-3,
        target: { x: 0.01, y: 0.01, w: 0.02, d: 0.02 },
        chfMultiplier: 2.0,
      },
    };
    const jet = runPlateSim(jetIn, () => {}, syntheticTable());
    expect(jet.ok).toBe(true);
    const b = base.flooded!;
    const j = jet.flooded!;
    // D-E12-2: the jet moves a CEILING, never a duty — so the whole level/charge solve, which is
    // driven by the duty, is bit-identical.
    expect(j.levelFraction).toBe(b.levelFraction);
    expect(j.levelHeightM).toBe(b.levelHeightM);
    expect(j.swellFraction).toBe(b.swellFraction);
    expect(j.liquidMassKg).toBe(b.liquidMassKg);
    expect(j.vaporMassKg).toBe(b.vaporMassKg);
    expect(j.outerIterations).toBe(b.outerIterations);
    expect(Array.from(jet.T)).toEqual(Array.from(base.T));
    // ...and the ONE number that moves is the ratio, by exactly 1/M.
    expect(b.chfRatio).toBeGreaterThan(0);
    expect(Math.abs(j.chfRatio - b.chfRatio / 2.0) / (b.chfRatio / 2.0)).toBeLessThanOrEqual(1e-12);
    expect(jet.warnings.map((w) => w.code)).toContain('JET_CHF_OVERRIDE');
  });

  // -------------------------------------------------------------------------------------------
  // E12δ / review F-A1 — THE ELIGIBILITY VERDICT IS THE ACCEPTED ITERATE'S OWN.
  //
  // Both cases below are `chargeInverse` runs on the fin mesh at the SAME commanded charge, so
  // both solve to the SAME interior level (~0.5); the only thing that differs is where the jet is
  // aimed. Before the per-iterate fix the eligibility verdict was taken once per run at the
  // FULLY-FLOODED upper bound, so (a) reported `applied` with a full advisory surface while the
  // seam credited nothing — a chfRatio bit-identical to the jet-absent counterfactual under a
  // FLOODED_CHF_MARGIN sentence naming a 2.00x jet-informed ceiling that no face received.
  //
  // (a) is the DROP direction: the target is the pillar TOP, whose owning cell centre sits at
  // 9.5 mm while the solved liquid line is ~5 mm — dry, so nothing is eligible.
  // (b) is the CREDIT direction on the same arm: the target is the base plate's exposed top at
  // 1.5 mm, which IS submerged at that same level — so the credit must stand.
  // Together they pin both directions of the guarantee, on the arm that had neither.
  it('E12δ: chargeInverse + a jet on the DRY pillar top HARD-DROPS at the solved level', { timeout: 120_000 }, () => {
    const commanded = EXTERNAL_KG + 5.5e-4; // the interior-level case above: level ≈ 0.4984
    const jetSpec = {
      jets: 1,
      nozzleDiameter: 1e-3,
      nozzleVelocity: 1.0,
      pitch: 5e-3,
      standoff: 4e-3,
      // The 8x8 mm pillar top, z = 10 mm. Above the liquid line at this charge.
      target: { x: 0.006, y: 0.006, w: 0.008, d: 0.008 },
      chfMultiplier: 2.0,
    };
    const base = runPlateSim(chargeInput(commanded, 100), () => {}, syntheticTable());
    const jetIn = chargeInput(commanded, 100);
    jetIn.flooded = { ...jetIn.flooded!, jet: jetSpec };
    const jet = runPlateSim(jetIn, () => {}, syntheticTable());

    expect(base.ok).toBe(true);
    expect(jet.ok).toBe(true);
    // The solved level really is interior, and really is below the pillar top's cell centre.
    const level = jet.flooded!.levelFraction;
    expect(level).toBeGreaterThan(0.3);
    expect(level).toBeLessThan(0.7);
    expect(jet.flooded!.levelFraction).toBe(base.flooded!.levelFraction);

    // 1. The credit is WITHDRAWN, and the withdrawal names its reason.
    const codes = jet.warnings.map((w) => w.code);
    expect(codes).toContain('JET_CHF_DROPPED');
    expect(jet.warnings.find((w) => w.code === 'JET_CHF_DROPPED')!.message).toContain(
      'targetNoOverlap',
    );
    // 2. NOT ONE applied-credit advisory survives the withdrawal.
    expect(codes).not.toContain('JET_CHF_OVERRIDE');
    expect(codes).not.toContain('JET_CHF_TRANSFER');
    expect(codes).not.toContain('JET_CHF_CAPPED');
    expect(codes).not.toContain('JET_CHF_FLOORED');
    // 3. NO confident margin message: the sentence must be the plain Zuber one, with no
    //    "jet-informed CHF ceiling" and no "up to 2.00x" that no face ever received.
    const margin = jet.warnings.find((w) => w.code === 'FLOODED_CHF_MARGIN');
    expect(margin).toBeDefined();
    expect(margin!.message).toContain('of Zuber CHF');
    expect(margin!.message).not.toContain('jet-informed');
    expect(margin!.message).not.toContain('2.00x');
    expect(margin!.message).toBe(
      base.warnings.find((w) => w.code === 'FLOODED_CHF_MARGIN')!.message,
    );
    // 4. The serialized ratio is BIT-IDENTICAL to the jet-absent counterfactual — which is the
    //    measurement that proves the credit reached no face.
    expect(jet.flooded!.chfRatio).toBe(base.flooded!.chfRatio);
    expect(Array.from(jet.T)).toEqual(Array.from(base.T));
  });

  it('E12δ: chargeInverse eligibility tracks the SOLVED level, both directions, one rig', { timeout: 120_000 }, () => {
    // ONE geometry, ONE jet spec, TWO commanded charges. The only thing that differs between the
    // two runs is the level the inverse solves to, so the verdict can come from nothing else.
    //   makeJetTopMesh is a 40x40x3 mm base plus a 20x20x1 mm centre pad: 4 solid layers, and the
    //   only free volume in the bounding box is layer k = 3, so an interior charge lands a level
    //   in (0.75, 1). The pad top's owning cell centre is 3.5 mm = level 0.875.
    const jetSpec = {
      jets: 1,
      nozzleDiameter: 1e-3,
      nozzleVelocity: 1.0,
      pitch: 5e-3,
      standoff: 4e-3,
      target: { x: 0.01, y: 0.01, w: 0.02, d: 0.02 }, // the pad top, exactly
      chfMultiplier: 2.0,
    };
    const run = (extraKg: number, withJet: boolean) => {
      const input = chargeInput(EXTERNAL_KG + extraKg, 100);
      input.mesh = makeJetTopMesh();
      input.load = { sources: [{ x: 0.015, y: 0.015, w: 0.01, d: 0.01, power: 100 }] };
      if (withJet) input.flooded = { ...input.flooded!, jet: jetSpec };
      return runPlateSim(input, () => {}, syntheticTable());
    };

    // --- DRY arm: level 0.865 < 0.875, so the pad top is above the liquid line ------------------
    const dryBase = run(3e-4, false);
    const dryJet = run(3e-4, true);
    expect(dryJet.ok).toBe(true);
    expect(dryJet.flooded!.levelFraction).toBeGreaterThan(0.75);
    expect(dryJet.flooded!.levelFraction).toBeLessThan(0.875);
    expect(dryJet.flooded!.levelFraction).toBe(dryBase.flooded!.levelFraction);
    const dryCodes = dryJet.warnings.map((w) => w.code);
    expect(dryCodes).toContain('JET_CHF_DROPPED');
    expect(dryCodes).not.toContain('JET_CHF_OVERRIDE');
    expect(dryCodes).not.toContain('JET_CHF_TRANSFER');
    expect(dryJet.flooded!.chfRatio).toBe(dryBase.flooded!.chfRatio);

    // --- WET arm: level 0.945 > 0.875 on the SAME rig, so the credit stands and lands -----------
    const wetBase = run(5e-4, false);
    const wetJet = run(5e-4, true);
    expect(wetJet.ok).toBe(true);
    // Still an INTERIOR level: this is not the fully-flooded upper bound in disguise.
    expect(wetJet.flooded!.levelFraction).toBeGreaterThan(0.875);
    expect(wetJet.flooded!.levelFraction).toBeLessThan(1);
    expect(wetJet.flooded!.levelFraction).toBe(wetBase.flooded!.levelFraction);
    expect(hasCode(wetJet, 'FLOODED_OVERCHARGED')).toBe(false);
    const wetCodes = wetJet.warnings.map((w) => w.code);
    expect(wetCodes).toContain('JET_CHF_OVERRIDE');
    expect(wetCodes).not.toContain('JET_CHF_DROPPED');
    // The credit REACHED the governing face: the ratio moves by exactly 1/M.
    expect(wetBase.flooded!.chfRatio).toBeGreaterThan(0);
    expect(wetJet.flooded!.chfRatio).toBe(wetBase.flooded!.chfRatio / 2.0);
    // ...and the level solve is duty-driven, so the jet moved a ceiling and nothing else.
    expect(Array.from(wetJet.T)).toEqual(Array.from(wetBase.T));

    // The two arms genuinely differ in level, which is the whole point of the pair.
    expect(wetJet.flooded!.levelFraction).toBeGreaterThan(dryJet.flooded!.levelFraction);
  });
});

// ---------------------------------------------------------------------------
// v0.7 cross-solve warm start (input.warmStart) — the Tsat-inversion singularity guard
// ---------------------------------------------------------------------------

/** A synthetic table pinned at an arbitrary Tsat, so a pair of solves can model two candidates
 *  whose pools differ (the coupled search re-solves the cycle per candidate, so each candidate
 *  carries its OWN pool pressure and therefore its own Tsat). */
function tableAtTsat(Tsat: number): SatTable {
  return syntheticTable({ Tbubble: new Float64Array(16).fill(Tsat), Tdew: new Float64Array(16).fill(Tsat) });
}

describe('flooded warm start — Tsat-inversion fallback (v0.7, native-lane finding)', () => {
  // The coupled orchestrator hands candidate N-1's temperature field to candidate N. Stepping
  // low-load -> high-load raises Tsat ABOVE every wall temperature in the previous field, so the
  // Cooper gate dT = w - Tsat > 0 is false at EVERY submerged face, no Robin entry is emitted, and
  // (with an adiabatic vapor space) the conduction system is singular. The guard rejects such a
  // field and runs the cold uniform-flux bootstrap instead.
  const ADIABATIC_VAPOR = { floodVaporH: 0, floodLevel: 0.6 };

  it('a warm field entirely BELOW the new Tsat falls back to the cold bootstrap (was: singular)', () => {
    // Candidate N-1 at a COLD pool (Tsat 250 K).
    const low = runPlateSim(boxInput(ADIABATIC_VAPOR), () => {}, tableAtTsat(250));
    expect(low.ok).toBe(true);
    // Candidate N at a HOTTER pool (Tsat 300 K) — its Tsat is above low's entire wall field.
    const cold = runPlateSim(boxInput(ADIABATIC_VAPOR), () => {}, tableAtTsat(300));
    expect(cold.ok).toBe(true);

    const warm = runPlateSim(
      { ...boxInput(ADIABATIC_VAPOR), warmStart: { T: Float64Array.from(low.T) } },
      () => {},
      tableAtTsat(300),
    );
    // Pre-guard this returned ok:false with "No Robin faces: the conduction system is singular"
    // plus ISOLATED_SOLID / NO_CONVERGENCE / POWER_DROPPED.
    expect(warm.ok).toBe(true);
    expect(warm.error).toBeUndefined();
    expect(hasCode(warm, 'NO_CONVERGENCE')).toBe(false);
    expect(hasCode(warm, 'ISOLATED_SOLID')).toBe(false);
    // The fallback reduces to the cold bootstrap EXACTLY — same field, byte for byte.
    expect(warm.Tmax).toBe(cold.Tmax);
    expect(Array.from(warm.T)).toEqual(Array.from(cold.T));
  }, 60_000);

  it('the guard also fires with a vapor-side h present (no singularity there, but zero pool faces)', () => {
    // floodVaporH > 0 keeps the system non-singular, so this is not a crash — but the warm field
    // still seeds ZERO pool Robin entries, so the same one-line condition rejects it.
    const vapor = { floodVaporH: 40, floodLevel: 0.6 };
    const low = runPlateSim(boxInput(vapor), () => {}, tableAtTsat(250));
    const cold = runPlateSim(boxInput(vapor), () => {}, tableAtTsat(300));
    const warm = runPlateSim(
      { ...boxInput(vapor), warmStart: { T: Float64Array.from(low.T) } },
      () => {},
      tableAtTsat(300),
    );
    expect(warm.ok).toBe(true);
    expect(Array.from(warm.T)).toEqual(Array.from(cold.T));
  }, 60_000);

  it('a marginal warm field with only barely-superheated faces falls back instead of diverging', () => {
    // Review reproduction: the 250 K candidate's submerged wall band ends near 266.2 K. Moving the
    // next pool to 266 K leaves only a few faces barely above Tsat, so the old boolean guard accepted
    // a Robin set far too weak to carry 100 W. It exhausted the outer cap and published Tmax=4629 K
    // (true cold solve: ~291.6 K). The conductance-adequacy guard must select the exact cold path.
    const low = runPlateSim(boxInput(ADIABATIC_VAPOR), () => {}, tableAtTsat(250));
    const cold = runPlateSim(boxInput(ADIABATIC_VAPOR), () => {}, tableAtTsat(266));
    const warm = runPlateSim(
      { ...boxInput(ADIABATIC_VAPOR), warmStart: { T: Float64Array.from(low.T) } },
      () => {},
      tableAtTsat(266),
    );

    expect(warm.ok).toBe(true);
    expect(warm.error).toBeUndefined();
    expect(hasCode(warm, 'FLOODED_OUTER_NOT_CONVERGED')).toBe(false);
    expect(hasCode(warm, 'NO_CONVERGENCE')).toBe(false);
    expect(warm.Tmax).toBe(cold.Tmax);
    expect(Array.from(warm.T)).toEqual(Array.from(cold.T));
  }, 60_000);

  it('the BENIGN direction (hot field into a colder pool) KEEPS the warm start', () => {
    // Guard must not disarm the feature it protects: a field with faces above the new Tsat is used,
    // which shows up as a result that is NOT the cold-bootstrap field (a different accepted iterate).
    const high = runPlateSim(boxInput(ADIABATIC_VAPOR), () => {}, tableAtTsat(300));
    const cold = runPlateSim(boxInput(ADIABATIC_VAPOR), () => {}, tableAtTsat(250));
    const warm = runPlateSim(
      { ...boxInput(ADIABATIC_VAPOR), warmStart: { T: Float64Array.from(high.T) } },
      () => {},
      tableAtTsat(250),
    );
    expect(warm.ok).toBe(true);
    // Same physics within the closure's 0.05 K wall tolerance, but a genuinely warm-started path.
    expect(warm.Tmax).toBeCloseTo(cold.Tmax, 1);
    expect(Array.from(warm.T)).not.toEqual(Array.from(cold.T));
  }, 60_000);

  it('an ABSENT warm start is byte-identical to one whose field is the wrong length', () => {
    // The length guard and the absent case must be the same code path (both -> cold bootstrap).
    const base = runPlateSim(boxInput(ADIABATIC_VAPOR), () => {}, tableAtTsat(300));
    const mismatched = runPlateSim(
      { ...boxInput(ADIABATIC_VAPOR), warmStart: { T: new Float64Array(7) } },
      () => {},
      tableAtTsat(300),
    );
    expect(mismatched.ok).toBe(true);
    expect(Array.from(mismatched.T)).toEqual(Array.from(base.T));
  }, 60_000);
});
