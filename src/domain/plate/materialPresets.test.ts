import { describe, expect, it } from 'vitest';

import {
  PLATE_MATERIAL_PRESETS,
  plateMaterialForKind,
  plateMaterialKind,
} from './materialPresets';

describe('plate material presets', () => {
  it('pins the mirrored material names and conductivities', () => {
    expect(PLATE_MATERIAL_PRESETS).toEqual({
      copper: { name: 'Copper', k: 390 },
      aluminum: { name: 'Aluminum 6061', k: 167 },
    });
  });

  it('requires both name and conductivity to identify a preset', () => {
    expect(plateMaterialKind({ name: 'Copper', k: 390 })).toBe('copper');
    expect(plateMaterialKind({ name: 'Aluminum 6061', k: 167 })).toBe('aluminum');
    expect(plateMaterialKind({ name: 'Copper', k: 391 })).toBe('custom');
    expect(plateMaterialKind({ name: 'Custom', k: 390 })).toBe('custom');
  });

  it('returns fresh preset values and preserves conductivity when switching to custom', () => {
    const copper = plateMaterialForKind('copper', 12);
    expect(copper).toEqual({ name: 'Copper', k: 390 });
    expect(copper).not.toBe(PLATE_MATERIAL_PRESETS.copper);
    expect(plateMaterialForKind('aluminum', 12)).toEqual({ name: 'Aluminum 6061', k: 167 });
    expect(plateMaterialForKind('custom', 222.5)).toEqual({ name: 'Custom', k: 222.5 });
  });
});
