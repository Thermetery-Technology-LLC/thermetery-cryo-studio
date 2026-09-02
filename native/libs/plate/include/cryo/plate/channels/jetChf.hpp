// ============================================================================================
// cryo/plate/channels/jetChf.hpp — E12 (D-E12-4) jet-impingement EFFECTIVE-CHF multiplier.
//
// WHAT THIS IS. One pure function from (FloodedJetSpec + the pool saturation state) to a CLAMPED
// multiplier on the Zuber (1959) flat-plate CHF, applied by the caller FACE-LOCALLY inside the
// jet footprint at exactly one seam (the flooded post-solve peak walk — D-E12-1). It raises a
// CEILING. It does NOT touch cooperPoolH, the Robin build, or anything the Picard closure sees
// (D-E12-2): fully-developed nucleate boiling is velocity-insensitive, so a submerged jet extends
// the boiling curve's ceiling without moving the curve at design load. Buchanan & Shedd's
// confined-refrigerant-jet-array CHF correlation is literally Cooper's 1984 pool-boiling
// prefactor (55·p_r^0.12·(−log10 p_r)^−0.55·M^−0.5) evaluated at a fixed CHF superheat and cubed,
// scaled by 0.013·Re^0.5 — the strongest independent evidence for exactly this split.
//
// WHAT THIS IS NOT. Not a burnout prediction. The printed claim of record stays "threshold check
// with a jet-informed ceiling (correlation transfer), not a burnout prediction."
//
// --------------------------------------------------------------------------------------------
// CORRELATION OF RECORD
//
//   V.S. Devahdhanush, I. Mudawar, "Critical Heat Flux of Confined Round Single Jet and Jet Array
//   Impingement Boiling", Int. J. Heat Mass Transfer 169 (2021) 120857, Eq. (9).
//   Corroboration: the companion review, IJHMT 169 (2021) 120893, Table 4, restates Eq. (9)
//   character-for-character from independent typesetting. (Cite 120857 as primary; 120893 is the
//   REVIEW, not the source of the correlation.)
//   Fit quality: MAE 16.66 %, RMSE 22.02 %, R² 0.991 over 320 points (R-134a + FC-72).
//
//   q"_CHF,jet = C1 · ρg · hfg · U · We⁻¹^C2 · (ρf/ρg)^(2/3) · A_r^C3 · N^C5 · [Ja brackets]
//     We⁻¹ = σ / (ρf · U² · (√2·L_c − D_n)),  A_r = N·A_n/A_s,  L_c = pitch
//     C1 = 0.270, C2 = 0.277, C3 = 0.259, C5 = −0.109; the (ρf/ρg) exponent is FIXED at 2/3
//     (Mudawar & Wadsworth 1991), not fitted.
//
//   A_r IS EVALUATED ON THE CREDITED SURFACE (E12 review A-2). [P1] p. 18 gives the identity
//   "A_r = N·A_n/A_s, which is the same as the ratio of a single jet area to the jet cell area,
//   A_n/A_c" — the two forms coincide only when the array's N cells TILE the heated surface,
//   which is exactly true of the paper's own rigs (their L_c ≡ L_h/√N ⇒ N·L_c² ≡ A_s) and is NOT
//   guaranteed by this schema, which accepts N, pitch AND the target rect independently. The
//   implemented A_r is therefore the LEFT-HAND form N·A_n/(target.w·target.d): the credit is
//   stamped on the target rect, so the area fraction must be the one that rect actually sees.
//   `L_c = pitch` is kept for the cell-diagonal characteristic length. The two remaining
//   well-posedness questions the over-determined spec raises are answered explicitly:
//   an outer-bore-envelope HARD-DROP (kJetArrayShape / footprintSpan) and a
//   cellConsistencyTransfer warn.
//
//   SATURATED POOL ⇒ ΔT_sub,in = 0 ⇒ BOTH Jakob brackets are exactly 1. The correlation therefore
//   consumes ρf, ρg, hfg, σ and NOTHING ELSE — the identical four arguments already passed to
//   zuberCHF at this very seam. Zero new property plumbing (cpF is never read).
//
//   TWO SOURCING-SPEC PREDICATES WERE DELIBERATELY NOT IMPLEMENTED (E12 review A-6), recorded
//   here rather than left as silent omissions — and NOT added as dead code:
//     * ΔT_sub,in = 0. jet-correlation-spec §6.3 asked for a subcooling-range warning (the
//       database is 1.50–40 °C). None is emitted, because at ΔT_sub,in = 0 both Jakob brackets
//       are the correlation's EXACT analytic limit (1 and 1), not an extrapolation: there is no
//       numerical transfer to disclose. This is a statement about the model, not a runtime
//       warning, and nothing in the emitted warning surface covers it.
//     * FLUID CLASS (refrigerant / fluorochemical, excludes water). jetChfMultiplier takes only
//       (ρf, ρg, hfg, σ) and has no fluid identity, so it cannot test this. In practice water at
//       1 bar has ρf/ρg ≈ 1600 and trips densityRatioTransfer — it warns, but for a different
//       reason, and a reader must not read densityRatioTransfer as a fluid-class check.
//
//   Multiplier form: M = q"_CHF,jet / q"_CHF,Zuber. Expressing the credit as a RATIO is what makes
//   the property transfer benign — the property dependence collapses to ρg^(−1/6)·ρf^0.140·σ^0.027,
//   nearly inert, so extrapolating ρf/ρg from the database's ~96 to this product's 161–295 costs
//   only ~+25–45 % on M rather than a factor on an absolute flux.
//
// --------------------------------------------------------------------------------------------
// STANDOFF DERATE (mandatory) — and the one invented element in the whole model
//
// There is NO fitted f(H) anywhere in the jet-CHF literature: the D&M correlation has no H term
// at all ("jet height, by itself, does not affect CHF"), and confined-jet studies find H nearly
// inert inside the confinement range. What the literature does give is (a) a MECHANISM —
// arrival-velocity loss by momentum diffusion into the surrounding pool (Robidou et al.) — and
// (b) ONE hard anchor: Katto & Kunihiro, submerged jets, D_n 0.71–1.60 mm, U_n < 3 m/s, found the
// jet effect "essentially lost … and the system behaved like pool boiling" at H = 30 mm.
//
// The model composes three pieces:
//   1. ARRIVAL VELOCITY (VERIFIED): Albertson et al. (1950) submerged round jet — potential core
//      6.2·D_n, then centreline decay U_c/U_0 = 6.2·D_n/H. So f_arr = min(1, 6.2·D_n/H) and the
//      correlation is evaluated at U_arr = U_n·f_arr. (Six independent studies bracket the decay
//      constant at 5.42–6.22; 6.2 is the Albertson value and the least-derating end.)
//   2. EXCESS FADE (ENGINEERING CLOSURE — NOT FROM ANY PAPER): M_eff = 1 + (M_raw − 1)·f_arr.
//      See kJetExcessFadeIsEngineeringClosure below for the full disclosure and the
//      counterexample that forces it.
//   3. HARD POOL-BOILING GATE (VERIFIED observation, chosen threshold): H ≥ 30 mm ⇒ credit
//      DROPPED outright. The composed fade approaches 1 asymptotically but never reaches it;
//      the gate is the clean terminator.
//
// --------------------------------------------------------------------------------------------
// TWO-CLASS ENVELOPE SEMANTICS (the precise meaning of "clamp-and-warn, never extrapolate")
//
//   HARD-DROP  → multiplier exactly 1.0, `applied` FALSE, warning. Reserved for: the 30 mm pool
//                gate; arrival velocity below the fitted floor; malformed spec/geometry; an
//                unavailable Zuber ceiling (composing with the D-V4-8 chfEvaluable guard — an
//                inevaluable bound gets no jet credit either); and (E12γ) a FROM-CYCLE drive that
//                reached this module unresolved, which is a drive with no flow behind it.
//   TRANSFER-WARN → the credit IS applied and a warning fires anyway, because the evaluation sits
//                outside the fitted database and the result carries ±30–50 % transfer
//                uncertainty. NEVER silenceable, NEVER tuned away. Note in particular that
//                ρf/ρg at this product's 0.9–1.5 bar design pressures (161–295) is permanently
//                outside the database band (28.7–96), so this warning fires on essentially every
//                real jet-enabled run. That is CORRECT and BY DESIGN.
//   The velocity CEILING is a clamp, not a drop: U_n above 10.08 m/s is clamped to the envelope
//   edge before evaluation (never extrapolated upward) and warns.
//
// `applied == false` means the HARD-DROP class ONLY. Do not collapse the two classes.
//
// --------------------------------------------------------------------------------------------
// THE STANDING CONFIGURATION TRANSFER: CONFINED FIT → UNCONFINED PRODUCT (E12 review A-1)
//
// Every one of the 320 fitted datapoints is a CONFINED jet. [P1]'s title is "Critical Heat Flux
// of CONFINED Round Single Jet and Jet Array Impingement Boiling", and in that apparatus `H` is
// the CONFINEMENT-CHANNEL HEIGHT between the nozzle plate and the heater — a fixed rig dimension
// (4.724 mm for R-134a, 2.03 mm for FC-72), not a free standoff.
//
// THE SHIPPED PRODUCT IS AN UNCONFINED SUBMERGED JET IN AN OPEN POOL. FloodedJetSpec has only a
// `standoff`; there is no confinement plate and no channel height, and the entire standoff derate
// above exists precisely because the jet decays into open liquid.
//
// This transfer is in the OPTIMISTIC direction for a ceiling. The companion review [P2] §2.1 p. 4,
// verbatim: "Amongst the three commonly used types of jet impingement (free-surface, submerged,
// and confined), CONFINED JETS TYPICALLY GIVE THE HIGHEST CHF VALUES." The magnitude is NOT
// quantified anywhere in this model.
//
// It therefore gets a STANDING TRANSFER-WARN — `ConfigurationTransfer` — which fires on EVERY
// applied correlation credit, in-envelope or not. It is not silenceable, it is not a band that
// can be widened, and no geometry can make it go away: the only configuration that would is one
// this product does not have. (The escape hatch bypasses it along with the rest of the
// correlation path, because on that path no correlation value was transferred at all.)
//
// E12ε F2: IT ALSO GETS ITS OWN WARNING ROW. It used to share the JET_CHF_TRANSFER sentence with
// the numeric-envelope reasons, which ends "...carries +/-30-50% uncertainty" — the FITTED-DATABASE
// transfer band (MAE 16.66 %, RMSE 22.02 % over 320 points). That band quantifies nothing about
// confinement, and the paragraph above is explicit that the confinement magnitude is unquantified,
// so lending it a number contradicted this very section. Two rows now, same code and severity:
// jetChfConfigurationTransfer() states the direction and quotes NO number; jetChfTransfer() keeps
// the band for the reasons it actually describes. On an in-database pool state the second row does
// not appear at all and this one stands alone — which is the disclosure the section demands.
//
// --------------------------------------------------------------------------------------------
// THE CAP IS LOAD-BEARING, NOT A SAFETY BELT (D-E12-5)
//
// Unclamped Eq. (9) reaches 3.3–8.2× Zuber at 5 m/s across every geometry sampled, and binds in
// about half of them at 2 m/s. The 3.0 cap is therefore physics-limiting machinery that fires in
// normal operation, not a guard against pathological input. When it binds, `capped` is set and
// the caller surfaces it distinctly: the honest claim is then "capped at 3.0× Zuber", NOT the raw
// correlation value.
//
// THE FLOOR IS THE SECOND LOAD-BEARING CLAMP, AND IT GETS THE SAME MACHINERY (E12 review A-4).
// Over a strictly in-envelope sweep at this product's pool state, MORE THAN HALF the sampled
// geometries have M_raw < 1 (e.g. D_n 0.40 mm / pitch 20 mm / N 9 / U_n 0.125 m/s ⇒ raw 0.2256):
// a coarse, slow array genuinely predicts LESS than Zuber. The floor holds the multiplier at
// exactly 1.0 — a jet never lowers the ceiling, because a saturated open pool always retains the
// pool-boiling path. That is a defensible rule, but it is a CLAMP, and the arc's own honesty rule
// ("the printed multiplier IS THE CAP, NOT THE CORRELATION") applies to it identically. So the
// floor sets `floored`, reports a `Floored` reason and emits an info warning naming the sub-unity
// correlation value, exactly as the cap does. Note the resulting third state — `applied == true`
// with `multiplier == 1.0` — is a real state and is NOT a hard drop: the credit was granted and
// evaluated, it simply bought nothing.
// ============================================================================================
#pragma once

#include <cstdint>
#include <vector>

#include "cryo/types.hpp"  // cryo::FloodedJetSpec

namespace cryo::plate {

// --- clamp + derate constants -----------------------------------------------------------------

/// D-E12-5 hard cap on the effective-CHF multiplier, every path. LOAD-BEARING (see the banner).
inline constexpr double kJetChfMultiplierCap = 3.0;

/// Submerged round-jet potential-core length in nozzle diameters, and the centreline-decay
/// constant of the established-flow zone — the same number, which is what makes the piecewise
/// arrival law C⁰-continuous with no extra constant. Albertson, Dai, Jensen & Rouse, "Diffusion
/// of Submerged Jets", Trans. ASCE 115 (1950) 639–697 (X/d < 6.2; U_c/U_0 = 6.2·d/x). VERIFIED
/// against two independent documents; six later studies bracket the decay constant at 5.42–6.22.
inline constexpr double kJetPotentialCoreDiameters = 6.2;

/// THE POOL-BOILING STANDOFF GATE, metres — the ABSOLUTE arm. Katto & Kunihiro: submerged jets,
/// D_n 0.71–1.60 mm, U_n < 3 m/s — "the jet effect was essentially lost for submerged jets with
/// H = 30 mm, and the system behaved like pool boiling". The OBSERVATION is verified
/// primary-review text; turning it into a discrete cut-off is this model's choice.
inline constexpr double kJetStandoffPoolLimitM = 30.0e-3;

/// The DIMENSIONLESS arm of the same gate, in nozzle diameters. ENGINEERING COMPOSITION, labelled
/// as such (E12 review A-7): Katto & Kunihiro's nozzles put their H = 30 mm observation at
/// H/D_n ≈ 19–42, so a ≳25 diameters rule is the dimensionless reading of the SAME sentence — but
/// only the absolute 30 mm was actually observed, which is why the effective gate is the MINIMUM
/// of the two rather than a replacement. The min() exists because the absolute arm alone is
/// unguarded BELOW mm-scale nozzles: at D_n = 0.1 mm its potential core is 0.62 mm, the jet is
/// long dead at H = 20 mm, yet a 30 mm-only gate would still hand out a (derated) credit.
///
/// KNOWN RESIDUE, deliberately not papered over: the min() does NOT close the symmetric hole
/// ABOVE mm scale. At D_n = 5 mm the dimensionless arm is 125 mm, so the absolute 30 mm still
/// binds; its potential core is 31 mm, so at H = 29.9 mm f_arr is exactly 1, H/D_n = 5.98 is
/// INSIDE the fitted band (StandoffRatioTransfer stays silent), the full correlation applies, and
/// at H = 30.0 mm the multiplier cliffs from a capped 3.0 straight to 1.0. A 5 mm nozzle is an odd
/// spec and it does emit NozzleDiameterTransfer, but the cliff is real and is recorded here rather
/// than in a reviewer's notebook.
inline constexpr double kJetStandoffPoolLimitDiameters = 25.0;

/// The effective pool-boiling gate for a given nozzle: min(kJetStandoffPoolLimitM,
/// kJetStandoffPoolLimitDiameters·D_n). H at or beyond it ⇒ the credit is DROPPED (hard-drop
/// class). Caller guarantees D_n > 0 and finite.
double jetStandoffPoolLimit(double nozzleDiameter);

/// EPISTEMIC MARKER, not a number to tune. The excess-fade weight w(H) = f_arr(H) in
/// M_eff = 1 + (M_raw − 1)·w(H) is the ONE element of this model that comes from no paper: it is
/// an ENGINEERING CLOSURE. Why it exists: the arrival-velocity derate ALONE does not satisfy the
/// Katto & Kunihiro anchor. At H = 30 mm (f_arr = 0.207) a velocity-only derate still hands out
/// M = 1.42 at U_n = 1 m/s and 1.93 at 2 m/s — squarely inside the range where pool boiling was
/// actually observed. Its two defences: (i) beyond the potential core the jet half-width grows
/// linearly (spread rates 0.086–0.109), so arriving momentum spreads over an area growing like
/// x² and a 1/H coverage weight is the MILD single-power version of that; (ii) it is the weakest
/// weight that satisfies the anchor over the range Katto & Kunihiro actually tested (with it,
/// M_eff at H = 30 mm, U_n < 3 m/s is 1.01–1.27). The fully-sourced alternative — velocity derate
/// plus the hard gate and nothing else — is available and physically worse; this closure is kept,
/// LABELLED, and pinned by test.
inline constexpr bool kJetExcessFadeIsEngineeringClosure = true;

// --- Devahdhanush & Mudawar (2021) Eq. (9) constants ------------------------------------------
// The PRINTED Eq. (9) values are used (not Table 5's unrounded regression estimates) because
// these appear identically in two independently typeset documents; the difference is < 0.3 % on M.

inline constexpr double kDmPrefactor = 0.270;         ///< C1
inline constexpr double kDmWeberExponent = 0.277;     ///< C2, on We⁻¹
inline constexpr double kDmAreaRatioExponent = 0.259; ///< C3, on A_r = A_n/A_c
inline constexpr double kDmJetCountExponent = -0.109; ///< C5, on N
/// The density-ratio exponent is FIXED at 2/3 by the authors (Mudawar & Wadsworth 1991), not
/// fitted — written as the exact quotient so it is never mistaken for a rounded fit value.
inline constexpr double kDmDensityExponent = 2.0 / 3.0;

// --- fitted-database envelope (Devahdhanush & Mudawar Table 3, and groups derived from it) -----
// Crossing any of these is a TRANSFER-WARN (credit still applies) EXCEPT the arrival-velocity
// floor, which is a hard drop, and the velocity ceiling, which clamps.

/// Union of both database fluids' nozzle-velocity range, m/s. The FLOOR is tested on the ARRIVAL
/// velocity and hard-drops (below it there is no jet left to credit); the CEILING is tested on
/// the nozzle velocity and CLAMPS (never extrapolate upward).
inline constexpr double kJetVelocityFloor = 0.125;
inline constexpr double kJetVelocityCeiling = 10.08;

/// Database nozzle diameters were 0.40 / 0.79 / 2.06 mm.
inline constexpr double kJetNozzleDiameterMin = 0.40e-3;
inline constexpr double kJetNozzleDiameterMax = 2.06e-3;

/// Jet-cell side L_c (= pitch), m — derived over the database's heater sizes and array counts.
inline constexpr double kJetPitchMin = 1.41e-3;
inline constexpr double kJetPitchMax = 25.4e-3;

/// Area ratio A_r = N·A_n/A_s — derived over the database. The MIN is the exact derived
/// 1.9478e−4 rounded UP to 1.95e−4 (E12 review A-5): the previous 1.9e−4 rounded the wrong way and
/// under-warned by a hair. Every other band already rounds conservatively.
inline constexpr double kJetAreaRatioMin = 1.95e-4;
inline constexpr double kJetAreaRatioMax = 0.186;

/// A-2(iii) CELL-CONSISTENCY TOLERANCE — the relative mismatch between the array's own tiled area
/// (N·pitch²) and the credited surface (target.w·target.d) that is tolerated before
/// `cellConsistencyTransfer` fires. Defined on the symmetric ratio
/// max(N·pitch²/A_s, A_s/(N·pitch²)) − 1, so it is direction-free.
///
/// DERIVATION (the paper's rigs must sit inside it, and they do — at exactly zero). D&M's own
/// rigs tile EXACTLY: their L_c ≡ L_h/√N gives N·L_c² ≡ A_s identically, for every row of
/// Table 3. The database therefore contains NO mismatched array and gives no empirical threshold,
/// while an ε>0 threshold would be arbitrary and a 0 threshold would fire on float rounding. The
/// defensible line is the correlation's OWN accuracy: a mismatch factor f moves M by f^C3, so it
/// stops being negligible exactly when f^0.259 exceeds the fit's MAE of 16.66 % —
///   f_tol = 1.1666^(1/0.259) = 1.81278  ⇒  tolerance 0.8128.
/// Rounded DOWN to 0.81 so the rule warns marginally sooner than its own derivation demands.
/// For scale: the three E12 jet goldens as first authored sat at 1.40 (a 2.40× mismatch) and
/// would have fired; their re-authored geometry sits at 0.068.
inline constexpr double kJetCellMismatchTolerance = 0.81;

/// E12ε F3 — TARGET-EDGE REPRESENTABILITY BOUND, in metres. NOT a physical size policy: it is the
/// magnitude past which the footprint stamper's `static_cast<int64_t>(std::ceil|floor(edge/dx …))`
/// stops being a defined operation (C++ [conv.fpint]/1 makes an unrepresentable conversion UB).
/// Every |x|, |y|, |x+w|, |y+d| must sit inside it or the credit is hard-dropped as `targetRange`.
///
/// VALUE. 1e6 m. The bound has to hold for the FINEST grid the product can build; even at an
/// absurd dx = 1 nm the quotient is 1e15, three orders inside INT64_MAX (9.22e18), and at the
/// realistic 1 µm–1 mm range it is 1e9–1e12. In the other direction 1e6 m is ~7 orders above the
/// largest cold plate anyone will voxelize, so no realizable design can trip it — a 1 m × 1 m rect
/// still evaluates normally. Web twin: JET_TARGET_EDGE_MAX_M (channels/jetChf.ts), where the
/// same bound is a DEFENCE-IN-DEPTH parity mirror rather than a UB fix (JS has no integral cast:
/// Math.floor of 1e20 is a well-defined 1e20 and the stamper's own clamp then handles it — see
/// that constant's note).
inline constexpr double kJetTargetEdgeMax = 1e6;

/// Database arrays were N = 1, 4, 9, 36.
inline constexpr int kJetCountMin = 1;
inline constexpr int kJetCountMax = 36;

/// H/D_n — derived over the database (FC-72 0.99–5.07; R-134a 2.29–11.81).
inline constexpr double kJetStandoffRatioMin = 0.99;
inline constexpr double kJetStandoffRatioMax = 11.81;

/// ρf/ρg — derived over the database. THIS PRODUCT'S DESIGN POINT (161–295 at 0.9–1.5 bar) IS
/// PERMANENTLY OUTSIDE IT. The resulting transfer warning is expected on every real run.
inline constexpr double kJetDensityRatioMin = 28.7;
inline constexpr double kJetDensityRatioMax = 96.0;

// --- the array-shape assumption (A-2(ii)) --------------------------------------------------------

/// The rows×cols the N nozzles are assumed to be laid out in. The schema carries only N and a
/// pitch, so SOME shape assumption is unavoidable the moment the array has to fit inside a rect;
/// this is that assumption, stated once, deterministically, and used for nothing else.
///
/// RULE — NEAREST-SQUARE FACTORIZATION: rows is the largest divisor of N with rows² ≤ N, and
/// cols = N/rows. So 1 → 1×1, 4 → 2×2, 9 → 3×3, 16 → 4×4, 36 → 6×6 (every array the D&M database
/// actually used is square, and this reproduces all of them), while a PRIME N degenerates to the
/// 1-D LINE 1×N — the only arrangement a prime count admits without leaving holes. rows ≤ cols
/// always.
struct JetArrayShape {
  int rows{1};  ///< The SHORTER count (rows ≤ cols).
  int cols{1};  ///< The LONGER count.
};

/// Nearest-square factorization of `jets` (see JetArrayShape). `jets` < 1 returns {1, 1}.
JetArrayShape jetArrayShape(int jets);

// --- result contract ----------------------------------------------------------------------------

/// Why the multiplier came out the way it did. Split into two classes by isJetChfHardDrop():
/// hard-drop reasons withdraw the credit entirely; the rest fire alongside an APPLIED credit.
enum class JetChfReason : uint8_t {
  // ---- HARD-DROP: multiplier 1.0, applied = false ----
  /// Spec malformed: N is outside [1, FLOODED_JET_COUNT_MAX], geometry is
  /// non-finite/non-positive, or the authored drive is not exactly one of nozzleVelocity XOR
  /// volumetricFlow XOR fromCycle (E12γ: an unresolved fromCycle drive reports
  /// FromCycleUnresolved instead — a more specific answer to "why"; E12δ: and
  /// CirculationRatioOutOfRange when its own CR is what made it unresolvable).
  SpecInvalid = 0,
  /// The target footprint rect is degenerate — a credit with nothing to apply to.
  TargetRange,
  /// The valid target rect overlaps no top-facing boundary face, so no physical surface can
  /// receive the authored credit.
  TargetNoOverlap,
  /// H ≥ kJetStandoffPoolLimitM: the Katto & Kunihiro pool-boiling gate.
  StandoffPoolLimit,
  /// Arrival velocity below kJetVelocityFloor — the jet has died before reaching the plate.
  ArrivalVelocityFloor,
  /// Degenerate correlation geometry (√2·L_c − D_n ≤ 0, or A_r ≥ 1): the jet cell cannot hold
  /// the nozzle.
  GeometryDegenerate,
  /// E12ε F1: D_n > pitch — adjacent nozzle BORES INTERSECT, so the array cannot be manufactured.
  /// EQUALITY IS ALLOWED: D_n == pitch is tangent bores, which is buildable, and the gate is
  /// therefore strictly `>`. Distinct from GeometryDegenerate, which only bites at the strictly
  /// stronger D_n ≥ √2·pitch; the band pitch < D_n < √2·pitch published an applied credit (a
  /// CAPPED 3.00× one, at one ulp of overlap) before this gate existed.
  NozzleOverlap,
  /// A-2(ii): the array's physical outer-bore envelope does not FIT its own footprint —
  /// (rows−1)·pitch + nozzleDiameter or (cols−1)·pitch + nozzleDiameter exceeds the target rect
  /// (jetArrayShape gives rows/cols). The spec does not describe one realizable array, so there is
  /// nothing honest to evaluate.
  FootprintSpan,
  /// The incumbent Zuber ceiling is unavailable (non-finite / non-positive) — composes with the
  /// D-V4-8 chfEvaluable guard: an unenforceable bound gets no jet credit either.
  ZuberUnavailable,
  /// E12γ (R1): the spec asked for the FROM-CYCLE drive and arrived here still asking. Resolution
  /// happens in the COUPLED layer (mdot·(1−x_in)·CR/ρf, at the carryJetSpec sites), so a spec that
  /// still carries `fromCycle` was not successfully resolved — either no usable cycle state
  /// existed or the resolver refused an invalid public-API input. There is NO flow to evaluate and
  /// no honest way to invent one, so the credit is WITHDRAWN. This is the plate module's ONLY new
  /// knowledge of the feature: it never learns what a cycle is, only that this drive is not one it
  /// can resolve.
  FromCycleUnresolved,
  /// E12δ (#60 AC-3): the spec arrived with an UNRESOLVED from-cycle drive AND its own
  /// `circulationRatio` outside the published closed contract [1, 10] (or non-finite). Both
  /// coupled resolvers refuse exactly that input and leave the drive authored, so this is the
  /// specific cause behind a whole class of what used to report FromCycleUnresolved — and it is
  /// the one cause the user can act on directly ("your circulation ratio is out of range"),
  /// rather than the umbrella "the drive was not resolved".
  ///
  /// This does NOT make the module cycle-aware. `circulationRatio` is a field of the spec the
  /// module is handed, and its admissible range is published on that field's own contract
  /// (types.hpp FloodedJetSpec); checking a spec field against its own documented domain is
  /// spec well-formedness, which is already this function's job. Nothing is read from a cycle.
  ///
  /// FromCycleUnresolved KEEPS its other causes: an in-range (or absent) CR that could not be
  /// resolved — no solved loop, no SatTable, an unclassifiable evaporator-inlet flash, a
  /// non-finite mdot — still reports the umbrella, because for those the CR is not the problem.
  CirculationRatioOutOfRange,

  // ---- TRANSFER-WARN / advisory: credit APPLIED ----
  /// The labeled escape hatch was used (correlation bypassed; cap and floor still enforced).
  Override,
  /// The 3.0 cap bound. LOAD-BEARING: the reported ceiling is the cap, not the correlation value.
  Capped,
  /// A-4: the sub-unity FLOOR bound — the correlation (or the override) asked for less than 1.0
  /// and the ceiling was held at the plain Zuber value. The mirror of Capped, and equally
  /// load-bearing: over half of a strictly in-envelope sweep lands here.
  Floored,
  /// U_n exceeded kJetVelocityCeiling and was CLAMPED to it before evaluation.
  VelocityCeilingClamped,
  /// A-1: THE STANDING CONFIGURATION TRANSFER — the correlation is fitted entirely on CONFINED
  /// jets and this product is an UNCONFINED open-pool jet, which [P2] §2.1 identifies as the
  /// lower-CHF configuration. Fires on EVERY applied correlation credit; unquantified and
  /// unsilenceable. See the banner section.
  ConfigurationTransfer,
  /// ρf/ρg outside the fitted band — the standing, expected transfer for this product.
  DensityRatioTransfer,
  /// Nozzle diameter outside the fitted set.
  NozzleDiameterTransfer,
  /// Jet-cell side (pitch) outside the fitted range.
  PitchTransfer,
  /// Area ratio A_r outside the fitted range.
  AreaRatioTransfer,
  /// Jet count outside the fitted set.
  JetCountTransfer,
  /// H/D_n outside the fitted range (inside the pool gate — the derate already handles the
  /// physics). NOTE what this does and does not say: the fitted band 0.99–11.81 is a band of
  /// CONFINEMENT-CHANNEL HEIGHTS over nozzle diameters, and it is being reused here as a check on
  /// the product's OPEN-POOL STANDOFF over nozzle diameter. Those are physically different
  /// quantities; the band is the closest dimensionless proxy available and this reason records
  /// that the product's standoff ratio is off-database, NOT that its confinement geometry is
  /// (it has none — see ConfigurationTransfer, which is the disclosure for that).
  StandoffRatioTransfer,
  /// A-2(iii): the array's own tiled area N·pitch² and the credited surface target.w·target.d
  /// disagree by more than kJetCellMismatchTolerance. The spec is over-determined; A_r is
  /// evaluated on the credited surface (which is where the credit lands), so a large mismatch
  /// means `pitch` and the target rect are telling two different stories about the same array.
  CellConsistencyTransfer,
};

/// True ⇒ this reason WITHDREW the credit (multiplier 1.0, applied false).
bool isJetChfHardDrop(JetChfReason r);

/// Stable machine-readable spelling for warning messages and diagnostics.
const char* toString(JetChfReason r);

/// The pool saturation state the multiplier consumes — exactly the four properties zuberCHF
/// takes, so the caller passes the SAME numbers it built the incumbent ceiling from.
struct JetChfSat {
  double rhoF{0};   ///< Saturated liquid density, kg/m³.
  double rhoG{0};   ///< Saturated vapour density, kg/m³.
  double hfg{0};    ///< Latent heat, J/kg.
  double sigma{0};  ///< Surface tension, N/m.
};

struct JetChfResult {
  /// The effective-CHF multiplier to apply INSIDE the footprint. Always finite, always in
  /// [1.0, kJetChfMultiplierCap]. Exactly 1.0 whenever `applied` is false.
  double multiplier{1.0};
  /// True ⇒ a credit was granted (correlation or escape hatch). False ⇒ the HARD-DROP class:
  /// multiplier is exactly 1.0 and the ceiling is the incumbent Zuber value everywhere.
  bool applied{false};
  /// True ⇒ the 3.0 cap bound and `multiplier` is the CAP, not the correlation's own value.
  bool capped{false};
  /// True ⇒ the sub-unity FLOOR bound and `multiplier` is exactly 1.0, not the correlation's own
  /// value (which was below 1). The mirror of `capped`; `applied` stays TRUE.
  bool floored{false};
  /// Nozzle-exit velocity as authored/resolved from the drive, m/s (0 when unresolved).
  double nozzleVelocity{0};
  /// Nozzle velocity actually evaluated — equals `nozzleVelocity` unless the envelope ceiling
  /// clamped it.
  double evaluatedVelocity{0};
  /// f_arr = min(1, 6.2·D_n/H), the standoff arrival fraction (0 when unresolved).
  double arrivalFraction{0};
  /// Arrival velocity at the plate, evaluatedVelocity·f_arr, m/s — what Eq. (9) is evaluated at.
  double arrivalVelocity{0};
  /// M_raw: Eq. (9) at the arrival velocity over Zuber, BEFORE the excess fade and the cap
  /// (0 when the correlation was not evaluated). Kept so evidence artifacts and diagnostics can
  /// state how far the cap had to reach.
  double rawMultiplier{0};
  /// Every reason that fired, in evaluation order. Deterministic: no set/hash ordering.
  ///
  /// EMPTY IS NOW UNREACHABLE ON THE CORRELATION PATH, and this comment used to say otherwise.
  /// It read "empty ⇒ a clean in-envelope correlation credit (which … effectively never happens —
  /// the density-ratio transfer always fires)", which was true when it was written and stopped
  /// being true when the E12 review added ConfigurationTransfer: that reason is a property of the
  /// PRODUCT (confined fit → unconfined open-pool jet), not of any number in the spec, and is
  /// pushed UNCONDITIONALLY on every applied correlation credit (jetChf.cpp, the A-1 push). So the
  /// vector is non-empty on every correlation credit as a matter of STRUCTURE, not of this
  /// product's pool pressures happening to sit off-database. Empty therefore means exactly one
  /// thing: the escape-hatch path was not taken, the correlation was not evaluated, and no
  /// hard-drop fired — i.e. nothing ran. (The escape hatch always pushes Override; every hard-drop
  /// path pushes its own reason.)
  std::vector<JetChfReason> reasons;
};

// --- the module API -------------------------------------------------------------------------

/// Devahdhanush & Mudawar (2021) Eq. (9) at SATURATION (both Jakob brackets = 1), divided by
/// zuberCHF — i.e. M_raw, BEFORE the excess fade and BEFORE the cap. Pure and deterministic; the
/// caller (jetChfMultiplier) guarantees every argument is finite, positive and geometrically
/// admissible. THE one place the correlation number is produced.
///   `arrivalVelocity` m/s, `nozzleDiameter` m, `pitch` m (= the jet-cell side L_c), `jets` = N,
///   `footprintArea` m² = the CREDITED surface A_s (target.w·target.d) that A_r = N·A_n/A_s is
///   evaluated on — see the A_r note in the banner. When the array tiles its footprint exactly
///   (N·pitch² == footprintArea) this reduces to the identity form A_n/pitch².
double jetChfRawMultiplier(double arrivalVelocity, double nozzleDiameter, double pitch, int jets,
                           double footprintArea, const JetChfSat& sat);

/// Resolve the effective-CHF multiplier for one flooded solve. Pure; no ordering dependence.
/// Guarantees on the returned value:
///   multiplier ∈ [1.0, kJetChfMultiplierCap] and finite, ALWAYS;
///   applied == false ⇒ multiplier == 1.0 exactly (bit-equal to the no-jet ceiling);
///   applied == false ⇔ at least one hard-drop reason is present.
JetChfResult jetChfMultiplier(const cryo::FloodedJetSpec& spec, const JetChfSat& sat);

}  // namespace cryo::plate

