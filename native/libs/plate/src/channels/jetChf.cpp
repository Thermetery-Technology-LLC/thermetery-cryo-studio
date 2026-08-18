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

#include <cmath>

#include "cryo/plate/channels/correlations.hpp"  // zuberCHF — the incumbent ceiling, untouched

namespace cryo::plate {

namespace {

/// π to f64. Written out rather than pulled from <numbers> so the constant is auditable next to
/// the two places it is used (nozzle area for the drive resolution and for A_r).
constexpr double PI = 3.14159265358979323846;

/// Resolve the nozzle-exit velocity from the drive pair. Returns a negative sentinel when the
/// drive is not exactly one of nozzleVelocity XOR volumetricFlow, or when the resolved value is
/// not finite and positive — the caller turns that into SpecInvalid (never a guess).
///
/// The conversion U_n = Q/(N·π·D_n²/4) is exact and pinned: N and D_n enter the correlation
/// again downstream, so a sloppy conversion would double-count them. (Devahdhanush & Mudawar's
/// own conclusion (1): jet VELOCITY has a far stronger influence on CHF than mass flow rate —
/// which is why velocity, not flow, is the quantity the correlation is written in.)
double resolveDrive(const cryo::FloodedJetSpec& spec) {
  const bool haveU = spec.nozzleVelocity.has_value();
  const bool haveQ = spec.volumetricFlow.has_value();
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

bool isJetChfHardDrop(JetChfReason r) {
  switch (r) {
    case JetChfReason::SpecInvalid:
    case JetChfReason::TargetRange:
    case JetChfReason::StandoffPoolLimit:
    case JetChfReason::ArrivalVelocityFloor:
    case JetChfReason::GeometryDegenerate:
    case JetChfReason::ZuberUnavailable:
      return true;
    case JetChfReason::Override:
    case JetChfReason::Capped:
    case JetChfReason::VelocityCeilingClamped:
    case JetChfReason::DensityRatioTransfer:
    case JetChfReason::NozzleDiameterTransfer:
    case JetChfReason::PitchTransfer:
    case JetChfReason::AreaRatioTransfer:
    case JetChfReason::JetCountTransfer:
    case JetChfReason::StandoffRatioTransfer:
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
    case JetChfReason::StandoffPoolLimit:
      return "standoffPoolLimit";
    case JetChfReason::ArrivalVelocityFloor:
      return "arrivalVelocityFloor";
    case JetChfReason::GeometryDegenerate:
      return "geometryDegenerate";
    case JetChfReason::ZuberUnavailable:
      return "zuberUnavailable";
    case JetChfReason::Override:
      return "override";
    case JetChfReason::Capped:
      return "capped";
    case JetChfReason::VelocityCeilingClamped:
      return "velocityCeilingClamped";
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
// jet-cell area ratio A_n/A_c = (π/4)(D_n/pitch)², which the authors state is exactly N·A_n/A_s;
// √2·L_c is the diagonal of the unit jet cell — CHF is expected at the cell's farthest corners,
// which is where the characteristic length comes from.
//
// Returned as a MULTIPLIER on the incumbent ceiling: M_raw = q"_jet / zuberCHF(...). Dividing by
// the very function the seam already uses is what makes the property transfer benign (the ratio's
// property dependence collapses to ρg^(−1/6)·ρf^0.140·σ^0.027).
// --------------------------------------------------------------------------------------------
double jetChfRawMultiplier(double arrivalVelocity, double nozzleDiameter, double pitch, int jets,
                           const JetChfSat& sat) {
  const double nozzleArea = 0.25 * PI * nozzleDiameter * nozzleDiameter;
  const double areaRatio = nozzleArea / (pitch * pitch);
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

  // The footprint must exist on EVERY path, escape hatch included: a credit with nothing to apply
  // to is a spec error, not a silent no-op (it would otherwise read as "applied" in the
  // diagnostics while changing nothing).
  if (!(std::isfinite(spec.target.x) && std::isfinite(spec.target.y) &&
        std::isfinite(spec.target.w) && std::isfinite(spec.target.d) && spec.target.w > 0 &&
        spec.target.d > 0)) {
    out.reasons.push_back(JetChfReason::TargetRange);
    return out;  // multiplier 1.0, applied false
  }

  // D-E12-6 LABELED ESCAPE HATCH. Mutually exclusive with the correlation BY PRECEDENCE: when
  // present, no correlation input is read, no derate runs and no envelope test fires — but the
  // cap and the no-penalty floor still bind, and the override is always reported.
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
    } else {
      out.multiplier = m < 1.0 ? 1.0 : m;  // no penalty: a jet never lowers the ceiling
    }
    out.applied = true;
    return out;
  }

  // --- correlation path: spec well-formedness ---------------------------------------------------
  const double dn = spec.nozzleDiameter;
  if (spec.jets < 1 || !std::isfinite(dn) || dn <= 0 || !std::isfinite(spec.pitch) ||
      spec.pitch <= 0 || !std::isfinite(spec.standoff) || spec.standoff <= 0) {
    out.reasons.push_back(JetChfReason::SpecInvalid);
    return out;
  }
  const double un = resolveDrive(spec);
  if (!(un > 0)) {
    out.reasons.push_back(JetChfReason::SpecInvalid);
    return out;
  }
  out.nozzleVelocity = un;

  // --- HARD GATE: the Katto & Kunihiro pool-boiling standoff -------------------------------------
  // Checked before anything else physical: beyond it the answer is "this is pool boiling", and no
  // amount of velocity or geometry changes that.
  if (spec.standoff >= kJetStandoffPoolLimitM) {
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
  const double areaRatio = nozzleArea / (spec.pitch * spec.pitch);
  const double charLength = std::sqrt(2.0) * spec.pitch - dn;
  if (!(charLength > 0) || !(areaRatio < 1.0)) {
    out.reasons.push_back(JetChfReason::GeometryDegenerate);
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

  // --- evaluate, fade, clamp ---------------------------------------------------------------------
  const double raw = jetChfRawMultiplier(uArr, dn, spec.pitch, spec.jets, sat);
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
  } else {
    out.multiplier = faded < 1.0 ? 1.0 : faded;  // no penalty: a jet never lowers the ceiling
  }
  out.applied = true;
  return out;
}

}  // namespace cryo::plate
