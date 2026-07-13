import { describe, expect, it } from 'vitest';

import { formatNumberFieldValue, resolveNumberFieldBlur } from './numberFieldModel';

describe('Plate Lab number-field model', () => {
  it.each([
    [12.34, 3, '12.34'],
    [-0, 3, '0'],
    [Number.NaN, 2, ''],
    [Number.POSITIVE_INFINITY, 2, ''],
    [Number.NEGATIVE_INFINITY, 2, ''],
    [-1.25, 1, '-1.3'],
    [-0.5, 0, '-1'],
    [-0.05, 1, '-0.1'],
    [1.125, 2, '1.13'],
    [1.375, 2, '1.38'],
    [2.675, 2, '2.67'],
    [1.005, 2, '1'],
    [1e-7, 3, '0'],
    [1e21, 2, '1e+21'],
  ])('formats %s at %i digits as %s', (value, digits, expected) => {
    expect(formatNumberFieldValue(value as number, digits as number)).toBe(expected);
  });

  it('distinguishes untouched, invalid, and alternate-spelling commits', () => {
    const rules = { digits: 2 };
    expect(resolveNumberFieldBlur('1', 1, rules)).toEqual({ kind: 'unchanged' });
    for (const raw of ['1.00', '01', '1e0']) {
      expect(resolveNumberFieldBlur(raw, 1, rules)).toEqual({ kind: 'commit', value: 1 });
    }
    for (const raw of ['', '-', '.', 'e', 'NaN', 'Infinity', '1e309']) {
      expect(resolveNumberFieldBlur(raw, 1, rules)).toEqual({ kind: 'invalid' });
    }
    expect(resolveNumberFieldBlur('  1.25junk', 1, rules)).toEqual({
      kind: 'commit',
      value: 1.25,
    });
    expect(resolveNumberFieldBlur('1e', 2, rules)).toEqual({ kind: 'commit', value: 1 });
    expect(resolveNumberFieldBlur('0x10', 2, rules)).toEqual({ kind: 'commit', value: 0 });
  });

  it('clamps in min-then-max order and still commits a numerically unchanged value', () => {
    const rules = { digits: 2, min: 0, max: 10 };
    expect(resolveNumberFieldBlur('-2', 5, rules)).toEqual({ kind: 'commit', value: 0 });
    expect(resolveNumberFieldBlur('7', 5, rules)).toEqual({ kind: 'commit', value: 7 });
    expect(resolveNumberFieldBlur('12', 5, rules)).toEqual({ kind: 'commit', value: 10 });
    expect(resolveNumberFieldBlur('-1', 0, rules)).toEqual({ kind: 'commit', value: 0 });
  });

  it('preserves JavaScript signed-zero behavior', () => {
    const clamped = resolveNumberFieldBlur('-0', 1, { digits: 2, min: 0, max: 10 });
    expect(clamped.kind).toBe('commit');
    if (clamped.kind === 'commit') expect(Object.is(clamped.value, 0)).toBe(true);

    const retained = resolveNumberFieldBlur('-0', 1, { digits: 2, min: -150, max: 150 });
    expect(retained.kind).toBe('commit');
    if (retained.kind === 'commit') expect(Object.is(retained.value, -0)).toBe(true);
  });

  it('compares against the latest value and accepts finite underflow', () => {
    expect(resolveNumberFieldBlur('2', 3, { digits: 2 })).toEqual({ kind: 'commit', value: 2 });
    expect(resolveNumberFieldBlur('3', 3, { digits: 2 })).toEqual({ kind: 'unchanged' });
    expect(resolveNumberFieldBlur('', Number.NaN, { digits: 2 })).toEqual({ kind: 'unchanged' });
    expect(resolveNumberFieldBlur('1', Number.NaN, { digits: 2 })).toEqual({
      kind: 'commit',
      value: 1,
    });
    expect(resolveNumberFieldBlur('1e-9999', 1, { digits: 2 })).toEqual({
      kind: 'commit',
      value: 0,
    });
  });
});
