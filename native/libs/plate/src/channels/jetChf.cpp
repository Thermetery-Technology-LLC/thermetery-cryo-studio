// ============================================================================================
// jetChf.cpp — E12 (D-E12-4) jet-impingement effective-CHF multiplier. The correlation of record
// (Devahdhanush & Mudawar 2021, IJHMT 169, 120857, Eq. 9), the standoff-derate construction and
// its one engineering closure, the two-class envelope semantics, and the load-bearing cap are all
// documented in cryo/plate/channels/jetChf.hpp — read it first.
//
// Structure (deliberate: the correlation VALUE lives in exactly one function):
//   resolveDrive()          — nozzleVelocity XOR volumetricFlow → U_n, with the spec-error rule.
//   arrivalFractionOf()     — f_arr = min(1, 6.2·D_n/H), the Albertson decay (VERIFIED).
//   jetChfRawMultiplier()   — Eq. (9) at saturation over Zuber. THE number.
//   jetChfMultiplier()      — envelope gating (hard-drop vs transfer-warn), the excess fade
//                             (ENGINEERING CLOSURE), the cap, the escape hatch.
//
// Determinism: pure arithmetic + libm on f64, no state, no time()/rand(); the plate lib is built
// under cryo_fp_strict (fp-contract off), so the same inputs give the same bits.
// ============================================================================================
#include "cryo/plate/channels/jetChf.hpp"

#include <algorithm>
#include <cmath>

#include "cryo/plate/channels/correlations.hpp"  // zuberCHF — the incumbent ceiling, untouched

namespace cryo::plate {

namespace {

/// π to f64. Written out rather than pulled from <numbers> so the constant is auditable next to
/// the two places it is used (nozzle area for the drive resolution and for A_r).
constexpr double PI = 3.14159265358979323846;

/// E12δ (#60 AC-3). True ⇒ the spec carries its own `circulationRatio` OUTSIDE the published
/// closed contract [FLOODED_JET_CIRCULATION_RATIO_MIN, _MAX], or non-finite.
///
/// Read only on the unresolved-from-cycle refusal path, to say WHICH refusal happened. This is
/// not cycle knowledge and does not make the module CR-aware in the sense the layering note
/// forbids: no cycle state is consulted, no flow is derived from CR, and CR never reaches the
/// correlation. It is a spec field checked against its own documented domain — the same kind of
/// test the block above already runs on `jets`, `nozzleDiameter`, `pitch` and `standoff`.
///
/// ABSENT CR IS IN CONTRACT, not out of it: absent means 1.0 (the conservative floor), which is
/// the range's own minimum. So an absent CR keeps the umbrella FromCycleUnresolved.
bool circulationRatioOutOfContract(const cryo::FloodedJetSpec& spec) {
  if (!spec.circulationRatio.has_value()) return false;
  const double cr = *spec.circulationRatio;
  return !std::isfinite(cr) || cr < cryo::FLOODED_JET_CIRCULATION_RATIO_MIN ||
         cr > cryo::FLOODED_JET_CIRCULATION_RATIO_MAX;
}

/// Resolve the nozzle-exit velocity from the drive. Returns a negative sentinel when the drive is
/// not exactly one of nozzleVelocity XOR volumetricFlow XOR fromCycle, when the selected drive is
/// `fromCycle` (which this module cannot resolve — see below), or when the resolved value is not
/// finite and positive. The caller turns that into a reason (never a guess).
///
/// E12γ (R1): `fromCycle` is the THIRD arm of the XOR and is the one arm this module can never
/// satisfy — resolution reads the solved cycle and therefore lives in the coupled layer, which
/// rewrites the drive to a concrete `volumetricFlow` before the plate solve consumes the spec. So
/// a spec still carrying it is refused OUTRIGHT here, and refused FIRST: whether it is the only
/// drive (the FromCycleUnresolved backstop) or one of two (ambiguous — nothing anywhere says
/// which wins), the answer is the same, and an authored drive must never be able to stand in for
/// an unresolved one just because it happens to be present.
///
/// The conversion U_n = Q/(N·π·D_n²/4) is exact and pinned: N and D_n enter the correlation
/// again downstream, so a sloppy conversion would double-count them. (Devahdhanush & Mudawar's
/// own conclusion (1): jet VELOCITY has a far stronger influence on CHF than mass flow rate —
/// which is why velocity, not flow, is the quantity the correlation is written in.)
///
/// E12ε F6 — THE CONTRACT THE READERS MUST MIRROR. "Supplied" here is has_value(), i.e. PRESENCE,
/// not positivity: `nozzleVelocity = 0` is a SUPPLIED velocity that this function then refuses on
/// its own line below. A reader that decides the XOR on positivity is measuring a different
/// predicate than this one, and the disagreement is not academic — it silently converts "two
/// supplied drives" (a spec error that must drop the credit) into "one valid drive" (a credit).
/// All three readers now key their XOR on presence: cryo::app::parseJetConfig (app_state.cpp),
/// cryo::plate::carryJetSpec (design_lower.cpp) and the web sanitizeJetConfig
/// (src/store/designValidation.ts). Value-level refusal is THIS function's, exclusively.
double resolveDrive(const cryo::FloodedJetSpec& spec) {
  const bool haveU = spec.nozzleVelocity.has_value();
  const bool haveQ = spec.volumetricFlow.has_value();
  if (spec.fromCycle) return -1.0;  // the one arm this module cannot resolve — refused first
  if (haveU == haveQ) return -1.0;  // both or neither: a spec error, not a default
  if (haveU) {
    const double u = *spec.nozzleVelocity;
    return (std::isfinite(u) && u > 0) ? u : -1.0;
  }
  const double q = *spec.volumetricFlow;
  if (!std::isfinite(q) || q <= 0) return -1.0;
  const double area = 0.25 * PI * spec.nozzleDiameter * spec.nozzleDiameter;
  const double u = q / (static_cast<double>(spec.jets) * area);
  return (std::isfinite(u) && u > 0) ? u : -1.0;
}

/// Albertson et al. (1950) submerged round jet: the centreline velocity holds at the nozzle value
/// through the potential core (H ≤ 6.2·D_n) and then decays as 6.2·D_n/H. VERIFIED against two
/// independent documents; the piecewise law is C⁰-continuous because the core length and the
/// decay constant are the SAME 6.2. Caller guarantees D_n > 0 and H > 0.
double arrivalFractionOf(double nozzleDiameter, double standoff) {
  const double core = kJetPotentialCoreDiameters * nozzleDiameter;
  return standoff <= core ? 1.0 : core / standoff;
}

}  // namespace

double jetStandoffPoolLimit(double nozzleDiameter) {
  return std::min(kJetStandoffPoolLimitM, kJetStandoffPoolLimitDiameters * nozzleDiameter);
}

// A-2(ii). Nearest-square factorization: walk DOWN from floor(sqrt(N)) to the first divisor. The
// loop is bounded by sqrt(N) and terminates at 1, which divides every N — so a prime falls
// straight through to the 1-D line 1xN, which is the documented rule and not an accident.
JetArrayShape jetArrayShape(int jets) {
  if (jets < 1) return JetArrayShape{1, 1};
  int rows = static_cast<int>(std::sqrt(static_cast<double>(jets)));
  if (rows < 1) rows = 1;
  // sqrt() rounding guard: never let the seed claim rows*rows > jets.
  while (rows > 1 && rows * rows > jets) --rows;
  while (rows > 1 && jets % rows != 0) --rows;
  return JetArrayShape{rows, jets / rows};
}

bool isJetChfHardDrop(JetChfReason r) {
  switch (r) {
    case JetChfReason::SpecInvalid:
    case JetChfReason::TargetRange:
    case JetChfReason::TargetNoOverlap:
    case JetChfReason::StandoffPoolLimit:
    case JetChfReason::ArrivalVelocityFloor:
    case JetChfReason::GeometryDegenerate:
    case JetChfReason::NozzleOverlap:
    case JetChfReason::FootprintSpan:
    case JetChfReason::ZuberUnavailable:
    case JetChfReason::FromCycleUnresolved:
    case JetChfReason::CirculationRatioOutOfRange:
      return true;
    case JetChfReason::Override:
    case JetChfReason::Capped:
    case JetChfReason::Floored:
    case JetChfReason::VelocityCeilingClamped:
    case JetChfReason::ConfigurationTransfer:
    case JetChfReason::DensityRatioTransfer:
    case JetChfReason::NozzleDiameterTransfer:
    case JetChfReason::PitchTransfer:
    case JetChfReason::AreaRatioTransfer:
    case JetChfReason::JetCountTransfer:
    case JetChfReason::StandoffRatioTransfer:
    case JetChfReason::CellConsistencyTransfer:
      return false;
  }
  return false;  // unreachable: the switch is exhaustive (-Werror=switch guards it)
}

const char* toString(JetChfReason r) {
  switch (r) {
    case JetChfReason::SpecInvalid:
      return "specInvalid";
    case JetChfReason::TargetRange:
      return "targetRange";
    case JetChfReason::TargetNoOverlap:
      return "targetNoOverlap";
    case JetChfReason::StandoffPoolLimit:
      return "standoffPoolLimit";
    case JetChfReason::ArrivalVelocityFloor:
      return "arrivalVelocityFloor";
    case JetChfReason::GeometryDegenerate:
      return "geometryDegenerate";
    case JetChfReason::NozzleOverlap:
      return "nozzleOverlap";
    case JetChfReason::FootprintSpan:
      return "footprintSpan";
    case JetChfReason::ZuberUnavailable:
      return "zuberUnavailable";
    case JetChfReason::FromCycleUnresolved:
      return "fromCycleUnresolved";
    case JetChfReason::CirculationRatioOutOfRange:
      return "circulationRatioOutOfRange";
    case JetChfReason::Override:
      return "override";
    case JetChfReason::Capped:
      return "capped";
    case JetChfReason::Floored:
      return "floored";
    case JetChfReason::VelocityCeilingClamped:
      return "velocityCeilingClamped";
    case JetChfReason::ConfigurationTransfer:
      return "configurationTransfer";
    case JetChfReason::DensityRatioTransfer:
      return "densityRatioTransfer";
    case JetChfReason::NozzleDiameterTransfer:
      return "nozzleDiameterTransfer";
    case JetChfReason::PitchTransfer:
      return "pitchTransfer";
    case JetChfReason::AreaRatioTransfer:
      return "areaRatioTransfer";
    case JetChfReason::JetCountTransfer:
      return "jetCountTransfer";
    case JetChfReason::StandoffRatioTransfer:
      return "standoffRatioTransfer";
    case JetChfReason::CellConsistencyTransfer:
      return "cellConsistencyTransfer";
  }
  return "unknown";  // unreachable: the switch is exhaustive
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
double jetChfRawMultiplier(double arrivalVelocity, double nozzleDiameter, double pitch, int jets,
                           double footprintArea, const JetChfSat& sat) {
  const double nozzleArea = 0.25 * PI * nozzleDiameter * nozzleDiameter;
  const double areaRatio = static_cast<double>(jets) * nozzleArea / footprintArea;
  const double charLength = std::sqrt(2.0) * pitch - nozzleDiameter;
  const double weberInv =
      sat.sigma / (sat.rhoF * arrivalVelocity * arrivalVelocity * charLength);
  const double qJet = kDmPrefactor * sat.rhoG * sat.hfg * arrivalVelocity *
                      std::pow(weberInv, kDmWeberExponent) *
                      std::pow(sat.rhoF / sat.rhoG, kDmDensityExponent) *
                      std::pow(areaRatio, kDmAreaRatioExponent) *
                      std::pow(static_cast<double>(jets), kDmJetCountExponent);
  return qJet / zuberCHF(sat.rhoF, sat.rhoG, sat.hfg, sat.sigma);
}

// --------------------------------------------------------------------------------------------
// Envelope gating, derate, cap. The ONLY place `applied` is set true.
// --------------------------------------------------------------------------------------------
JetChfResult jetChfMultiplier(const cryo::FloodedJetSpec& spec, const JetChfSat& sat) {
  JetChfResult out;

  // Jet count is a structural contract even on the labeled override path. Integrality and the
  // signed-32-bit upper bound are inherent in the native field type; reject the remaining invalid
  // state before either path can publish an applied credit.
  if (spec.jets < 1) {
    out.reasons.push_back(JetChfReason::SpecInvalid);
    return out;
  }

  // The footprint must exist on EVERY path, escape hatch included: a credit with nothing to apply
  // to is a spec error, not a silent no-op (it would otherwise read as "applied" in the
  // diagnostics while changing nothing).
  if (!(std::isfinite(spec.target.x) && std::isfinite(spec.target.y) &&
        std::isfinite(spec.target.w) && std::isfinite(spec.target.d) && spec.target.w > 0 &&
        spec.target.d > 0)) {
    out.reasons.push_back(JetChfReason::TargetRange);
    return out;  // multiplier 1.0, applied false
  }
  // E12ε F3: the FAR EDGES, bounded BEFORE anything downstream divides by dx and casts.
  // classifyJetFootprint (flooded.cpp) computes
  //     static_cast<int64_t>(std::ceil|floor((edge ± eps)/dx − 0.5))
  // for x, x+w, y and y+d. The four finiteness tests above do not bound those quotients: two
  // finite operands can sum to +inf (1.5e308 + 1.5e308), and a merely LARGE finite far edge
  // (1e17 m on a 1 mm grid ⇒ 1e20) is already three orders past INT64_MAX. A floating→integral
  // conversion whose truncated value is not representable is UNDEFINED BEHAVIOUR
  // (C++ [conv.fpint]/1) — not a clamp, not a wrap, not a saturation, and the clamp on the NEXT
  // line of the stamper runs too late to help. So the bound belongs here, where the credit is
  // decided, and the answer for a rect no grid can index is the same hard drop a degenerate rect
  // already gets.
  //
  // The magnitude bound is expressed on the EDGE ITSELF rather than on edge/dx, because dx is not
  // known at this seam. kJetTargetEdgeMax is chosen so that even the finest grid the voxelizer
  // will build keeps the quotient inside int64 with many orders to spare (see its definition);
  // it is a REPRESENTABILITY bound, not a physical size policy — a 1 m × 1 m rect still evaluates.
  const double farX = spec.target.x + spec.target.w;
  const double farY = spec.target.y + spec.target.d;
  if (!(std::isfinite(farX) && std::isfinite(farY) &&
        std::abs(spec.target.x) <= kJetTargetEdgeMax && std::abs(spec.target.y) <= kJetTargetEdgeMax &&
        std::abs(farX) <= kJetTargetEdgeMax && std::abs(farY) <= kJetTargetEdgeMax)) {
    out.reasons.push_back(JetChfReason::TargetRange);
    return out;  // multiplier 1.0, applied false
  }
  const double footprintArea = spec.target.w * spec.target.d;

  // FROM-CYCLE STRUCTURE IS NOT A CORRELATION ENVELOPE. The labeled override below may bypass
  // the correlation's numeric inputs, but it cannot turn a malformed public FloodedJetSpec into
  // an applied ceiling. In particular, the coupled resolver deliberately leaves an ambiguous
  // fromCycle + authored drive untouched so THIS authority can reject it. If the override ran
  // first, that refusal would be laundered into an applied credit. The circulation-ratio range is
  // likewise a published invariant of the from-cycle drive (and every design reader rejects it),
  // so direct API callers receive the same hard drop even when no flow needs to be resolved.
  if (spec.fromCycle) {
    if (spec.nozzleVelocity.has_value() || spec.volumetricFlow.has_value()) {
      out.reasons.push_back(JetChfReason::SpecInvalid);
      return out;
    }
    if (circulationRatioOutOfContract(spec)) {
      out.reasons.push_back(JetChfReason::CirculationRatioOutOfRange);
      return out;
    }
  }

  // D-E12-6 LABELED ESCAPE HATCH. Mutually exclusive with the correlation BY PRECEDENCE: when
  // present, no correlation input VALUE is read after the structural contract above, no derate
  // runs and no envelope test fires — but the cap and the no-penalty floor still bind (BOTH now
  // reported, A-4), and the override is always reported. No ConfigurationTransfer either:
  // nothing was transferred from the confined database on this path, because the correlation was
  // never evaluated.
  if (spec.chfMultiplier.has_value()) {
    const double m = *spec.chfMultiplier;
    if (!std::isfinite(m) || m <= 0) {
      out.reasons.push_back(JetChfReason::SpecInvalid);
      return out;
    }
    out.reasons.push_back(JetChfReason::Override);
    if (m > kJetChfMultiplierCap) {
      out.multiplier = kJetChfMultiplierCap;
      out.capped = true;
      out.reasons.push_back(JetChfReason::Capped);
    } else if (m < 1.0) {
      out.multiplier = 1.0;  // no penalty: a jet never lowers the ceiling
      out.floored = true;
      out.reasons.push_back(JetChfReason::Floored);
    } else {
      out.multiplier = m;
    }
    out.applied = true;
    return out;
  }

  // --- correlation path: spec well-formedness ---------------------------------------------------
  const double dn = spec.nozzleDiameter;
  if (!std::isfinite(dn) || dn <= 0 || !std::isfinite(spec.pitch) ||
      spec.pitch <= 0 || !std::isfinite(spec.standoff) || spec.standoff <= 0) {
    out.reasons.push_back(JetChfReason::SpecInvalid);
    return out;
  }
  const double un = resolveDrive(spec);
  if (!(un > 0)) {
    // E12γ (R1) THE PLATE-SIDE BACKSTOP. `fromCycle` ALONE means no concrete flow reached this
    // module: the run may have had no usable cycle state, or the coupled resolver may have refused
    // an invalid public-API input. Report THAT rather than the generic "malformed"; this module
    // is deliberately blind to the cycle (E12δ narrowed the CR half of that claim — see below and
    // the enum's doc comment: CR is read HERE and only here, to say which refusal happened, never
    // to derive a flow). `fromCycle` set ALONGSIDE another drive is a different failure — an
    // ambiguous drive — and stays SpecInvalid.
    const bool fromCycleAlone = spec.fromCycle && !spec.nozzleVelocity.has_value() &&
                                !spec.volumetricFlow.has_value();
    // E12δ (#60 AC-3): of the several ways resolution can fail, ONE is fully diagnosable from the
    // spec alone — an out-of-contract circulationRatio, which every resolver refuses by
    // construction and no cycle state can rescue. Name it, so the user who typed CR = 12 is told
    // that, instead of the umbrella "the drive was not resolved" a missing cycle would also give.
    // The umbrella keeps every other cause (see the enum's doc comment).
    out.reasons.push_back(!fromCycleAlone         ? JetChfReason::SpecInvalid
                          : circulationRatioOutOfContract(spec)
                              ? JetChfReason::CirculationRatioOutOfRange
                              : JetChfReason::FromCycleUnresolved);
    return out;
  }
  out.nozzleVelocity = un;

  // --- HARD GATE: the Katto & Kunihiro pool-boiling standoff -------------------------------------
  // Checked before anything else physical: beyond it the answer is "this is pool boiling", and no
  // amount of velocity or geometry changes that. A-7: the gate is min(30 mm, 25·D_n) — the
  // absolute observation and its dimensionless reading, whichever bites first.
  if (spec.standoff >= jetStandoffPoolLimit(dn)) {
    out.reasons.push_back(JetChfReason::StandoffPoolLimit);
    return out;
  }

  // --- saturation state + the incumbent ceiling --------------------------------------------------
  // Composes with D-V4-8: when the Zuber bound is unenforceable the jet credit is withdrawn too,
  // rather than scaling an unenforceable number.
  if (!(std::isfinite(sat.rhoF) && sat.rhoF > 0 && std::isfinite(sat.rhoG) && sat.rhoG > 0 &&
        std::isfinite(sat.hfg) && sat.hfg > 0 && std::isfinite(sat.sigma) && sat.sigma > 0 &&
        sat.rhoF > sat.rhoG)) {
    out.reasons.push_back(JetChfReason::ZuberUnavailable);
    return out;
  }
  const double qZuber = zuberCHF(sat.rhoF, sat.rhoG, sat.hfg, sat.sigma);
  if (!std::isfinite(qZuber) || qZuber <= 0) {
    out.reasons.push_back(JetChfReason::ZuberUnavailable);
    return out;
  }

  // --- correlation geometry admissibility --------------------------------------------------------
  const double nozzleArea = 0.25 * PI * dn * dn;
  const double areaRatio = static_cast<double>(spec.jets) * nozzleArea / footprintArea;
  const double charLength = std::sqrt(2.0) * spec.pitch - dn;
  if (!(charLength > 0) || !(areaRatio < 1.0)) {
    out.reasons.push_back(JetChfReason::GeometryDegenerate);
    return out;
  }

  // --- E12ε F1 HARD GATE: OVERLAPPING NOZZLE BORES ------------------------------------------------
  // For a multi-nozzle array, D_n > pitch means adjacent bores intersect. That array cannot be
  // drilled, so there is no rig for Eq. (9) to describe and no honest number to publish —
  // WITHDRAWN, not derated, exactly like the span gate above.
  //
  // THE BOUNDARY IS EQUALITY-INCLUSIVE. D_n == pitch is TANGENT bores: a real, buildable,
  // maximally-dense array, and every fitted point in the database is at D_n/pitch < 1 anyway, so
  // there is no reason to refuse the limit case. The comparison is therefore strictly `>`, and it
  // is tested at exactly that resolution (D_n == pitch allowed, std::nextafter(pitch, +inf)
  // dropped) in jet_chf_test.cpp::nozzleOverlapBoundary.
  //
  // ORDER: deliberately AFTER the degeneracy check above, not before. √2·L_c − D_n ≤ 0 is the
  // strictly stronger condition (D_n ≥ √2·pitch ⇒ D_n > pitch), it already had a reason of record
  // and committed pins carrying it, and re-labelling that established case would be churn for no
  // information. What this gate adds is the band it never covered: pitch < D_n < √2·pitch — a 41 %
  // window of unbuildable arrays that evaluated, applied, and (at one ulp of overlap) CAPPED at
  // 3.00× Zuber.
  if (spec.jets > 1 && dn > spec.pitch) {
    out.reasons.push_back(JetChfReason::NozzleOverlap);
    return out;
  }

  // --- A-2(ii) HARD GATE: does the array FIT the surface the credit is stamped on? ---------------
  // (N, pitch, nozzle diameter, target) is over-determined and the schema does not make them agree.
  // The PHYSICAL outer-bore envelope on each axis is (count - 1)·pitch + D_n; checking only the
  // centre-to-centre span would let half a nozzle overhang each edge while still crediting its full
  // area. Compare the shorter/longer envelopes to the shorter/longer rect sides so orientation is
  // irrelevant. If the nozzles cannot be laid out inside the footprint at all, evaluating Eq. (9)
  // would invent a geometry — so the credit is WITHDRAWN rather than derated.
  const JetArrayShape shape = jetArrayShape(spec.jets);
  const double envelopeShort = static_cast<double>(shape.rows - 1) * spec.pitch + dn;
  const double envelopeLong = static_cast<double>(shape.cols - 1) * spec.pitch + dn;
  if (envelopeShort > std::min(spec.target.w, spec.target.d) ||
      envelopeLong > std::max(spec.target.w, spec.target.d)) {
    out.reasons.push_back(JetChfReason::FootprintSpan);
    return out;
  }

  // --- velocity ceiling: CLAMP at the envelope edge, never extrapolate upward ---------------------
  double evaluated = un;
  if (evaluated > kJetVelocityCeiling) {
    evaluated = kJetVelocityCeiling;
    out.reasons.push_back(JetChfReason::VelocityCeilingClamped);
  }
  out.evaluatedVelocity = evaluated;

  // --- the MANDATORY standoff derate (part 1 of 2: arrival velocity) -----------------------------
  const double fArr = arrivalFractionOf(dn, spec.standoff);
  out.arrivalFraction = fArr;
  const double uArr = evaluated * fArr;
  out.arrivalVelocity = uArr;
  // The FLOOR is tested on the ARRIVAL velocity: a fast jet that has decayed below the fitted
  // floor by the time it reaches the plate is out of envelope, and saying so is the whole point
  // of the derate. Hard drop — there is no jet left to credit.
  if (!std::isfinite(uArr) || uArr < kJetVelocityFloor) {
    out.reasons.push_back(JetChfReason::ArrivalVelocityFloor);
    out.multiplier = 1.0;
    out.applied = false;
    // Drop every transfer-warn reason gathered so far: the credit is withdrawn, so advisories
    // about how it was computed would only be noise on top of the drop.
    out.reasons = {JetChfReason::ArrivalVelocityFloor};
    return out;
  }

  // --- TRANSFER-WARN envelope tests (credit still applies; NEVER silenceable) --------------------
  // A-1 first, and unconditionally: the confined→unconfined configuration transfer is a property
  // of the PRODUCT, not of any number in this spec, so it fires on every applied correlation
  // credit whether or not the run is otherwise in-envelope. (It is pushed here rather than at the
  // end so that a non-finite raw value below, which replaces `reasons` wholesale, still cannot
  // leave a withdrawn credit advertising a transfer.)
  out.reasons.push_back(JetChfReason::ConfigurationTransfer);
  const double densityRatio = sat.rhoF / sat.rhoG;
  if (densityRatio < kJetDensityRatioMin || densityRatio > kJetDensityRatioMax)
    out.reasons.push_back(JetChfReason::DensityRatioTransfer);
  if (dn < kJetNozzleDiameterMin || dn > kJetNozzleDiameterMax)
    out.reasons.push_back(JetChfReason::NozzleDiameterTransfer);
  if (spec.pitch < kJetPitchMin || spec.pitch > kJetPitchMax)
    out.reasons.push_back(JetChfReason::PitchTransfer);
  if (areaRatio < kJetAreaRatioMin || areaRatio > kJetAreaRatioMax)
    out.reasons.push_back(JetChfReason::AreaRatioTransfer);
  if (spec.jets < kJetCountMin || spec.jets > kJetCountMax)
    out.reasons.push_back(JetChfReason::JetCountTransfer);
  const double standoffRatio = spec.standoff / dn;
  if (standoffRatio < kJetStandoffRatioMin || standoffRatio > kJetStandoffRatioMax)
    out.reasons.push_back(JetChfReason::StandoffRatioTransfer);
  // A-2(iii): the array fits (the span gate passed) but its own cells and the credited surface
  // may still disagree in AREA. Direction-free symmetric ratio; see kJetCellMismatchTolerance.
  const double cellArea = static_cast<double>(spec.jets) * spec.pitch * spec.pitch;
  const double cellMismatch =
      std::max(cellArea / footprintArea, footprintArea / cellArea) - 1.0;
  if (!(cellMismatch <= kJetCellMismatchTolerance))
    out.reasons.push_back(JetChfReason::CellConsistencyTransfer);

  // --- evaluate, fade, clamp ---------------------------------------------------------------------
  const double raw = jetChfRawMultiplier(uArr, dn, spec.pitch, spec.jets, footprintArea, sat);
  if (!std::isfinite(raw)) {
    // Defence in depth: an in-envelope non-finite is a correlation bug, and the honest response is
    // still to withdraw the credit rather than propagate a poisoned ceiling.
    out.multiplier = 1.0;
    out.applied = false;
    out.reasons = {JetChfReason::SpecInvalid};
    return out;
  }
  out.rawMultiplier = raw;

  // Part 2 of 2 of the standoff derate: the EXCESS FADE. ENGINEERING CLOSURE — this weight comes
  // from no paper (see kJetExcessFadeIsEngineeringClosure). The same arrival fraction is used
  // twice: once on the momentum that reaches the wall, once as the fraction of the jet cell still
  // seeing jet-like rather than pool-like conditions. Without it, a velocity-only derate still
  // grants M = 1.42-1.93 at H = 30 mm and U_n = 1-2 m/s, where pool boiling was actually observed.
  const double faded = 1.0 + (raw - 1.0) * fArr;

  if (faded > kJetChfMultiplierCap) {
    out.multiplier = kJetChfMultiplierCap;
    out.capped = true;
    out.reasons.push_back(JetChfReason::Capped);
  } else if (faded < 1.0) {
    // A-4: the FLOOR, with the cap's machinery. `applied` stays true — the credit was granted and
    // evaluated; it just bought nothing, and saying so is the point.
    out.multiplier = 1.0;
    out.floored = true;
    out.reasons.push_back(JetChfReason::Floored);
  } else {
    out.multiplier = faded;
  }
  out.applied = true;
  return out;
}

}  // namespace cryo::plate
