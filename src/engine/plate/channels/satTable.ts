/**
 * Per-solve saturation-property table + C¹ interpolation — the per-channel
 * march's ONLY property source.
 *
 * Why this module exists
 * ----------------------
 * The cycle-level propsCache keys on exact input floats, so it is useless for a
 * continuous march that queries a property at every marching pressure. Instead
 * we sample the saturation dome ONCE per solve onto a log-spaced pressure grid
 * (worker-side, where CoolProp lives — the plate module itself stays
 * CoolProp-free by receiving the finished SatTable), then interpolate with a
 * Fritsch–Carlson monotone cubic in x = ln P. Monotone-cubic gives us C¹
 * smoothness (every downstream layer that finite-differences through a property
 * stays smooth) with NO overshoot (the interpolant never leaves the envelope of
 * the bracketing knots — important for physical quantities like density that
 * must stay positive).
 *
 * Units: STRICT SI (Pa, K, J/kg, J/(kg·K), kg/m³, Pa·s, W/(m·K), N/m). molarMass
 * is kg/mol — CoolProp's PropsSI('M', …) returns kg/mol (verified: R134a →
 * 0.102032 kg/mol = 102.032 g/mol).
 *
 * Determinism: no Date.now / Math.random; fixed iteration counts; ascending
 * scan orders; deterministic binary search for the interpolation interval.
 * Failures surface as SimWarning — never NaN, never a throw out of buildSatTable.
 */
import type { PropsAPI } from '../../props/api';
import { PropsError } from '../../props/api';
import type { SatTable, SimWarning } from '../../types';

/** Default number of pressure grid points. */
const DEFAULT_N = 128;
/** Stay this far below Pcrit — properties diverge / lose meaning near the top. */
const PCRIT_FRACTION = 0.95;
/** Fraction of grid points that may be dropped before we warn. */
const DROP_WARN_FRACTION = 0.1;
/** Fewer valid rows than this ⇒ the table is unusable (caller falls back to E0). */
const MIN_VALID_POINTS = 8;

/** SimWarning code for saturation-table property-range problems. */
export const CHANNEL_PROPS_RANGE = 'CHANNEL_PROPS_RANGE';

/**
 * One saturation sample: one number per SatTable column, plus the latent heat
 * hfg = hG − hF (precomputed so callers never subtract two interpolated values
 * and accumulate error / risk sign flips near the critical point).
 */
export interface SatSample {
  Tbubble: number; // K
  Tdew: number; // K
  hF: number; // J/kg
  hG: number; // J/kg
  rhoF: number; // kg/m³
  rhoG: number; // kg/m³
  muF: number; // Pa·s
  muG: number; // Pa·s
  kF: number; // W/(m·K)
  kG: number; // W/(m·K)
  cpF: number; // J/(kg·K)
  cpG: number; // J/(kg·K)
  sigma: number; // N/m
  /** Latent heat of vaporization, J/kg. */
  hfg: number;
}

/**
 * Interpolator over a built SatTable. `at(P)` returns a fully finite SatSample
 * for any P; queries outside [P[0], P[last]] clamp to the nearest endpoint
 * sample and set the sticky clamp flag (the caller emits PROPS_TABLE_CLAMP once
 * per solve — the flags are cumulative across every at() call).
 */
export interface SatInterp {
  at(P: number): SatSample;
  clampedLow: boolean;
  clampedHigh: boolean;
}

// ---------------------------------------------------------------------------
// Column bookkeeping
// ---------------------------------------------------------------------------

/**
 * The interpolated columns, in a fixed order. `sigma` is included but handled
 * specially during the build (nearest-neighbor fill when only sigma fails).
 */
const COLUMN_KEYS = [
  'Tbubble',
  'Tdew',
  'hF',
  'hG',
  'rhoF',
  'rhoG',
  'muF',
  'muG',
  'kF',
  'kG',
  'cpF',
  'cpG',
  'sigma',
] as const;

type ColumnKey = (typeof COLUMN_KEYS)[number];

/**
 * D-E8γ-4 column-softness mode.
 *  - 'full' (default): every non-sigma column is ROW-GATING (a failure drops the whole grid point);
 *    only sigma is soft. Byte-identical to the pre-γ builder.
 *  - 'eos': the four TRANSPORT columns (muF/muG/kF/kG) become soft LIKE sigma — a transport-only
 *    failure keeps the row, back-filled from the nearest valid neighbor; a transport column with
 *    ZERO valid rows is zero-filled and flags the table `transportValid: false` (+ ONE warning). The
 *    row-gating columns (Tbubble/Tdew/hF/hG/rhoF/rhoG/cpF/cpG) still drop the row on failure. Used
 *    ONLY by the floodedPool prep, whose closures consume no transport column (the R1150 unblock).
 */
export type SatTableColumns = 'full' | 'eos';

/** The transport columns that are ROW-GATING in 'full' but SOFT (sigma-like) in 'eos'. */
const TRANSPORT_KEYS = ['muF', 'muG', 'kF', 'kG'] as const;

// ---------------------------------------------------------------------------
// buildSatTable
// ---------------------------------------------------------------------------

/**
 * Build a saturation-property table over a log-spaced pressure grid.
 *
 * @param props PropsAPI (worker-side CoolProp backend or a test adapter).
 * @param fluid CoolProp fluid name.
 * @param pLo   Low pressure bound, Pa (caller supplies a validated range;
 *              internally clamped up to Pmin(fluid) when available).
 * @param pHi   High pressure bound, Pa (internally clamped down to
 *              PCRIT_FRACTION·Pcrit when available).
 * @param n     Grid points, default 128.
 *
 * Per-pressure failures (PropsError) drop that grid point entirely — all
 * columns for the row are dropped together so the remaining rows stay aligned.
 * A point where ONLY sigma fails is kept (sigma back-filled from the nearest
 * valid neighbor; sigma is future-facing and must not gate the whole row). In
 * the 'eos' column mode (D-E8γ-4) the four transport columns join sigma in the
 * soft set (transport-only failure keeps the row).
 *
 *  - >10% of points dropped ⇒ a `warning`-severity CHANNEL_PROPS_RANGE.
 *  - fewer than 8 valid points ⇒ `{ table: null }` + a `critical`
 *    CHANNEL_PROPS_RANGE (caller falls back to the uniform-BC E0 path).
 *  - 'eos' only: a transport column with ZERO valid rows ⇒ zero-fill +
 *    `transportValid: false` + ONE `warning`-severity CHANNEL_PROPS_RANGE.
 */
export function buildSatTable(
  props: PropsAPI,
  fluid: string,
  pLo: number,
  pHi: number,
  n: number = DEFAULT_N,
  columns: SatTableColumns = 'full',
): { table: SatTable | null; warnings: SimWarning[] } {
  const warnings: SimWarning[] = [];

  const count = Math.max(2, Math.floor(n));
  // D-E8γ-4: in 'eos' the transport columns are evaluated softly (like sigma), not row-gating.
  const softTransport = columns === 'eos';

  // --- Scalars via the PropsAPI helpers. A failure here is fatal for the table.
  let Pcrit: number;
  let Tcrit: number;
  let molarMass: number;
  try {
    Pcrit = props.Pcrit(fluid);
    Tcrit = props.Tcrit(fluid);
    // CoolProp PropsSI('M', …) returns molar mass in kg/mol (verified: R134a
    // → 0.102032 kg/mol). Evaluate at a saturated liquid state on the (clamped)
    // low bound so the call always sits inside the dome; M is state-independent.
    molarMass = props.props('M', 'P', pLo, 'Q', 0, fluid);
  } catch (err) {
    if (!(err instanceof PropsError)) throw err;
    warnings.push({
      code: CHANNEL_PROPS_RANGE,
      severity: 'critical',
      message: `buildSatTable('${fluid}'): could not read critical point / molar mass — ${err.message}`,
    });
    return { table: null, warnings };
  }

  // --- Clamp the requested range into the fluid's usable window.
  let lo = pLo;
  let hi = pHi;
  try {
    const pmin = props.Pmin(fluid);
    if (Number.isFinite(pmin)) lo = Math.max(lo, pmin);
  } catch (err) {
    // Pmin is best-effort; a failure just means we keep the caller's pLo.
    if (!(err instanceof PropsError)) throw err;
  }
  if (Number.isFinite(Pcrit) && Pcrit > 0) hi = Math.min(hi, PCRIT_FRACTION * Pcrit);

  if (!(lo > 0) || !(hi > lo)) {
    warnings.push({
      code: CHANNEL_PROPS_RANGE,
      severity: 'critical',
      message:
        `buildSatTable('${fluid}'): empty pressure range after clamping ` +
        `[${lo}, ${hi}] Pa (requested [${pLo}, ${pHi}]).`,
    });
    return { table: null, warnings };
  }

  // --- Log-spaced ascending pressure grid.
  const lnLo = Math.log(lo);
  const lnHi = Math.log(hi);

  // Accumulate valid rows column-by-column. sigma tracked separately: a null
  // entry marks "sigma failed at this kept row" for a later nearest-fill pass.
  const cols: Record<ColumnKey, number[]> = {
    Tbubble: [],
    Tdew: [],
    hF: [],
    hG: [],
    rhoF: [],
    rhoG: [],
    muF: [],
    muG: [],
    kF: [],
    kG: [],
    cpF: [],
    cpG: [],
    sigma: [],
  };
  const P: number[] = [];
  const sigmaMissing: boolean[] = [];
  // D-E8γ-4: per-transport-column missing trackers (all false in 'full', where transport is
  // row-gating so a kept row always has valid transport). Parallel to the kept rows.
  const transportMissing: Record<(typeof TRANSPORT_KEYS)[number], boolean[]> = {
    muF: [],
    muG: [],
    kF: [],
    kG: [],
  };

  // Evaluate one soft property; a PropsError marks it missing (null). Non-PropsError rethrows.
  const softProp = (output: string, q: number, Pi: number): number | null => {
    try {
      return props.props(output, 'P', Pi, 'Q', q, fluid);
    } catch (err) {
      if (!(err instanceof PropsError)) throw err;
      return null;
    }
  };

  for (let i = 0; i < count; i++) {
    const lnP = lnLo + ((lnHi - lnLo) * i) / (count - 1);
    const Pi = Math.exp(lnP);

    // Evaluate every row-gating column first. If ANY of these throws, the whole grid point is
    // dropped (rows stay aligned). In 'full' the transport columns are row-gating too (evaluated
    // here); in 'eos' they carry a 0 placeholder here and are evaluated softly below.
    let row: Omit<Record<ColumnKey, number>, 'sigma'> | null = null;
    try {
      row = {
        Tbubble: props.props('T', 'P', Pi, 'Q', 0, fluid),
        Tdew: props.props('T', 'P', Pi, 'Q', 1, fluid),
        hF: props.props('H', 'P', Pi, 'Q', 0, fluid),
        hG: props.props('H', 'P', Pi, 'Q', 1, fluid),
        rhoF: props.props('D', 'P', Pi, 'Q', 0, fluid),
        rhoG: props.props('D', 'P', Pi, 'Q', 1, fluid),
        muF: softTransport ? 0 : props.props('V', 'P', Pi, 'Q', 0, fluid),
        muG: softTransport ? 0 : props.props('V', 'P', Pi, 'Q', 1, fluid),
        kF: softTransport ? 0 : props.props('L', 'P', Pi, 'Q', 0, fluid),
        kG: softTransport ? 0 : props.props('L', 'P', Pi, 'Q', 1, fluid),
        cpF: props.props('C', 'P', Pi, 'Q', 0, fluid),
        cpG: props.props('C', 'P', Pi, 'Q', 1, fluid),
      };
    } catch (err) {
      if (!(err instanceof PropsError)) throw err;
      row = null; // drop this grid point
    }
    if (row === null) continue;

    // sigma is quality-independent; evaluate at Q=0. Failure keeps the row.
    const sigmaVal = softProp('I', 0, Pi);

    // D-E8γ-4: transport columns — soft ONLY in 'eos'. In 'full' the row values above are
    // authoritative and every tracker stays false (no back-fill, no flag).
    let mfMiss = false;
    let mgMiss = false;
    let kfMiss = false;
    let kgMiss = false;
    if (softTransport) {
      const mf = softProp('V', 0, Pi);
      const mg = softProp('V', 1, Pi);
      const kf = softProp('L', 0, Pi);
      const kg = softProp('L', 1, Pi);
      if (mf === null) mfMiss = true;
      else row.muF = mf;
      if (mg === null) mgMiss = true;
      else row.muG = mg;
      if (kf === null) kfMiss = true;
      else row.kF = kf;
      if (kg === null) kgMiss = true;
      else row.kG = kg;
    }

    P.push(Pi);
    cols.Tbubble.push(row.Tbubble);
    cols.Tdew.push(row.Tdew);
    cols.hF.push(row.hF);
    cols.hG.push(row.hG);
    cols.rhoF.push(row.rhoF);
    cols.rhoG.push(row.rhoG);
    cols.muF.push(row.muF); // 0 placeholder if missing; back-filled below
    cols.muG.push(row.muG);
    cols.kF.push(row.kF);
    cols.kG.push(row.kG);
    cols.cpF.push(row.cpF);
    cols.cpG.push(row.cpG);
    cols.sigma.push(sigmaVal ?? 0); // placeholder; filled below
    sigmaMissing.push(sigmaVal === null);
    transportMissing.muF.push(mfMiss);
    transportMissing.muG.push(mgMiss);
    transportMissing.kF.push(kfMiss);
    transportMissing.kG.push(kgMiss);
  }

  const valid = P.length;
  const dropped = count - valid;

  if (valid < MIN_VALID_POINTS) {
    warnings.push({
      code: CHANNEL_PROPS_RANGE,
      severity: 'critical',
      message:
        `buildSatTable('${fluid}'): only ${valid}/${count} saturation points ` +
        `computable over [${lo.toExponential(3)}, ${hi.toExponential(3)}] Pa ` +
        `(need ≥ ${MIN_VALID_POINTS}).`,
    });
    return { table: null, warnings };
  }

  if (dropped > DROP_WARN_FRACTION * count) {
    warnings.push({
      code: CHANNEL_PROPS_RANGE,
      severity: 'warning',
      message:
        `buildSatTable('${fluid}'): dropped ${dropped}/${count} saturation points ` +
        `(> ${Math.round(DROP_WARN_FRACTION * 100)}%) over ` +
        `[${lo.toExponential(3)}, ${hi.toExponential(3)}] Pa; interpolation range narrowed.`,
    });
  }

  // --- Back-fill sigma at any kept row where sigma failed, using the nearest
  // valid neighbor by grid index (ascending scan for the left neighbor, then a
  // descending fallback for the right). Deterministic; documented as
  // future-facing (sigma has no consumer yet). Sigma all-missing ⇒ 0-fill, no
  // warning (unlike transport, sigma is not gated).
  backfillColumn(cols.sigma, sigmaMissing);

  // D-E8γ-4: back-fill each soft transport column ('eos' only — every tracker is false in 'full',
  // so this is a no-op there). A transport column with ZERO valid rows is zero-filled and named for
  // ONE aggregate warning; the table is then flagged transportValid: false (post-assigned below).
  const zeroValidTransport: string[] = [];
  for (const key of TRANSPORT_KEYS) {
    const anyValid = backfillColumn(cols[key], transportMissing[key]);
    if (!anyValid) zeroValidTransport.push(key);
  }
  if (zeroValidTransport.length > 0) {
    warnings.push({
      code: CHANNEL_PROPS_RANGE,
      severity: 'warning',
      message:
        `buildSatTable('${fluid}'): transport column(s) [${zeroValidTransport.join(', ')}] have no ` +
        `valid saturation points over [${lo.toExponential(3)}, ${hi.toExponential(3)}] Pa and were ` +
        `zero-filled — transport-dependent closures are unavailable; the EOS/cp/sigma columns are usable.`,
    });
  }

  const table: SatTable = {
    fluid,
    Pcrit,
    Tcrit,
    molarMass,
    P: Float64Array.from(P),
    Tbubble: Float64Array.from(cols.Tbubble),
    Tdew: Float64Array.from(cols.Tdew),
    hF: Float64Array.from(cols.hF),
    hG: Float64Array.from(cols.hG),
    rhoF: Float64Array.from(cols.rhoF),
    rhoG: Float64Array.from(cols.rhoG),
    muF: Float64Array.from(cols.muF),
    muG: Float64Array.from(cols.muG),
    kF: Float64Array.from(cols.kF),
    kG: Float64Array.from(cols.kG),
    cpF: Float64Array.from(cols.cpF),
    cpG: Float64Array.from(cols.cpG),
    sigma: Float64Array.from(cols.sigma),
  };
  // Post-assign the flag ONLY when a transport column was zero-filled — present-IFF-false keeps
  // every other table (all 'full' builds, and every eos build with valid transport) byte-identical.
  if (zeroValidTransport.length > 0) table.transportValid = false;

  return { table, warnings };
}

/**
 * Fill placeholders (rows where `missing[i]` is true) from the nearest valid
 * neighbor. If every row is missing, fill with 0 and return `false` (no valid
 * row). Ties (equal distance) resolve to the left neighbor for determinism.
 * Returns whether the column had at least one valid row.
 */
function backfillColumn(col: number[], missing: boolean[]): boolean {
  const nRows = col.length;
  let anyValid = false;
  for (let i = 0; i < nRows; i++) {
    if (!missing[i]) {
      anyValid = true;
      break;
    }
  }
  if (!anyValid) {
    for (let i = 0; i < nRows; i++) col[i] = 0;
    return false;
  }
  for (let i = 0; i < nRows; i++) {
    if (!missing[i]) continue;
    // Search outward for the nearest valid neighbor; ties (equal distance)
    // resolve to the left neighbor for determinism.
    let filled = false;
    for (let d = 1; d < nRows; d++) {
      const left = i - d;
      if (left >= 0 && !missing[left]) {
        col[i] = col[left];
        filled = true;
        break;
      }
      const right = i + d;
      if (right < nRows && !missing[right]) {
        col[i] = col[right];
        filled = true;
        break;
      }
    }
    if (!filled) col[i] = 0; // unreachable given anyValid, but keeps it finite
  }
  return true;
}

// ---------------------------------------------------------------------------
// Fritsch–Carlson monotone cubic
// ---------------------------------------------------------------------------

/**
 * Compute Fritsch–Carlson tangents for one column y sampled at strictly
 * increasing knots x.
 *
 * Standard construction:
 *  - secants d_i = (y_{i+1} − y_i) / (x_{i+1} − x_i)
 *  - endpoint tangents: m_0 = d_0, m_{n-1} = d_{n-2} (one-sided)
 *  - interior tangent m_i: if the two adjacent secants have opposite signs (or
 *    either is zero) the point is a local extremum ⇒ m_i = 0 (flat, so the
 *    Hermite segment cannot overshoot). Otherwise use the weighted-harmonic-
 *    mean form that guarantees monotonicity:
 *        m_i = (w1 + w2) / (w1/d_{i-1} + w2/d_i),
 *        w1 = 2 h_i + h_{i-1},  w2 = h_i + 2 h_{i-1}
 *    where h_{i-1} = x_i − x_{i-1}, h_i = x_{i+1} − x_i.
 *
 * With these tangents plus the Fritsch–Carlson α/β region (automatically
 * satisfied by the harmonic-mean form) the cubic Hermite is monotone on every
 * interval where the data is monotone, and never overshoots the knot values.
 */
export function fcTangents(x: readonly number[], y: readonly number[]): Float64Array {
  const n = x.length;
  const m = new Float64Array(n);
  if (n === 1) {
    m[0] = 0;
    return m;
  }
  const d = new Float64Array(n - 1);
  const h = new Float64Array(n - 1);
  for (let i = 0; i < n - 1; i++) {
    h[i] = x[i + 1] - x[i];
    d[i] = (y[i + 1] - y[i]) / h[i];
  }
  m[0] = d[0];
  m[n - 1] = d[n - 2];
  for (let i = 1; i < n - 1; i++) {
    const dPrev = d[i - 1];
    const dCurr = d[i];
    if (dPrev * dCurr <= 0) {
      m[i] = 0;
    } else {
      const w1 = 2 * h[i] + h[i - 1];
      const w2 = h[i] + 2 * h[i - 1];
      m[i] = (w1 + w2) / (w1 / dPrev + w2 / dCurr);
    }
  }
  return m;
}

/**
 * Evaluate a cubic Hermite segment on [x0, x1] with endpoint values y0,y1 and
 * endpoint tangents m0,m1, at query xq (assumed within [x0, x1]).
 */
export function hermite(
  x0: number,
  x1: number,
  y0: number,
  y1: number,
  m0: number,
  m1: number,
  xq: number,
): number {
  const hSeg = x1 - x0;
  const t = (xq - x0) / hSeg;
  const t2 = t * t;
  const t3 = t2 * t;
  const h00 = 2 * t3 - 3 * t2 + 1;
  const h10 = t3 - 2 * t2 + t;
  const h01 = -2 * t3 + 3 * t2;
  const h11 = t3 - t2;
  return h00 * y0 + h10 * hSeg * m0 + h01 * y1 + h11 * hSeg * m1;
}

// ---------------------------------------------------------------------------
// makeSatInterp
// ---------------------------------------------------------------------------

/**
 * Build a C¹ Fritsch–Carlson interpolator over a SatTable. Tangent arrays for
 * every column are precomputed ONCE here (never per query). Queries use a
 * deterministic binary search over x = ln P.
 */
export function makeSatInterp(table: SatTable): SatInterp {
  const nRows = table.P.length;

  // Interpolate in x = ln P (the grid is log-spaced, so this is near-uniform
  // and the physical properties are smoother in ln P than in P).
  const x = new Float64Array(nRows);
  for (let i = 0; i < nRows; i++) x[i] = Math.log(table.P[i]);

  const columns: Record<ColumnKey, Float64Array> = {
    Tbubble: table.Tbubble,
    Tdew: table.Tdew,
    hF: table.hF,
    hG: table.hG,
    rhoF: table.rhoF,
    rhoG: table.rhoG,
    muF: table.muF,
    muG: table.muG,
    kF: table.kF,
    kG: table.kG,
    cpF: table.cpF,
    cpG: table.cpG,
    sigma: table.sigma,
  };

  // Precompute tangents per column, once.
  const xArr = Array.from(x);
  const tangents = {} as Record<ColumnKey, Float64Array>;
  for (const key of COLUMN_KEYS) {
    tangents[key] = fcTangents(xArr, Array.from(columns[key]));
  }

  const xLo = x[0];
  const xHi = x[nRows - 1];

  const state = { clampedLow: false, clampedHigh: false };

  /** Deterministic binary search: largest i with x[i] <= xq, in [0, nRows-2]. */
  const findInterval = (xq: number): number => {
    let lo = 0;
    let hi = nRows - 1;
    // Invariant: x[lo] <= xq < x[hi] once bracketed (xq already clamped inside).
    while (hi - lo > 1) {
      const mid = (lo + hi) >> 1;
      if (x[mid] <= xq) lo = mid;
      else hi = mid;
    }
    return lo;
  };

  const evalColumn = (key: ColumnKey, seg: number, xq: number): number => {
    const y = columns[key];
    const m = tangents[key];
    return hermite(x[seg], x[seg + 1], y[seg], y[seg + 1], m[seg], m[seg + 1], xq);
  };

  const at = (Pq: number): SatSample => {
    let xq: number;
    if (Number.isFinite(Pq) && Pq > 0) {
      xq = Math.log(Pq);
    } else {
      // Invalid query (NaN or non-positive P): coerce to the low endpoint AND
      // flag the clamp so the caller emits PROPS_TABLE_CLAMP — an invalid input
      // is an out-of-range input, not a silent "exactly at row 0".
      xq = xLo;
      state.clampedLow = true;
    }
    if (xq <= xLo) {
      if (xq < xLo) state.clampedLow = true;
      // At or below the low endpoint ⇒ clamp to row 0's sample (segment 0, t=0).
      xq = xLo;
    } else if (xq >= xHi) {
      if (xq > xHi) state.clampedHigh = true;
      xq = xHi;
    }
    const seg = findInterval(xq);

    const hF = evalColumn('hF', seg, xq);
    const hG = evalColumn('hG', seg, xq);
    return {
      Tbubble: evalColumn('Tbubble', seg, xq),
      Tdew: evalColumn('Tdew', seg, xq),
      hF,
      hG,
      rhoF: evalColumn('rhoF', seg, xq),
      rhoG: evalColumn('rhoG', seg, xq),
      muF: evalColumn('muF', seg, xq),
      muG: evalColumn('muG', seg, xq),
      kF: evalColumn('kF', seg, xq),
      kG: evalColumn('kG', seg, xq),
      cpF: evalColumn('cpF', seg, xq),
      cpG: evalColumn('cpG', seg, xq),
      sigma: evalColumn('sigma', seg, xq),
      hfg: hG - hF,
    };
  };

  return {
    at,
    get clampedLow() {
      return state.clampedLow;
    },
    get clampedHigh() {
      return state.clampedHigh;
    },
  };
}
