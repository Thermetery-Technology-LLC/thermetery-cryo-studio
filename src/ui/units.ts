/**
 * SI ↔ display unit conversion + formatting. Contract — do not edit.
 * The store and engine are SI-only; use these ONLY at the presentation boundary.
 */

export const KC = 273.15;

export const toC = (K: number): number => K - KC;
export const fromC = (C: number): number => C + KC;
export const toBar = (Pa: number): number => Pa / 1e5;
export const fromBar = (bar: number): number => bar * 1e5;
export const toKPa = (Pa: number): number => Pa / 1e3;
export const toKJkg = (Jkg: number): number => Jkg / 1e3;
export const toGs = (kgs: number): number => kgs * 1e3;
export const toMm = (m: number): number => m * 1e3;
export const fromMm = (mm: number): number => mm / 1e3;
export const toCm3 = (m3: number): number => m3 * 1e6;
export const fromCm3 = (cm3: number): number => cm3 / 1e6;
export const toRpm = (revPerS: number): number => revPerS * 60;
export const fromRpm = (rpm: number): number => rpm / 60;

const nf = (digits: number) =>
  new Intl.NumberFormat('en-US', { maximumFractionDigits: digits, minimumFractionDigits: 0 });

export const fmt = (v: number, digits = 2): string =>
  Number.isFinite(v) ? nf(digits).format(v) : '—';

export const fmtT = (K: number, digits = 1): string => `${fmt(toC(K), digits)} °C`;
export const fmtP = (Pa: number, digits = 2): string => `${fmt(toBar(Pa), digits)} bar`;
export const fmtQ = (W: number, digits = 0): string =>
  Math.abs(W) >= 10000 ? `${fmt(W / 1000, 2)} kW` : `${fmt(W, digits)} W`;
export const fmtH = (Jkg: number, digits = 1): string => `${fmt(toKJkg(Jkg), digits)} kJ/kg`;
export const fmtMdot = (kgs: number, digits = 2): string => `${fmt(toGs(kgs), digits)} g/s`;
export const fmtUA = (WK: number, digits = 1): string => `${fmt(WK, digits)} W/K`;
export const fmtCOP = (v: number, digits = 2): string => fmt(v, digits);
export const fmtK = (K: number, digits = 1): string => `${fmt(K, digits)} K`;
export const fmtMm = (m: number, digits = 1): string => `${fmt(toMm(m), digits)} mm`;
export const fmtRes = (KW: number, digits = 4): string => `${fmt(KW, digits)} K/W`;
/** Pressure *drop* (e.g. line loss), Pa → kPa — distinct scale from fmtP's bar. */
export const fmtDeltaP = (Pa: number, digits = 1): string => `${fmt(toKPa(Pa), digits)} kPa`;
/** E7δ bath boil-off rate readout, already in L/h (BathResult.boiloffLh). */
export const fmtBoiloff = (Lh: number, digits = 2): string => `${fmt(Lh, digits)} L/h`;
/** E7δ quasi-static time-to-dry, s → h/min/s (the largest sensible unit; '—' when non-finite). */
export const fmtTimeToDry = (s: number): string => {
  if (!Number.isFinite(s)) return '—';
  if (s >= 3600) return `${fmt(s / 3600, 1)} h`;
  if (s >= 60) return `${fmt(s / 60, 1)} min`;
  return `${fmt(s, 0)} s`;
};
/** E7δ CHF margin: the dimensionless peak-flux / Zuber-CHF ratio (BathResult.chfRatio). */
export const fmtChfRatio = (ratio: number, digits = 2): string => fmt(ratio, digits);
