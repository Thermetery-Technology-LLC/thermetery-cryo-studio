/**
 * E7ε.0 — bath fluid registry + pressure-floor verdict + embedded BathSatTable contracts
 * (D-E7-23 rev / D-E7-24 rev). The matrix/refusal WIRING (couple.ts / outputs.ts) is tested in
 * ε.1; this pins the pure contract surface the ε.0 scaffolding introduces.
 */
import { describe, expect, it } from 'vitest';
import {
  BATH_FLUIDS,
  BATH_NEAR_FLOOR_RATIO,
  BATH_OPEN_ATM_P_HI,
  BATH_OPEN_ATM_P_LO,
  COOPER_PR_FLOOR,
  bathFilmBoilingSuperheatK,
  bathFluidLabel,
  bathFluidUsesTable,
  bathPressureFloorVerdict,
} from './fluids';
import { bathSatTableFor } from './bathSatTable';
import { makeSatInterp } from '../channels/satTable';

describe('E7ε bath fluid registry (D-E7-23 rev)', () => {
  it('records the audit verdict sources + triple/band floors + per-fluid label & film-boiling ceiling', () => {
    expect(BATH_FLUIDS.Nitrogen).toEqual({
      source: 'coolprop',
      floorPa: 12520,
      label: 'LN2 pot',
      filmBoilingSuperheatK: 10,
    });
    // Water floor is the full-precision triple-point pressure (no sub-triple sliver, review parity#4).
    expect(BATH_FLUIDS.Water).toEqual({
      source: 'coolprop',
      floorPa: 611.657,
      label: 'water bath',
      filmBoilingSuperheatK: 30,
    });
    expect(BATH_FLUIDS.Novec649).toEqual({
      source: 'table',
      floorPa: 40530,
      label: 'Novec 649 bath',
      filmBoilingSuperheatK: 25,
    });
    // FC-72 is descoped (no CoolProp EOS) — deliberately absent.
    expect(BATH_FLUIDS.FC72).toBeUndefined();
  });

  it('per-fluid vessel label + film-boiling ceiling accessors (review physics#1/#2)', () => {
    // Nitrogen keeps "LN2 pot" (pre-ε golden text byte-frozen); Water/Novec name themselves honestly.
    expect(bathFluidLabel('Nitrogen')).toBe('LN2 pot');
    expect(bathFluidLabel('Water')).toBe('water bath');
    expect(bathFluidLabel('Novec649')).toBe('Novec 649 bath');
    // Unregistered / absent ⇒ fluid-neutral, never mislabeled.
    expect(bathFluidLabel('FC72')).toBe('nucleate pool');
    expect(bathFluidLabel(undefined)).toBe('nucleate pool');
    // Per-fluid nucleate-validity superheat; unregistered ⇒ the caller's LN2-calibrated fallback.
    expect(bathFilmBoilingSuperheatK('Nitrogen', 10)).toBe(10);
    expect(bathFilmBoilingSuperheatK('Water', 10)).toBe(30);
    expect(bathFilmBoilingSuperheatK('Novec649', 10)).toBe(25);
    expect(bathFilmBoilingSuperheatK('FC72', 10)).toBe(10);
    expect(bathFilmBoilingSuperheatK(undefined, 10)).toBe(10);
  });

  it('routes only table-source fluids to the embedded table', () => {
    expect(bathFluidUsesTable('Novec649')).toBe(true);
    expect(bathFluidUsesTable('Water')).toBe(false);
    expect(bathFluidUsesTable('Nitrogen')).toBe(false);
    expect(bathFluidUsesTable('Unknown')).toBe(false);
  });

  it('named pressure-semantics constants (D-E7-24 rev)', () => {
    expect(COOPER_PR_FLOOR).toBe(1e-3);
    expect(BATH_OPEN_ATM_P_LO).toBe(95000);
    expect(BATH_OPEN_ATM_P_HI).toBe(110000);
    expect(BATH_NEAR_FLOOR_RATIO).toBe(1.5);
  });
});

describe('E7ε bathPressureFloorVerdict (D-E7-24 rev)', () => {
  it('below / near / ok bands per fluid', () => {
    // Water floor 611 Pa; near band [611, 916.5).
    expect(bathPressureFloorVerdict('Water', 500)).toBe('below');
    expect(bathPressureFloorVerdict('Water', 700)).toBe('near');
    expect(bathPressureFloorVerdict('Water', 5000)).toBe('ok'); // the water-vac golden pressure
    // Nitrogen floor 12520 Pa; the LN2 goldens at 101325 Pa stay 'ok'.
    expect(bathPressureFloorVerdict('Nitrogen', 10000)).toBe('below');
    expect(bathPressureFloorVerdict('Nitrogen', 15000)).toBe('near');
    expect(bathPressureFloorVerdict('Nitrogen', 101325)).toBe('ok');
    // Novec649 floor 40530 Pa; the closed golden at 101325 Pa stays 'ok'.
    expect(bathPressureFloorVerdict('Novec649', 30000)).toBe('below');
    expect(bathPressureFloorVerdict('Novec649', 50000)).toBe('near');
    expect(bathPressureFloorVerdict('Novec649', 101325)).toBe('ok');
    // Unknown fluid ⇒ no floor recorded ⇒ never floor-refused here.
    expect(bathPressureFloorVerdict('Unknown', 1)).toBe('ok');
  });
});

describe('E7ε embedded Novec649 BathSatTable (CoolProp 6.6.0 EOS)', () => {
  it('returns null for non-table fluids', () => {
    expect(bathSatTableFor('Water')).toBeNull();
    expect(bathSatTableFor('Nitrogen')).toBeNull();
  });

  it('101325 Pa is an exact node returning the captured EOS values (σ absent ⇒ 0)', () => {
    const table = bathSatTableFor('Novec649');
    expect(table).not.toBeNull();
    expect(table!.molarMass).toBeCloseTo(0.3160438, 10);
    expect(table!.Pcrit).toBeCloseTo(1869027.11, 1);
    const interp = makeSatInterp(table!);
    const s = interp.at(101325);
    // Monotone-Hermite passes through nodes ⇒ exact CoolProp 6.6.0 values at 101325 Pa.
    expect(s.Tdew).toBeCloseTo(322.2016497282918, 9);
    expect(s.rhoF).toBeCloseTo(1526.968063011764, 6);
    expect(s.rhoG).toBeCloseTo(12.777965762320946, 9);
    expect(s.hfg).toBeCloseTo(342097.68991456064 - 254150.15538383342, 3);
    expect(s.sigma).toBe(0); // surface tension unavailable ⇒ Zuber CHF omitted downstream
  });
});
