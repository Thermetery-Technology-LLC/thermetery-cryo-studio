/**
 * Deterministic number → string formatting for ENGINE-authored strings (warning
 * messages, errors). Contract — output must not depend on the host locale.
 *
 * `Number.prototype.toLocaleString()` with no locale argument resolves the HOST
 * default: "1,000,000,000" on an en-US machine, "1.000.000.000" on a de-DE one.
 * Engine warning messages are byte-serialized into the golden fixtures
 * (`native/tests/fixtures/modules/**`, `expected/**`), so a host-locale-dependent
 * separator makes a committed fixture reproducible only on the machine that
 * froze it. Everything here is therefore pure string arithmetic — no `Intl`, no
 * `toLocale*` — so the bytes are identical on every host.
 *
 * The grouping is US (comma every three digits), which is what the presentation
 * boundary already pins on both sides of the mirror: `src/ui/units.ts` builds
 * its `Intl.NumberFormat('en-US', …)` and its native twin `groupInteger` in
 * `native/libs/app/src/units.cpp` inserts ','. `groupInteger` below is a 1:1
 * transliteration of that C++ helper (same expressions), so an engine-side
 * native twin, should one ever be needed, is a copy rather than a re-derivation.
 * Today the native engine does not need one: `native/libs/plate/src/voxelize.cpp`
 * emits code-only warning messages, and warning parity compares codes, never
 * message text (CLAUDE.md, "Warning parity").
 */

/**
 * Insert US thousands separators into a plain (unsigned) integer digit string.
 * Mirror of `groupInteger` in `native/libs/app/src/units.cpp`.
 */
function groupInteger(intDigits: string): string {
  if (intDigits.length <= 3) return intDigits === '' ? '0' : intDigits;
  const n = intDigits.length;
  const firstGroup = n % 3 === 0 ? 3 : n % 3;
  let out = intDigits.slice(0, firstGroup);
  for (let pos = firstGroup; pos < n; pos += 3) {
    out += `,${intDigits.slice(pos, pos + 3)}`;
  }
  return out;
}
/**
 * Format an integer count (cell counts, voxel counts) with US thousands
 * separators, identically on every host: `1000000000` → `"1,000,000,000"`.
 *
 * Defined for finite integers within the plain-decimal range of `String(n)`,
 * which is every count the engine produces (all are bounded by
 * `MAX_STRUCTURAL_CELLS` = 2^31 − 1). Anything else — non-finite, or large
 * enough that `String` switches to exponential notation — falls back to
 * `String(n)` ungrouped rather than emitting a malformed group.
 */
export function formatCount(n: number): string {
  const negative = n < 0;
  const intDigits = String(Math.abs(Math.trunc(n)));
  if (!/^[0-9]+$/.test(intDigits)) return String(n);
  const grouped = groupInteger(intDigits);
  return negative ? `-${grouped}` : grouped;
}

/** Drop the trailing zeros of a fractional part, and the '.' if nothing survives it — the
 *  no-'#'-flag behaviour of C's `%g`. Leaves integer-only strings alone. */
function stripTrailingFractionZeros(s: string): string {
  if (!s.includes('.')) return s;
  return s.replace(/0+$/, '').replace(/\.$/, '');
}

/**
 * C's `%.<precision>g`, exactly — for engine-authored strings that must byte-match a native
 * `std::snprintf` twin.
 *
 * E12γ: `src/engine/coupled/poolMapping.ts` builds the JET_FLOW_FROM_CYCLE disclosure with the
 * same conversions its native twin uses (`coupled.cpp`, `"...%.6g...%.4g..."`), and the two
 * products' reports of the SAME resolved numbers have to read identically. Nothing in JS does
 * this: `toPrecision` switches to exponential at a different threshold (exponent < −6 rather than
 * C's < −4), keeps trailing zeros that `%g` drops, and writes a one-digit exponent (`e-8`) where C
 * writes two (`e-08`).
 *
 * THE RULE, transcribed from C99 7.21.6.1: let P be the precision (0 ⇒ 1) and X the base-10
 * exponent of the value rounded to P significant digits. If −4 ≤ X < P the conversion is `%f`
 * with P−1−X fraction digits; otherwise it is `%e` with P−1 fraction digits and a ≥2-digit
 * exponent. Either way the trailing zeros of the fraction are removed, and the '.' with them.
 *
 * TIE ROUNDING is one of two things that are not bit-for-bit guaranteed: ECMAScript rounds a
 * decimal tie AWAY from zero, the C runtime rounds the exactly-representable tie to even. A tie
 * requires the binary double to sit exactly on a decimal half-way point at the requested
 * precision, which no solver-derived quantity here does; the pinned realized values are compared
 * as NUMBERS on both sides (`±2 %` bands) and as TEXT only against this function's own contract.
 *
 * SIGNED ZERO is the other, and it is OUT OF CONTRACT rather than handled (E12γ review, lens 2
 * §3.4): `value === 0` is true for `-0`, so `formatG(-0, p)` returns `'0'` where C prints `-0`.
 * That divergence has no row in the differential table and is deliberately not fixed: all six
 * quantities this function formats for the disclosure (Q, mdot, x_in, CR, rhoF, U_n) are strictly
 * positive by construction, so the case is unreachable today. This is a narrowing of the claim,
 * not a defect: `formatG` is C's `%g` on the DOMAIN IT IS USED ON, not on every double. Anyone
 * reusing it outside that domain owes the `-0` row first.
 *
 * THE ORACLE IS NOT glibc, whatever the differential table's older comments said (E12γ review,
 * lens 2 §3.3). The 83 rows were produced by w64devkit's mingw-w64 GCC against msvcrt's printf —
 * there is no glibc on this box — and that is the STRONGER oracle, not a weaker one: the native
 * twin `coupled.cpp` is built with the same toolchain, so `std::snprintf` there resolves to the
 * very implementation that generated the table. (Two-digit exponents in the output confirm
 * mingw's ANSI stdio is active rather than the legacy three-digit msvcrt form, so the table is
 * also portable to real glibc.)
 */
export function formatG(value: number, precision: number): string {
  if (Number.isNaN(value)) return 'nan';
  if (!Number.isFinite(value)) return value > 0 ? 'inf' : '-inf';
  const p = precision < 1 ? 1 : Math.trunc(precision);
  if (value === 0) return '0';
  const e = value.toExponential(p - 1);
  const at = e.indexOf('e');
  const exponent = Number(e.slice(at + 1));
  if (exponent < -4 || exponent >= p) {
    const mantissa = stripTrailingFractionZeros(e.slice(0, at));
    const sign = exponent < 0 ? '-' : '+';
    return `${mantissa}e${sign}${String(Math.abs(exponent)).padStart(2, '0')}`;
  }
  return stripTrailingFractionZeros(value.toFixed(p - 1 - exponent));
}
