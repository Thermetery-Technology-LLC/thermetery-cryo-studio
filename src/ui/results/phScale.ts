/**
 * Pure scaling/axis math for the P-h diagram (results module).
 * Inputs are strict SI (J/kg, Pa); outputs are SVG pixel coordinates or
 * tick values. Kept free of React/DOM so it can be unit-tested directly.
 *
 * Every function must be total: garbage in (NaN, Infinity, empty, degenerate
 * domains) yields a safe finite result — the diagram must never emit NaN paths.
 */

export interface PhDomain {
  /** Specific enthalpy range, J/kg. */
  hMin: number;
  hMax: number;
  /** Pressure range, Pa (always > 0; y axis is log10). */
  pMin: number;
  pMax: number;
}

export interface PlotMargin {
  left: number;
  right: number;
  top: number;
  bottom: number;
}

export interface PhScale {
  domain: PhDomain;
  /** Plot rectangle in pixels: x0/y0 = left/top, x1/y1 = right/bottom. */
  plot: { x0: number; x1: number; y0: number; y1: number };
  /** Enthalpy (J/kg) -> pixel x. */
  x: (h: number) => number;
  /** Pressure (Pa) -> pixel y (log10 axis, higher P is higher on screen). */
  y: (P: number) => number;
}

/** Used when no finite data exists at all (e.g. dome missing AND cycle empty). */
export const FALLBACK_DOMAIN: PhDomain = {
  hMin: 0,
  hMax: 5e5, // 0..500 kJ/kg
  pMin: 0.5e5, // 0.5 bar
  pMax: 50e5, // 50 bar
};

const isFin = (v: number): boolean => Number.isFinite(v);

/**
 * Compute an autoscaled domain from any mix of dome/cycle/extra samples.
 * Non-finite values and non-positive pressures are ignored. Degenerate spans
 * (single point, all-equal) are expanded so the scale never divides by zero.
 */
export function computePhDomain(hValues: number[], pValues: number[]): PhDomain {
  const hs = hValues.filter(isFin);
  const ps = pValues.filter((v) => isFin(v) && v > 0);

  let hMin: number;
  let hMax: number;
  if (hs.length === 0) {
    hMin = FALLBACK_DOMAIN.hMin;
    hMax = FALLBACK_DOMAIN.hMax;
  } else {
    hMin = Math.min(...hs);
    hMax = Math.max(...hs);
  }
  if (hMax - hMin <= 0) {
    // degenerate: expand around the value
    const pad = Math.max(Math.abs(hMin) * 0.1, 2e4);
    hMin -= pad;
    hMax += pad;
  }
  const hPad = (hMax - hMin) * 0.06;
  hMin -= hPad;
  hMax += hPad;

  let pMin: number;
  let pMax: number;
  if (ps.length === 0) {
    pMin = FALLBACK_DOMAIN.pMin;
    pMax = FALLBACK_DOMAIN.pMax;
  } else {
    pMin = Math.min(...ps);
    pMax = Math.max(...ps);
  }
  if (pMax <= pMin) {
    // degenerate: expand one decade-ish around the value
    pMin /= 2;
    pMax *= 2;
  }
  // multiplicative padding (log axis)
  const f = Math.pow(pMax / pMin, 0.05);
  pMin /= f;
  pMax *= f;

  return { hMin, hMax, pMin, pMax };
}

/** Repair a domain so makePhScale can never produce NaN. Exported for tests. */
export function sanitizePhDomain(domain: PhDomain): PhDomain {
  let { hMin, hMax, pMin, pMax } = domain;
  if (!isFin(hMin) || !isFin(hMax) || hMax <= hMin) {
    hMin = FALLBACK_DOMAIN.hMin;
    hMax = FALLBACK_DOMAIN.hMax;
  }
  if (!isFin(pMin) || !isFin(pMax) || pMin <= 0 || pMax <= pMin) {
    pMin = FALLBACK_DOMAIN.pMin;
    pMax = FALLBACK_DOMAIN.pMax;
  }
  return { hMin, hMax, pMin, pMax };
}

/** Build pixel mapping for a linear-h / log10-P plot area. */
export function makePhScale(
  rawDomain: PhDomain,
  width: number,
  height: number,
  margin: PlotMargin,
): PhScale {
  const domain = sanitizePhDomain(rawDomain);
  const x0 = margin.left;
  const x1 = Math.max(width - margin.right, x0 + 1);
  const y0 = margin.top;
  const y1 = Math.max(height - margin.bottom, y0 + 1);
  const logLo = Math.log10(domain.pMin);
  const logHi = Math.log10(domain.pMax);
  const hSpan = domain.hMax - domain.hMin;
  const logSpan = logHi - logLo;
  return {
    domain,
    plot: { x0, x1, y0, y1 },
    x: (h: number) => x0 + ((h - domain.hMin) / hSpan) * (x1 - x0),
    y: (P: number) => y1 - ((Math.log10(P) - logLo) / logSpan) * (y1 - y0),
  };
}

/**
 * Pressure tick values in BAR for a log axis, 1-2-5 per decade
 * (yields 0.5, 1, 2, 5, 10, 20, 50 ... within range). Falls back to a finer
 * integer-mantissa grid for narrow ranges, then to the raw endpoints, so at
 * least two ticks are returned for any valid range.
 */
export function pressureTicksBar(pMinPa: number, pMaxPa: number): number[] {
  if (!isFin(pMinPa) || !isFin(pMaxPa) || pMinPa <= 0 || pMaxPa <= pMinPa) return [];
  const lo = pMinPa / 1e5;
  const hi = pMaxPa / 1e5;

  const collect = (mantissas: number[]): number[] => {
    const out: number[] = [];
    const kLo = Math.floor(Math.log10(lo)) - 1;
    const kHi = Math.ceil(Math.log10(hi)) + 1;
    for (let k = kLo; k <= kHi; k++) {
      const dec = Math.pow(10, k);
      for (const m of mantissas) {
        const v = m * dec;
        if (v >= lo * (1 - 1e-9) && v <= hi * (1 + 1e-9)) out.push(v);
      }
    }
    return out;
  };

  let ticks = collect([1, 2, 5]);
  if (ticks.length < 2) ticks = collect([1, 1.5, 2, 2.5, 3, 4, 5, 6, 7, 8, 9]);
  if (ticks.length < 2) ticks = [lo, hi];
  return [...new Set(ticks)].sort((a, b) => a - b);
}

/**
 * "Nice" enthalpy tick values in J/kg for a linear axis; aims for
 * approximately `target` ticks. Returns [] for degenerate input.
 */
export function enthalpyTicks(hMin: number, hMax: number, target = 6): number[] {
  if (!isFin(hMin) || !isFin(hMax) || hMax <= hMin || !(target > 0)) return [];
  const rawStep = (hMax - hMin) / target;
  const mag = Math.pow(10, Math.floor(Math.log10(rawStep)));
  let step = mag * 10;
  for (const m of [1, 2, 2.5, 5, 10]) {
    if (mag * m >= rawStep) {
      step = mag * m;
      break;
    }
  }
  if (!isFin(step) || step <= 0) return [];
  const ticks: number[] = [];
  const first = Math.ceil(hMin / step) * step;
  for (let v = first, i = 0; v <= hMax + step * 1e-6 && i < 100; v += step, i++) {
    ticks.push(v);
  }
  return ticks;
}

/**
 * Build an SVG path string from pixel points, silently dropping any
 * non-finite point. Returns '' when fewer than 2 valid points remain —
 * callers can render nothing instead of a NaN path.
 */
export function svgPath(points: Array<[number, number]>, close = false): string {
  const pts = points.filter(([x, y]) => isFin(x) && isFin(y));
  if (pts.length < 2) return '';
  const d = pts
    .map(([x, y], i) => `${i === 0 ? 'M' : 'L'}${x.toFixed(2)} ${y.toFixed(2)}`)
    .join(' ');
  return close ? `${d} Z` : d;
}

/**
 * Pressure floor for plotting a saturation dome. CoolProp domes extend down to
 * the fluid's EOS limit (nano-bar for propane), which would stretch a log axis
 * into a wall of "0" ticks. Anchor the floor a fixed factor below the lowest
 * pressure that matters to the reader (cycle points + cascade band), with an
 * absolute floor for safety when no cycle exists.
 */
export function domePressureFloor(
  relevantPs: number[],
  factor = 6,
  absFloorPa = 2000,
): number {
  const ps = relevantPs.filter((v) => isFin(v) && v > 0);
  if (ps.length === 0) return absFloorPa;
  return Math.max(Math.min(...ps) / factor, absFloorPa);
}

/** Dome arrays restricted to samples with P >= floorPa (order preserved). */
export function filterDomeToFloor(
  dome: { P: number[]; Tbubble: number[]; Tdew: number[]; hLiq: number[]; hVap: number[] },
  floorPa: number,
): { P: number[]; Tbubble: number[]; Tdew: number[]; hLiq: number[]; hVap: number[] } {
  const keep: number[] = [];
  for (let i = 0; i < dome.P.length; i++) if (dome.P[i] >= floorPa) keep.push(i);
  const pick = (a: number[]): number[] => keep.map((i) => a[i]).filter(isFin);
  return {
    P: keep.map((i) => dome.P[i]),
    Tbubble: pick(dome.Tbubble),
    Tdew: pick(dome.Tdew),
    hLiq: pick(dome.hLiq),
    hVap: pick(dome.hVap),
  };
}

/**
 * Saturation dome outline as (h, P) pairs: bubble line from low P up to the
 * critical region, then dew line back down — the two branches join at the top.
 */
export function domeOutlinePoints(dome: {
  P: number[];
  hLiq: number[];
  hVap: number[];
}): Array<[number, number]> {
  const n = Math.min(dome.P.length, dome.hLiq.length, dome.hVap.length);
  const pts: Array<[number, number]> = [];
  for (let i = 0; i < n; i++) pts.push([dome.hLiq[i], dome.P[i]]);
  for (let i = n - 1; i >= 0; i--) pts.push([dome.hVap[i], dome.P[i]]);
  return pts;
}
