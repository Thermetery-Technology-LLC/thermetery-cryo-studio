/**
 * E12 (D-E12-4) jet-impingement EFFECTIVE-CHF multiplier.
 *
 * NATIVE TWIN: native/libs/plate/include/cryo/plate/channels/jetChf.hpp (contract + the full
 * epistemic banner) and native/libs/plate/src/channels/jetChf.cpp (this arithmetic). The two are
 * kept in sync the way SOLVEFOR_CHF_RESOLUTION_REL / kSolveForChfResolutionRel are: every
 * constant is written once per engine with a cross-reference comment naming its twin, and the
 * realized values are pinned identically on both sides (jetChf.test.ts / jet_chf_test.cpp).
 *
 * WHAT THIS IS. One pure function from (FloodedJetSpec + the pool saturation state) to a CLAMPED
 * multiplier on the Zuber (1959) flat-plate CHF, applied by the caller FACE-LOCALLY inside the
 * jet footprint at exactly one seam (the flooded post-solve peak walk — D-E12-1). It raises a
 * CEILING. It does NOT touch cooperPoolH, the Robin build, or anything the Picard closure sees
 * (D-E12-2): fully-developed nucleate boiling is velocity-insensitive, so a submerged jet extends
 * the boiling curve's ceiling without moving the curve at design load. Buchanan & Shedd's
 * confined-refrigerant-jet-array CHF correlation is literally Cooper's 1984 pool-boiling
 * prefactor (55·p_r^0.12·(−log10 p_r)^−0.55·M^−0.5) evaluated at a fixed CHF superheat and cubed,
 * scaled by 0.013·Re^0.5 — the strongest independent evidence for exactly this split.
 *
 * WHAT THIS IS NOT. Not a burnout prediction. The printed claim of record stays "threshold check
 * with a jet-informed ceiling (correlation transfer), not a burnout prediction."
 *
 * ---------------------------------------------------------------------------------------------
 * CORRELATION OF RECORD
 *
 *   V.S. Devahdhanush, I. Mudawar, "Critical Heat Flux of Confined Round Single Jet and Jet Array
 *   Impingement Boiling", Int. J. Heat Mass Transfer 169 (2021) 120857, Eq. (9).
 *   Corroboration: the companion review, IJHMT 169 (2021) 120893, Table 4, restates Eq. (9)
 *   character-for-character from independent typesetting. (Cite 120857 as primary; 120893 is the
 *   REVIEW, not the source of the correlation.)
 *   Fit quality: MAE 16.66 %, RMSE 22.02 %, R² 0.991 over 320 points (R-134a + FC-72).
 *
 *   q"_CHF,jet = C1 · ρg · hfg · U · We⁻¹^C2 · (ρf/ρg)^(2/3) · A_r^C3 · N^C5 · [Ja brackets]
 *     We⁻¹ = σ / (ρf · U² · (√2·L_c − D_n)),  A_r = A_n/A_c = (π/4)(D_n/p)²,  L_c = pitch
 *     C1 = 0.270, C2 = 0.277, C3 = 0.259, C5 = −0.109; the (ρf/ρg) exponent is FIXED at 2/3
 *     (Mudawar & Wadsworth 1991), not fitted.
 *
 *   SATURATED POOL ⇒ ΔT_sub,in = 0 ⇒ BOTH Jakob brackets are exactly 1. The correlation therefore
 *   consumes ρf, ρg, hfg, σ and NOTHING ELSE — the identical four arguments already passed to
 *   zuberCHF at this very seam. Zero new property plumbing (cpF is never read).
 *
 *   Multiplier form: M = q"_CHF,jet / q"_CHF,Zuber. Expressing the credit as a RATIO is what makes
 *   the property transfer benign — the property dependence collapses to ρg^(−1/6)·ρf^0.140·σ^0.027,
 *   nearly inert, so extrapolating ρf/ρg from the database's ~96 to this product's 161–295 costs
 *   only ~+25–45 % on M rather than a factor on an absolute flux.
 *
 * ---------------------------------------------------------------------------------------------
 * STANDOFF DERATE (mandatory) — and the one invented element in the whole model
 *
 * There is NO fitted f(H) anywhere in the jet-CHF literature: the D&M correlation has no H term
 * at all ("jet height, by itself, does not affect CHF"), and confined-jet studies find H nearly
 * inert inside the confinement range. What the literature does give is (a) a MECHANISM —
 * arrival-velocity loss by momentum diffusion into the surrounding pool (Robidou et al.) — and
 * (b) ONE hard anchor: Katto & Kunihiro, submerged jets, D_n 0.71–1.60 mm, U_n < 3 m/s, found the
 * jet effect "essentially lost … and the system behaved like pool boiling" at H = 30 mm.
 *
 * The model composes three pieces:
 *   1. ARRIVAL VELOCITY (VERIFIED): Albertson et al. (1950) submerged round jet — potential core
 *      6.2·D_n, then centreline decay U_c/U_0 = 6.2·D_n/H. So f_arr = min(1, 6.2·D_n/H) and the
 *      correlation is evaluated at U_arr = U_n·f_arr. (Six independent studies bracket the decay
 *      constant at 5.42–6.22; 6.2 is the Albertson value and the least-derating end.)
 *   2. EXCESS FADE (ENGINEERING CLOSURE — NOT FROM ANY PAPER): M_eff = 1 + (M_raw − 1)·f_arr.
 *      See JET_EXCESS_FADE_IS_ENGINEERING_CLOSURE below for the full disclosure and the
 *      counterexample that forces it.
 *   3. HARD POOL-BOILING GATE (VERIFIED observation, chosen threshold): H ≥ 30 mm ⇒ credit
 *      DROPPED outright. The composed fade approaches 1 asymptotically but never reaches it;
 *      the gate is the clean terminator.
 *
 * ---------------------------------------------------------------------------------------------
 * TWO-CLASS ENVELOPE SEMANTICS (the precise meaning of "clamp-and-warn, never extrapolate")
 *
 *   HARD-DROP  → multiplier exactly 1.0, `applied` FALSE, warning. Reserved for: the 30 mm pool
 *                gate; arrival velocity below the fitted floor; malformed spec/geometry; and an
 *                unavailable Zuber ceiling (composing with the D-V4-8 chfEvaluable guard — an
 *                inevaluable bound gets no jet credit either).
 *   TRANSFER-WARN → the credit IS applied and a warning fires anyway, because the evaluation sits
 *                outside the fitted database and the result carries ±30–50 % transfer
 *                uncertainty. NEVER silenceable, NEVER tuned away. Note in particular that
 *                ρf/ρg at this product's 0.9–1.5 bar design pressures (161–295) is permanently
 *                outside the database band (28.7–96), so this warning fires on essentially every
 *                real jet-enabled run. That is CORRECT and BY DESIGN.
 *   The velocity CEILING is a clamp, not a drop: U_n above 10.08 m/s is clamped to the envelope
 *   edge before evaluation (never extrapolated upward) and warns.
 *
 * `applied === false` means the HARD-DROP class ONLY. Do not collapse the two classes.
 *
 * ---------------------------------------------------------------------------------------------
 * THE CAP IS LOAD-BEARING, NOT A SAFETY BELT (D-E12-5)
 *
 * Unclamped Eq. (9) reaches 3.3–8.2× Zuber at 5 m/s across every geometry sampled, and binds in
 * about half of them at 2 m/s. The 3.0 cap is therefore physics-limiting machinery that fires in
 * normal operation, not a guard against pathological input. When it binds, `capped` is set and
 * the caller surfaces it distinctly: the honest claim is then "capped at 3.0× Zuber", NOT the raw
 * correlation value.
 *
 * Determinism: pure arithmetic on f64, no state, no Date/Math.random.
 */
import type { FloodedJetSpec } from '../../types';
import { zuberCHF } from './correlations'; // the incumbent ceiling, untouched

// --- clamp + derate constants -------------------------------------------------------------------

/** D-E12-5 hard cap on the effective-CHF multiplier, every path. LOAD-BEARING (see the banner).
 *  Native twin: cryo::plate::kJetChfMultiplierCap (jetChf.hpp). */
export const JET_CHF_MULTIPLIER_CAP = 3.0;

/**
 * Submerged round-jet potential-core length in nozzle diameters, and the centreline-decay
 * constant of the established-flow zone — the same number, which is what makes the piecewise
 * arrival law C⁰-continuous with no extra constant. Albertson, Dai, Jensen & Rouse, "Diffusion
 * of Submerged Jets", Trans. ASCE 115 (1950) 639–697 (X/d < 6.2; U_c/U_0 = 6.2·d/x). VERIFIED
 * against two independent documents; six later studies bracket the decay constant at 5.42–6.22.
 * Native twin: cryo::plate::kJetPotentialCoreDiameters.
 */
export const JET_POTENTIAL_CORE_DIAMETERS = 6.2;

/**
 * THE POOL-BOILING STANDOFF GATE, metres. Katto & Kunihiro: submerged jets, D_n 0.71–1.60 mm,
 * U_n < 3 m/s — "the jet effect was essentially lost for submerged jets with H = 30 mm, and the
 * system behaved like pool boiling". At/beyond this the credit is DROPPED (hard-drop class).
 * The OBSERVATION is verified primary-review text; turning it into a discrete cut-off is this
 * model's choice. Dimensionless equivalent for the record: those nozzles put H = 30 mm at
 * H/D_n ≈ 19–42, so for mm-scale nozzles the absolute 30 mm and an H/D_n ≳ 25 rule coincide —
 * the ABSOLUTE value is used because that is what was observed.
 * Native twin: cryo::plate::kJetStandoffPoolLimitM.
 */
export const JET_STANDOFF_POOL_LIMIT_M = 30.0e-3;

/**
 * EPISTEMIC MARKER, not a number to tune. The excess-fade weight w(H) = f_arr(H) in
 * M_eff = 1 + (M_raw − 1)·w(H) is the ONE element of this model that comes from no paper: it is
 * an ENGINEERING CLOSURE. Why it exists: the arrival-velocity derate ALONE does not satisfy the
 * Katto & Kunihiro anchor. At H = 30 mm (f_arr = 0.207) a velocity-only derate still hands out
 * M = 1.42 at U_n = 1 m/s and 1.93 at 2 m/s — squarely inside the range where pool boiling was
 * actually observed. Its two defences: (i) beyond the potential core the jet half-width grows
 * linearly (spread rates 0.086–0.109), so arriving momentum spreads over an area growing like
 * x² and a 1/H coverage weight is the MILD single-power version of that; (ii) it is the weakest
 * weight that satisfies the anchor over the range Katto & Kunihiro actually tested (with it,
 * M_eff at H = 30 mm, U_n < 3 m/s is 1.01–1.27). The fully-sourced alternative — velocity derate
 * plus the hard gate and nothing else — is available and physically worse; this closure is kept,
 * LABELLED, and pinned by test.
 * Native twin: cryo::plate::kJetExcessFadeIsEngineeringClosure.
 */
export const JET_EXCESS_FADE_IS_ENGINEERING_CLOSURE = true;

// --- Devahdhanush & Mudawar (2021) Eq. (9) constants ---------------------------------------------
// The PRINTED Eq. (9) values are used (not Table 5's unrounded regression estimates) because
// these appear identically in two independently typeset documents; the difference is < 0.3 % on M.
// Native twins: kDmPrefactor / kDmWeberExponent / kDmAreaRatioExponent / kDmJetCountExponent /
// kDmDensityExponent.

/** C1. */
export const DM_PREFACTOR = 0.27;
/** C2, on We⁻¹. */
export const DM_WEBER_EXPONENT = 0.277;
/** C3, on A_r = A_n/A_c. */
export const DM_AREA_RATIO_EXPONENT = 0.259;
/** C5, on N. */
export const DM_JET_COUNT_EXPONENT = -0.109;
/** The density-ratio exponent is FIXED at 2/3 by the authors (Mudawar & Wadsworth 1991), not
 *  fitted — written as the exact quotient so it is never mistaken for a rounded fit value. */
export const DM_DENSITY_EXPONENT = 2 / 3;

// --- fitted-database envelope (Devahdhanush & Mudawar Table 3, and groups derived from it) -------
// Crossing any of these is a TRANSFER-WARN (credit still applies) EXCEPT the arrival-velocity
// floor, which is a hard drop, and the velocity ceiling, which clamps.

/** Union of both database fluids' nozzle-velocity range, m/s. The FLOOR is tested on the ARRIVAL
 *  velocity and hard-drops (below it there is no jet left to credit); the CEILING is tested on
 *  the nozzle velocity and CLAMPS (never extrapolate upward). */
export const JET_VELOCITY_FLOOR = 0.125;
export const JET_VELOCITY_CEILING = 10.08;

/** Database nozzle diameters were 0.40 / 0.79 / 2.06 mm. */
export const JET_NOZZLE_DIAMETER_MIN = 0.4e-3;
export const JET_NOZZLE_DIAMETER_MAX = 2.06e-3;

/** Jet-cell side L_c (= pitch), m — derived over the database's heater sizes and array counts. */
export const JET_PITCH_MIN = 1.41e-3;
export const JET_PITCH_MAX = 25.4e-3;

/** Area ratio A_r = A_n/A_c — derived over the database. */
export const JET_AREA_RATIO_MIN = 1.9e-4;
export const JET_AREA_RATIO_MAX = 0.186;

/** Database arrays were N = 1, 4, 9, 36. */
export const JET_COUNT_MIN = 1;
export const JET_COUNT_MAX = 36;

/** H/D_n — derived over the database (FC-72 0.99–5.07; R-134a 2.29–11.81). */
export const JET_STANDOFF_RATIO_MIN = 0.99;
export const JET_STANDOFF_RATIO_MAX = 11.81;

/** ρf/ρg — derived over the database. THIS PRODUCT'S DESIGN POINT (161–295 at 0.9–1.5 bar) IS
 *  PERMANENTLY OUTSIDE IT. The resulting transfer warning is expected on every real run. */
export const JET_DENSITY_RATIO_MIN = 28.7;
export const JET_DENSITY_RATIO_MAX = 96.0;

// --- result contract ------------------------------------------------------------------------------

/**
 * Why the multiplier came out the way it did. Split into two classes by isJetChfHardDrop():
 * hard-drop reasons withdraw the credit entirely; the rest fire alongside an APPLIED credit.
 *
 * The spellings ARE the native cryo::plate::toString(JetChfReason) spellings — the warning
 * messages embed them verbatim in both engines, so this union is the twin of the native enum AND
 * of its stable machine-readable names in one declaration.
 */
export type JetChfReason =
  // ---- HARD-DROP: multiplier 1.0, applied = false ----
  /** Spec malformed: N < 1, non-finite/non-positive geometry, or the drive is not exactly one of
   *  nozzleVelocity XOR volumetricFlow. */
  | 'specInvalid'
  /** The target footprint rect is degenerate — a credit with nothing to apply to. */
  | 'targetRange'
  /** H ≥ JET_STANDOFF_POOL_LIMIT_M: the Katto & Kunihiro pool-boiling gate. */
  | 'standoffPoolLimit'
  /** Arrival velocity below JET_VELOCITY_FLOOR — the jet has died before reaching the plate. */
  | 'arrivalVelocityFloor'
  /** Degenerate correlation geometry (√2·L_c − D_n ≤ 0, or A_r ≥ 1): the jet cell cannot hold
   *  the nozzle. */
  | 'geometryDegenerate'
  /** The incumbent Zuber ceiling is unavailable (non-finite / non-positive) — composes with the
   *  D-V4-8 chfEvaluable guard: an unenforceable bound gets no jet credit either. */
  | 'zuberUnavailable'
  // ---- TRANSFER-WARN / advisory: credit APPLIED ----
  /** The labeled escape hatch was used (correlation bypassed; cap and floor still enforced). */
  | 'override'
  /** The 3.0 cap bound. LOAD-BEARING: the reported ceiling is the cap, not the correlation value. */
  | 'capped'
  /** U_n exceeded JET_VELOCITY_CEILING and was CLAMPED to it before evaluation. */
  | 'velocityCeilingClamped'
  /** ρf/ρg outside the fitted band — the standing, expected transfer for this product. */
  | 'densityRatioTransfer'
  /** Nozzle diameter outside the fitted set. */
  | 'nozzleDiameterTransfer'
  /** Jet-cell side (pitch) outside the fitted range. */
  | 'pitchTransfer'
  /** Area ratio A_r outside the fitted range. */
  | 'areaRatioTransfer'
  /** Jet count outside the fitted set. */
  | 'jetCountTransfer'
  /** H/D_n outside the fitted range (inside the 30 mm gate — the derate already handles the
   *  physics; this records that the confinement geometry is off-database). */
  | 'standoffRatioTransfer';

/** The hard-drop class, as a SET so the classification lives in exactly one place (the native
 *  twin uses an exhaustive switch that -Werror=switch guards). */
const JET_CHF_HARD_DROP_REASONS: ReadonlySet<JetChfReason> = new Set<JetChfReason>([
  'specInvalid',
  'targetRange',
  'standoffPoolLimit',
  'arrivalVelocityFloor',
  'geometryDegenerate',
  'zuberUnavailable',
]);

/** True ⇒ this reason WITHDREW the credit (multiplier 1.0, applied false). */
export function isJetChfHardDrop(reason: JetChfReason): boolean {
  return JET_CHF_HARD_DROP_REASONS.has(reason);
}

/**
 * The pool saturation state the multiplier consumes — exactly the four properties zuberCHF
 * takes, so the caller passes the SAME numbers it built the incumbent ceiling from.
 */
export interface JetChfSat {
  /** Saturated liquid density, kg/m³. */
  rhoF: number;
  /** Saturated vapour density, kg/m³. */
  rhoG: number;
  /** Latent heat, J/kg. */
  hfg: number;
  /** Surface tension, N/m. */
  sigma: number;
}

export interface JetChfResult {
  /** The effective-CHF multiplier to apply INSIDE the footprint. Always finite, always in
   *  [1.0, JET_CHF_MULTIPLIER_CAP]. Exactly 1.0 whenever `applied` is false. */
  multiplier: number;
  /** True ⇒ a credit was granted (correlation or escape hatch). False ⇒ the HARD-DROP class:
   *  multiplier is exactly 1.0 and the ceiling is the incumbent Zuber value everywhere. */
  applied: boolean;
  /** True ⇒ the 3.0 cap bound and `multiplier` is the CAP, not the correlation's own value. */
  capped: boolean;
  /** Nozzle-exit velocity as authored/resolved from the drive, m/s (0 when unresolved). */
  nozzleVelocity: number;
  /** Nozzle velocity actually evaluated — equals `nozzleVelocity` unless the envelope ceiling
   *  clamped it. */
  evaluatedVelocity: number;
  /** f_arr = min(1, 6.2·D_n/H), the standoff arrival fraction (0 when unresolved). */
  arrivalFraction: number;
  /** Arrival velocity at the plate, evaluatedVelocity·f_arr, m/s — what Eq. (9) is evaluated at. */
  arrivalVelocity: number;
  /** M_raw: Eq. (9) at the arrival velocity over Zuber, BEFORE the excess fade and the cap
   *  (0 when the correlation was not evaluated). Kept so evidence artifacts and diagnostics can
   *  state how far the cap had to reach. */
  rawMultiplier: number;
  /** Every reason that fired, in evaluation order. Empty ⇒ a clean in-envelope correlation
   *  credit (which, for this product's pool pressures, effectively never happens — the
   *  density-ratio transfer always fires). Deterministic: no set/hash ordering. */
  reasons: JetChfReason[];
}

/** π to f64. Bit-identical to the native module's written-out `PI` literal (jetChf.cpp writes it
 *  out for auditability; here the literal would trip the no-loss-of-precision lint, and Math.PI
 *  IS that same f64). Named locally so the two places it is used read the same in both engines. */
const PI = Math.PI;

/**
 * Resolve the nozzle-exit velocity from the drive pair. Returns a negative sentinel when the
 * drive is not exactly one of nozzleVelocity XOR volumetricFlow, or when the resolved value is
 * not finite and positive — the caller turns that into 'specInvalid' (never a guess).
 *
 * The conversion U_n = Q/(N·π·D_n²/4) is exact and pinned: N and D_n enter the correlation
 * again downstream, so a sloppy conversion would double-count them. (Devahdhanush & Mudawar's
 * own conclusion (1): jet VELOCITY has a far stronger influence on CHF than mass flow rate —
 * which is why velocity, not flow, is the quantity the correlation is written in.)
 */
function resolveDrive(spec: FloodedJetSpec): number {
  const haveU = spec.nozzleVelocity !== undefined;
  const haveQ = spec.volumetricFlow !== undefined;
  if (haveU === haveQ) return -1; // both or neither: a spec error, not a default
  if (haveU) {
    const u = spec.nozzleVelocity as number;
    return Number.isFinite(u) && u > 0 ? u : -1;
  }
  const q = spec.volumetricFlow as number;
  if (!Number.isFinite(q) || q <= 0) return -1;
  const area = 0.25 * PI * spec.nozzleDiameter * spec.nozzleDiameter;
  const u = q / (spec.jets * area);
  return Number.isFinite(u) && u > 0 ? u : -1;
}

/**
 * Albertson et al. (1950) submerged round jet: the centreline velocity holds at the nozzle value
 * through the potential core (H ≤ 6.2·D_n) and then decays as 6.2·D_n/H. VERIFIED against two
 * independent documents; the piecewise law is C⁰-continuous because the core length and the
 * decay constant are the SAME 6.2. Caller guarantees D_n > 0 and H > 0.
 */
function arrivalFractionOf(nozzleDiameter: number, standoff: number): number {
  const core = JET_POTENTIAL_CORE_DIAMETERS * nozzleDiameter;
  return standoff <= core ? 1 : core / standoff;
}

// --------------------------------------------------------------------------------------------
// THE ONE FUNCTION THAT PRODUCES A NUMBER.
//
// Devahdhanush & Mudawar (2021) Eq. (9), IJHMT 169 (2021) 120857, at SATURATION:
//
//   q"_jet = C1 · ρg · hfg · U · [σ/(ρf·U²·(√2·L_c − D_n))]^C2 · (ρf/ρg)^(2/3) · A_r^C3 · N^C5
//
// with both Jakob brackets identically 1 because ΔT_sub,in = 0 in a saturated pool. A_r is the
// jet-cell area ratio A_n/A_c = (π/4)(D_n/pitch)², which the authors state is exactly N·A_n/A_s;
// √2·L_c is the diagonal of the unit jet cell — CHF is expected at the cell's farthest corners,
// which is where the characteristic length comes from.
//
// Returned as a MULTIPLIER on the incumbent ceiling: M_raw = q"_jet / zuberCHF(...). Dividing by
// the very function the seam already uses is what makes the property transfer benign (the ratio's
// property dependence collapses to ρg^(−1/6)·ρf^0.140·σ^0.027).
// --------------------------------------------------------------------------------------------
/**
 * Devahdhanush & Mudawar (2021) Eq. (9) at SATURATION (both Jakob brackets = 1), divided by
 * zuberCHF — i.e. M_raw, BEFORE the excess fade and BEFORE the cap. Pure and deterministic; the
 * caller (jetChfMultiplier) guarantees every argument is finite, positive and geometrically
 * admissible. THE one place the correlation number is produced.
 *   `arrivalVelocity` m/s, `nozzleDiameter` m, `pitch` m (= the jet-cell side L_c), `jets` = N.
 */
export function jetChfRawMultiplier(
  arrivalVelocity: number,
  nozzleDiameter: number,
  pitch: number,
  jets: number,
  sat: JetChfSat,
): number {
  const nozzleArea = 0.25 * PI * nozzleDiameter * nozzleDiameter;
  const areaRatio = nozzleArea / (pitch * pitch);
  const charLength = Math.sqrt(2) * pitch - nozzleDiameter;
  const weberInv = sat.sigma / (sat.rhoF * arrivalVelocity * arrivalVelocity * charLength);
  const qJet =
    DM_PREFACTOR *
    sat.rhoG *
    sat.hfg *
    arrivalVelocity *
    Math.pow(weberInv, DM_WEBER_EXPONENT) *
    Math.pow(sat.rhoF / sat.rhoG, DM_DENSITY_EXPONENT) *
    Math.pow(areaRatio, DM_AREA_RATIO_EXPONENT) *
    Math.pow(jets, DM_JET_COUNT_EXPONENT);
  return qJet / zuberCHF(sat.rhoF, sat.rhoG, sat.hfg, sat.sigma);
}

// --------------------------------------------------------------------------------------------
// Envelope gating, derate, cap. The ONLY place `applied` is set true.
// --------------------------------------------------------------------------------------------
/**
 * Resolve the effective-CHF multiplier for one flooded solve. Pure; no ordering dependence.
 * Guarantees on the returned value:
 *   multiplier ∈ [1.0, JET_CHF_MULTIPLIER_CAP] and finite, ALWAYS;
 *   applied === false ⇒ multiplier === 1.0 exactly (bit-equal to the no-jet ceiling);
 *   applied === false ⇔ at least one hard-drop reason is present.
 */
export function jetChfMultiplier(spec: FloodedJetSpec, sat: JetChfSat): JetChfResult {
  const out: JetChfResult = {
    multiplier: 1,
    applied: false,
    capped: false,
    nozzleVelocity: 0,
    evaluatedVelocity: 0,
    arrivalFraction: 0,
    arrivalVelocity: 0,
    rawMultiplier: 0,
    reasons: [],
  };

  // The footprint must exist on EVERY path, escape hatch included: a credit with nothing to apply
  // to is a spec error, not a silent no-op (it would otherwise read as "applied" in the
  // diagnostics while changing nothing).
  const t = spec.target;
  if (
    !(
      Number.isFinite(t.x) &&
      Number.isFinite(t.y) &&
      Number.isFinite(t.w) &&
      Number.isFinite(t.d) &&
      t.w > 0 &&
      t.d > 0
    )
  ) {
    out.reasons.push('targetRange');
    return out; // multiplier 1.0, applied false
  }

  // D-E12-6 LABELED ESCAPE HATCH. Mutually exclusive with the correlation BY PRECEDENCE: when
  // present, no correlation input is read, no derate runs and no envelope test fires — but the
  // cap and the no-penalty floor still bind, and the override is always reported.
  if (spec.chfMultiplier !== undefined) {
    const m = spec.chfMultiplier;
    if (!Number.isFinite(m) || m <= 0) {
      out.reasons.push('specInvalid');
      return out;
    }
    out.reasons.push('override');
    if (m > JET_CHF_MULTIPLIER_CAP) {
      out.multiplier = JET_CHF_MULTIPLIER_CAP;
      out.capped = true;
      out.reasons.push('capped');
    } else {
      out.multiplier = m < 1 ? 1 : m; // no penalty: a jet never lowers the ceiling
    }
    out.applied = true;
    return out;
  }

  // --- correlation path: spec well-formedness ----------------------------------------------------
  const dn = spec.nozzleDiameter;
  if (
    spec.jets < 1 ||
    !Number.isFinite(dn) ||
    dn <= 0 ||
    !Number.isFinite(spec.pitch) ||
    spec.pitch <= 0 ||
    !Number.isFinite(spec.standoff) ||
    spec.standoff <= 0
  ) {
    out.reasons.push('specInvalid');
    return out;
  }
  const un = resolveDrive(spec);
  if (!(un > 0)) {
    out.reasons.push('specInvalid');
    return out;
  }
  out.nozzleVelocity = un;

  // --- HARD GATE: the Katto & Kunihiro pool-boiling standoff -------------------------------------
  // Checked before anything else physical: beyond it the answer is "this is pool boiling", and no
  // amount of velocity or geometry changes that.
  if (spec.standoff >= JET_STANDOFF_POOL_LIMIT_M) {
    out.reasons.push('standoffPoolLimit');
    return out;
  }

  // --- saturation state + the incumbent ceiling ---------------------------------------------------
  // Composes with D-V4-8: when the Zuber bound is unenforceable the jet credit is withdrawn too,
  // rather than scaling an unenforceable number.
  if (
    !(
      Number.isFinite(sat.rhoF) &&
      sat.rhoF > 0 &&
      Number.isFinite(sat.rhoG) &&
      sat.rhoG > 0 &&
      Number.isFinite(sat.hfg) &&
      sat.hfg > 0 &&
      Number.isFinite(sat.sigma) &&
      sat.sigma > 0 &&
      sat.rhoF > sat.rhoG
    )
  ) {
    out.reasons.push('zuberUnavailable');
    return out;
  }
  const qZuber = zuberCHF(sat.rhoF, sat.rhoG, sat.hfg, sat.sigma);
  if (!Number.isFinite(qZuber) || qZuber <= 0) {
    out.reasons.push('zuberUnavailable');
    return out;
  }

  // --- correlation geometry admissibility ---------------------------------------------------------
  const nozzleArea = 0.25 * PI * dn * dn;
  const areaRatio = nozzleArea / (spec.pitch * spec.pitch);
  const charLength = Math.sqrt(2) * spec.pitch - dn;
  if (!(charLength > 0) || !(areaRatio < 1)) {
    out.reasons.push('geometryDegenerate');
    return out;
  }

  // --- velocity ceiling: CLAMP at the envelope edge, never extrapolate upward ---------------------
  let evaluated = un;
  if (evaluated > JET_VELOCITY_CEILING) {
    evaluated = JET_VELOCITY_CEILING;
    out.reasons.push('velocityCeilingClamped');
  }
  out.evaluatedVelocity = evaluated;

  // --- the MANDATORY standoff derate (part 1 of 2: arrival velocity) ------------------------------
  const fArr = arrivalFractionOf(dn, spec.standoff);
  out.arrivalFraction = fArr;
  const uArr = evaluated * fArr;
  out.arrivalVelocity = uArr;
  // The FLOOR is tested on the ARRIVAL velocity: a fast jet that has decayed below the fitted
  // floor by the time it reaches the plate is out of envelope, and saying so is the whole point
  // of the derate. Hard drop — there is no jet left to credit.
  if (!Number.isFinite(uArr) || uArr < JET_VELOCITY_FLOOR) {
    out.multiplier = 1;
    out.applied = false;
    // Drop every transfer-warn reason gathered so far: the credit is withdrawn, so advisories
    // about how it was computed would only be noise on top of the drop.
    out.reasons = ['arrivalVelocityFloor'];
    return out;
  }

  // --- TRANSFER-WARN envelope tests (credit still applies; NEVER silenceable) ---------------------
  const densityRatio = sat.rhoF / sat.rhoG;
  if (densityRatio < JET_DENSITY_RATIO_MIN || densityRatio > JET_DENSITY_RATIO_MAX)
    out.reasons.push('densityRatioTransfer');
  if (dn < JET_NOZZLE_DIAMETER_MIN || dn > JET_NOZZLE_DIAMETER_MAX)
    out.reasons.push('nozzleDiameterTransfer');
  if (spec.pitch < JET_PITCH_MIN || spec.pitch > JET_PITCH_MAX) out.reasons.push('pitchTransfer');
  if (areaRatio < JET_AREA_RATIO_MIN || areaRatio > JET_AREA_RATIO_MAX)
    out.reasons.push('areaRatioTransfer');
  if (spec.jets < JET_COUNT_MIN || spec.jets > JET_COUNT_MAX) out.reasons.push('jetCountTransfer');
  const standoffRatio = spec.standoff / dn;
  if (standoffRatio < JET_STANDOFF_RATIO_MIN || standoffRatio > JET_STANDOFF_RATIO_MAX)
    out.reasons.push('standoffRatioTransfer');

  // --- evaluate, fade, clamp ----------------------------------------------------------------------
  const raw = jetChfRawMultiplier(uArr, dn, spec.pitch, spec.jets, sat);
  if (!Number.isFinite(raw)) {
    // Defence in depth: an in-envelope non-finite is a correlation bug, and the honest response is
    // still to withdraw the credit rather than propagate a poisoned ceiling.
    out.multiplier = 1;
    out.applied = false;
    out.reasons = ['specInvalid'];
    return out;
  }
  out.rawMultiplier = raw;

  // Part 2 of 2 of the standoff derate: the EXCESS FADE. ENGINEERING CLOSURE — this weight comes
  // from no paper (see JET_EXCESS_FADE_IS_ENGINEERING_CLOSURE). The same arrival fraction is used
  // twice: once on the momentum that reaches the wall, once as the fraction of the jet cell still
  // seeing jet-like rather than pool-like conditions. Without it, a velocity-only derate still
  // grants M = 1.42-1.93 at H = 30 mm and U_n = 1-2 m/s, where pool boiling was actually observed.
  const faded = 1 + (raw - 1) * fArr;

  if (faded > JET_CHF_MULTIPLIER_CAP) {
    out.multiplier = JET_CHF_MULTIPLIER_CAP;
    out.capped = true;
    out.reasons.push('capped');
  } else {
    out.multiplier = faded < 1 ? 1 : faded; // no penalty: a jet never lowers the ceiling
  }
  out.applied = true;
  return out;
}
