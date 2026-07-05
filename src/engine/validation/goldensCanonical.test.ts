/**
 * M10.1 — canonicalizer unit tests (design §1.2). Pins the byte-critical rules
 * the whole ledger stands on: recursive key sort, typed-array → number array,
 * undefined-key drop, NaN→null inside typed arrays, non-finite scalar rejection,
 * and the LF + trailing-newline + indent policy.
 */
import { describe, expect, it } from 'vitest';
import { canonicalize, canonicalStringify } from './goldens';

describe('canonicalize', () => {
  it('sorts object keys recursively', () => {
    const out = canonicalize({ b: 1, a: { d: 2, c: 3 } });
    expect(JSON.stringify(out)).toBe('{"a":{"c":3,"d":2},"b":1}');
  });

  it('converts typed arrays to plain number arrays', () => {
    const out = canonicalize({ f64: new Float64Array([1.5, 2.25]), i32: new Int32Array([-1, 7]) });
    expect(out).toEqual({ f64: [1.5, 2.25], i32: [-1, 7] });
  });

  it('drops undefined-valued keys but keeps null', () => {
    const out = canonicalize({ a: undefined, b: null, c: 1 });
    expect(out).toEqual({ b: null, c: 1 });
  });

  it('encodes NaN inside a typed array as null (void-voxel contract)', () => {
    const out = canonicalize({ T: new Float32Array([300, NaN, 250]) });
    expect(out).toEqual({ T: [300, null, 250] });
  });

  it('rejects a non-finite SCALAR (never contractually NaN)', () => {
    expect(() => canonicalize({ x: NaN })).toThrow(/non-finite/);
    expect(() => canonicalize({ x: Infinity })).toThrow(/non-finite/);
  });

  it('rejects unsupported value types', () => {
    expect(() => canonicalize({ f: () => 0 })).toThrow(/unsupported/);
    expect(() => canonicalize({ b: 1n })).toThrow(/unsupported/);
  });
});

describe('canonicalStringify', () => {
  it('2-space indent for cases, trailing LF newline', () => {
    const s = canonicalStringify({ b: 1, a: 2 }, 2);
    expect(s).toBe('{\n  "a": 2,\n  "b": 1\n}\n');
  });

  it('no indent for expected, trailing LF newline', () => {
    const s = canonicalStringify({ b: 1, a: 2 }, 0);
    expect(s).toBe('{"a":2,"b":1}\n');
  });

  it('never emits CRLF', () => {
    const s = canonicalStringify({ nested: { arr: [1, 2, 3] } }, 2);
    expect(s.includes('\r')).toBe(false);
  });
});
