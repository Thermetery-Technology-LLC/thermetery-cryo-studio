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
