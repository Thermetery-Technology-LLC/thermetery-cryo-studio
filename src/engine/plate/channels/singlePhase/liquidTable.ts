/**
 * E7β — subcooled-liquid property table (build + C¹ interpolation) for the single-phase
 * waterblock march (D-E7-9). The `SatTable` liquid side is explicitly REJECTED: it samples
 * saturated-liquid props at `Tsat(P)`, but a cold waterblock runs its water far below `Tsat(P)`
 * (e.g. 300 K inlet at 1 bar where `Tsat ≈ 373 K`), where sat-liquid μ/ρ/cp/k are wrong by up to
 * ~2× (μ especially) — silently corrupting Re, Pr and h. Instead this module samples the
 * SUBCOOLED liquid via `PropsSI('H'/'D'/'V'/'L'/'C', 'T', T, 'P', pressure, fluid)` over a linear
 * temperature grid and interpolates C¹ in T with the SAME Fritsch–Carlson monotone cubic the
 * saturation table uses (reused from satTable.ts — review physics#8).
 *
 * Structure (the satTable.ts pattern): `buildLiquidPropTable` takes an injected PropsAPI (the
 * plate module never links CoolProp — the worker owns props), returns a finished LiquidPropTable
 * or null (+ warnings) on failure; `makeLiquidInterp` builds the query interpolator over a
 * finished table. Determinism: no Date.now / Math.random; fixed grid, ascending scans,
 * deterministic binary search; failures surface as SimWarning, never NaN, never a throw out of
 * buildLiquidPropTable.
 *
 * The march evolves ENTHALPY (`h_out = h_in + Q_bin/ṁ`) and resolves the local fluid temperature
 * from it: `T = T(h_local)` via `TfromH` (the h column is ascending because cp > 0, so its knot
 * set is invertible), then evaluates props AT that temperature via `atT`. `dT = q/(ṁ·cp)` is a
 * diagnostic only. This removes the determinism ambiguity of a cp-that-varies-with-T march.
 */
import type { LiquidPropTable, SimWarning } from '../../../types';
import { PropsError } from '../../../props/api';
import type { PropsAPI } from '../../../props/api';
import { fcTangents, hermite } from '../satTable';

/** Default number of temperature grid points (props are smooth in T — a small table suffices). */
const DEFAULT_N = 64;
/** Stay this far below `Tsat(P)` so every sampled (T, P) is unambiguously subcooled liquid, K. */
const TSAT_MARGIN_K = 0.5;
/** Fewer valid rows than this ⇒ the table is unusable (caller falls back to uniform-h). */
const MIN_VALID_POINTS = 4;

/** SimWarning code for single-phase liquid-property-range problems (mirrors the module factory). */
export const SP_PROPS_RANGE = 'SP_PROPS_RANGE';

/** One local liquid state (props at a temperature). */
export interface LiquidState {
  T: number; // K
  rho: number; // kg/m³
  mu: number; // Pa·s
  k: number; // W/(m·K)
  cp: number; // J/(kg·K)
}

/**
 * Interpolator over a built LiquidPropTable. `atT(T)` returns props at temperature T (columns
 * interpolated over the T grid); `TfromH(h)` inverts the ascending h column to the local
 * temperature; `hAtT(T)` gives the enthalpy at a temperature (inlet-T → inlet-h resolution);
 * `atH(h)` composes them: `T = TfromH(h)` then props AT that T. Queries outside the table clamp
 * to the nearest endpoint and set the sticky clamp flags.
 */
export interface LiquidInterp {
  atT(T: number): LiquidState;
  TfromH(h: number): number;
  hAtT(T: number): number;
  atH(h: number): LiquidState;
  clampedLow: boolean;
  clampedHigh: boolean;
}

/**
 * Build a subcooled-liquid property table over a linear temperature grid at a single operating
 * pressure. `tHi` is clamped internally to `Tsat(pressure) − TSAT_MARGIN_K` so every row is
 * unambiguously liquid (the buildSatTable-clamps-to-Pcrit discipline). Per-temperature PropsError
 * drops that grid point (rows stay aligned); fewer than MIN_VALID_POINTS valid rows ⇒
 * `{ table: null }` + a critical SP_PROPS_RANGE. Never throws.
 */
export function buildLiquidPropTable(
  props: PropsAPI,
  fluid: string,
  tLo: number,
  tHi: number,
  pressure: number,
  n: number = DEFAULT_N,
): { table: LiquidPropTable | null; warnings: SimWarning[] } {
  const warnings: SimWarning[] = [];
  const count = Math.max(2, Math.floor(n));

  // Saturation temperature at the operating pressure — the boiling-onset reference AND the upper
  // clamp for the liquid band. A failure here is fatal for the table.
  let Tsat: number;
  try {
    Tsat = props.props('T', 'P', pressure, 'Q', 0, fluid);
  } catch (err) {
    if (!(err instanceof PropsError)) throw err;
    warnings.push({
      code: SP_PROPS_RANGE,
      severity: 'critical',
      message: `buildLiquidPropTable('${fluid}'): could not read Tsat at ${pressure} Pa — ${err.message}`,
    });
    return { table: null, warnings };
  }

  const lo = tLo;
  const hi = Math.min(tHi, Tsat - TSAT_MARGIN_K);
  if (!(lo > 0) || !(hi > lo)) {
    warnings.push({
      code: SP_PROPS_RANGE,
      severity: 'critical',
      message:
        `buildLiquidPropTable('${fluid}'): empty liquid temperature range after clamping ` +
        `[${lo}, ${hi}] K (requested [${tLo}, ${tHi}] K; Tsat = ${Tsat.toFixed(2)} K at ${pressure} Pa).`,
    });
    return { table: null, warnings };
  }

  const T: number[] = [];
  const h: number[] = [];
  const rho: number[] = [];
  const mu: number[] = [];
  const k: number[] = [];
  const cp: number[] = [];

  for (let i = 0; i < count; i++) {
    const Ti = lo + ((hi - lo) * i) / (count - 1);
    try {
      const hi_ = props.props('H', 'T', Ti, 'P', pressure, fluid);
      const rhoi = props.props('D', 'T', Ti, 'P', pressure, fluid);
      const mui = props.props('V', 'T', Ti, 'P', pressure, fluid);
      const ki = props.props('L', 'T', Ti, 'P', pressure, fluid);
      const cpi = props.props('C', 'T', Ti, 'P', pressure, fluid);
      T.push(Ti);
      h.push(hi_);
      rho.push(rhoi);
      mu.push(mui);
      k.push(ki);
      cp.push(cpi);
    } catch (err) {
      if (!(err instanceof PropsError)) throw err;
      // Drop this grid point (all columns together so rows stay aligned).
    }
  }

  const valid = T.length;
  if (valid < MIN_VALID_POINTS) {
    warnings.push({
      code: SP_PROPS_RANGE,
      severity: 'critical',
      message:
        `buildLiquidPropTable('${fluid}'): only ${valid}/${count} liquid points computable over ` +
        `[${lo.toFixed(2)}, ${hi.toFixed(2)}] K at ${pressure} Pa (need ≥ ${MIN_VALID_POINTS}).`,
    });
    return { table: null, warnings };
  }

  const table: LiquidPropTable = {
    fluid,
    pressure,
    Tsat,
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
 * A C¹ Fritsch–Carlson interpolator over one ascending knot array `x`, for a set of named
 * columns. Tangents are precomputed once. Queries clamp to [x[0], x[last]] and set the shared
 * sticky clamp flags. Deterministic binary search for the segment.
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

/** Build the C¹ query interpolator over a finished LiquidPropTable. */
export function makeLiquidInterp(table: LiquidPropTable): LiquidInterp {
  const state = { clampedLow: false, clampedHigh: false };
  // Props (and enthalpy) interpolated over the TEMPERATURE grid.
  const byT = makeMultiInterp(table.T, { h: table.h, rho: table.rho, mu: table.mu, k: table.k, cp: table.cp }, state);
  // Temperature inverted from the ascending ENTHALPY grid (cp > 0 ⇒ h monotone in T).
  const byH = makeMultiInterp(table.h, { T: table.T }, state);

  const atT = (T: number): LiquidState => {
    const s = byT(T);
    return { T, rho: s.rho, mu: s.mu, k: s.k, cp: s.cp };
  };
  const TfromH = (h: number): number => byH(h).T;
  const hAtT = (T: number): number => byT(T).h;
  const atH = (h: number): LiquidState => atT(TfromH(h));

  return {
    atT,
    TfromH,
    hAtT,
    atH,
    get clampedLow() {
      return state.clampedLow;
    },
    get clampedHigh() {
      return state.clampedHigh;
    },
  };
}
