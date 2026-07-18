/**
 * E7α — bath per-face h closures (D-E7-2/D-E7-6). Both families produce a per-face h vector
 * (parallel to the wetted-face list, submerged faces only) from a LAGGED wall-temperature field,
 * exactly as flooded/index.ts's evalG does; bath/couple.ts owns the damped-Picard outer loop
 * around them.
 *
 *  - nucleatePool (LN2 pot): the EXACT Cooper closure the flooded solver uses — cooperPoolH at
 *    q = 1 for the prefactor K, then q = (K·ΔT)^(1/0.33), h = q/ΔT (a controlled duplicate of
 *    flooded/index.ts:304-324, D-E7-2). TfluidRef = Tsat.
 *  - naturalConvection (dry-ice/IPA bath): the NEW Churchill-Chu / McAdams closure — properties
 *    evaluated at the FILM temperature T_f = (T_w + T_bath)/2 (D-E7-5), Ra from the typed
 *    per-orientation characteristic length (vertical height for ±x/±y faces, A_s/P for horizontal
 *    faces, D-E7-6), Nu by orientation, h = Nu·k_liq/L_c. TfluidRef = Tbath.
 *
 * PURE per the correlation modules: no CoolProp, no solver calls. The naturalConvection liquid
 * props arrive through the injected BathLiquidProps (the IPA table lands in E7α.3 — closures are
 * unit-tested here with hand-computed fixture props). Determinism: no Date.now / Math.random;
 * arithmetic written 1:1-transliterable for the native mirror.
 */
import {
  churchillChuVerticalNu,
  cooperPoolH,
  horizontalPlateNu,
  rayleigh,
} from '../channels/correlations';

/** Subcooled-liquid state at one temperature (strict SI). */
export interface BathLiquidState {
  rho: number;   // kg/m³
  mu: number;    // Pa·s
  k: number;     // W/(m·K)
  cp: number;    // J/(kg·K)
  beta: number;  // 1/K, volumetric thermal expansion
}

/** Liquid-property source keyed on temperature (IPA table in E7α.3; fixtures in tests). */
export interface BathLiquidProps {
  at(T: number): BathLiquidState;
  /**
   * True iff the temperature is inside the tabulated band (no extrapolation). Optional so
   * hand-built test fixtures need not implement it (absent ⇒ never out of band); the IPA table
   * provides it so the caller can emit BATH_IPA_PROPS_RANGE when a film-T leaves the band.
   */
  inBand?(T: number): boolean;
}

/** A closure-pluggable per-face h map (D-E7-2). */
export interface BathClosure {
  /** Robin Tf and the Rjc reference, K (Tsat for nucleate, Tbath for natural). */
  TfluidRef: number;
  /**
   * Per-face h (W/(m²·K)), parallel to the wetted list; 0 for non-submerged or subcooled faces.
   * `w === null` ⇒ bootstrap (uniform seed), else the exact per-face closure at the lagged wall
   * field w.
   */
  h(w: Float64Array | null): Float64Array;
}

/** Natural-convection bootstrap wall superheat seed, K (the ω=1 map is self-contractive). */
export const BATH_NAT_BOOTSTRAP_DT = 10;

export interface NucleatePoolClosureArgs {
  /** Reduced pressure P/Pcrit, dimensionless. */
  pr: number;
  /** Molar mass in GRAMS PER MOLE (Cooper's fit — SatTable stores kg/mol, ×1000). */
  molarG: number;
  /** Pool saturation temperature, K. */
  Tsat: number;
  /** Submerged mask, parallel to the wetted list (1 = submerged). */
  sub: Uint8Array;
  /** Submerged face count (bootstrap flux denominator). */
  nSubmerged: number;
  /** Face area dx², m². */
  faceArea: number;
  /** Total applied load, W (bootstrap uniform-flux guess). */
  appliedPower: number;
}

/**
 * LN2 nucleate-pool closure — the EXACT Cooper closure (reused from flooded, D-E7-2). Bootstrap
 * (w === null) seeds a uniform flux qpp0 = max(0, appliedPower)/(nSubmerged·faceArea) →
 * cooperPoolH; thereafter q = (K·ΔT)^(1/0.33), h = q/ΔT with K = cooperPoolH(pr, M, 1). A face at
 * or below Tsat gets h = 0 (subcooled → no Robin entry).
 */
export function makeNucleatePoolClosure(a: NucleatePoolClosureArgs): BathClosure {
  const nFaces = a.sub.length;
  // K = 55·pr^0.12·(−log10 pr)^−0.55·M^−0.5, reused from cooperPoolH at q = 1 (1^0.67 = 1).
  const K = cooperPoolH(a.pr, a.molarG, 1);
  return {
    TfluidRef: a.Tsat,
    h(w: Float64Array | null): Float64Array {
      const h = new Float64Array(nFaces);
      if (w === null) {
        const qpp0 = Math.max(0, a.appliedPower) / (a.nSubmerged * a.faceArea);
        const h0 = cooperPoolH(a.pr, a.molarG, qpp0);
        for (let i = 0; i < nFaces; i++) if (a.sub[i] === 1) h[i] = h0;
        return h;
      }
      for (let i = 0; i < nFaces; i++) {
        if (a.sub[i] !== 1) continue;
        const dT = w[i] - a.Tsat;
        if (dT > 0) {
          const q = Math.pow(K * dT, 1 / 0.33);
          h[i] = q / dT;
        }
      }
      return h;
    },
  };
}

export interface NaturalConvectionClosureArgs {
  /** Bath bulk temperature, K. */
  Tbath: number;
  /** Liquid-property source keyed on film temperature. */
  props: BathLiquidProps;
  /** Submerged mask, parallel to the wetted list. */
  sub: Uint8Array;
  /** Outward face-normal index per wetted face (0-5), parallel to the wetted list (D-E7-19). */
  dir: number[];
  /** Vertical characteristic length (submerged height), m — used by ±x/±y faces. */
  Lvertical: number;
  /** Horizontal characteristic length A_s/P, m — used by ±z faces. */
  Lhorizontal: number;
}

/**
 * Dry-ice/IPA natural-convection closure (D-E7-6). Per submerged face i with outward normal
 * dir[i]: ΔT = T_w − T_bath (≤ 0 ⇒ h = 0 — no buoyant drive), properties at the film temperature
 * T_f = (T_w + T_bath)/2, then
 *   vertical (dir 0-3):      L_c = Lvertical,   Nu = churchillChuVerticalNu(Ra, Pr)
 *   horizontal up (dir 5):   L_c = Lhorizontal, Nu = horizontalPlateNu(Ra, up = true)
 *   horizontal down (dir 4): L_c = Lhorizontal, Nu = horizontalPlateNu(Ra, up = false)
 *   h = Nu·k_liq / L_c
 * An invalid L_c (≤ 0) or property gives h = 0 (finite, no NaN). Bootstrap (w === null) evaluates
 * every submerged face at a uniform wall superheat BATH_NAT_BOOTSTRAP_DT above the bath.
 */
export function makeNaturalConvectionClosure(a: NaturalConvectionClosureArgs): BathClosure {
  const nFaces = a.sub.length;

  const faceH = (wallT: number, dir: number): number => {
    const dT = wallT - a.Tbath;
    if (!(dT > 0)) return 0;
    const Lc = dir <= 3 ? a.Lvertical : a.Lhorizontal;
    if (!(Lc > 0)) return 0;
    const Tf = 0.5 * (wallT + a.Tbath);
    const p = a.props.at(Tf);
    if (!(p.rho > 0) || !(p.mu > 0) || !(p.k > 0)) return 0;
    const nu = p.mu / p.rho;
    const Pr = (p.mu * p.cp) / p.k;
    const Ra = rayleigh(p.beta, dT, Lc, Pr, nu);
    const Nu = dir <= 3 ? churchillChuVerticalNu(Ra, Pr) : horizontalPlateNu(Ra, dir === 5);
    return (Nu * p.k) / Lc;
  };

  return {
    TfluidRef: a.Tbath,
    h(w: Float64Array | null): Float64Array {
      const h = new Float64Array(nFaces);
      const bootstrapT = a.Tbath + BATH_NAT_BOOTSTRAP_DT;
      for (let i = 0; i < nFaces; i++) {
        if (a.sub[i] !== 1) continue;
        const wallT = w === null ? bootstrapT : w[i];
        h[i] = faceH(wallT, a.dir[i]);
      }
      return h;
    },
  };
}
