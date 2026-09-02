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
 *     We⁻¹ = σ / (ρf · U² · (√2·L_c − D_n)),  A_r = N·A_n/A_s,  L_c = pitch
 *     C1 = 0.270, C2 = 0.277, C3 = 0.259, C5 = −0.109; the (ρf/ρg) exponent is FIXED at 2/3
 *     (Mudawar & Wadsworth 1991), not fitted.
 *
 *   A_r IS EVALUATED ON THE CREDITED SURFACE (E12 review A-2). [P1] p. 18 gives the identity
 *   "A_r = N·A_n/A_s, which is the same as the ratio of a single jet area to the jet cell area,
 *   A_n/A_c" — the two forms coincide only when the array's N cells TILE the heated surface,
 *   which is exactly true of the paper's own rigs (their L_c ≡ L_h/√N ⇒ N·L_c² ≡ A_s) and is NOT
 *   guaranteed by this schema, which accepts N, pitch AND the target rect independently. The
 *   implemented A_r is therefore the LEFT-HAND form N·A_n/(target.w·target.d): the credit is
 *   stamped on the target rect, so the area fraction must be the one that rect actually sees.
 *   `L_c = pitch` is kept for the cell-diagonal characteristic length. The two remaining
 *   well-posedness questions the over-determined spec raises are answered explicitly: an
 *   outer-bore-envelope HARD-DROP (jetArrayShape / 'footprintSpan') and a
 *   'cellConsistencyTransfer' warn.
 *
 *   SATURATED POOL ⇒ ΔT_sub,in = 0 ⇒ BOTH Jakob brackets are exactly 1. The correlation therefore
 *   consumes ρf, ρg, hfg, σ and NOTHING ELSE — the identical four arguments already passed to
 *   zuberCHF at this very seam. Zero new property plumbing (cpF is never read).
 *
 *   TWO SOURCING-SPEC PREDICATES WERE DELIBERATELY NOT IMPLEMENTED (E12 review A-6), recorded
 *   here rather than left as silent omissions — and NOT added as dead code:
 *     * ΔT_sub,in = 0. jet-correlation-spec §6.3 asked for a subcooling-range warning (the
 *       database is 1.50–40 °C). None is emitted, because at ΔT_sub,in = 0 both Jakob brackets
 *       are the correlation's EXACT analytic limit (1 and 1), not an extrapolation: there is no
 *       numerical transfer to disclose. This is a statement about the model, not a runtime
 *       warning, and nothing in the emitted warning surface covers it.
 *     * FLUID CLASS (refrigerant / fluorochemical, excludes water). jetChfMultiplier takes only
 *       (ρf, ρg, hfg, σ) and has no fluid identity, so it cannot test this. In practice water at
 *       1 bar has ρf/ρg ≈ 1600 and trips densityRatioTransfer — it warns, but for a different
 *       reason, and a reader must not read densityRatioTransfer as a fluid-class check.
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
 *                gate; arrival velocity below the fitted floor; malformed spec/geometry; an
 *                unavailable Zuber ceiling (composing with the D-V4-8 chfEvaluable guard — an
 *                inevaluable bound gets no jet credit either); and (E12γ) a FROM-CYCLE drive that
 *                reached this module unresolved, which is a drive with no flow behind it.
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
 * THE STANDING CONFIGURATION TRANSFER: CONFINED FIT → UNCONFINED PRODUCT (E12 review A-1)
 *
 * Every one of the 320 fitted datapoints is a CONFINED jet. [P1]'s title is "Critical Heat Flux
 * of CONFINED Round Single Jet and Jet Array Impingement Boiling", and in that apparatus `H` is
 * the CONFINEMENT-CHANNEL HEIGHT between the nozzle plate and the heater — a fixed rig dimension
 * (4.724 mm for R-134a, 2.03 mm for FC-72), not a free standoff.
 *
 * THE SHIPPED PRODUCT IS AN UNCONFINED SUBMERGED JET IN AN OPEN POOL. FloodedJetSpec has only a
 * `standoff`; there is no confinement plate and no channel height, and the entire standoff derate
 * above exists precisely because the jet decays into open liquid.
 *
 * This transfer is in the OPTIMISTIC direction for a ceiling. The companion review [P2] §2.1 p. 4,
 * verbatim: "Amongst the three commonly used types of jet impingement (free-surface, submerged,
 * and confined), CONFINED JETS TYPICALLY GIVE THE HIGHEST CHF VALUES." The magnitude is NOT
 * quantified anywhere in this model.
 *
 * It therefore gets a STANDING TRANSFER-WARN — 'configurationTransfer' — which fires on EVERY
 * applied correlation credit, in-envelope or not. It is not silenceable, it is not a band that
 * can be widened, and no geometry can make it go away: the only configuration that would is one
 * this product does not have. (The escape hatch bypasses it along with the rest of the
 * correlation path, because on that path no correlation value was transferred at all.)
 *
 * E12ε F2: IT ALSO GETS ITS OWN WARNING ROW. It used to share the JET_CHF_TRANSFER sentence with
 * the numeric-envelope reasons, which ends "...carries +/-30-50% uncertainty" — the FITTED-DATABASE
 * transfer band (MAE 16.66 %, RMSE 22.02 % over 320 points). That band quantifies nothing about
 * confinement, and the paragraph above is explicit that the confinement magnitude is unquantified,
 * so lending it a number contradicted this very section. Two rows now, same code and severity:
 * jetChfConfigurationTransfer() states the direction and quotes NO number; jetChfTransfer() keeps
 * the band for the reasons it actually describes. On an in-database pool state the second row does
 * not appear at all and this one stands alone — which is the disclosure the section demands.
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
 * THE FLOOR IS THE SECOND LOAD-BEARING CLAMP, AND IT GETS THE SAME MACHINERY (E12 review A-4).
 * Over a strictly in-envelope sweep at this product's pool state, MORE THAN HALF the sampled
 * geometries have M_raw < 1 (e.g. D_n 0.40 mm / pitch 20 mm / N 9 / U_n 0.125 m/s ⇒ raw 0.2256):
 * a coarse, slow array genuinely predicts LESS than Zuber. The floor holds the multiplier at
 * exactly 1.0 — a jet never lowers the ceiling, because a saturated open pool always retains the
 * pool-boiling path. That is a defensible rule, but it is a CLAMP, and the arc's own honesty rule
 * ("the printed multiplier IS THE CAP, NOT THE CORRELATION") applies to it identically. So the
 * floor sets `floored`, reports a 'floored' reason and emits an info warning naming the sub-unity
 * correlation value, exactly as the cap does. Note the resulting third state — `applied === true`
 * with `multiplier === 1.0` — is a real state and is NOT a hard drop: the credit was granted and
 * evaluated, it simply bought nothing.
 *
 * Determinism: pure arithmetic on f64, no state, no Date/Math.random.
 */
import {
  FLOODED_JET_CIRCULATION_RATIO_MAX,
  FLOODED_JET_CIRCULATION_RATIO_MIN,
  FLOODED_JET_COUNT_MAX,
  type FloodedJetSpec,
} from '../../types';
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
 * THE POOL-BOILING STANDOFF GATE, metres — the ABSOLUTE arm. Katto & Kunihiro: submerged jets,
 * D_n 0.71–1.60 mm, U_n < 3 m/s — "the jet effect was essentially lost for submerged jets with
 * H = 30 mm, and the system behaved like pool boiling". The OBSERVATION is verified
 * primary-review text; turning it into a discrete cut-off is this model's choice.
 * Native twin: cryo::plate::kJetStandoffPoolLimitM.
 */
export const JET_STANDOFF_POOL_LIMIT_M = 30.0e-3;

/**
 * The DIMENSIONLESS arm of the same gate, in nozzle diameters. ENGINEERING COMPOSITION, labelled
 * as such (E12 review A-7): Katto & Kunihiro's nozzles put their H = 30 mm observation at
 * H/D_n ≈ 19–42, so a ≳25 diameters rule is the dimensionless reading of the SAME sentence — but
 * only the absolute 30 mm was actually observed, which is why the effective gate is the MINIMUM
 * of the two rather than a replacement. The min() exists because the absolute arm alone is
 * unguarded BELOW mm-scale nozzles: at D_n = 0.1 mm its potential core is 0.62 mm, the jet is
 * long dead at H = 20 mm, yet a 30 mm-only gate would still hand out a (derated) credit.
 *
 * KNOWN RESIDUE, deliberately not papered over: the min() does NOT close the symmetric hole
 * ABOVE mm scale. At D_n = 5 mm the dimensionless arm is 125 mm, so the absolute 30 mm still
 * binds; its potential core is 31 mm, so at H = 29.9 mm f_arr is exactly 1, H/D_n = 5.98 is
 * INSIDE the fitted band ('standoffRatioTransfer' stays silent), the full correlation applies,
 * and at H = 30.0 mm the multiplier cliffs from a capped 3.0 straight to 1.0. A 5 mm nozzle is an
 * odd spec and it does emit 'nozzleDiameterTransfer', but the cliff is real and is recorded here
 * rather than in a reviewer's notebook.
 * Native twin: cryo::plate::kJetStandoffPoolLimitDiameters.
 */
export const JET_STANDOFF_POOL_LIMIT_DIAMETERS = 25.0;

/**
 * The effective pool-boiling gate for a given nozzle: min(JET_STANDOFF_POOL_LIMIT_M,
 * JET_STANDOFF_POOL_LIMIT_DIAMETERS·D_n). H at or beyond it ⇒ the credit is DROPPED (hard-drop
 * class). Caller guarantees D_n > 0 and finite.
 * Native twin: cryo::plate::jetStandoffPoolLimit.
 */
export function jetStandoffPoolLimit(nozzleDiameter: number): number {
  return Math.min(JET_STANDOFF_POOL_LIMIT_M, JET_STANDOFF_POOL_LIMIT_DIAMETERS * nozzleDiameter);
}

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

/** C1. Spelled 0.270 to match the native kDmPrefactor and the paper's own printing (review C-8);
 *  0.270 and 0.27 are the same f64. */
export const DM_PREFACTOR = 0.270;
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

/** Area ratio A_r = N·A_n/A_s — derived over the database. The MIN is the exact derived
 *  1.9478e−4 rounded UP to 1.95e−4 (E12 review A-5): the previous 1.9e−4 rounded the wrong way and
 *  under-warned by a hair. Every other band already rounds conservatively. */
export const JET_AREA_RATIO_MIN = 1.95e-4;
export const JET_AREA_RATIO_MAX = 0.186;

/**
 * A-2(iii) CELL-CONSISTENCY TOLERANCE — the relative mismatch between the array's own tiled area
 * (N·pitch²) and the credited surface (target.w·target.d) that is tolerated before
 * 'cellConsistencyTransfer' fires. Defined on the symmetric ratio
 * max(N·pitch²/A_s, A_s/(N·pitch²)) − 1, so it is direction-free.
 *
 * DERIVATION (the paper's rigs must sit inside it, and they do — at exactly zero). D&M's own
 * rigs tile EXACTLY: their L_c ≡ L_h/√N gives N·L_c² ≡ A_s identically, for every row of
 * Table 3. The database therefore contains NO mismatched array and gives no empirical threshold,
 * while an ε>0 threshold would be arbitrary and a 0 threshold would fire on float rounding. The
 * defensible line is the correlation's OWN accuracy: a mismatch factor f moves M by f^C3, so it
 * stops being negligible exactly when f^0.259 exceeds the fit's MAE of 16.66 % —
 *   f_tol = 1.1666^(1/0.259) = 1.81278  ⇒  tolerance 0.8128.
 * Rounded DOWN to 0.81 so the rule warns marginally sooner than its own derivation demands.
 * For scale: the three E12 jet goldens as first authored sat at 1.40 (a 2.40× mismatch) and
 * would have fired; their re-authored geometry sits at 0.068.
 * Native twin: cryo::plate::kJetCellMismatchTolerance.
 */
export const JET_CELL_MISMATCH_TOLERANCE = 0.81;

/**
 * E12ε F3 — TARGET-EDGE REPRESENTABILITY BOUND, in metres. Every |x|, |y|, |x+w|, |y+d| must sit
 * inside it or the credit is hard-dropped as 'targetRange'.
 *
 * WHY THE NUMBER EXISTS AT ALL is a NATIVE concern: there the footprint stamper does
 * `static_cast<int64_t>(std::ceil|floor(edge/dx − 0.5))`, and a conversion whose truncated value
 * will not fit is undefined behaviour, so an unbounded far edge is a UB path. THIS engine has no
 * such hazard — `Math.floor(1e20)` is a perfectly well-defined 1e20, and classifyJetFootprint's
 * own `i1 > nx − 1` clamp then reduces it to the grid — which is why the finding is a native-only
 * defect and the web side carries the gate as DEFENCE IN DEPTH and cross-engine parity: the two
 * resolvers must agree on which specs are creditable, or the goldens diverge.
 *
 * VALUE 1e6 m: at an absurd dx = 1 nm the native quotient is 1e15, three orders inside INT64_MAX,
 * while 1e6 m is ~7 orders above any cold plate that will ever be voxelized.
 * Native twin: cryo::plate::kJetTargetEdgeMax.
 */
export const JET_TARGET_EDGE_MAX_M = 1e6;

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
  /** Spec malformed: N is not a safe integer in [1, FLOODED_JET_COUNT_MAX], geometry is
   *  non-finite/non-positive, or the authored drive is not exactly one of nozzleVelocity XOR
   *  volumetricFlow XOR fromCycle (E12γ: an unresolved fromCycle drive reports
   *  'fromCycleUnresolved' instead — a more specific answer to "why"; E12δ: and
   *  'circulationRatioOutOfRange' when its own CR is what made it unresolvable). */
  | 'specInvalid'
  /** The target footprint rect is degenerate — a credit with nothing to apply to. */
  | 'targetRange'
  /** The valid target rect overlaps no top-facing boundary face, so no physical surface can
   *  receive the authored credit. */
  | 'targetNoOverlap'
  /** H ≥ JET_STANDOFF_POOL_LIMIT_M: the Katto & Kunihiro pool-boiling gate. */
  | 'standoffPoolLimit'
  /** Arrival velocity below JET_VELOCITY_FLOOR — the jet has died before reaching the plate. */
  | 'arrivalVelocityFloor'
  /** Degenerate correlation geometry (√2·L_c − D_n ≤ 0, or A_r ≥ 1): the jet cell cannot hold
   *  the nozzle. */
  | 'geometryDegenerate'
  /** E12ε F1: D_n > pitch — adjacent nozzle BORES INTERSECT, so the array cannot be manufactured.
   *  EQUALITY IS ALLOWED (D_n === pitch is tangent bores, which is buildable), so the gate is
   *  strictly `>`. Distinct from 'geometryDegenerate', which only bites at the strictly stronger
   *  D_n ≥ √2·pitch; the band pitch < D_n < √2·pitch published an applied — at one ulp of overlap,
   *  a CAPPED 3.00× — credit before this gate existed. */
  | 'nozzleOverlap'
  /** A-2(ii): the array does not FIT its own footprint — the full outer-bore envelope,
   *  (rows−1)·pitch + nozzleDiameter by (cols−1)·pitch + nozzleDiameter, exceeds the target rect
   *  in both possible orientations (jetArrayShape gives rows/cols). The over-determined inputs do
   *  not describe one realizable array, so there is nothing honest to evaluate. */
  | 'footprintSpan'
  /** The incumbent Zuber ceiling is unavailable (non-finite / non-positive) — composes with the
   *  D-V4-8 chfEvaluable guard: an unenforceable bound gets no jet credit either. */
  | 'zuberUnavailable'
  /** E12γ (R1): the spec asked for the FROM-CYCLE drive and arrived here still asking. Resolution
   *  happens in the COUPLED layer (mdot·(1−x_in)·CR/ρf, at the carryJetSpec sites), so a spec that
   *  still carries `fromCycle` was not successfully resolved — either no usable cycle state
   *  existed or the resolver refused an invalid public-API input. There is NO flow to evaluate and
   *  no honest way to invent one, so the credit is
   *  WITHDRAWN. This is the plate engine's ONLY new knowledge of the feature: it never learns what
   *  a cycle is, only that this drive is not one it can resolve. */
  | 'fromCycleUnresolved'
  /** E12δ (#60 AC-3): the spec arrived with an UNRESOLVED from-cycle drive AND its own
   *  `circulationRatio` outside the published closed contract [1, 10] (or non-finite). Both
   *  coupled resolvers refuse exactly that input and leave the drive authored, so this is the
   *  specific cause behind a whole class of what used to report 'fromCycleUnresolved' — and it is
   *  the one cause the user can act on directly ("your circulation ratio is out of range")
   *  rather than the umbrella "the drive was not resolved".
   *
   *  This does NOT make the engine cycle-aware. `circulationRatio` is a field of the spec this
   *  function is handed, and its admissible range is published on that field's own contract
   *  (types.ts FloodedJetSpec); checking a spec field against its own documented domain is spec
   *  well-formedness, which is already this function's job. Nothing is read from a cycle.
   *
   *  'fromCycleUnresolved' KEEPS its other causes: an in-range (or absent) CR that could not be
   *  resolved — no solved loop, no SatTable, an unclassifiable evaporator-inlet flash, a
   *  non-finite mdot — still reports the umbrella, because for those the CR is not the problem. */
  | 'circulationRatioOutOfRange'
  // ---- TRANSFER-WARN / advisory: credit APPLIED ----
  /** The labeled escape hatch was used (correlation bypassed; cap and floor still enforced). */
  | 'override'
  /** The 3.0 cap bound. LOAD-BEARING: the reported ceiling is the cap, not the correlation value. */
  | 'capped'
  /** A-4: the sub-unity FLOOR bound — the correlation (or the override) asked for less than 1.0
   *  and the ceiling was held at the plain Zuber value. The mirror of 'capped', and equally
   *  load-bearing: over half of a strictly in-envelope sweep lands here. */
  | 'floored'
  /** U_n exceeded JET_VELOCITY_CEILING and was CLAMPED to it before evaluation. */
  | 'velocityCeilingClamped'
  /** A-1: THE STANDING CONFIGURATION TRANSFER — the correlation is fitted entirely on CONFINED
   *  jets and this product is an UNCONFINED open-pool jet, which [P2] §2.1 identifies as the
   *  lower-CHF configuration. Fires on EVERY applied correlation credit; unquantified and
   *  unsilenceable. See the banner section. */
  | 'configurationTransfer'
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
  /** H/D_n outside the fitted range (inside the pool gate — the derate already handles the
   *  physics). NOTE what this does and does not say: the fitted band 0.99–11.81 is a band of
   *  CONFINEMENT-CHANNEL HEIGHTS over nozzle diameters, and it is being reused here as a check on
   *  the product's OPEN-POOL STANDOFF over nozzle diameter. Those are physically different
   *  quantities; the band is the closest dimensionless proxy available and this reason records
   *  that the product's standoff ratio is off-database, NOT that its confinement geometry is
   *  (it has none — see 'configurationTransfer', which is the disclosure for that). */
  | 'standoffRatioTransfer'
  /** A-2(iii): the array's own tiled area N·pitch² and the credited surface target.w·target.d
   *  disagree by more than JET_CELL_MISMATCH_TOLERANCE. The spec is over-determined; A_r is
   *  evaluated on the credited surface (which is where the credit lands), so a large mismatch
   *  means `pitch` and the target rect are telling two different stories about the same array. */
  | 'cellConsistencyTransfer';

/** The hard-drop class, as a SET so the classification lives in exactly one place (the native
 *  twin uses an exhaustive switch that -Werror=switch guards). */
const JET_CHF_HARD_DROP_REASONS: ReadonlySet<JetChfReason> = new Set<JetChfReason>([
  'specInvalid',
  'targetRange',
  'targetNoOverlap',
  'standoffPoolLimit',
  'arrivalVelocityFloor',
  'geometryDegenerate',
  'nozzleOverlap',
  'footprintSpan',
  'zuberUnavailable',
  'fromCycleUnresolved',
  'circulationRatioOutOfRange',
]);

/** True ⇒ this reason WITHDREW the credit (multiplier 1.0, applied false). */
export function isJetChfHardDrop(reason: JetChfReason): boolean {
  return JET_CHF_HARD_DROP_REASONS.has(reason);
}

/**
 * The rows×cols the N nozzles are assumed to be laid out in (A-2(ii)). The schema carries only N
 * and a pitch, so SOME shape assumption is unavoidable the moment the array has to fit inside a
 * rect; this is that assumption, stated once, deterministically, and used for nothing else.
 *
 * RULE — NEAREST-SQUARE FACTORIZATION: rows is the largest divisor of N with rows² ≤ N, and
 * cols = N/rows. So 1 → 1×1, 4 → 2×2, 9 → 3×3, 16 → 4×4, 36 → 6×6 (every array the D&M database
 * actually used is square, and this reproduces all of them), while a PRIME N degenerates to the
 * 1-D LINE 1×N — the only arrangement a prime count admits without leaving holes. rows ≤ cols
 * always. Native twin: cryo::plate::JetArrayShape / jetArrayShape.
 */
export interface JetArrayShape {
  /** The SHORTER count (rows ≤ cols). */
  rows: number;
  /** The LONGER count. */
  cols: number;
}

/** Nearest-square factorization of `jets` (see JetArrayShape). `jets` < 1 returns {1, 1}. */
export function jetArrayShape(jets: number): JetArrayShape {
  if (!(jets >= 1)) return { rows: 1, cols: 1 };
  let rows = Math.floor(Math.sqrt(jets));
  if (rows < 1) rows = 1;
  // sqrt() rounding guard: never let the seed claim rows*rows > jets.
  while (rows > 1 && rows * rows > jets) rows -= 1;
  while (rows > 1 && jets % rows !== 0) rows -= 1;
  return { rows, cols: jets / rows };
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
  /** True ⇒ the sub-unity FLOOR bound and `multiplier` is exactly 1.0, not the correlation's own
   *  value (which was below 1). The mirror of `capped`; `applied` stays TRUE. */
  floored: boolean;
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
  /** Every reason that fired, in evaluation order. Deterministic: no set/hash ordering.
   *  NEVER empty on a resolved jet, and the old "empty ⇒ a clean in-envelope correlation credit"
   *  reading is dead: since A-1 the correlation path pushes `configurationTransfer`
   *  UNCONDITIONALLY (a property of the product, not of the spec), and the override path pushes
   *  `override`, so every APPLIED credit carries at least one reason and every refused one carries
   *  its hard-drop reason. An empty list means no jet was resolved at all — the default value of
   *  this record on a jet-less pool. The UI layers rely on exactly that totality: with
   *  `applied ⟺ (JET_CHF_TRANSFER ∨ JET_CHF_OVERRIDE)` the readouts derive the credit's state from
   *  the warnings alone (src/ui/platelab/resultsPanelModel.ts). */
  reasons: JetChfReason[];
}

/** π to f64. Bit-identical to the native module's written-out `PI` literal (jetChf.cpp writes it
 *  out for auditability; here the literal would trip the no-loss-of-precision lint, and Math.PI
 *  IS that same f64). Named locally so the two places it is used read the same in both engines. */
const PI = Math.PI;

/**
 * Resolve the nozzle-exit velocity from the drive. Returns a negative sentinel when the drive is
 * not exactly one of nozzleVelocity XOR volumetricFlow XOR fromCycle, when the selected drive is
 * `fromCycle` (which this module cannot resolve — see below), or when the resolved value is not
 * finite and positive. The caller turns that into a reason (never a guess).
 *
 * E12γ (R1): `fromCycle` is the THIRD arm of the XOR and is the one arm this module can never
 * satisfy — resolution reads the solved cycle and therefore lives in the coupled layer, which
 * rewrites the drive to a concrete `volumetricFlow` before the plate solve consumes the spec. So
 * a spec still carrying it is refused OUTRIGHT here, and refused FIRST: whether it is the only
 * drive (the 'fromCycleUnresolved' backstop) or one of two (ambiguous — nothing anywhere says
 * which wins), the answer is the same, and an authored drive must never be able to stand in for
 * an unresolved one just because it happens to be present.
 *
 * The conversion U_n = Q/(N·π·D_n²/4) is exact and pinned: N and D_n enter the correlation
 * again downstream, so a sloppy conversion would double-count them. (Devahdhanush & Mudawar's
 * own conclusion (1): jet VELOCITY has a far stronger influence on CHF than mass flow rate —
 * which is why velocity, not flow, is the quantity the correlation is written in.)
 *
 * E12ε F6 — THE CONTRACT THE READERS MUST MIRROR. "Supplied" here is `!== undefined`, i.e.
 * PRESENCE, not positivity: `nozzleVelocity: 0` is a SUPPLIED velocity that this function then
 * refuses on its own line below. A reader that decides the XOR on positivity is measuring a
 * different predicate than this one, and the disagreement is not academic — it silently converts
 * "two supplied drives" (a spec error that must drop the credit) into "one valid drive" (a
 * credit). All three readers now key their XOR on presence: sanitizeJetConfig
 * (src/store/designValidation.ts), cryo::app::parseJetConfig (app_state.cpp) and
 * cryo::plate::carryJetSpec (design_lower.cpp). Value-level refusal is THIS function's, exclusively.
 */
function resolveDrive(spec: FloodedJetSpec): number {
  const haveU = spec.nozzleVelocity !== undefined;
  const haveQ = spec.volumetricFlow !== undefined;
  if (spec.fromCycle === true) return -1; // the one arm this module cannot resolve — refused first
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
 * E12δ (#60 AC-3). True ⇒ the spec carries its own `circulationRatio` OUTSIDE the published
 * closed contract [FLOODED_JET_CIRCULATION_RATIO_MIN, _MAX], or non-finite.
 *
 * Read only on the unresolved-from-cycle refusal path, to say WHICH refusal happened. This is not
 * cycle knowledge and does not make the engine CR-aware in the sense the layering note forbids:
 * no cycle state is consulted, no flow is derived from CR, and CR never reaches the correlation.
 * It is a spec field checked against its own documented domain — the same kind of test the
 * well-formedness block already runs on `jets`, `nozzleDiameter`, `pitch` and `standoff`.
 *
 * ABSENT CR IS IN CONTRACT, not out of it: absent means 1.0 (the conservative floor), which is the
 * range's own minimum. So an absent CR keeps the umbrella 'fromCycleUnresolved'.
 *
 * Native twin: `circulationRatioOutOfContract` (plate/src/channels/jetChf.cpp).
 */
function circulationRatioOutOfContract(spec: FloodedJetSpec): boolean {
  const cr = spec.circulationRatio;
  if (cr === undefined) return false;
  return (
    !Number.isFinite(cr) ||
    cr < FLOODED_JET_CIRCULATION_RATIO_MIN ||
    cr > FLOODED_JET_CIRCULATION_RATIO_MAX
  );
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
// authors' own A_r = N·A_n/A_s, evaluated on the CREDITED surface `footprintArea` — see the
// banner's A_r note for why the alternative A_n/A_c reading is not usable on this schema.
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
 *   `arrivalVelocity` m/s, `nozzleDiameter` m, `pitch` m (= the jet-cell side L_c), `jets` = N,
 *   `footprintArea` m² = the CREDITED surface A_s (target.w·target.d) that A_r = N·A_n/A_s is
 *   evaluated on — see the A_r note in the banner. When the array tiles its footprint exactly
 *   (N·pitch² === footprintArea) this reduces to the identity form A_n/pitch².
 */
export function jetChfRawMultiplier(
  arrivalVelocity: number,
  nozzleDiameter: number,
  pitch: number,
  jets: number,
  footprintArea: number,
  sat: JetChfSat,
): number {
  const nozzleArea = 0.25 * PI * nozzleDiameter * nozzleDiameter;
  const areaRatio = (jets * nozzleArea) / footprintArea;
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
    floored: false,
    nozzleVelocity: 0,
    evaluatedVelocity: 0,
    arrivalFraction: 0,
    arrivalVelocity: 0,
    rawMultiplier: 0,
    reasons: [],
  };

  // `jets` is a structural cross-engine contract, including on the override path. The native
  // twin stores it as a signed 32-bit int, so reject values that cannot be represented there
  // before either the correlation or the labeled override can publish an applied credit.
  if (
    !Number.isSafeInteger(spec.jets) ||
    spec.jets < 1 ||
    spec.jets > FLOODED_JET_COUNT_MAX
  ) {
    out.reasons.push('specInvalid');
    return out;
  }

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
  // E12ε F3: the FAR EDGES, bounded before anything downstream indexes a grid with them.
  // Cross-engine parity mirror of the native gate (which is a genuine UB fix there — see
  // JET_TARGET_EDGE_MAX_M). Two finite operands can still sum to Infinity, and a merely large
  // finite far edge produces a column index no grid can hold; either way the rect does not
  // describe a surface this product can stamp a credit on, so it is the same hard drop a
  // degenerate rect gets. A 1 m × 1 m rect is unaffected.
  const farX = t.x + t.w;
  const farY = t.y + t.d;
  if (
    !(
      Number.isFinite(farX) &&
      Number.isFinite(farY) &&
      Math.abs(t.x) <= JET_TARGET_EDGE_MAX_M &&
      Math.abs(t.y) <= JET_TARGET_EDGE_MAX_M &&
      Math.abs(farX) <= JET_TARGET_EDGE_MAX_M &&
      Math.abs(farY) <= JET_TARGET_EDGE_MAX_M
    )
  ) {
    out.reasons.push('targetRange');
    return out; // multiplier 1.0, applied false
  }
  const footprintArea = t.w * t.d;

  // FROM-CYCLE STRUCTURE IS NOT A CORRELATION ENVELOPE. The labeled override below may bypass
  // the correlation's numeric inputs, but it cannot turn a malformed public FloodedJetSpec into
  // an applied ceiling. In particular, the coupled resolver deliberately leaves an ambiguous
  // fromCycle + authored drive untouched so THIS authority can reject it. If the override ran
  // first, that refusal would be laundered into an applied credit. The circulation-ratio range is
  // likewise a published invariant of the from-cycle drive (and every design reader rejects it),
  // so direct API callers receive the same hard drop even when no flow needs to be resolved.
  if (spec.fromCycle === true) {
    if (spec.nozzleVelocity !== undefined || spec.volumetricFlow !== undefined) {
      out.reasons.push('specInvalid');
      return out;
    }
    if (circulationRatioOutOfContract(spec)) {
      out.reasons.push('circulationRatioOutOfRange');
      return out;
    }
  }

  // D-E12-6 LABELED ESCAPE HATCH. Mutually exclusive with the correlation BY PRECEDENCE: when
  // present, no correlation input VALUE is read after the structural contract above, no derate
  // runs and no envelope test fires — but the cap and the no-penalty floor still bind (BOTH now
  // reported, A-4), and the override is always reported. No 'configurationTransfer' either:
  // nothing was transferred from the confined database on this path, because the correlation was
  // never evaluated.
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
    } else if (m < 1) {
      out.multiplier = 1; // no penalty: a jet never lowers the ceiling
      out.floored = true;
      out.reasons.push('floored');
    } else {
      out.multiplier = m;
    }
    out.applied = true;
    return out;
  }

  // --- correlation path: spec well-formedness ----------------------------------------------------
  const dn = spec.nozzleDiameter;
  if (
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
    // E12γ (R1) THE PLATE-SIDE BACKSTOP. `fromCycle` ALONE means no concrete flow reached this
    // engine: the run may have had no usable cycle state, or the coupled resolver may have refused
    // an invalid public-API input. Report THAT rather than the generic "malformed"; this engine is
    // deliberately blind to the cycle (E12δ narrowed the CR half of that claim — see below and the
    // reason's doc comment: CR is read HERE and only here, to say which refusal happened, never to
    // derive a flow). `fromCycle` set ALONGSIDE another drive is a different failure — an
    // ambiguous drive — and stays 'specInvalid'.
    const fromCycleAlone =
      spec.fromCycle === true &&
      spec.nozzleVelocity === undefined &&
      spec.volumetricFlow === undefined;
    // E12δ (#60 AC-3): of the several ways resolution can fail, ONE is fully diagnosable from the
    // spec alone — an out-of-contract circulationRatio, which every resolver refuses by
    // construction and no cycle state can rescue. Name it, so the user who typed CR = 12 is told
    // that, instead of the umbrella "the drive was not resolved" a missing cycle would also give.
    // The umbrella keeps every other cause (see the reason's doc comment).
    if (!fromCycleAlone) out.reasons.push('specInvalid');
    else if (circulationRatioOutOfContract(spec)) out.reasons.push('circulationRatioOutOfRange');
    else out.reasons.push('fromCycleUnresolved');
    return out;
  }
  out.nozzleVelocity = un;

  // --- HARD GATE: the Katto & Kunihiro pool-boiling standoff -------------------------------------
  // Checked before anything else physical: beyond it the answer is "this is pool boiling", and no
  // amount of velocity or geometry changes that.
  // A-7: the gate is min(30 mm, 25·D_n) — the absolute observation and its dimensionless
  // reading, whichever bites first.
  if (spec.standoff >= jetStandoffPoolLimit(dn)) {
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
  const areaRatio = (spec.jets * nozzleArea) / footprintArea;
  const charLength = Math.sqrt(2) * spec.pitch - dn;
  if (!(charLength > 0) || !(areaRatio < 1)) {
    out.reasons.push('geometryDegenerate');
    return out;
  }

  // --- E12ε F1 HARD GATE: OVERLAPPING NOZZLE BORES ------------------------------------------------
  // For a multi-nozzle array, D_n > pitch ⇒ adjacent bores intersect ⇒ the array cannot be drilled,
  // so there is no rig for Eq. (9) to describe. WITHDRAWN, not derated, exactly like the envelope
  // gate below.
  //
  // THE BOUNDARY IS EQUALITY-INCLUSIVE: D_n === pitch is tangent bores, buildable, ALLOWED — the
  // comparison is strictly `>`, tested at D_n === pitch and at the next representable double above
  // it. ORDER: after the degeneracy check above, which is the strictly stronger D_n ≥ √2·pitch and
  // keeps its established reason. What this adds is the band pitch < D_n < √2·pitch, which
  // evaluated, applied, and at one ulp of overlap CAPPED at 3.00× Zuber.
  // Native twin: jetChf.cpp, JetChfReason::NozzleOverlap.
  if (spec.jets > 1 && dn > spec.pitch) {
    out.reasons.push('nozzleOverlap');
    return out;
  }

  // --- A-2(ii) HARD GATE: does the full array FIT the surface the credit is stamped on? ----------
  // (N, D_n, pitch, target) is over-determined and the schema does not make the inputs agree. The
  // complete outer-bore envelope is the first-to-last centre span PLUS one nozzle diameter, under
  // the documented nearest-square array shape. Match short-to-short and long-to-long so rotation
  // is immaterial. If the bores cannot be laid out wholly inside the footprint, evaluating Eq. (9)
  // would invent a geometry — so the credit is WITHDRAWN rather than derated.
  const shape = jetArrayShape(spec.jets);
  const envelopeShort = (shape.rows - 1) * spec.pitch + dn;
  const envelopeLong = (shape.cols - 1) * spec.pitch + dn;
  if (envelopeShort > Math.min(t.w, t.d) || envelopeLong > Math.max(t.w, t.d)) {
    out.reasons.push('footprintSpan');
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
  // A-1 first, and unconditionally: the confined→unconfined configuration transfer is a property
  // of the PRODUCT, not of any number in this spec, so it fires on every applied correlation
  // credit whether or not the run is otherwise in-envelope. (It is pushed here rather than at the
  // end so that a non-finite raw value below, which replaces `reasons` wholesale, still cannot
  // leave a withdrawn credit advertising a transfer.)
  out.reasons.push('configurationTransfer');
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
  // A-2(iii): the array fits (the span gate passed) but its own cells and the credited surface
  // may still disagree in AREA. Direction-free symmetric ratio; see JET_CELL_MISMATCH_TOLERANCE.
  const cellArea = spec.jets * spec.pitch * spec.pitch;
  const cellMismatch = Math.max(cellArea / footprintArea, footprintArea / cellArea) - 1;
  if (!(cellMismatch <= JET_CELL_MISMATCH_TOLERANCE)) out.reasons.push('cellConsistencyTransfer');

  // --- evaluate, fade, clamp ----------------------------------------------------------------------
  const raw = jetChfRawMultiplier(uArr, dn, spec.pitch, spec.jets, footprintArea, sat);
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
  } else if (faded < 1) {
    // A-4: the FLOOR, with the cap's machinery. `applied` stays true — the credit was granted and
    // evaluated; it just bought nothing, and saying so is the point.
    out.multiplier = 1;
    out.floored = true;
    out.reasons.push('floored');
  } else {
    out.multiplier = faded;
  }
  out.applied = true;
  return out;
}

