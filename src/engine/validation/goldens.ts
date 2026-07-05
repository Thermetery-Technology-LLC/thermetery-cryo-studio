/**
 * Golden-fixture canonicalizer (M10.1 validation ledger, design §1.2).
 *
 * ONE implementation, shared by the Node generator (`scripts/generate-goldens.mjs`
 * via `scripts/lib/loadEngine.mjs`) and the vitest byte-gate (`goldens.test.ts`),
 * so the committed fixtures are byte-identical no matter which side wrote or
 * checked them.
 *
 * Canonicalization rules (design §1.2):
 *  - Typed arrays (any ArrayBuffer view) → plain number arrays via `Array.from`.
 *    NO base64: shortest-round-trip JSON is exact for f32 and f64 values in both
 *    V8 and nlohmann/strtod, and the TS byte-gate needs stable text.
 *  - Object keys sorted lexicographically, recursively.
 *  - Numbers via `JSON.stringify` default (shortest round-trip).
 *  - `undefined`-valued keys dropped; no timestamps, no absolute paths.
 *  - LF line endings, trailing newline; 2-space indent for cases, no indent for
 *    expected (size — expected files carry the large per-voxel arrays).
 *
 * The determinism rulebook forbids Date.now / Math.random in this module (it
 * sits on the generator's output path); the grep-guard test enforces it.
 */

/** A JSON value after canonicalization — plain, sorted, no typed arrays. */
export type CanonicalValue =
  | null
  | boolean
  | number
  | string
  | CanonicalValue[]
  | { [key: string]: CanonicalValue };

/**
 * How a non-finite value inside a TYPED ARRAY is encoded. The plate result's
 * `T` array is NaN at void voxels BY CONTRACT (types.ts: "NaN for void
 * voxels"), so this is a legitimate value that must round-trip, not a bug.
 * `null` is chosen because it is the mutual default of both `JSON.stringify`
 * (V8) and nlohmann/json (native): both emit `null` for NaN/±Inf and both
 * parse `null` back inside a number array, so the f64-array decoder on either
 * side reconstructs NaN deterministically. A non-finite SCALAR (outside a
 * typed array) is still rejected — those are never contractually NaN.
 */
function encodeTypedArrayValue(n: number): number | null {
  return Number.isFinite(n) ? n : null;
}

/**
 * Recursively canonicalize an arbitrary engine result / spec into a plain
 * JSON-safe tree: typed arrays become number arrays, object keys are sorted
 * lexicographically, and `undefined`-valued keys are dropped.
 *
 * Throws on values JSON cannot represent exactly and stably (functions,
 * symbols, bigint, non-finite numbers) rather than silently emitting `null` —
 * a golden must never hide a NaN behind a `null`.
 */
export function canonicalize(value: unknown): CanonicalValue {
  if (value === null) return null;

  const t = typeof value;

  if (t === 'number') {
    const n = value as number;
    if (!Number.isFinite(n)) {
      throw new Error(`canonicalize: non-finite number ${String(n)} cannot be a golden value`);
    }
    return n;
  }
  if (t === 'boolean') return value as boolean;
  if (t === 'string') return value as string;
  if (t === 'bigint' || t === 'function' || t === 'symbol' || t === 'undefined') {
    throw new Error(`canonicalize: unsupported value of type ${t}`);
  }

  // Typed arrays (Float64Array, Float32Array, Int32Array, Uint8Array, …) and
  // DataView all satisfy ArrayBuffer.isView; DataView has no numeric iteration
  // and is not expected in engine results, so treat any view as a number array.
  if (ArrayBuffer.isView(value)) {
    const arr = Array.from(value as unknown as ArrayLike<number>);
    return arr.map(encodeTypedArrayValue);
  }

  if (Array.isArray(value)) {
    return value.map((v) => canonicalize(v));
  }

  // Plain object: sort keys recursively, drop undefined-valued keys.
  const obj = value as Record<string, unknown>;
  const out: { [key: string]: CanonicalValue } = {};
  for (const key of Object.keys(obj).sort()) {
    const v = obj[key];
    if (v === undefined) continue;
    out[key] = canonicalize(v);
  }
  return out;
}

/**
 * Canonicalize and serialize to the committed fixture text: LF line endings,
 * a single trailing newline, and the indent policy from design §1.2 (2-space
 * for hand-authored/read cases, no indent for size-sensitive expected files).
 *
 * `JSON.stringify` already emits LF (never CRLF) and shortest-round-trip
 * numbers, so no post-processing of line endings is needed.
 */
export function canonicalStringify(value: unknown, indent: 0 | 2 = 2): string {
  const canonical = canonicalize(value);
  const text = indent === 0 ? JSON.stringify(canonical) : JSON.stringify(canonical, null, 2);
  return `${text}\n`;
}
