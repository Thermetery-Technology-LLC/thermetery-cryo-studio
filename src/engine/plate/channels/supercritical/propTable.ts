/**
 * E7ζ — supercritical (sCO2) property table build + C¹ interpolation for the Jackson march
 * (D-E7-26 rev — EXPERIMENTAL). The structural twin of `singlePhase/liquidTable.ts`: it samples the
 * single-phase supercritical fluid via `PropsSI('H'/'D'/'V'/'L'/'C', 'T', T, 'P', pressure, fluid)`
 * over a temperature grid at one operating pressure `P > Pcrit`, and C¹-interpolates in T with the
 * SAME Fritsch–Carlson monotone cubic (reused from `satTable.ts`). The march evolves ENTHALPY and
 * resolves the local temperature from it (`T = T(h_local)`) exactly as the β sensible march does —
 * `h(T)` is strictly increasing at supercritical pressure (cp > 0), so its knot set inverts.
 *
 * What differs from `liquidTable.ts` (the reason this is its own module, not a reuse):
 *  1. NO `Tsat` (supercritical — no saturation dome). The pseudo-critical temperature `Tpc` (argmax
 *     cp over the band) replaces it as the physical anchor.
 *  2. NON-UNIFORM node placement: a stated uniform BASE grid PLUS an accuracy-based DETERMINISTIC
 *     refinement. The cp spike at 8 MPa is ~9× the far field and only a fraction of a K wide; a
 *     uniform grid coarse enough to be cheap misses it and corrupts the `cp_b` denominator in the
 *     Jackson ratio. The refinement bisects the interval CONTAINING `Tpc` (Tpc located by a fixed
 *     fine scan — inputs are (P, band) ONLY, never solver state, so the table is byte-deterministic)
 *     and inserts the midpoint until the LINEAR cp interpolation error at that midpoint drops below
 *     `CP_REFINE_TOL` or `MAX_REFINE_DEPTH` insertions are spent. This converges a node onto the
 *     peak (unlike a fixed 2-level midpoint-trigger rule, which can stop while the peak sits between
 *     a node and the tested midpoint — the review-physics#3 failure mode).
 *  3. A TABLE-BUILD ASSERTION: the tabulated cp maximum must capture ≥ 90 % of the CoolProp cp
 *     maximum over the band. A build that cannot (degenerate band / exhausted depth) returns
 *     `{ table: null }` + a critical `SC_PROPS_RANGE` — the caller falls back to uniform-h and the
 *     STOP rule fires in the ζ gate.
 *
 * Determinism: no Date.now / Math.random; fixed base grid, fixed fine scan, deterministic midpoint
 * bisection + binary-search insertion; failures surface as SimWarning, never NaN, never a throw out
 * of `buildSupercriticalPropTable`.
 */
import type { SupercriticalPropTable, SimWarning } from '../../../types';
import { PropsError } from '../../../props/api';
import type { PropsAPI } from '../../../props/api';
import { fcTangents, hermite } from '../satTable';

/** Default number of uniform BASE temperature grid points before refinement. */
const DEFAULT_N_BASE = 48;
/** Fine scan resolution for locating Tpc (argmax cp) and the band cp maximum. (P, band)-only. */
const TPC_SCAN_N = 4096;
/**
 * Midpoint cp interpolation tolerance for the refinement stop, relative.
 *
 * The stop metric is the LINEAR midpoint error `|0.5·(cpA+cpB) − cp(Tm)|/cp(Tm)`, whereas every
 * runtime cp lookup uses the Fritsch–Carlson monotone CUBIC (`makeMultiInterp` → `hermite`). The
 * linear proxy is INTENTIONAL (review physics#5): it is a strictly CONSERVATIVE bound on the cubic
 * error near the cp peak — FC flattens to zero tangents at a local max, so the cubic tracks the
 * spike at least as well as the chord it refines against, i.e. the linear error over-estimates the
 * cubic error there. The stop is additionally backstopped by (a) the ≥90% cp-capture assertion
 * below (a direct guarantee on the cubic's peak) and (b) the dense full-band refinement (≈0.14 K
 * gaps on the golden band ⇒ >99.9% capture), so the proxy↔query gap is immaterial in practice.
 */
const CP_REFINE_TOL = 0.02;
/**
 * Insertion budget for the FULL-BAND accuracy refinement (below). The 8 MPa spike needs ~40-80
 * inserted nodes at the 5% tolerance over a 100 K band; the budget bounds the build on any
 * pathological EOS behavior. Deterministic — a pure function of (P, band, nBase).
 */
const MAX_BAND_REFINE_NODES = 192;
/**
 * The refinement ALSO keeps bisecting until the tabulated cp peak captures this fraction of the
 * scanned cp maximum (above the 0.9 assertion floor). A midpoint-error test ALONE can stop early:
 * at some node phases the spike's value at the interval midpoint coincidentally matches the linear
 * average (~1% error) while the PEAK between the nodes is still unresolved (~82% capture) — the
 * exact review-physics#3 miss the assertion exists to catch. Found by the native port's different
 * test band ([300, 400] K, 32 base nodes); regression-tested on both engines.
 */
const CP_REFINE_CAPTURE = 0.95;
/** Max refinement insertions (depth budget > 2, D-E7-26 rev). */
const MAX_REFINE_DEPTH = 24;
/** The table's cp peak must capture at least this fraction of the CoolProp cp maximum. */
const CP_CAPTURE_MIN = 0.9;
/** Fewer valid base rows than this ⇒ the table is unusable (caller falls back to uniform-h). */
const MIN_VALID_POINTS = 8;

/** SimWarning code for supercritical property-range problems (mirrors the module factory). */
export const SC_PROPS_RANGE = 'SC_PROPS_RANGE';

/** One local supercritical state (props at a temperature). */
export interface SupercriticalState {
  T: number; // K
  rho: number; // kg/m³
  mu: number; // Pa·s
  k: number; // W/(m·K)
  cp: number; // J/(kg·K)
}

/**
 * Interpolator over a built SupercriticalPropTable. `atT(T)` returns props at temperature T;
 * `TfromH(h)` inverts the ascending h column to the local temperature; `hAtT(T)` gives the enthalpy
 * at a temperature (inlet-T → inlet-h resolution AND the wall enthalpy `h_w` the Jackson `c̄p` needs);
 * `atH(h)` composes them. Queries outside the table clamp to the nearest endpoint and set the sticky
 * clamp flags. Identical shape to `LiquidInterp`.
 */
export interface SupercriticalInterp {
  atT(T: number): SupercriticalState;
  TfromH(h: number): number;
  hAtT(T: number): number;
  atH(h: number): SupercriticalState;
  /** Tabulated band bounds, K — consumers that must stay CONSISTENT with the clamped lookups
   * (the Jackson c̄p denominator, hField.ts) clamp their temperature argument to these. */
  bandLo: number;
  bandHi: number;
  clampedLow: boolean;
  clampedHigh: boolean;
}

/** One sampled column set at a temperature; null when CoolProp rejects the point. */
interface Row {
  h: number;
  rho: number;
  mu: number;
  k: number;
  cp: number;
}

function sampleRow(props: PropsAPI, fluid: string, T: number, pressure: number): Row | null {
  try {
    return {
      h: props.props('H', 'T', T, 'P', pressure, fluid),
      rho: props.props('D', 'T', T, 'P', pressure, fluid),
      mu: props.props('V', 'T', T, 'P', pressure, fluid),
      k: props.props('L', 'T', T, 'P', pressure, fluid),
      cp: props.props('C', 'T', T, 'P', pressure, fluid),
    };
  } catch (err) {
    if (!(err instanceof PropsError)) throw err;
    return null;
  }
}

/**
 * Build a supercritical property table over `[tLo, tHi]` at operating pressure `pressure` (> Pcrit),
 * with the accuracy-based deterministic refinement + the ≥90% cp-capture assertion (D-E7-26 rev).
 * Per-temperature PropsError drops that point; fewer than MIN_VALID_POINTS valid base rows, or a
 * cp-capture below CP_CAPTURE_MIN, ⇒ `{ table: null }` + a critical SC_PROPS_RANGE. Never throws.
 */
export function buildSupercriticalPropTable(
  props: PropsAPI,
  fluid: string,
  tLo: number,
  tHi: number,
  pressure: number,
  nBase: number = DEFAULT_N_BASE,
): { table: SupercriticalPropTable | null; warnings: SimWarning[] } {
  const warnings: SimWarning[] = [];
  const count = Math.max(2, Math.floor(nBase));

  // Critical pressure — the P > Pcrit anchor carried on the table (defense in depth; the dispatch
  // refuses P ≤ Pcrit before ever calling this).
  let Pcrit: number;
  try {
    Pcrit = props.Pcrit(fluid);
  } catch (err) {
    if (!(err instanceof PropsError)) throw err;
    warnings.push({
      code: SC_PROPS_RANGE,
      severity: 'critical',
      message: `buildSupercriticalPropTable('${fluid}'): could not read Pcrit — ${err.message}`,
    });
    return { table: null, warnings };
  }

  if (!(tLo > 0) || !(tHi > tLo)) {
    warnings.push({
      code: SC_PROPS_RANGE,
      severity: 'critical',
      message: `buildSupercriticalPropTable('${fluid}'): empty temperature range [${tLo}, ${tHi}] K.`,
    });
    return { table: null, warnings };
  }

  // --- fine deterministic scan for Tpc (argmax cp) AND the band cp maximum ((P, band)-only) ------
  let Tpc = tLo;
  let cpMaxTrue = -Infinity;
  for (let i = 0; i <= TPC_SCAN_N; i++) {
    const T = tLo + ((tHi - tLo) * i) / TPC_SCAN_N;
    let cp: number;
    try {
      cp = props.props('C', 'T', T, 'P', pressure, fluid);
    } catch (err) {
      if (!(err instanceof PropsError)) throw err;
      continue;
    }
    if (cp > cpMaxTrue) {
      cpMaxTrue = cp;
      Tpc = T;
    }
  }
  if (!(cpMaxTrue > 0)) {
    warnings.push({
      code: SC_PROPS_RANGE,
      severity: 'critical',
      message:
        `buildSupercriticalPropTable('${fluid}'): no valid cp over [${tLo.toFixed(2)}, ${tHi.toFixed(2)}] K ` +
        `at ${pressure} Pa.`,
    });
    return { table: null, warnings };
  }

  // --- uniform base grid --------------------------------------------------------------------------
  const T: number[] = [];
  const h: number[] = [];
  const rho: number[] = [];
  const mu: number[] = [];
  const k: number[] = [];
  const cp: number[] = [];
  for (let i = 0; i < count; i++) {
    const Ti = tLo + ((tHi - tLo) * i) / (count - 1);
    const r = sampleRow(props, fluid, Ti, pressure);
    if (r) {
      T.push(Ti);
      h.push(r.h);
      rho.push(r.rho);
      mu.push(r.mu);
      k.push(r.k);
      cp.push(r.cp);
    }
  }
  if (T.length < MIN_VALID_POINTS) {
    warnings.push({
      code: SC_PROPS_RANGE,
      severity: 'critical',
      message:
        `buildSupercriticalPropTable('${fluid}'): only ${T.length}/${count} base points computable over ` +
        `[${tLo.toFixed(2)}, ${tHi.toFixed(2)}] K at ${pressure} Pa (need ≥ ${MIN_VALID_POINTS}).`,
    });
    return { table: null, warnings };
  }

  // --- FULL-BAND accuracy refinement (deterministic FIFO interval queue) --------------------------
  // The Gate-ζ closure-sensitive check exposed that refining ONLY the Tpc interval leaves the
  // spike's FLANKS at the base spacing (2.24 K on the golden band), where the FC-interpolated cp is
  // 15-39% high and k/ρ are 2-4% off — exactly the stations the Jackson closure samples for bulk
  // temperatures approaching Tpc (14.6% local-Nu error vs a CoolProp-direct hand evaluation).
  // So: subdivide EVERY interval whose midpoint cp interpolation error exceeds CP_REFINE_TOL,
  // FIFO over the initial intervals then the produced halves. The node SET is processing-order
  // independent (each interval's test depends only on its own endpoints + midpoint sample), and
  // all inputs are (P, band, nBase) — byte-deterministic. Budgeted by MAX_BAND_REFINE_NODES.
  // The Tpc capture loop below stays as the peak guarantee (mostly a no-op after this).
  const insertAt = (Tm: number, r: Row): void => {
    let lo = 0;
    let hi = T.length - 1;
    while (hi - lo > 1) {
      const mid = (lo + hi) >> 1;
      if (T[mid] <= Tm) lo = mid;
      else hi = mid;
    }
    const at = lo + 1;
    T.splice(at, 0, Tm);
    h.splice(at, 0, r.h);
    rho.splice(at, 0, r.rho);
    mu.splice(at, 0, r.mu);
    k.splice(at, 0, r.k);
    cp.splice(at, 0, r.cp);
  };
  {
    // FIFO queue of [Tlo, Thi, cpLo, cpHi] intervals (endpoint cp carried so the test needs only
    // the midpoint sample). Head-index queue — no shift() reallocation, deterministic order.
    const queue: Array<[number, number, number, number]> = [];
    for (let j = 0; j < T.length - 1; j++) queue.push([T[j], T[j + 1], cp[j], cp[j + 1]]);
    let head = 0;
    let insertedBand = 0;
    while (head < queue.length && insertedBand < MAX_BAND_REFINE_NODES) {
      const [a, b, cpA, cpB] = queue[head++];
      const Tm = 0.5 * (a + b);
      const r = sampleRow(props, fluid, Tm, pressure);
      if (!r) continue; // CoolProp rejected the midpoint — leave this interval as-is.
      const cpInterp = 0.5 * (cpA + cpB);
      if (Math.abs(cpInterp - r.cp) / r.cp <= CP_REFINE_TOL) continue;
      insertAt(Tm, r);
      insertedBand++;
      queue.push([a, Tm, cpA, r.cp], [Tm, b, r.cp, cpB]);
    }
  }
  // --- Tpc-targeted capture refinement (the D-E7-26 rev peak guarantee) ---------------------------
  for (let d = 0; d < MAX_REFINE_DEPTH; d++) {
    // Locate the interval [T[j], T[j+1]] containing Tpc.
    let j = 0;
    while (j < T.length - 1 && !(T[j] <= Tpc && Tpc <= T[j + 1])) j++;
    if (j >= T.length - 1) break; // Tpc outside the sampled range — nothing to refine.
    const Tm = 0.5 * (T[j] + T[j + 1]);
    const r = sampleRow(props, fluid, Tm, pressure);
    if (!r) break; // CoolProp rejected the midpoint — stop refining (rare in the SC region).
    const cpInterp = cp[j] + ((cp[j + 1] - cp[j]) * (Tm - T[j])) / (T[j + 1] - T[j]);
    // Stop only when the midpoint interpolates well AND the tabulated peak has converged onto the
    // scanned maximum (CP_REFINE_CAPTURE) — either alone can false-stop (see the constant's note).
    let cpTabMax = -Infinity;
    for (let i = 0; i < cp.length; i++) if (cp[i] > cpTabMax) cpTabMax = cp[i];
    if (Math.abs(cpInterp - r.cp) / r.cp <= CP_REFINE_TOL && cpTabMax >= CP_REFINE_CAPTURE * cpMaxTrue) break;
    insertAt(Tm, r);
  }

  // --- cp-capture assertion (D-E7-26 rev): tabulated cp peak ≥ 90% of the CoolProp cp max ---------
  let cpMaxTab = -Infinity;
  for (let i = 0; i < cp.length; i++) if (cp[i] > cpMaxTab) cpMaxTab = cp[i];
  if (cpMaxTab < CP_CAPTURE_MIN * cpMaxTrue) {
    warnings.push({
      code: SC_PROPS_RANGE,
      severity: 'critical',
      message:
        `buildSupercriticalPropTable('${fluid}'): refinement captured only ` +
        `${((cpMaxTab / cpMaxTrue) * 100).toFixed(1)}% of the CoolProp cp maximum ` +
        `(tab ${cpMaxTab.toFixed(0)} vs true ${cpMaxTrue.toFixed(0)} J/kgK at Tpc=${Tpc.toFixed(2)} K) — ` +
        `below the ${(CP_CAPTURE_MIN * 100).toFixed(0)}% floor; the Jackson cp_b denominator would be corrupt.`,
    });
    return { table: null, warnings };
  }

  // Enthalpy at Tpc — the SBO deterioration denominator i_pc (D-E7-28), sampled directly.
  const ipcRow = sampleRow(props, fluid, Tpc, pressure);
  const ipc = ipcRow ? ipcRow.h : NaN;
  if (!Number.isFinite(ipc)) {
    warnings.push({
      code: SC_PROPS_RANGE,
      severity: 'critical',
      message: `buildSupercriticalPropTable('${fluid}'): could not read enthalpy at Tpc=${Tpc.toFixed(2)} K.`,
    });
    return { table: null, warnings };
  }

  const table: SupercriticalPropTable = {
    fluid,
    pressure,
    Pcrit,
    Tpc,
    cpMax: cpMaxTrue,
    ipc,
    T: Float64Array.from(T),
    h: Float64Array.from(h),
    rho: Float64Array.from(rho),
    mu: Float64Array.from(mu),
    k: Float64Array.from(k),
    cp: Float64Array.from(cp),
  };
  return { table, warnings };
}

/**
 * A C¹ Fritsch–Carlson interpolator over one ascending knot array `x`, for a set of named columns.
 * Tangents precomputed once. Queries clamp to [x[0], x[last]] and set the shared sticky clamp flags.
 * (Identical to the singlePhase/liquidTable helper — kept local so this module never edits the
 * byte-frozen β file.)
 */
function makeMultiInterp(
  x: Float64Array,
  cols: Record<string, Float64Array>,
  state: { clampedLow: boolean; clampedHigh: boolean },
): (xq: number) => Record<string, number> {
  const n = x.length;
  const xArr = Array.from(x);
  const keys = Object.keys(cols);
  const tangents: Record<string, Float64Array> = {};
  for (const key of keys) tangents[key] = fcTangents(xArr, Array.from(cols[key]));
  const xLo = x[0];
  const xHi = x[n - 1];

  const findInterval = (xq: number): number => {
    let lo = 0;
    let hi = n - 1;
    while (hi - lo > 1) {
      const mid = (lo + hi) >> 1;
      if (x[mid] <= xq) lo = mid;
      else hi = mid;
    }
    return lo;
  };

  return (xqIn: number): Record<string, number> => {
    let xq: number;
    if (Number.isFinite(xqIn)) {
      xq = xqIn;
    } else {
      xq = xLo;
      state.clampedLow = true;
    }
    if (xq <= xLo) {
      if (xq < xLo) state.clampedLow = true;
      xq = xLo;
    } else if (xq >= xHi) {
      if (xq > xHi) state.clampedHigh = true;
      xq = xHi;
    }
    const seg = findInterval(xq);
    const out: Record<string, number> = {};
    for (const key of keys) {
      const y = cols[key];
      const m = tangents[key];
      out[key] = hermite(x[seg], x[seg + 1], y[seg], y[seg + 1], m[seg], m[seg + 1], xq);
    }
    return out;
  };
}

/** Build the C¹ query interpolator over a finished SupercriticalPropTable. */
export function makeSupercriticalInterp(table: SupercriticalPropTable): SupercriticalInterp {
  const state = { clampedLow: false, clampedHigh: false };
  const byT = makeMultiInterp(
    table.T,
    { h: table.h, rho: table.rho, mu: table.mu, k: table.k, cp: table.cp },
    state,
  );
  const byH = makeMultiInterp(table.h, { T: table.T }, state);

  const atT = (T: number): SupercriticalState => {
    const s = byT(T);
    return { T, rho: s.rho, mu: s.mu, k: s.k, cp: s.cp };
  };
  const TfromH = (h: number): number => byH(h).T;
  const hAtT = (T: number): number => byT(T).h;
  const atH = (h: number): SupercriticalState => atT(TfromH(h));

  return {
    atT,
    TfromH,
    hAtT,
    atH,
    bandLo: table.T[0],
    bandHi: table.T[table.T.length - 1],
    get clampedLow() {
      return state.clampedLow;
    },
    get clampedHigh() {
      return state.clampedHigh;
    },
  };
}
