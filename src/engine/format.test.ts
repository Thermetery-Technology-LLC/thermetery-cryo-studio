/**
 * `formatCount` is the locale-independence gate for engine-authored strings.
 * The literals below are the whole point: they are asserted as exact bytes, so
 * a regression to `toLocaleString()` (host default) fails this suite on any
 * machine whose locale groups with '.' or ' ' — which is exactly the class of
 * bug that made `native/tests/fixtures/modules/voxelize/voxelize-oversized-grid.json`
 * reproducible only on the machine that froze it.
 */
import { describe, expect, it } from 'vitest';
import { formatCount, formatG } from './format';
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

// --- E12γ: formatG, pinned DIFFERENTIALLY against the native twin's own printf -----------------
// E12γ review, lens 2 §3.3: this header used to call the reference "glibc's own printf". It is
// not glibc — there is no glibc on this box. The rows were produced by w64devkit's mingw-w64 GCC
// against msvcrt's printf, which is the SAME conversion `coupled.cpp`'s std::snprintf resolves to,
// because the native twin is built with that toolchain. Naming it correctly makes the pin
// stronger, not weaker: it is a pin against the actual twin rather than against a standard's
// second implementation.
//
// Every row below was produced by running C's printf over that exact double
// (scratchpad/g2-gfmt.c, `printf("%.17g|%.6g|%.4g")`) and freezing the output. That is the point:
// formatG exists so the JET_FLOW_FROM_CYCLE disclosure reads identically in both products, and
// the only oracle that settles "identically" is the conversion the native twin actually calls —
// not a reading of C99, and emphatically not `toPrecision`, which switches to exponential at a
// different threshold, keeps trailing zeros and writes a one-digit exponent.
//
// The first rows are the realized E12γ operating point (the disclosure's own numbers: Q, mdot,
// rhoF, U_n) and the structural edges — the %e/%f switch at BOTH ends, 9.9999e-5 whose rounding
// moves it across the low switch, the carry that turns 999999.5 into 1e+06, three-digit
// exponents, negatives and zero. The remaining 60 are pseudorandom over 1e−12 … 1e+12.
const G_CASES: ReadonlyArray<readonly [number, string, string]> = [
  [7.2553399999999996e-8, '7.25534e-08', '7.255e-08'],
  [8.4457599999999996e-5, '8.44576e-05', '8.446e-05'],
  [610.30499999999995, '610.305', '610.3'],
  [0.57738699999999998, '0.577387', '0.5774'],
  [1, '1', '1'],
  [2.5, '2.5', '2.5'],
  [0, '0', '0'],
  [0.0001, '0.0001', '0.0001'],
  [9.9999000000000003e-5, '9.9999e-05', '0.0001'],
  [0.000123456789, '0.000123457', '0.0001235'],
  [123456.789, '123457', '1.235e+05'],
  [1234567.8899999999, '1.23457e+06', '1.235e+06'],
  [999999.5, '1e+06', '1e+06'],
  [1000000, '1e+06', '1e+06'],
  [1e100, '1e+100', '1e+100'],
  [1e-100, '1e-100', '1e-100'],
  [-7.2553399999999996e-8, '-7.25534e-08', '-7.255e-08'],
  [-610.30499999999995, '-610.305', '-610.3'],
  [0.10000000000000001, '0.1', '0.1'],
  [100, '100', '100'],
  [1.0000000000000001e-5, '1e-05', '1e-05'],
  [3, '3', '3'],
  [1.4999999999999999e-7, '1.5e-07', '1.5e-07'],
  [740.27913554027919, '740.279', '740.3'],
  [7911033190911.0332, '7.91103e+12', '7.911e+12'],
  [9.3502820973502818e-7, '9.35028e-07', '9.35e-07'],
  [0.024983967174983968, '0.024984', '0.02498'],
  [5191974.3021919746, '5.19197e+06', '5.192e+06'],
  [7161.8958971618958, '7161.9', '7162'],
  [440065.54934006557, '440066', '4.401e+05'],
  [4.4874598274874592e-12, '4.48746e-12', '4.487e-12'],
  [1.7216655227216655, '1.72167', '1.722'],
  [7.4353128914353135e-5, '7.43531e-05', '7.435e-05'],
  [24163.947564163947, '24163.9', '2.416e+04'],
  [881037366281.03735, '8.81037e+11', '8.81e+11'],
  [1.6264047616264049e-10, '1.6264e-10', '1.626e-10'],
  [9662.5780566625781, '9662.58', '9663'],
  [0.00064148517334148528, '0.000641485', '0.0006415'],
  [0.00048523830708523835, '0.000485238', '0.0004852'],
  [0.076858322206858315, '0.0768583', '0.07686'],
  [32647438472.647438, '3.26474e+10', '3.265e+10'],
  [9287366571.2873669, '9.28737e+09', '9.287e+09'],
  [800102.33450010233, '800102', '8.001e+05'],
  [9.0201695850201702e-10, '9.02017e-10', '9.02e-10'],
  [2.2596650032596653e-5, '2.25967e-05', '2.26e-05'],
  [2.2072513792072518e-9, '2.20725e-09', '2.207e-09'],
  [389380889189.38092, '3.89381e+11', '3.894e+11'],
  [586176728086.17676, '5.86177e+11', '5.862e+11'],
  [3.3192674133192676e-10, '3.31927e-10', '3.319e-10'],
  [80.837953730837953, '80.838', '80.84'],
  [8.8658223928658231e-9, '8.86582e-09', '8.866e-09'],
  [2645689.6736456896, '2.64569e+06', '2.646e+06'],
  [290684919890.68494, '2.90685e+11', '2.907e+11'],
  [329992538.72999257, '3.29993e+08', '3.3e+08'],
  [0.0098372522798372518, '0.00983725', '0.009837'],
  [493557899.89355791, '4.93558e+08', '4.936e+08'],
  [7.008878086008878e-6, '7.00888e-06', '7.009e-06'],
  [7323280.7653232804, '7.32328e+06', '7.323e+06'],
  [57833956.227833964, '5.7834e+07', '5.783e+07'],
  [2.4730710324730714e-12, '2.47307e-12', '2.473e-12'],
  [6682275690682.2754, '6.68228e+12', '6.682e+12'],
  [3529582707529.583, '3.52958e+12', '3.53e+12'],
  [917073.22231707326, '917073', '9.171e+05'],
  [0.0030480165120480166, '0.00304802', '0.003048'],
  [6737.2456747372453, '6737.25', '6737'],
  [0.76200179206200191, '0.762002', '0.762'],
  [393877514193.8775, '3.93878e+11', '3.939e+11'],
  [823116581.92311656, '8.23117e+08', '8.231e+08'],
  [0.00031480046491480046, '0.0003148', '0.0003148'],
  [7.9841811229841816e-5, '7.98418e-05', '7.984e-05'],
  [259560933559.56094, '2.59561e+11', '2.596e+11'],
  [9.7714075867714083, '9.77141', '9.771'],
  [0.039039681639039682, '0.0390397', '0.03904'],
  [9126193347.126194, '9.12619e+09', '9.126e+09'],
  [8.50545942250546e-10, '8.50546e-10', '8.505e-10'],
  [132.93599143293599, '132.936', '132.9'],
  [7.230037327230038e-5, '7.23004e-05', '7.23e-05'],
  [0.02102578292102578, '0.0210258', '0.02103'],
  [0.98911198808911205, '0.989112', '0.9891'],
  [82.184381902184384, '82.1844', '82.18'],
  [29520197.489520196, '2.95202e+07', '2.952e+07'],
  [5.1848584881848576e-6, '5.18486e-06', '5.185e-06'],
  [0.00058825522948825531, '0.000588255', '0.0005883'],
];

describe('formatG — C %g, for messages with a native snprintf twin', () => {
  it('reproduces the native twin’s printf on all 83 differential rows, at BOTH precisions', () => {
    for (const [v, g6, g4] of G_CASES) {
      expect([v, formatG(v, 6)]).toStrictEqual([v, g6]);
      expect([v, formatG(v, 4)]).toStrictEqual([v, g4]);
    }
  });

  it('switches to %e exactly where C does — exponent < -4 or >= precision, not toPrecision’s -6', () => {
    // The boundary in both directions, at P = 6. These four rows are the whole reason this
    // function exists rather than a `toPrecision(6)` call.
    expect(formatG(0.0001, 6)).toBe('0.0001'); // X = -4 ⇒ fixed
    expect(formatG(0.00001, 6)).toBe('1e-05'); // X = -5 ⇒ exponential (toPrecision would say 0.0000100000)
    expect(formatG(123456, 6)).toBe('123456'); // X = 5 < 6 ⇒ fixed
    expect(formatG(1234567, 6)).toBe('1.23457e+06'); // X = 6 ⇒ exponential
    expect((0.00001).toPrecision(6)).toBe('0.0000100000'); // …the oracle that would have been wrong
  });

  it('strips the trailing zeros %g drops, and pads the exponent to two digits', () => {
    expect(formatG(1.5, 6)).toBe('1.5'); // not '1.50000'
    expect(formatG(2, 6)).toBe('2'); // not '2.00000'
    expect(formatG(1.5e-7, 6)).toBe('1.5e-07'); // not '1.500000e-7'
    expect((1.5e-7).toExponential(5)).toBe('1.50000e-7'); // …again, the oracle that would be wrong
    expect(formatG(1e-100, 6)).toBe('1e-100'); // three digits are NOT padded to four
  });

  it('is total: zero, negatives and non-finites all produce printf spellings', () => {
    expect(formatG(0, 6)).toBe('0');
    expect(formatG(-0.5, 4)).toBe('-0.5');
    expect(formatG(Number.NaN, 6)).toBe('nan');
    expect(formatG(Number.POSITIVE_INFINITY, 6)).toBe('inf');
    expect(formatG(Number.NEGATIVE_INFINITY, 6)).toBe('-inf');
    // Precision 0 means 1 in C, and negative precision cannot be expressed by the format string.
    expect(formatG(1234, 0)).toBe('1e+03');
  });
});
