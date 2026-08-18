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
//     We⁻¹ = σ / (ρf · U² · (√2·L_c − D_n)),  A_r = A_n/A_c = (π/4)(D_n/p)²,  L_c = pitch
//     C1 = 0.270, C2 = 0.277, C3 = 0.259, C5 = −0.109; the (ρf/ρg) exponent is FIXED at 2/3
//     (Mudawar & Wadsworth 1991), not fitted.
//
//   SATURATED POOL ⇒ ΔT_sub,in = 0 ⇒ BOTH Jakob brackets are exactly 1. The correlation therefore
//   consumes ρf, ρg, hfg, σ and NOTHING ELSE — the identical four arguments already passed to
//   zuberCHF at this very seam. Zero new property plumbing (cpF is never read). That the flooded
//   pool sits at saturation while the database's lowest subcooling was 1.5 K is itself a (mild,
//   analytically-exact) transfer, folded into the transfer-warning disclosure below.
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
//                gate; arrival velocity below the fitted floor; malformed spec/geometry; and an
//                unavailable Zuber ceiling (composing with the D-V4-8 chfEvaluable guard — an
//                inevaluable bound gets no jet credit either).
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
// THE CAP IS LOAD-BEARING, NOT A SAFETY BELT (D-E12-5)
//
// Unclamped Eq. (9) reaches 3.3–8.2× Zuber at 5 m/s across every geometry sampled, and binds in
// about half of them at 2 m/s. The 3.0 cap is therefore physics-limiting machinery that fires in
// normal operation, not a guard against pathological input. When it binds, `capped` is set and
// the caller surfaces it distinctly: the honest claim is then "capped at 3.0× Zuber", NOT the raw
// correlation value.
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

/// THE POOL-BOILING STANDOFF GATE, metres. Katto & Kunihiro: submerged jets, D_n 0.71–1.60 mm,
/// U_n < 3 m/s — "the jet effect was essentially lost for submerged jets with H = 30 mm, and the
/// system behaved like pool boiling". At/beyond this the credit is DROPPED (hard-drop class).
/// The OBSERVATION is verified primary-review text; turning it into a discrete cut-off is this
/// model's choice. Dimensionless equivalent for the record: those nozzles put H = 30 mm at
/// H/D_n ≈ 19–42, so for mm-scale nozzles the absolute 30 mm and an H/D_n ≳ 25 rule coincide —
/// the ABSOLUTE value is used because that is what was observed.
inline constexpr double kJetStandoffPoolLimitM = 30.0e-3;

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

/// Area ratio A_r = A_n/A_c — derived over the database.
inline constexpr double kJetAreaRatioMin = 1.9e-4;
inline constexpr double kJetAreaRatioMax = 0.186;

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

// --- result contract ----------------------------------------------------------------------------

/// Why the multiplier came out the way it did. Split into two classes by isJetChfHardDrop():
/// hard-drop reasons withdraw the credit entirely; the rest fire alongside an APPLIED credit.
enum class JetChfReason : uint8_t {
  // ---- HARD-DROP: multiplier 1.0, applied = false ----
  /// Spec malformed: N < 1, non-finite/non-positive geometry, or the drive is not exactly one of
  /// nozzleVelocity XOR volumetricFlow.
  SpecInvalid = 0,
  /// The target footprint rect is degenerate — a credit with nothing to apply to.
  TargetRange,
  /// H ≥ kJetStandoffPoolLimitM: the Katto & Kunihiro pool-boiling gate.
  StandoffPoolLimit,
  /// Arrival velocity below kJetVelocityFloor — the jet has died before reaching the plate.
  ArrivalVelocityFloor,
  /// Degenerate correlation geometry (√2·L_c − D_n ≤ 0, or A_r ≥ 1): the jet cell cannot hold
  /// the nozzle.
  GeometryDegenerate,
  /// The incumbent Zuber ceiling is unavailable (non-finite / non-positive) — composes with the
  /// D-V4-8 chfEvaluable guard: an unenforceable bound gets no jet credit either.
  ZuberUnavailable,

  // ---- TRANSFER-WARN / advisory: credit APPLIED ----
  /// The labeled escape hatch was used (correlation bypassed; cap and floor still enforced).
  Override,
  /// The 3.0 cap bound. LOAD-BEARING: the reported ceiling is the cap, not the correlation value.
  Capped,
  /// U_n exceeded kJetVelocityCeiling and was CLAMPED to it before evaluation.
  VelocityCeilingClamped,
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
  /// H/D_n outside the fitted range (inside the 30 mm gate — the derate already handles the
  /// physics; this records that the confinement geometry is off-database).
  StandoffRatioTransfer,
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
  /// Every reason that fired, in evaluation order. Empty ⇒ a clean in-envelope correlation
  /// credit (which, for this product's pool pressures, effectively never happens — the
  /// density-ratio transfer always fires). Deterministic: no set/hash ordering.
  std::vector<JetChfReason> reasons;
};

// --- the module API -------------------------------------------------------------------------

/// Devahdhanush & Mudawar (2021) Eq. (9) at SATURATION (both Jakob brackets = 1), divided by
/// zuberCHF — i.e. M_raw, BEFORE the excess fade and BEFORE the cap. Pure and deterministic; the
/// caller (jetChfMultiplier) guarantees every argument is finite, positive and geometrically
/// admissible. THE one place the correlation number is produced.
///   `arrivalVelocity` m/s, `nozzleDiameter` m, `pitch` m (= the jet-cell side L_c), `jets` = N.
double jetChfRawMultiplier(double arrivalVelocity, double nozzleDiameter, double pitch, int jets,
                           const JetChfSat& sat);

/// Resolve the effective-CHF multiplier for one flooded solve. Pure; no ordering dependence.
/// Guarantees on the returned value:
///   multiplier ∈ [1.0, kJetChfMultiplierCap] and finite, ALWAYS;
///   applied == false ⇒ multiplier == 1.0 exactly (bit-equal to the no-jet ceiling);
///   applied == false ⇔ at least one hard-drop reason is present.
JetChfResult jetChfMultiplier(const cryo::FloodedJetSpec& spec, const JetChfSat& sat);

}  // namespace cryo::plate
