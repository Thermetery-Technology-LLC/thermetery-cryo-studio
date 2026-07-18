/**
 * E7γ.1 — TEC (Peltier) stage PURE model: datasheet→(α,R,K) derivation (D-E7-12), the affine
 * cold-side solve, the composed plate↔TEC coefficients, and the DIRECT affine base-temperature
 * solve with the thermal-runaway guard (D-E7-13/D-E7-20). No solver / no props here — this file
 * is the analytic core, transliterated 1:1 into native/libs/plate/src/tec.cpp.
 *
 * Ideal single-stage model (Thomson effect neglected; Joule heat splits ½/½ hot/cold):
 *   Qc = α·I·Tc − ½·I²·R − K·(Th − Tc)      (cold-side heat pumped)
 *   Qh = α·I·Th + ½·I²·R − K·(Th − Tc)      (hot-side heat rejected) = Qc + P_elec
 *   V  = α·(Th − Tc) + I·R                    P_elec = V·I = Qh − Qc
 * The die dissipates Q_die at the cold face; steady state fixes Qc = Q_die and solves for Tc.
 */
import type { TecStageSpec } from '../../types';

/** Derived ideal-module constants (scaled by the module count) + the datasheet cross-check. */
export interface TecModule {
  /** Seebeck coefficient α, V/K (scaled by modules). */
  alpha: number;
  /** Electrical resistance R, Ω (scaled by modules). */
  R: number;
  /** Thermal conductance K, W/K (scaled by modules). */
  K: number;
  /** Effective module count used (default 1). */
  modules: number;
  /** Datasheet max lift ΔTmax, K (per module; unchanged by the count — a ratio). */
  dtMax: number;
  /** Datasheet max current Imax, A. */
  iMax: number;
  /** Datasheet qMax echoed (per module), W. */
  qMaxDatasheet: number;
  /** Ideal max cooling at ΔT = 0 implied by the derived (α, R) (per module), W. */
  qMaxImplied: number;
}

/**
 * D-E7-12: invert the datasheet maxima (Qmax, ΔTmax, Imax, Vmax at the hot-side reference thRef)
 * to the ideal per-module constants, then scale by `modules` (N modules electrically in series /
 * thermally in parallel at the same drive current: α, R, K each ×N, so Qc/Qh/V/P_elec scale ×N
 * while Tc/Th/ΔT/COP are unchanged). `qMax` is used only as a consistency cross-check (D-E7-12).
 * The arithmetic here is FP-pinned — do not collapse the closed forms to decimals.
 */
export function deriveTecModule(spec: TecStageSpec): TecModule {
  const N = spec.modules !== undefined && spec.modules > 0 ? spec.modules : 1;
  const Th = spec.thRef;
  const dtMax = spec.dtMax;
  const Imax = spec.iMax;
  const Vmax = spec.vMax;
  // Per-module ideal constants (the textbook closed-form inversion, D-E7-12).
  const alpha1 = Vmax / Th;
  const R1 = ((Th - dtMax) * Vmax) / (Th * Imax);
  const K1 = ((Th - dtMax) * Vmax * Imax) / (2 * Th * dtMax);
  // qMax cross-check (per module): Qc,max(ΔT = 0) = α·Imax·Th − ½·Imax²·R.
  const qMaxImplied = alpha1 * Imax * Th - 0.5 * Imax * Imax * R1;
  return {
    alpha: N * alpha1,
    R: N * R1,
    K: N * K1,
    modules: N,
    dtMax,
    iMax: Imax,
    qMaxDatasheet: spec.qMax,
    qMaxImplied,
  };
}

/**
 * A datasheet is USABLE for the ideal derivation only when the maxima are physical: all finite and
 * positive, the hot-side reference strictly above the max lift (`thRef > dtMax`, else R/K go
 * negative), a non-negative drive current, and a positive module count when present. An unusable
 * spec is treated as a plain load and flagged TEC_DATASHEET_INCONSISTENT rather than fed to the
 * derivation (which would produce NaN/negative constants).
 */
export function tecSpecUsable(spec: TecStageSpec): boolean {
  const finite = (x: number): boolean => Number.isFinite(x);
  if (![spec.qMax, spec.dtMax, spec.iMax, spec.vMax, spec.thRef, spec.current].every(finite)) return false;
  if (!(spec.qMax > 0) || !(spec.dtMax > 0) || !(spec.iMax > 0) || !(spec.vMax > 0)) return false;
  if (!(spec.thRef > spec.dtMax)) return false;
  if (!(spec.current >= 0)) return false;
  if (spec.modules !== undefined && !(spec.modules > 0)) return false;
  return true;
}

/** Relative tolerance for the qMax datasheet cross-check (D-E7-12) — allows normal datasheet spread. */
export const TEC_QMAX_REL_TOL = 0.15;

/** True when the datasheet qMax disagrees with the derived-implied qMax beyond TEC_QMAX_REL_TOL. */
export function tecDatasheetInconsistent(mod: TecModule): boolean {
  const denom = Math.max(Math.abs(mod.qMaxDatasheet), 1e-9);
  return Math.abs(mod.qMaxImplied - mod.qMaxDatasheet) / denom > TEC_QMAX_REL_TOL;
}

/** Cold-side state at a known plate-base temperature Th and fixed die load Q_die (D-E7-13). */
export interface TecColdSide {
  /** Cold-side (die-junction) temperature, K. */
  Tc: number;
  /** Cold-side heat pumped (= Q_die), W. */
  Qc: number;
  /** Hot-side heat rejected into the plate, W. */
  Qh: number;
  /** Electrical power drawn, W (= Qh − Qc). */
  powerElec: number;
  /** Terminal voltage, V. */
  V: number;
  /** Coefficient of performance Qc/P_elec, or undefined when P_elec ≤ 0 (D-E7-21). */
  COP: number | undefined;
}

/**
 * The affine cold-side solve (D-E7-13): with Th known and the cold load fixed at Q_die,
 *   Tc = (Q_die + ½·I²·R + K·Th) / (α·I + K),
 * then Qh = Q_die + α·I·(Th − Tc) + I²·R (die power + electrical power). COP is finite-guarded.
 */
export function tecColdSide(mod: TecModule, current: number, Qdie: number, Th: number): TecColdSide {
  const { alpha, R, K } = mod;
  const I = current;
  const aI = alpha * I;
  const Tc = (Qdie + 0.5 * I * I * R + K * Th) / (aI + K);
  const Qc = Qdie;
  const Qh = Qdie + aI * (Th - Tc) + I * I * R;
  const powerElec = Qh - Qc;
  const V = alpha * (Th - Tc) + I * R;
  const COP = powerElec > 0 ? Qc / powerElec : undefined;
  return { Tc, Qc, Qh, powerElec, V, COP };
}

/**
 * The TEC-side affine coefficients of Qh in Th at fixed current (D-E7-20): Qh = C·Th + d, where
 *   C = (α·I)² / (α·I + K)   (> 0 — the positive-feedback gain),
 *   d = Q_die + I²·R − α·I·(Q_die + ½·I²·R)/(α·I + K).
 */
export interface TecCoeff {
  C: number;
  d: number;
}
export function tecCoefficients(mod: TecModule, current: number, Qdie: number): TecCoeff {
  const { alpha, R, K } = mod;
  const I = current;
  const aI = alpha * I;
  const C = (aI * aI) / (aI + K);
  const d = Qdie + I * I * R - (aI * (Qdie + 0.5 * I * I * R)) / (aI + K);
  return { C, d };
}

/**
 * The DIRECT affine base-temperature solve (D-E7-20). The plate gives Th = A·Qh + b (A the
 * rect-to-rect thermal-response matrix, b the base temps under the TEC rects from all NON-TEC
 * loads + fluid), and the TEC gives Qh = diag(C)·Th + d. Substituting,
 *   (I − A·diag(C))·Th = A·d + b,
 * solved directly. Because A ≥ 0 (heat added anywhere raises every base temp) and C > 0, the
 * feedback matrix G = A·diag(C) is non-negative; when its spectral radius < 1 (stable) M = I − G
 * is a nonsingular M-matrix and Gaussian elimination WITHOUT pivoting has strictly positive
 * pivots. A pivot ≤ 0 is therefore the deterministic signature of ρ(G) ≥ 1 — the PHYSICAL
 * thermal-runaway state (D-E7-20), not an iteration cap. For n = 1 this reduces to the scalar
 * `1 − A·C ≤ 0` guard.
 */
export interface DirectSolveResult {
  /** Solved base temperatures per TEC rect, K. Empty on runaway. */
  Th: number[];
  /** True ⇒ ρ(A·diag(C)) ≥ 1 (a pivot went non-positive): thermal runaway, no steady state. */
  runaway: boolean;
  /** The scalar feedback gain A·C (n = 1 only) — the honest runaway quantity for the single-rect
   * message. NaN for n ≥ 2, where the criterion is a non-positive Gaussian pivot, not a diagonal
   * gain (F2/parity#5/contracts#4: the max diagonal A[r][r]·C[r] can be < 1 while ρ ≥ 1). */
  feedbackGain: number;
  /**
   * Matrix-case runaway signal (n ≥ 2 only, F2): the non-positive Gaussian pivot that tripped the
   * guard (the Schur-complement diagonal ≤ 0 ⇔ ρ(A·diag C) ≥ 1) and the rect index where it went
   * non-positive. Post-assigned only on a matrix runaway; the message reports these instead of a
   * diagonal gain masquerading as "A·C ≥ 1".
   */
  runawayPivot?: number;
  runawayIndex?: number;
}
export function directSolveBaseTemps(A: number[][], b: number[], C: number[], d: number[]): DirectSolveResult {
  const n = b.length;
  // Scalar fast path (the common single-TEC-rect case) — exact and unambiguous.
  if (n === 1) {
    const ac = A[0][0] * C[0];
    if (1 - ac <= 0) return { Th: [], runaway: true, feedbackGain: ac };
    const Th = (A[0][0] * d[0] + b[0]) / (1 - ac);
    return { Th: [Th], runaway: false, feedbackGain: ac };
  }
  // General n×n: M = I − A·diag(C), rhs = A·d + b; no-pivot Gaussian elimination.
  const M: number[][] = [];
  const rhs: number[] = [];
  for (let r = 0; r < n; r++) {
    const row = new Array<number>(n);
    for (let s = 0; s < n; s++) row[s] = (r === s ? 1 : 0) - A[r][s] * C[s];
    let adSum = 0;
    for (let s = 0; s < n; s++) adSum += A[r][s] * d[s];
    M.push(row);
    rhs.push(adSum + b[r]);
  }
  // Forward elimination (no pivoting — stable for the M-matrix; a non-positive pivot ⇒ runaway).
  // The failing pivot IS the spectral-radius-relevant quantity (Z-matrix: pivot ≤ 0 ⇔ ρ ≥ 1), so
  // it — not the max diagonal gain — is what the runaway message reports (F2/parity#5/contracts#4).
  for (let p = 0; p < n; p++) {
    const pivot = M[p][p];
    if (pivot <= 0) return { Th: [], runaway: true, feedbackGain: NaN, runawayPivot: pivot, runawayIndex: p };
    for (let r = p + 1; r < n; r++) {
      const factor = M[r][p] / pivot;
      for (let s = p; s < n; s++) M[r][s] -= factor * M[p][s];
      rhs[r] -= factor * rhs[p];
    }
  }
  // Back substitution.
  const Th = new Array<number>(n);
  for (let r = n - 1; r >= 0; r--) {
    let acc = rhs[r];
    for (let s = r + 1; s < n; s++) acc -= M[r][s] * Th[s];
    Th[r] = acc / M[r][r];
  }
  return { Th, runaway: false, feedbackGain: NaN };
}
