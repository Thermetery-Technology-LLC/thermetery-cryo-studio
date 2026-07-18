/**
 * E5/α — per-source contact resistance (decoration-only junction temperature).
 *
 * Pins the D-E5-1/D-E5-4 contract: `contactResistance` never touches the solve
 * (identical T field with and without it), `contactSources` is present IFF a
 * simulated rect carries the field, and junctionTemp is exactly
 * TbaseAvg_source + (power / (w·d)) · R″ · 1e-6.
 */
import { describe, expect, it } from 'vitest';
import type { PlateSimInput } from '../types';
import { runPlateSim } from './index';
import { generateSamplePlateDetached, makeBoxMesh } from './sample';

const COPPER = { name: 'Copper', k: 390 };

/** 20×20×5 mm box, allExceptBase — the smallest fast end-to-end solve. */
function boxInput(sources: PlateSimInput['load']['sources']): PlateSimInput {
  return {
    mesh: makeBoxMesh([0, 0, 0], [0.02, 0.02, 0.005]),
    voxelSize: 1e-3,
    material: COPPER,
    hCoolant: 5000,
    Tcoolant: 250,
    wettedMode: 'allExceptBase',
    load: { sources },
  };
}

const DIE = { x: 0.002, y: 0.002, w: 0.005, d: 0.005, power: 50, label: 'die' };
const HBM = { x: 0.012, y: 0.012, w: 0.004, d: 0.004, power: 20, label: 'hbm' };

describe('contactResistance — decoration-only (D-E5-1)', () => {
  it('absent ⇒ no contactSources key; present ⇒ the solved field is untouched', () => {
    const plain = runPlateSim(boxInput([{ ...DIE }, { ...HBM }]));
    const decorated = runPlateSim(boxInput([{ ...DIE, contactResistance: 30 }, { ...HBM }]));

    expect(plain.ok).toBe(true);
    expect('contactSources' in plain).toBe(false);

    expect(decorated.ok).toBe(true);
    expect(decorated.contactSources).toBeDefined();
    // Zero solver impact: identical temperatures and aggregate metrics.
    expect(decorated.T).toEqual(plain.T);
    expect(decorated.TbaseAvg).toBe(plain.TbaseAvg);
    expect(decorated.Rjc).toBe(plain.Rjc);
    expect(decorated.Tmax).toBe(plain.Tmax);
    expect(decorated.iterations).toBe(plain.iterations);
  });

  it('mixed rects: only the R″-carrying source emits an entry, with the exact formula', () => {
    const R = 30; // K·mm²/W
    const result = runPlateSim(boxInput([{ ...DIE, contactResistance: R }, { ...HBM }]));
    expect(result.ok).toBe(true);
    expect(result.contactSources).toHaveLength(1);

    const src = result.contactSources![0];
    expect(src.label).toBe('die');
    expect(src.appliedPower).toBe(DIE.power);
    expect(src.contactResistance).toBe(R);
    expect(src.TbaseAvg).toBeGreaterThan(250);
    // ΔT = (power / (w·d)) · R″ · 1e-6 — exact arithmetic identity, not physics.
    const dT = (DIE.power / (DIE.w * DIE.d)) * R * 1e-6;
    expect(src.junctionTemp).toBe(src.TbaseAvg + dT);
    expect(dT).toBeCloseTo(60, 9); // 2 MW/m² × 30 K·mm²/W
  });

  it('single source: per-source TbaseAvg equals the aggregate exactly; R″=0 ⇒ Tj = TbaseAvg', () => {
    const result = runPlateSim(boxInput([{ ...DIE, contactResistance: 0 }]));
    expect(result.ok).toBe(true);
    expect(result.contactSources).toHaveLength(1);
    const src = result.contactSources![0];
    // Same cells, same summation order as the aggregate loadedCellPower walk.
    expect(src.TbaseAvg).toBe(result.TbaseAvg);
    expect(src.junctionTemp).toBe(src.TbaseAvg);
  });

  it('invalid R″ warns BAD_CONTACT_RESISTANCE and emits nothing', () => {
    const result = runPlateSim(boxInput([{ ...DIE, contactResistance: -5 }]));
    expect(result.ok).toBe(true);
    expect('contactSources' in result).toBe(false);
    expect(
      result.warnings.some((w) => w.code === 'BAD_CONTACT_RESISTANCE' && w.severity === 'warning'),
    ).toBe(true);
  });

  it('a JSON-authored null is absent, not invalid (native readOpt parity)', () => {
    const result = runPlateSim(
      boxInput([{ ...DIE, contactResistance: null as unknown as number }]),
    );
    expect(result.ok).toBe(true);
    expect('contactSources' in result).toBe(false);
    expect(result.warnings.some((w) => w.code === 'BAD_CONTACT_RESISTANCE')).toBe(false);
  });

  it('a dropped (outside-plate) rect emits no entry even with R″ set', () => {
    const result = runPlateSim(
      boxInput([
        { ...DIE }, // keeps the solve alive, no R″
        { x: 1.0, y: 1.0, w: 0.005, d: 0.005, power: 25, label: 'stray', contactResistance: 40 },
      ]),
    );
    expect(result.ok).toBe(true);
    expect(result.warnings.some((w) => w.code === 'LOAD_OUTSIDE_PLATE')).toBe(true);
    expect('contactSources' in result).toBe(false);
  });
});

describe('D-V4-1 peak junction temperature', () => {
  it('junctionTempPeak ≥ junctionTemp; strictly greater on a nonuniform footprint; R″-independent gap', () => {
    const R = 30; // K·mm²/W
    // R″ never touches the solve (D-E5-1), so the R″=30 and R″=0 runs share ONE T field ⇒ the same
    // TbasePeak and TbaseAvg over the die's cells. The die's 5×5-column footprint has a real
    // center-to-edge gradient, so the peak strictly exceeds the mean.
    const withR = runPlateSim(boxInput([{ ...DIE, contactResistance: R }])).contactSources![0];
    const zeroR = runPlateSim(boxInput([{ ...DIE, contactResistance: 0 }])).contactSources![0];
    expect(withR.junctionTempPeak).toBeGreaterThanOrEqual(withR.junctionTemp);
    expect(withR.junctionTempPeak).toBeGreaterThan(withR.junctionTemp);
    // R″=0 ⇒ junctionTemp = TbaseAvg (mean base) and junctionTempPeak = TbasePeak (peak base).
    expect(zeroR.junctionTemp).toBe(zeroR.TbaseAvg);
    expect(zeroR.junctionTempPeak).toBeGreaterThan(zeroR.TbaseAvg);
    // The stack ΔT is shared between peak and mean, so the peak−mean gap is R″-independent
    // (= TbasePeak − TbaseAvg, from the untouched field). Bit-neutral modulo FP re-association.
    expect(withR.junctionTempPeak - withR.junctionTemp).toBeCloseTo(
      zeroR.junctionTempPeak - zeroR.junctionTemp,
      9,
    );
  });

  it('all-excluded rect (ISOLATED_SOLID): junctionTempPeak is NaN, mirroring TbaseAvg/junctionTemp', () => {
    // The detached-island fixture: internalChannels wets the main plate's bores; the island shares
    // no wetted face, so a die placed entirely on it has every cell excluded (T = NaN) ⇒ n === 0.
    const result = runPlateSim({
      mesh: generateSamplePlateDetached(),
      voxelSize: 1e-3,
      material: COPPER,
      hCoolant: 5000,
      Tcoolant: 250,
      wettedMode: 'internalChannels',
      load: {
        sources: [
          { x: 0.01, y: 0.01, w: 0.04, d: 0.04, power: 200, label: 'main' }, // on the plate, keeps the solve alive
          { x: 0.066, y: 0.026, w: 0.008, d: 0.008, power: 50, label: 'island', contactResistance: 30 },
        ],
      },
    });
    expect(result.ok).toBe(true);
    expect(result.warnings.some((w) => w.code === 'ISOLATED_SOLID')).toBe(true);
    const island = result.contactSources?.find((c) => c.label === 'island');
    expect(island).toBeDefined();
    expect(Number.isNaN(island!.TbaseAvg)).toBe(true);
    expect(Number.isNaN(island!.junctionTemp)).toBe(true);
    expect(Number.isNaN(island!.junctionTempPeak)).toBe(true);
  });
});
