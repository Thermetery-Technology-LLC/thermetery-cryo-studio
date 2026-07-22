import { describe, expect, it } from 'vitest';

import { readDesignVersion, sanitizePersistedPlate } from './designValidation';

describe('design-file validation parity', () => {
  it('mirrors native version defaults and numeric truncation', () => {
    expect(readDesignVersion(undefined)).toBe(1);
    expect(readDesignVersion('5')).toBe(1);
    expect(readDesignVersion(null)).toBe(1);
    expect(readDesignVersion(5.9)).toBe(5);
    expect(readDesignVersion(4294967297)).toBe(4294967297);
  });

  it('defaults missing material and heat-source fields like native JSON adapters', () => {
    expect(
      sanitizePersistedPlate({
        material: {},
        load: { sources: [{ futureSourceField: 'preserved' }] },
      }),
    ).toEqual({
      material: { name: '', k: 0 },
      floodVaporH: 0,
      load: {
        sources: [
          {
            futureSourceField: 'preserved',
            x: 0,
            y: 0,
            w: 0,
            d: 0,
            power: 0,
          },
        ],
      },
    });
  });

  it('defaults a missing sources key to an empty list while preserving extensions', () => {
    expect(sanitizePersistedPlate({ load: { futureLoadPolicy: 'preserved' } }).load).toEqual({
      futureLoadPolicy: 'preserved',
      sources: [],
    });
  });

  it('ignores fields with present malformed modeled values', () => {
    const patch = sanitizePersistedPlate({
      material: { name: 7 },
      load: { sources: [{ x: 'left' }] },
    });
    expect(patch.material).toBeUndefined();
    expect(patch.load).toBeUndefined();
    expect(patch.floodVaporH).toBe(0);
  });

  it('E9 (D-E9-6): adopts finite material density/cp; null ⇒ absent (native readOpt spelling)', () => {
    const full = sanitizePersistedPlate({
      material: { name: 'Copper', k: 390, density: 8960, cp: 385 },
    });
    expect(full.material).toEqual({ name: 'Copper', k: 390, density: 8960, cp: 385 });

    // JSON null is the native readOpt spelling of absent — the key must NOT survive (an
    // `undefined`-valued key would still change `in` checks; present-IFF discipline).
    const nulled = sanitizePersistedPlate({
      material: { name: 'Copper', k: 390, density: null, cp: 385 },
    });
    expect(nulled.material).toEqual({ name: 'Copper', k: 390, cp: 385 });
    expect('density' in nulled.material!).toBe(false);

    // Absent stays absent — pre-E9 materials sanitize byte-identically.
    const legacy = sanitizePersistedPlate({ material: { name: 'Copper', k: 390 } });
    expect(legacy.material).toEqual({ name: 'Copper', k: 390 });
    expect('density' in legacy.material!).toBe(false);
    expect('cp' in legacy.material!).toBe(false);
  });

  it('E9 (D-E9-6): present malformed density/cp rejects the whole material (native from_json throw mirror)', () => {
    expect(
      sanitizePersistedPlate({ material: { name: 'Copper', k: 390, density: 'heavy' } }).material,
    ).toBeUndefined();
    expect(
      sanitizePersistedPlate({ material: { name: 'Copper', k: 390, cp: Number.NaN } }).material,
    ).toBeUndefined();
  });
});
