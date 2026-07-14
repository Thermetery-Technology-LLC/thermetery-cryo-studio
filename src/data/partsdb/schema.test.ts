/**
 * Parts-DB schema validator tests. Pure — no CoolProp, no engine runtime, no
 * real manufacturer data (all fixtures are synthetic per the legality posture).
 */
import { describe, expect, it } from 'vitest';
import type { PartRecord, Provenance } from './schema';
import { isPartRecord, validatePartRecord } from './schema';

const goodProvenance: Provenance = {
  sourceUrl: 'https://example.invalid/datasheet',
  datasheetTitle: 'Synthetic Example Datasheet',
  retrievedAt: '2026-07-04',
  license: 'freely published datasheet; facts hand-compiled per Feist',
  confidence: 'datasheet',
};

const validCompressor: PartRecord = {
  id: 'synthetic-comp-1',
  category: 'compressor',
  manufacturer: 'ExampleCo',
  model: 'GENERIC-100',
  params: {
    displacement: 1.0e-5,
    speed: 50,
    etaVolumetric: 0.85,
    etaIsentropic: 0.7,
    heatLossFraction: 0.1,
    internalVolume: 2.0e-4,
  },
  provenance: goodProvenance,
};

describe('validatePartRecord — valid records', () => {
  it('accepts a valid compressor record', () => {
    const res = validatePartRecord(validCompressor);
    expect(res.ok).toBe(true);
    expect(res.errors).toEqual([]);
  });

  it('accepts a valid condenser record (UA-based, optional operating point)', () => {
    const rec: PartRecord = {
      id: 'synthetic-cond-1',
      category: 'condenser',
      params: { UA: 120, subcooling: 3, internalVolume: 5e-4 },
      provenance: goodProvenance,
    };
    expect(validatePartRecord(rec).ok).toBe(true);
  });

  it('accepts Infinity for condenser mediumFlowCapacity (fixed-T reservoir)', () => {
    const rec: PartRecord = {
      id: 'synthetic-cond-2',
      category: 'condenser',
      params: { UA: 120, mediumFlowCapacity: Infinity },
      provenance: goodProvenance,
    };
    expect(validatePartRecord(rec).ok).toBe(true);
  });

  it('accepts a valid captube record (geometry)', () => {
    const rec: PartRecord = {
      id: 'synthetic-captube-1',
      category: 'captube',
      params: { diameter: 0.0008, length: 1.2 },
      provenance: goodProvenance,
    };
    expect(validatePartRecord(rec).ok).toBe(true);
  });

  it('accepts a valid coldplate record (internalVolume required)', () => {
    const rec: PartRecord = {
      id: 'synthetic-plate-1',
      category: 'coldplate',
      params: { internalVolume: 3e-5, hCoolant: 5000 },
      provenance: goodProvenance,
    };
    expect(validatePartRecord(rec).ok).toBe(true);
  });

  it('isPartRecord type-guards a valid record', () => {
    expect(isPartRecord(validCompressor)).toBe(true);
    expect(isPartRecord({ nope: true })).toBe(false);
  });
});

describe('validatePartRecord — wrong-category params fail', () => {
  it('rejects a record whose category is compressor but params are condenser-shaped', () => {
    const rec = {
      id: 'mismatch-1',
      category: 'compressor',
      // condenser-shaped params: missing all required compressor fields
      params: { UA: 120, subcooling: 3 },
      provenance: goodProvenance,
    };
    const res = validatePartRecord(rec);
    expect(res.ok).toBe(false);
    // The compressor-required fields are all flagged missing.
    const paths = res.errors.map((e) => e.path);
    expect(paths).toContain('params.displacement');
    expect(paths).toContain('params.etaIsentropic');
    expect(res.errors.every((e) => e.code === 'MISSING')).toBe(true);
  });

  it('rejects a captube record given coldplate-shaped params', () => {
    const rec = {
      id: 'mismatch-2',
      category: 'captube',
      params: { internalVolume: 3e-5 }, // missing diameter + length
      provenance: goodProvenance,
    };
    const res = validatePartRecord(rec);
    expect(res.ok).toBe(false);
    const paths = res.errors.map((e) => e.path);
    expect(paths).toContain('params.diameter');
    expect(paths).toContain('params.length');
  });

  it('rejects an unknown category', () => {
    const rec = {
      id: 'bad-cat',
      category: 'flux-capacitor',
      params: {},
      provenance: goodProvenance,
    };
    const res = validatePartRecord(rec);
    expect(res.ok).toBe(false);
    expect(res.errors.some((e) => e.code === 'UNKNOWN_CATEGORY')).toBe(true);
  });
});

describe('validatePartRecord — missing provenance fails', () => {
  it('rejects a record with no provenance', () => {
    const { provenance: _omit, ...rest } = validCompressor;
    void _omit;
    const res = validatePartRecord(rest);
    expect(res.ok).toBe(false);
    expect(res.errors.some((e) => e.path === 'provenance' && e.code === 'MISSING')).toBe(true);
  });

  it('rejects provenance missing sourceUrl', () => {
    const { sourceUrl: _omit, ...prov } = goodProvenance;
    void _omit;
    const rec = { ...validCompressor, provenance: prov };
    const res = validatePartRecord(rec);
    expect(res.ok).toBe(false);
    expect(res.errors.some((e) => e.path === 'provenance.sourceUrl' && e.code === 'MISSING')).toBe(true);
  });

  it('rejects provenance with an empty license string', () => {
    const rec = { ...validCompressor, provenance: { ...goodProvenance, license: '   ' } };
    const res = validatePartRecord(rec);
    expect(res.ok).toBe(false);
    expect(res.errors.some((e) => e.path === 'provenance.license' && e.code === 'EMPTY_STRING')).toBe(true);
  });

  it('rejects an out-of-range confidence value', () => {
    const rec = { ...validCompressor, provenance: { ...goodProvenance, confidence: 'guess' } };
    const res = validatePartRecord(rec);
    expect(res.ok).toBe(false);
    expect(res.errors.some((e) => e.path === 'provenance.confidence' && e.code === 'OUT_OF_RANGE')).toBe(true);
  });
});

describe('validatePartRecord — NaN / non-finite params fail', () => {
  it('rejects NaN in a required numeric param', () => {
    const rec = {
      ...validCompressor,
      params: { ...validCompressor.params, displacement: NaN },
    };
    const res = validatePartRecord(rec);
    expect(res.ok).toBe(false);
    expect(res.errors.some((e) => e.path === 'params.displacement' && e.code === 'NOT_FINITE')).toBe(true);
  });

  it('rejects Infinity in a param that must be finite (UA)', () => {
    const rec = {
      id: 'inf-ua',
      category: 'condenser' as const,
      params: { UA: Infinity },
      provenance: goodProvenance,
    };
    const res = validatePartRecord(rec);
    expect(res.ok).toBe(false);
    expect(res.errors.some((e) => e.path === 'params.UA' && e.code === 'NOT_FINITE')).toBe(true);
  });

  it('rejects NaN in an optional param when it is present', () => {
    const rec = {
      ...validCompressor,
      params: { ...validCompressor.params, internalVolume: NaN },
    };
    const res = validatePartRecord(rec);
    expect(res.ok).toBe(false);
    expect(res.errors.some((e) => e.path === 'params.internalVolume' && e.code === 'NOT_FINITE')).toBe(true);
  });

  it('rejects a non-positive dimension', () => {
    const rec = {
      id: 'zero-dia',
      category: 'captube' as const,
      params: { diameter: 0, length: 1.2 },
      provenance: goodProvenance,
    };
    const res = validatePartRecord(rec);
    expect(res.ok).toBe(false);
    expect(res.errors.some((e) => e.path === 'params.diameter' && e.code === 'OUT_OF_RANGE')).toBe(true);
  });

  it('rejects a wrong-typed numeric param', () => {
    const rec = {
      ...validCompressor,
      params: { ...validCompressor.params, speed: '50' },
    };
    const res = validatePartRecord(rec);
    expect(res.ok).toBe(false);
    expect(res.errors.some((e) => e.path === 'params.speed' && e.code === 'WRONG_TYPE')).toBe(true);
  });
});

describe('validatePartRecord — efficiency bounds (0..1]', () => {
  it('rejects etaIsentropic > 1 (was previously accepted)', () => {
    const rec = {
      ...validCompressor,
      params: { ...validCompressor.params, etaIsentropic: 2.0 },
    };
    const res = validatePartRecord(rec);
    expect(res.ok).toBe(false);
    expect(res.errors.some((e) => e.path === 'params.etaIsentropic' && e.code === 'OUT_OF_RANGE')).toBe(true);
  });

  it('rejects etaVolumetric > 1', () => {
    const rec = {
      ...validCompressor,
      params: { ...validCompressor.params, etaVolumetric: 1.5 },
    };
    const res = validatePartRecord(rec);
    expect(res.ok).toBe(false);
    expect(res.errors.some((e) => e.path === 'params.etaVolumetric' && e.code === 'OUT_OF_RANGE')).toBe(true);
  });

  it('accepts efficiencies exactly at 1 (upper bound is inclusive)', () => {
    const rec = {
      ...validCompressor,
      params: { ...validCompressor.params, etaVolumetric: 1, etaIsentropic: 1 },
    };
    expect(validatePartRecord(rec).ok).toBe(true);
  });
});
