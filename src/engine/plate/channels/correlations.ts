/**
 * M7.2 — boiling / single-phase heat-transfer correlations for the E1
 * per-channel two-phase march.
 *
 * PURE module: no CoolProp, no imports beyond types. Every function takes a
 * plain-object or scalar input in STRICT SI UNITS (Pa, K, W, m, kg/s, kg/m³,
 * W/(m²·K), W/(m·K), J/kg …) — with ONE loudly-flagged exception documented at
 * each call site: the pool-boiling molar-mass argument is in GRAMS PER MOLE
 * (g/mol), because Cooper's 1984 dimensional fit is written for M in g/mol. See
 * `cooperPoolH` — do NOT pass kg/mol there.
 *
 * Determinism: no Date.now / Math.random, no runtime-adaptive iteration, no
 * NaN. Singularities (x→0, x→1 give ∞ in Xtt / Co; pr→1 gives 0 in the Cooper
 * −log10 term; qpp=0 gives Bo=0) are guarded so every path returns a finite
 * number — failures in the caller surface as SimWarning, never as NaN here.
 *
 * Sources (each constant is annotated inline; a reviewer checks every one):
 *  - Gungor & Winterton 1986  (Int. J. Heat Mass Transfer 29(3) 351–358):
 *      flow-boiling enhancement/suppression E, S; the horizontal Froude
 *      corrections; the 24000·Bo^1.16 + 1.37·(1/Xtt)^0.86 enhancement and the
 *      1.15e-6·E²·ReL^1.17 suppression.
 *  - Cooper 1984  (Adv. Heat Transfer, reduced-pressure pool boiling):
 *      h = 55·pr^0.12·(−log10 pr)^−0.55·M^−0.5·q^0.67, Rp = 1 µm standard.
 *  - Kandlikar 1990  (J. Heat Transfer 112 219–228): convective + nucleate
 *      flow-boiling branches, fluid-dependent Ffl, horizontal Froude factor.
 *  - Gnielinski 1976  (Int. Chem. Eng. 16 359–368): transitional/turbulent Nu.
 *  - Dittus & Boelter 1930  (Univ. Calif. Publ. Eng. 2 443): Nu = 0.023 Re^0.8 Pr^0.4.
 *  - Zuber 1959  (AECU-4439, flat-plate critical heat flux).
 */

// ---------------------------------------------------------------------------
// Numerical guards
// ---------------------------------------------------------------------------

/**
 * Quality clamp. Xtt (Gungor-Winterton) and Co (Kandlikar) both contain a
 * ((1-x)/x) factor that diverges to +∞ as x→0 and to 0 as x→1; the raised
 * powers then give ∞ or 0 downstream. Clamping x into [X_MIN, 1-X_MIN] before
 * those factors keeps every result finite while leaving the physically
 * interesting mid-quality range (where boiling correlations are validated)
 * untouched. 1e-6 is far below any bin the march resolves.
 */
const X_MIN = 1e-6;

/** Clamp vapor quality into (0,1) so the Xtt / Co singularities never fire. */
function clampQuality(x: number): number {
  if (x < X_MIN) return X_MIN;
  if (x > 1 - X_MIN) return 1 - X_MIN;
  return x;
}

// ---------------------------------------------------------------------------
// Single-phase Nusselt correlations
// ---------------------------------------------------------------------------

/**
 * Dittus–Boelter (1930) turbulent single-phase Nusselt number.
 * Nu = 0.023·Re^0.8·Pr^0.4 (heating exponent 0.4 on Pr).
 * Re, Pr dimensionless → Nu dimensionless.
 */
export function dittusBoelterNu(Re: number, Pr: number): number {
  // 0.023, 0.8, 0.4 are the Dittus–Boelter 1930 constants (heating: Pr^0.4).
  return 0.023 * Math.pow(Re, 0.8) * Math.pow(Pr, 0.4);
}

/**
 * Fully-developed laminar Nusselt number for a circular duct with constant
 * wall heat flux (Nu = 48/11 = 4.3636…). Used below Re = 2300.
 */
export const LAMINAR_NU = 4.36;

/**
 * Gnielinski (1976) transitional/turbulent single-phase Nusselt number.
 *   f  = (0.79·ln(Re) − 1.64)^−2                        (Petukhov friction form)
 *   Nu = (f/8)(Re − 1000)·Pr / (1 + 12.7·√(f/8)·(Pr^(2/3) − 1))
 * Re, Pr dimensionless → Nu dimensionless. Valid ~3000 < Re < 5e6.
 */
export function gnielinskiNu(Re: number, Pr: number): number {
  // 0.79 and 1.64: Gnielinski 1976 Petukhov-type friction factor.
  const f = Math.pow(0.79 * Math.log(Re) - 1.64, -2);
  // 1000, 12.7, 2/3: Gnielinski 1976 turbulent Nu correlation.
  const fOver8 = f / 8;
  return (fOver8 * (Re - 1000) * Pr) / (1 + 12.7 * Math.sqrt(fOver8) * (Math.pow(Pr, 2 / 3) - 1));
}

/**
 * Blended single-phase Nusselt number across the laminar→turbulent transition:
 *   Re < 2300           → LAMINAR_NU (4.36)
 *   Re > 4000           → Gnielinski(Re, Pr)
 *   2300 ≤ Re ≤ 4000    → LINEAR blend in Re between LAMINAR_NU and
 *                         Gnielinski(4000, Pr).
 *
 * The blend is C0-continuous at BOTH endpoints by construction (test-asserted
 * to ±1e-9): at Re=2300 it equals LAMINAR_NU exactly, at Re=4000 it equals
 * Gnielinski(4000,Pr) exactly. Because Gnielinski(4000,Pr) > LAMINAR_NU for the
 * Pr of interest and the interpolation is linear, the blend is monotone in Re.
 * The fixed anchor Gnielinski(4000,Pr) (rather than Gnielinski(Re,Pr)) keeps the
 * transition a straight line, which is what guarantees monotonicity.
 */
export function singlePhaseNu(Re: number, Pr: number): number {
  if (Re < 2300) return LAMINAR_NU;
  if (Re > 4000) return gnielinskiNu(Re, Pr);
  // Linear blend: t=0 at Re=2300 (laminar end), t=1 at Re=4000 (turbulent end).
  const t = (Re - 2300) / (4000 - 2300);
  const nuTurb = gnielinskiNu(4000, Pr);
  return (1 - t) * LAMINAR_NU + t * nuTurb;
}

// ---------------------------------------------------------------------------
// Pool boiling — Cooper (1984)
// ---------------------------------------------------------------------------

/**
 * Cooper (1984) reduced-pressure pool-boiling coefficient (Rp = 1 µm standard
 * surface roughness, so the Rp^0.2·(…) roughness term collapses to 1):
 *   h = 55·pr^0.12·(−log10 pr)^−0.55·M^−0.5·q^0.67      [W/(m²·K)]
 *
 * UNITS — READ CAREFULLY:
 *   pr    reduced pressure P/Pcrit, dimensionless (0,1)
 *   M     molar mass in GRAMS PER MOLE (g/mol) — NOT kg/mol. Cooper's fit is
 *         dimensional and calibrated for M in g/mol (e.g. water 18, R134a 102).
 *         Passing kg/mol (0.018, 0.102) silently inflates h by ~31×. The E1
 *         SatTable stores molarMass in kg/mol, so callers MUST multiply by 1000.
 *   qpp   wall heat flux, W/m²
 *   →     h in W/(m²·K)
 *
 * Guard: qpp=0 ⇒ q^0.67 = 0 ⇒ h = 0 (finite, no NaN). pr is clamped just below
 * 1 so −log10(pr) stays strictly positive (at pr=1 the term is 0 and h→∞); the
 * clamp keeps h finite for near-critical inputs.
 */
export function cooperPoolH(pr: number, mGramsPerMol: number, qpp: number): number {
  // qpp=0 short-circuits to 0 (Bo=0 path): 0^0.67 is 0 in JS but be explicit.
  if (qpp <= 0) return 0;
  // Clamp pr into (0,1) so −log10(pr) is finite and strictly positive.
  const prC = pr < X_MIN ? X_MIN : pr > 1 - X_MIN ? 1 - X_MIN : pr;
  const negLog10 = -Math.log10(prC); // > 0 for prC < 1
  // 55, 0.12, −0.55, −0.5, 0.67: Cooper 1984 constants (Rp=1µm ⇒ roughness term 1).
  return 55 * Math.pow(prC, 0.12) * Math.pow(negLog10, -0.55) * Math.pow(mGramsPerMol, -0.5) * Math.pow(qpp, 0.67);
}

// ---------------------------------------------------------------------------
// Froude number
// ---------------------------------------------------------------------------

/**
 * Liquid Froude number Fr = G² / (ρF²·g·Dh), used by the horizontal-flow
 * stratification corrections in both Gungor-Winterton and Kandlikar.
 *   G     mass flux, kg/(m²·s)
 *   rhoF  liquid density, kg/m³
 *   Dh    hydraulic diameter, m
 *   →     dimensionless
 * g = 9.81 m/s².
 */
export function froudeL(G: number, rhoF: number, Dh: number): number {
  return (G * G) / (rhoF * rhoF * 9.81 * Dh);
}

// ---------------------------------------------------------------------------
// Gungor–Winterton (1986)
// ---------------------------------------------------------------------------

/** Input properties for the Gungor-Winterton factor bundle (strict SI). */
export interface GWInput {
  /** Mass flux, kg/(m²·s). */
  G: number;
  /** Vapor quality, dimensionless (clamped internally into [1e-6, 1−1e-6]). */
  x: number;
  /** Hydraulic diameter, m. */
  Dh: number;
  /** Wall heat flux, W/m². */
  qpp: number;
  /** Liquid density, kg/m³. */
  rhoF: number;
  /** Vapor density, kg/m³. */
  rhoG: number;
  /** Liquid dynamic viscosity, Pa·s. */
  muF: number;
  /** Vapor dynamic viscosity, Pa·s. */
  muG: number;
  /** Liquid thermal conductivity, W/(m·K). */
  kF: number;
  /** Liquid Prandtl number, dimensionless. */
  PrF: number;
  /** Latent heat of vaporization, J/kg. */
  hfg: number;
  /** Horizontal channel (default true) ⇒ apply the Froude stratification correction. */
  horizontal?: boolean;
}

/** Gungor-Winterton intermediate factors. */
export interface GWFactors {
  /** Liquid-only Reynolds number G·(1−x)·Dh/muF, clamped ≥ 50. */
  ReL: number;
  /** Liquid-only Dittus–Boelter coefficient, W/(m²·K). */
  hL: number;
  /** Boiling number qpp/(G·hfg), dimensionless. */
  Bo: number;
  /** Lockhart–Martinelli turbulent–turbulent parameter, dimensionless. */
  Xtt: number;
  /** Two-phase convective enhancement factor (Froude-corrected if horizontal). */
  E: number;
  /** Nucleate-boiling suppression factor (Froude-corrected if horizontal). */
  S: number;
  /** Liquid Froude number used for the correction (always reported). */
  Fr: number;
}

/**
 * Gungor–Winterton (1986) intermediate factors.
 *
 *   ReL = G·(1−x)·Dh / muF                    (clamped ≥ 50 — see below)
 *   hL  = dittusBoelterNu(ReL, PrF)·kF / Dh
 *   Bo  = qpp / (G·hfg)
 *   Xtt = ((1−x)/x)^0.9 · (rhoG/rhoF)^0.5 · (muF/muG)^0.1
 *   E   = 1 + 24000·Bo^1.16 + 1.37·(1/Xtt)^0.86
 *   S   = 1 / (1 + 1.15e-6·E²·ReL^1.17)
 *
 * Horizontal correction (default horizontal=true) applied only when Fr < 0.05:
 *   E *= Fr^(0.1 − 2·Fr)      (stratification weakens convective enhancement)
 *   S *= √Fr                  (and weakens suppression, i.e. boosts nucleate)
 * At Fr ≥ 0.05, or when horizontal=false, no correction (multipliers = 1).
 *
 * ReL clamp: at very low mass flux / near x→1 the liquid Reynolds number can
 * drop to a handful; clamping to ≥ 50 keeps hL and the E,S powers physically
 * sane and prevents the Dittus–Boelter extrapolation from collapsing hL to a
 * near-zero value. 50 is the conventional liquid-only floor for this class.
 */
export function gwFactors(inp: GWInput): GWFactors {
  const xC = clampQuality(inp.x);
  // ReL clamped ≥ 50 (liquid-only floor).
  let ReL = (inp.G * (1 - xC) * inp.Dh) / inp.muF;
  if (ReL < 50) ReL = 50;

  const hL = (dittusBoelterNu(ReL, inp.PrF) * inp.kF) / inp.Dh;
  const Bo = inp.qpp / (inp.G * inp.hfg);

  // Lockhart–Martinelli Xtt: exponents 0.9, 0.5, 0.1 (Gungor-Winterton 1986).
  const Xtt =
    Math.pow((1 - xC) / xC, 0.9) * Math.pow(inp.rhoG / inp.rhoF, 0.5) * Math.pow(inp.muF / inp.muG, 0.1);

  // E: 24000, 1.16, 1.37, 0.86 (Gungor-Winterton 1986 enhancement factor).
  let E = 1 + 24000 * Math.pow(Bo, 1.16) + 1.37 * Math.pow(1 / Xtt, 0.86);
  // S: 1.15e-6, 1.17 (Gungor-Winterton 1986 suppression factor).
  let S = 1 / (1 + 1.15e-6 * E * E * Math.pow(ReL, 1.17));

  const Fr = froudeL(inp.G, inp.rhoF, inp.Dh);
  const horizontal = inp.horizontal ?? true;
  // Horizontal Froude stratification correction, threshold Fr < 0.05
  // (Gungor-Winterton 1986). Exponent 0.1−2·Fr on E; √Fr on S.
  if (horizontal && Fr < 0.05) {
    E *= Math.pow(Fr, 0.1 - 2 * Fr);
    S *= Math.sqrt(Fr);
  }

  return { ReL, hL, Bo, Xtt, E, S, Fr };
}

/** Input for the full Gungor-Winterton coefficient: GW factors + pool-boiling props. */
export interface GungorWintertonInput extends GWInput {
  /** Reduced pressure P/Pcrit for the Cooper pool term, dimensionless. */
  pr: number;
  /** Molar mass in GRAMS PER MOLE (g/mol) for the Cooper term — see cooperPoolH. */
  mGramsPerMol: number;
}

/**
 * Full Gungor–Winterton (1986) two-phase flow-boiling coefficient:
 *   h = E·hL + S·h_pool                       [W/(m²·K)]
 * where h_pool is the Cooper (1984) pool-boiling coefficient. This is the
 * enhancement/suppression additive form (superposition of convective boiling
 * E·hL and suppressed nucleate boiling S·h_pool).
 *
 * qpp = 0 guard: Bo = 0, and cooperPoolH returns 0, so h = E(Bo=0)·hL exactly —
 * a pure single-phase-like convective value with no NaN from the −log10 or Bo^…
 * powers.
 */
export function gungorWinterton(inp: GungorWintertonInput): { h: number; factors: GWFactors } {
  const factors = gwFactors(inp);
  const hPool = cooperPoolH(inp.pr, inp.mGramsPerMol, inp.qpp);
  const h = factors.E * factors.hL + factors.S * hPool;
  return { h, factors };
}

// ---------------------------------------------------------------------------
// Kandlikar (1990)
// ---------------------------------------------------------------------------

/**
 * Kandlikar (1990) fluid-dependent nucleate-boiling multiplier Ffl. Values from
 * Kandlikar 1990 Table (stainless/copper tube data). Water = 1.0 by definition.
 * Unknown fluids fall back to 1.63 (the R134a value — a mid-range refrigerant),
 * flagged so the caller can emit a provenance/accuracy warning.
 */
export const KANDLIKAR_FFL: Record<string, number> = {
  R11: 1.3, // Kandlikar 1990
  R12: 1.5, // Kandlikar 1990
  R22: 2.2, // Kandlikar 1990
  R113: 1.3, // Kandlikar 1990
  R114: 1.24, // Kandlikar 1990
  R134a: 1.63, // Kandlikar 1990
  R152a: 1.1, // Kandlikar 1990
  water: 1.0, // Kandlikar 1990 (reference fluid)
};

/**
 * Resolve the Kandlikar Ffl for a fluid name. Unknown ⇒ 1.63 (R134a value),
 * with fallback=true so the caller can badge the reduced confidence.
 */
export function kandlikarFfl(fluid: string): { ffl: number; fallback: boolean } {
  const ffl = KANDLIKAR_FFL[fluid];
  if (ffl === undefined) return { ffl: 1.63, fallback: true };
  return { ffl, fallback: false };
}

/**
 * Kandlikar (1990) convection number Co = ((1−x)/x)^0.8·(rhoG/rhoF)^0.5.
 * Dimensionless. x is clamped into (0,1) to avoid the (1−x)/x singularity.
 */
export function convectionNumber(x: number, rhoG: number, rhoF: number): number {
  const xC = clampQuality(x);
  // 0.8, 0.5: Kandlikar 1990 convection number exponents.
  return Math.pow((1 - xC) / xC, 0.8) * Math.pow(rhoG / rhoF, 0.5);
}

/** Input for the Kandlikar (1990) coefficient (all dimensionless except hL). */
export interface KandlikarInput {
  /** Convection number Co, dimensionless. */
  Co: number;
  /** Boiling number Bo = qpp/(G·hfg), dimensionless. */
  Bo: number;
  /** Liquid Froude number, dimensionless. */
  FrL: number;
  /** Liquid-only convective coefficient, W/(m²·K). */
  hL: number;
  /** Fluid-dependent nucleate multiplier Ffl (from kandlikarFfl), dimensionless. */
  ffl: number;
  /** Horizontal channel (default true) ⇒ apply the Froude factor fFr. */
  horizontal?: boolean;
}

/**
 * Kandlikar (1990) flow-boiling coefficient — larger of the convective and
 * nucleate branches:
 *   fFr        = (horizontal && FrL < 0.04) ? (25·FrL)^0.3 : 1
 *   convective = (1.1360·Co^−0.9·fFr + 667.2·Bo^0.7·Ffl)·hL
 *   nucleate   = (0.6683·Co^−0.2·fFr + 1058.0·Bo^0.7·Ffl)·hL
 *   h          = max(convective, nucleate)                 [W/(m²·K)]
 *
 * The Froude factor fFr < 1 (horizontal, low Fr) suppresses the convective
 * Co-terms to model stratification; the nucleate Bo-terms are unaffected. The
 * max-pick reflects that the dominant mechanism (convective at low Co, nucleate
 * at high Bo) governs.
 */
export function kandlikar(inp: KandlikarInput): { h: number; convective: number; nucleate: number } {
  const horizontal = inp.horizontal ?? true;
  // fFr: 25, 0.3, threshold FrL < 0.04 (Kandlikar 1990 horizontal factor).
  const fFr = horizontal && inp.FrL < 0.04 ? Math.pow(25 * inp.FrL, 0.3) : 1;

  // Convective branch: 1.1360, −0.9, 667.2, 0.7 (Kandlikar 1990).
  const convective = (1.136 * Math.pow(inp.Co, -0.9) * fFr + 667.2 * Math.pow(inp.Bo, 0.7) * inp.ffl) * inp.hL;
  // Nucleate branch: 0.6683, −0.2, 1058.0, 0.7 (Kandlikar 1990).
  const nucleate = (0.6683 * Math.pow(inp.Co, -0.2) * fFr + 1058.0 * Math.pow(inp.Bo, 0.7) * inp.ffl) * inp.hL;

  return { h: Math.max(convective, nucleate), convective, nucleate };
}

// ---------------------------------------------------------------------------
// Critical heat flux — Zuber (1959)
// ---------------------------------------------------------------------------

/**
 * Zuber (1959) flat-plate hydrodynamic critical heat flux:
 *   q_CHF = 0.131·hfg·√ρG·(σ·g·(ρF − ρG))^0.25            [W/m²]
 *   hfg   latent heat, J/kg
 *   rhoF  liquid density, kg/m³
 *   rhoG  vapor density, kg/m³
 *   sigma surface tension, N/m
 * g = 9.81 m/s². Used as the wall-flux bracket cap in the march.
 */
export function zuberCHF(rhoF: number, rhoG: number, hfg: number, sigma: number): number {
  // 0.131: Zuber 1959 flat-plate CHF coefficient. Exponents 0.5 on ρG, 0.25 on group.
  return 0.131 * hfg * Math.sqrt(rhoG) * Math.pow(sigma * 9.81 * (rhoF - rhoG), 0.25);
}

// ---------------------------------------------------------------------------
// Natural convection — Churchill–Chu (1975) / McAdams / Lloyd–Moran (E7α, D-E7-6)
// ---------------------------------------------------------------------------

/**
 * Rayleigh number for external natural convection over a submerged wall warmer than the bath:
 *   Ra = g·β·ΔT·L_c³·Pr / ν²                              [dimensionless]
 *   β    volumetric thermal-expansion coefficient, 1/K
 *   dT   wall−bath temperature difference, K (caller passes max(Tw−Tbath, 0))
 *   Lc   characteristic length, m (ORIENTATION-SPECIFIC — D-E7-6)
 *   Pr   liquid Prandtl number, dimensionless
 *   nu   kinematic viscosity μ/ρ, m²/s
 * g = 9.81 m/s². Properties are evaluated at the FILM temperature (D-E7-5). Guards: a
 * non-positive dT, Lc or ν returns 0 (no buoyant drive ⇒ no free convection, finite, no NaN).
 */
export function rayleigh(beta: number, dT: number, Lc: number, Pr: number, nu: number): number {
  if (!(dT > 0) || !(Lc > 0) || !(nu > 0)) return 0;
  return (9.81 * beta * dT * Lc * Lc * Lc * Pr) / (nu * nu);
}

/**
 * Churchill–Chu (1975) all-Ra vertical-plate Nusselt number:
 *   Nu = {0.825 + 0.387·Ra^(1/6) / [1 + (0.492/Pr)^(9/16)]^(8/27)}²   [dimensionless]
 * Valid across the whole Ra range for a vertical isothermal-ish plate. Characteristic length is
 * the vertical (submerged-height) extent (D-E7-6). Guard: Ra ≤ 0 ⇒ the conduction floor
 * Nu = 0.825² (dT ≤ 0 gives no convective enhancement), finite and ≥ 0.
 */
export function churchillChuVerticalNu(Ra: number, Pr: number): number {
  // 0.825, 0.387, 0.492, 9/16, 8/27, 1/6: Churchill-Chu 1975 vertical-plate constants.
  const denom = Math.pow(1 + Math.pow(0.492 / Pr, 9 / 16), 8 / 27);
  const raTerm = Ra > 0 ? (0.387 * Math.pow(Ra, 1 / 6)) / denom : 0;
  const root = 0.825 + raTerm;
  return root * root;
}

/**
 * Horizontal-plate natural-convection Nusselt number (McAdams / Lloyd–Moran), by whether the hot
 * face points UP into the liquid (+z, e.g. a pot interior floor) or DOWN (−z):
 *   hot-face-up:   Nu = 0.54·Ra^(1/4)   (10⁴ < Ra < 10⁷)
 *                  Nu = 0.15·Ra^(1/3)   (10⁷ < Ra < 10¹¹)
 *   hot-face-down: Nu = 0.27·Ra^(1/4)   (10⁵ < Ra < 10¹⁰)
 * Characteristic length is A_s/P (submerged footprint area ÷ perimeter), NOT a z-height (D-E7-6).
 * The Ra branch for the up-facing plate switches at 10⁷; outside the tabulated bands the nearest
 * correlation is used (a documented correlation30-class extrapolation). Guard: Ra ≤ 0 ⇒ 0.
 *
 * Conduction floor (rev. 2026-07-16 post-α-review, physics#2 / D-E7-6): McAdams is exercised
 * BELOW its Ra validity band (10⁴..10⁷) for a low-drive face, where the bare correlation drives
 * Nu → 0 — i.e. h below the pure-conduction limit, non-physical. Floor Nu at the conduction limit
 * 1 (mirroring the vertical Churchill-Chu 0.825² floor). dT ≤ 0 (Ra ≤ 0 ⇒ no buoyant drive) still
 * returns 0 — the floor applies only to a positive-Ra convecting face.
 */
export function horizontalPlateNu(Ra: number, faceUp: boolean): number {
  if (!(Ra > 0)) return 0;
  let Nu: number;
  if (faceUp) {
    // 0.54, 1/4 (Ra ≤ 1e7); 0.15, 1/3 (Ra > 1e7): McAdams/Lloyd-Moran hot-face-up.
    Nu = Ra <= 1e7 ? 0.54 * Math.pow(Ra, 1 / 4) : 0.15 * Math.pow(Ra, 1 / 3);
  } else {
    // 0.27, 1/4: McAdams hot-face-down (stable stratification, single branch).
    Nu = 0.27 * Math.pow(Ra, 1 / 4);
  }
  return Math.max(Nu, 1);
}
