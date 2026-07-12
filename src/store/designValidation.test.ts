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
});
