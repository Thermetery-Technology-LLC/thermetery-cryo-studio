/**
 * `formatCount` is the locale-independence gate for engine-authored strings.
 * The literals below are the whole point: they are asserted as exact bytes, so
 * a regression to `toLocaleString()` (host default) fails this suite on any
 * machine whose locale groups with '.' or ' ' — which is exactly the class of
 * bug that made `native/tests/fixtures/modules/voxelize/voxelize-oversized-grid.json`
 * reproducible only on the machine that froze it.
 */
import { describe, expect, it } from 'vitest';
import { formatCount } from './format';
import { MAX_SOLID_CELLS, MAX_STRUCTURAL_CELLS, MAX_TOTAL_CELLS } from './plate/voxelize';

describe('formatCount', () => {
  it('groups in threes with US commas', () => {
    expect(formatCount(0)).toBe('0');
    expect(formatCount(1)).toBe('1');
    expect(formatCount(999)).toBe('999');
    expect(formatCount(1_000)).toBe('1,000');
    expect(formatCount(12_345)).toBe('12,345');
    expect(formatCount(123_456)).toBe('123,456');
    expect(formatCount(1_234_567)).toBe('1,234,567');
    expect(formatCount(1_000_000_000)).toBe('1,000,000,000');
  });

  it('formats the engine cell-count constants embedded in warning messages', () => {
    expect(formatCount(MAX_TOTAL_CELLS)).toBe('2,500,000');
    expect(formatCount(MAX_SOLID_CELLS)).toBe('600,000');
    expect(formatCount(MAX_STRUCTURAL_CELLS)).toBe('2,147,483,647');
  });

  it('matches the en-US grouping src/ui/units.ts and its native twin pin', () => {
    // Pinned as BYTES, not compared against toLocaleString('en-US'): on a Node built
    // --without-intl the oracle degrades to String(n) and this case would fail while
    // formatCount is correct — reintroducing exactly the host dependence being removed.
    const cases: ReadonlyArray<readonly [number, string]> = [
      [0, '0'],
      [7, '7'],
      [42, '42'],
      [999, '999'],
      [1_000, '1,000'],
      [65_536, '65,536'],
      [729_000, '729,000'],
      [2_147_483_647, '2,147,483,647'],
    ];
    for (const [n, want] of cases) expect(formatCount(n)).toBe(want);
  });

  it('is independent of the host locale (no Intl / toLocale* in the implementation)', () => {
    // A de-DE host default would render '1.000.000.000'; formatCount never does.
    expect(formatCount(1_000_000_000)).not.toContain('.');
    expect(formatCount(1_000_000_000)).not.toContain(' ');
  });

  it('falls back to String(n) rather than emitting malformed groups', () => {
    expect(formatCount(Number.NaN)).toBe('NaN');
    expect(formatCount(Number.POSITIVE_INFINITY)).toBe('Infinity');
    expect(formatCount(-1_234)).toBe('-1,234');
  });
});
