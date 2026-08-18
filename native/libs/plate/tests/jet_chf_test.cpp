// ============================================================================================
// jet_chf_test.cpp (labels cpu;plate) — E12 unit gate for the jet-impingement effective-CHF
// multiplier (cryo/plate/channels/jetChf.hpp): Devahdhanush & Mudawar (2021) IJHMT 169, 120857,
// Eq. (9) at saturation, over Zuber, with the composed standoff derate and the 3.0 cap.
//
// TEST DOCTRINE (docs/PLAN-E12-kickoff.md, "Test doctrine"): every pin below is a REALIZED-VALUE
// pin at a fixed rel tolerance, never `> 0` or `!= 1`. The suite is MUTATION-VERIFIED: flipping
// any Eq. (9) constant, the Albertson core constant, the excess fade, the pool-limit gate, the
// cap, or the envelope bands each kills a named pin here, and the unmutated suite passes.
//
// WHERE THE REFERENCE NUMBERS COME FROM. They are the realized values of the SOURCED correlation,
// computed independently of this C++ (an f64 evaluation of Eq. (9) as printed in the paper) and
// cross-checked against the sourcing agent's own sanity tables — pins 1-7 below reproduce that
// table to every digit it published. They are NOT captured from this implementation's output.
//
// THE POOL STATE used for most pins is R-134a at 1.0 bar (rhoF 1377.5, rhoG 5.193, hfg 217.2
// kJ/kg, sigma 15.24 mN/m) — this product's actual design point, where rhoF/rhoG = 265 sits far
// outside the correlation database's 28.7-96 and the transfer warning is EXPECTED to fire. One
// pin deliberately uses an in-database state (R-134a at 6.7 bar) to prove the module can also
// produce a clean, warning-free credit — otherwise "the warning always fires" would be
// indistinguishable from "the warning is hardcoded on".
// ============================================================================================
#include <cmath>
#include <limits>
#include <string>
#include <vector>

#include "cryo/plate/channels/jetChf.hpp"
#include "golden.hpp"

namespace cp = cryo::plate;
using cryo::plate::JetChfReason;
using cryo::plate::JetChfResult;
using cryo::plate::JetChfSat;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

/// Rel tolerance for the correlation-value pins. The evaluation is a handful of libm pow calls on
/// f64; 1e-12 is orders looser than the achievable ulp error and orders tighter than any constant
/// change the mutation checks make.
constexpr double REL = 1e-12;

/// R-134a at 1.0 bar — the product design point (rhoF/rhoG = 265.3, OUT of the fitted band).
JetChfSat designSat() { return JetChfSat{1377.5, 5.193, 217200.0, 0.01524}; }
/// R-134a at 6.7 bar — INSIDE the correlation database (rhoF/rhoG = 37.0).
JetChfSat inDatabaseSat() { return JetChfSat{1205.8, 32.58, 177600.0, 0.008}; }

/// The reference array of the sourcing spec's sanity tables: 3x3 of 1 mm nozzles on a 5 mm pitch,
/// 4 mm standoff (H/D_n = 4 — inside the 6.2·D_n potential core, so arrival == nozzle velocity),
/// aimed at a 10x10 mm footprint.
cryo::FloodedJetSpec refSpec(double un = 1.0) {
  cryo::FloodedJetSpec s;
  s.jets = 9;
  s.nozzleDiameter = 1e-3;
  s.nozzleVelocity = un;
  s.pitch = 5e-3;
  s.standoff = 4e-3;
  s.target = cryo::FloodedJetTarget{0.005, 0.005, 0.010, 0.010};
  return s;
}

bool relOk(double actual, double expected, double rel) {
  if (!std::isfinite(actual) || !std::isfinite(expected)) return false;
  return std::abs(actual - expected) / std::max(std::abs(expected), 1e-300) <= rel;
}

bool hasReason(const JetChfResult& r, JetChfReason want) {
  for (JetChfReason g : r.reasons)
    if (g == want) return true;
  return false;
}

std::string reasonsOf(const JetChfResult& r) {
  std::string s;
  for (JetChfReason g : r.reasons) {
    if (!s.empty()) s += ",";
    s += cp::toString(g);
  }
  return s.empty() ? "(none)" : s;
}

std::string num(double v) { return std::to_string(v); }

// --- realized reference values (Eq. (9) at saturation / Zuber, R-134a @ 1 bar unless noted) -----
constexpr double REALIZED_REF_U1 = 2.8674834655182933;        // U_n 1 m/s, H 4 mm (f_arr = 1)
constexpr double REALIZED_REF_U2 = 3.906252390101047;         // U_n 2 m/s, raw
constexpr double REALIZED_REF_U05 = 2.104948836858979;        // U_n 0.5 m/s, raw
constexpr double REALIZED_REF_U5_RAW = 5.878161910490237;     // U_n 5 m/s, raw — the cap binds
constexpr double REALIZED_PITCH10_U1 = 1.6168187840835035;    // pitch 10 mm, U_n 1 m/s, raw
constexpr double REALIZED_PITCH_RATIO = 0.5638458960708483;   // M(p=10)/M(p=5) at U_n 1
constexpr double REALIZED_H10_U1 = 1.8164790793078487;        // H 10 mm, U_n 1 (f_arr 0.62)
constexpr double REALIZED_H10_U05 = 1.4344838369677504;       // H 10 mm, U_n 0.5
constexpr double REALIZED_H15_U2 = 1.675423071470445;         // H 15 mm, U_n 2
constexpr double REALIZED_CEILING_RAW = 8.036081260641414;    // raw at the clamped 10.08 m/s
constexpr double REALIZED_IN_DATABASE = 1.5871551192650517;   // in-db state, D&M 3x3 Large, U_n 2

// --- 1. the anchor value ------------------------------------------------------------------------
void anchorValue() {
  const JetChfResult r = cp::jetChfMultiplier(refSpec(1.0), designSat());
  check(r.applied, "anchor: credit applied", reasonsOf(r));
  check(relOk(r.multiplier, REALIZED_REF_U1, REL),
        "anchor: M(U_n 1 m/s, D_n 1 mm, p 5 mm, N 9, H 4 mm) == 2.8674834655182933",
        num(r.multiplier));
  check(!r.capped, "anchor: the cap did not bind here", num(r.multiplier));
  check(relOk(r.arrivalFraction, 1.0, REL),
        "anchor: f_arr == 1 inside the 6.2·D_n potential core", num(r.arrivalFraction));
  check(relOk(r.arrivalVelocity, 1.0, REL), "anchor: arrival velocity == nozzle velocity",
        num(r.arrivalVelocity));
  check(relOk(r.rawMultiplier, REALIZED_REF_U1, REL),
        "anchor: raw == effective when f_arr is 1 and the cap is slack", num(r.rawMultiplier));
  // The design point is a density-ratio extrapolation and MUST say so — on every run.
  check(hasReason(r, JetChfReason::DensityRatioTransfer),
        "anchor: the design point's rhoF/rhoG = 265 fires the transfer warning", reasonsOf(r));
  check(!cp::isJetChfHardDrop(JetChfReason::DensityRatioTransfer),
        "anchor: the transfer warning is NOT a hard drop (credit survives it)");
}

// --- 2. the module can produce a CLEAN credit ----------------------------------------------------
// If every real run warns, a hardcoded-on warning would be indistinguishable from a working
// envelope test. This pin evaluates a fully in-database configuration and demands silence.
void cleanInDatabaseCredit() {
  cryo::FloodedJetSpec s = refSpec(2.0);
  s.nozzleDiameter = 0.79e-3;  // a database nozzle
  s.pitch = 8.47e-3;           // the D&M "3x3 Large" jet cell
  s.standoff = 4.724e-3;       // the database jet height (H/D_n = 5.98)
  const JetChfResult r = cp::jetChfMultiplier(s, inDatabaseSat());
  check(r.applied, "in-database: credit applied", reasonsOf(r));
  check(r.reasons.empty(), "in-database: NO warnings — every envelope test passes", reasonsOf(r));
  check(relOk(r.multiplier, REALIZED_IN_DATABASE, REL),
        "in-database: M == 1.5871551192650517", num(r.multiplier));
}

// --- 3. the velocity exponent (U^0.446, exact) ----------------------------------------------------
// U appears nowhere else in Eq. (9) (L_ch is U-independent), so the raw-multiplier ratio over a
// 4x velocity change is EXACTLY 4^0.446. Pinning the ratio kills a wrong C2 even if someone
// re-baselines the absolute values.
void velocityExponent() {
  const JetChfSat sat = designSat();
  const double m2 = cp::jetChfRawMultiplier(2.0, 1e-3, 5e-3, 9, sat);
  const double m05 = cp::jetChfRawMultiplier(0.5, 1e-3, 5e-3, 9, sat);
  check(relOk(m2, REALIZED_REF_U2, REL), "velocity exponent: raw M(U 2) == 3.906252390101047",
        num(m2));
  check(relOk(m05, REALIZED_REF_U05, REL),
        "velocity exponent: raw M(U 0.5) == 2.104948836858979", num(m05));
  check(relOk(m2 / m05, std::pow(4.0, 0.446), 1e-9),
        "velocity exponent: M(U 2)/M(U 0.5) == 4^0.446 (== 1 - 2·C2)", num(m2 / m05));
}

// --- 4. the cell-size decay ------------------------------------------------------------------------
// The design-of-record obligation "decaying with per-jet cell size". Pinned as the COMPUTED ratio
// 0.5638, not the p^-0.795 asymptote (they differ by 2.2 % because L_ch = sqrt(2)p - D_n is not
// exactly proportional to p — the asymptote is for reasoning, not for gating).
void cellSizeDecay() {
  const JetChfSat sat = designSat();
  const double m5 = cp::jetChfRawMultiplier(1.0, 1e-3, 5e-3, 9, sat);
  const double m10 = cp::jetChfRawMultiplier(1.0, 1e-3, 10e-3, 9, sat);
  check(relOk(m10, REALIZED_PITCH10_U1, REL), "cell size: raw M(pitch 10 mm) == 1.6168187840835035",
        num(m10));
  check(relOk(m10 / m5, REALIZED_PITCH_RATIO, REL),
        "cell size: M(p 10)/M(p 5) == 0.5638458960708483 (credit decays with cell size)",
        num(m10 / m5));
}

// --- 5. the composed standoff derate ---------------------------------------------------------------
void standoffDerate() {
  const JetChfSat sat = designSat();
  // (a) Albertson decay past the potential core, then the excess fade on top.
  cryo::FloodedJetSpec far = refSpec(1.0);
  far.standoff = 10e-3;  // H/d = 10 > 6.2
  const JetChfResult r = cp::jetChfMultiplier(far, sat);
  check(r.applied, "standoff: credit alive at H = 10 mm", reasonsOf(r));
  check(relOk(r.arrivalFraction, 0.62, 1e-12),
        "standoff: f_arr == 6.2·D_n/H == 0.620", num(r.arrivalFraction));
  check(relOk(r.arrivalVelocity, 0.62, 1e-12), "standoff: U_arr == U_n·f_arr == 0.62 m/s",
        num(r.arrivalVelocity));
  check(relOk(r.multiplier, REALIZED_H10_U1, REL),
        "standoff: M_eff(U_n 1, H 10 mm) == 1.8164790793078487", num(r.multiplier));
  // The EXCESS FADE is a separate multiplication on top of the velocity decay — pinned by the gap
  // between raw and effective, so deleting the fade cannot pass by adjusting the arrival law.
  check(relOk(r.multiplier, 1.0 + (r.rawMultiplier - 1.0) * r.arrivalFraction, 1e-12),
        "standoff: M_eff == 1 + (M_raw - 1)·f_arr (the engineering-closure excess fade)",
        num(r.rawMultiplier));
  check(r.multiplier < r.rawMultiplier,
        "standoff: the excess fade strictly reduces the credit past the potential core",
        num(r.multiplier) + " < " + num(r.rawMultiplier));

  cryo::FloodedJetSpec slowFar = refSpec(0.5);
  slowFar.standoff = 10e-3;
  check(relOk(cp::jetChfMultiplier(slowFar, sat).multiplier, REALIZED_H10_U05, REL),
        "standoff: M_eff(U_n 0.5, H 10 mm) == 1.4344838369677504");

  cryo::FloodedJetSpec mid = refSpec(2.0);
  mid.standoff = 15e-3;
  const JetChfResult rm = cp::jetChfMultiplier(mid, sat);
  check(relOk(rm.multiplier, REALIZED_H15_U2, REL),
        "standoff: M_eff(U_n 2, H 15 mm) == 1.675423071470445", num(rm.multiplier));
  // H/D_n = 15 is past the database's 11.81 — off-database confinement geometry must be disclosed
  // even though the derate handles the physics.
  check(hasReason(rm, JetChfReason::StandoffRatioTransfer),
        "standoff: H/D_n past the fitted band fires the transfer warning", reasonsOf(rm));
  check(!hasReason(cp::jetChfMultiplier(refSpec(1.0), sat), JetChfReason::StandoffRatioTransfer),
        "standoff: H/D_n = 4 is in-band and fires nothing");

  // (b) monotone in standoff — the credit must die AS standoff grows, not jump around.
  double prev = std::numeric_limits<double>::infinity();
  for (double h : {4e-3, 8e-3, 12e-3, 16e-3, 20e-3, 24e-3, 28e-3}) {
    cryo::FloodedJetSpec s = refSpec(2.0);
    s.standoff = h;
    const double m = cp::jetChfMultiplier(s, sat).multiplier;
    if (!(m <= prev)) {
      check(false, "standoff: credit is monotone non-increasing in H", num(h) + " " + num(m));
      return;
    }
    prev = m;
  }
  check(true, "standoff: credit is monotone non-increasing in H");
}

// --- 6. the Katto & Kunihiro pool-boiling gate (H >= 30 mm) ------------------------------------------
void poolLimitGate() {
  const JetChfSat sat = designSat();
  cryo::FloodedJetSpec dead = refSpec(2.0);
  dead.standoff = 30e-3;
  const JetChfResult rd = cp::jetChfMultiplier(dead, sat);
  check(!rd.applied, "pool limit: credit NOT applied at H = 30 mm", reasonsOf(rd));
  check(rd.multiplier == 1.0, "pool limit: multiplier is EXACTLY 1.0 (bit-equal to no-jet)",
        num(rd.multiplier));
  check(hasReason(rd, JetChfReason::StandoffPoolLimit), "pool limit: StandoffPoolLimit reason",
        reasonsOf(rd));
  check(cp::isJetChfHardDrop(JetChfReason::StandoffPoolLimit),
        "pool limit: classified as a HARD DROP");
  // The gate BITES: just inside it a real credit survives, so the drop above is the rule firing
  // rather than the correlation having quietly decayed to nothing on its own.
  cryo::FloodedJetSpec alive = refSpec(2.0);
  alive.standoff = 29.9e-3;
  const JetChfResult ra = cp::jetChfMultiplier(alive, sat);
  check(ra.applied && ra.multiplier > 1.15,
        "pool limit: a real credit still exists at H = 29.9 mm (the gate is doing the work)",
        num(ra.multiplier));
  // ...and the surviving credit is small, which is the whole point of the excess fade: a
  // velocity-only derate would hand out ~1.93 here.
  check(ra.multiplier < 1.30,
        "pool limit: the excess fade has the credit down to ~1.2 at the anchor condition",
        num(ra.multiplier));
}

// --- 7. the cap is LOAD-BEARING -----------------------------------------------------------------
void capIsLoadBearing() {
  const JetChfSat sat = designSat();
  // The raw value is pinned so the test records how far the cap had to reach: a cap test whose
  // raw value never exceeds the cap is vacuous.
  const double raw = cp::jetChfRawMultiplier(5.0, 1e-3, 5e-3, 9, sat);
  check(relOk(raw, REALIZED_REF_U5_RAW, REL),
        "cap: raw M at 5 m/s == 5.878161910490237 — nearly 2x over the cap", num(raw));
  const JetChfResult r = cp::jetChfMultiplier(refSpec(5.0), sat);
  check(r.applied, "cap: credit still applied when clamped", reasonsOf(r));
  // LITERAL 3.0, not kJetChfMultiplierCap: comparing the clamp against the constant it clamped
  // with is a tautology that survives moving the cap.
  check(r.multiplier == 3.0, "cap: multiplier clamped to EXACTLY 3.0", num(r.multiplier));
  check(cp::kJetChfMultiplierCap == 3.0, "cap: the cap of record is 3.0",
        num(cp::kJetChfMultiplierCap));
  check(r.capped, "cap: the distinct `capped` flag is set (the claim is the cap, not the value)");
  check(hasReason(r, JetChfReason::Capped), "cap: Capped reason reported", reasonsOf(r));
  check(relOk(r.rawMultiplier, REALIZED_REF_U5_RAW, REL),
        "cap: the uncapped value is still reported for the evidence record",
        num(r.rawMultiplier));
  // `capped` DISCRIMINATES rather than being always-on: at 1 m/s the same array lands at 2.867
  // and the flag is clear. (At 2 m/s the raw value is already 3.906, so the cap binds there too —
  // which is exactly the "load-bearing" point: it fires in normal operation, not at extremes.)
  const JetChfResult r1 = cp::jetChfMultiplier(refSpec(1.0), sat);
  check(!r1.capped && relOk(r1.multiplier, REALIZED_REF_U1, REL),
        "cap: does NOT bind at 1 m/s on this geometry (flag discriminates)", num(r1.multiplier));
  const JetChfResult r2 = cp::jetChfMultiplier(refSpec(2.0), sat);
  check(r2.capped && r2.multiplier == 3.0 && relOk(r2.rawMultiplier, REALIZED_REF_U2, REL),
        "cap: already binds at 2 m/s (raw 3.906) — it is normal-operation machinery",
        num(r2.rawMultiplier));
}

// --- 7b. NO PENALTY: a jet never lowers the ceiling ------------------------------------------------
// At a coarse enough array Eq. (9) predicts LESS than Zuber (raw 0.529 at pitch 40 mm). The floor
// must hold the multiplier at exactly 1.0 with the credit still declared applied — a jet is never
// allowed to make the plate look worse than no jet at all.
void noPenaltyFloor() {
  cryo::FloodedJetSpec coarse = refSpec(1.0);
  coarse.pitch = 40e-3;
  const JetChfResult r = cp::jetChfMultiplier(coarse, designSat());
  check(relOk(r.rawMultiplier, 0.5288677717391322, REL),
        "no penalty: the raw correlation really is below 1 here (0.5288677717391322)",
        num(r.rawMultiplier));
  check(r.applied && r.multiplier == 1.0,
        "no penalty: floored to EXACTLY 1.0, credit still declared applied", num(r.multiplier));
}

// --- 8. the velocity ceiling CLAMPS (never extrapolates upward) -------------------------------------
void velocityCeilingClamp() {
  const JetChfSat sat = designSat();
  cryo::FloodedJetSpec fast = refSpec(25.0);  // far above the fitted 10.08 m/s
  const JetChfResult r = cp::jetChfMultiplier(fast, sat);
  check(r.applied, "velocity ceiling: credit still applied (clamp, not drop)", reasonsOf(r));
  check(hasReason(r, JetChfReason::VelocityCeilingClamped),
        "velocity ceiling: VelocityCeilingClamped reason", reasonsOf(r));
  check(!cp::isJetChfHardDrop(JetChfReason::VelocityCeilingClamped),
        "velocity ceiling: classified as a transfer-warn, not a hard drop");
  check(relOk(r.nozzleVelocity, 25.0, REL), "velocity ceiling: the authored velocity is reported",
        num(r.nozzleVelocity));
  check(relOk(r.evaluatedVelocity, 10.08, REL),
        "velocity ceiling: evaluated at the envelope edge 10.08 m/s", num(r.evaluatedVelocity));
  check(relOk(r.rawMultiplier, REALIZED_CEILING_RAW, REL),
        "velocity ceiling: raw evaluated at the CLAMPED velocity == 8.036081260641414",
        num(r.rawMultiplier));
  check(r.multiplier == 3.0 && r.capped, "velocity ceiling: then capped at 3.0", num(r.multiplier));
}

// --- 9. the arrival-velocity floor HARD-DROPS ------------------------------------------------------
void arrivalFloorDrop() {
  const JetChfSat sat = designSat();
  // U_n 0.5 m/s at H = 25 mm ⇒ f_arr = 0.248 ⇒ U_arr = 0.124 m/s, just under the 0.125 floor.
  cryo::FloodedJetSpec faint = refSpec(0.5);
  faint.standoff = 25e-3;
  const JetChfResult r = cp::jetChfMultiplier(faint, sat);
  check(!r.applied, "arrival floor: credit dropped when the jet dies before the plate",
        reasonsOf(r));
  check(r.multiplier == 1.0, "arrival floor: multiplier EXACTLY 1.0", num(r.multiplier));
  check(hasReason(r, JetChfReason::ArrivalVelocityFloor), "arrival floor: reason", reasonsOf(r));
  check(r.reasons.size() == 1,
        "arrival floor: the drop is reported alone (no advisory noise on a withdrawn credit)",
        reasonsOf(r));
  check(relOk(r.arrivalVelocity, 0.124, 1e-12), "arrival floor: U_arr == 0.124 m/s",
        num(r.arrivalVelocity));
  // The floor BITES: a hair more nozzle velocity and the credit survives.
  cryo::FloodedJetSpec justAlive = refSpec(0.51);
  justAlive.standoff = 25e-3;
  const JetChfResult ra = cp::jetChfMultiplier(justAlive, sat);
  check(ra.applied && relOk(ra.arrivalVelocity, 0.12648, 1e-12),
        "arrival floor: U_arr = 0.12648 m/s clears the floor", num(ra.arrivalVelocity));
}

// --- 10. the labeled escape hatch (D-E12-6) ---------------------------------------------------------
void escapeHatch() {
  const JetChfSat sat = designSat();
  cryo::FloodedJetSpec ov = refSpec(1.0);
  ov.chfMultiplier = 2.5;
  const JetChfResult r = cp::jetChfMultiplier(ov, sat);
  check(r.applied && r.multiplier == 2.5,
        "escape hatch: the override is honored verbatim (2.5)", num(r.multiplier));
  check(hasReason(r, JetChfReason::Override), "escape hatch: Override reason", reasonsOf(r));
  check(r.rawMultiplier == 0,
        "escape hatch: the correlation was NEVER evaluated (mutual exclusivity)",
        num(r.rawMultiplier));

  // It bypasses every correlation envelope — including the 30 mm pool gate, which is a
  // correlation-path rule, not a physical veto on an explicit user number.
  cryo::FloodedJetSpec bypass = ov;
  bypass.standoff = 100e-3;
  bypass.nozzleVelocity = 50.0;
  const JetChfResult rb = cp::jetChfMultiplier(bypass, sat);
  check(rb.applied && rb.multiplier == 2.5 && rb.reasons.size() == 1,
        "escape hatch: bypasses the correlation envelope entirely",
        num(rb.multiplier) + " " + reasonsOf(rb));

  // The cap still binds, and binds VISIBLY (spec pin: chfMultiplier 7.0 ⇒ 3.0).
  cryo::FloodedJetSpec huge = refSpec(1.0);
  huge.chfMultiplier = 7.0;
  const JetChfResult rh = cp::jetChfMultiplier(huge, sat);
  check(rh.applied && rh.multiplier == 3.0, "escape hatch: override 7.0 clamped to 3.0",
        num(rh.multiplier));
  check(rh.capped && hasReason(rh, JetChfReason::Override) && hasReason(rh, JetChfReason::Capped),
        "escape hatch: a clamped override reports BOTH Override and Capped", reasonsOf(rh));

  // No penalty: an override below 1 is floored, but it is still a user-declared jet.
  cryo::FloodedJetSpec weak = refSpec(1.0);
  weak.chfMultiplier = 0.8;
  const JetChfResult rw = cp::jetChfMultiplier(weak, sat);
  check(rw.applied && rw.multiplier == 1.0,
        "escape hatch: sub-unity override floored to 1.0 (no penalty), still applied",
        num(rw.multiplier));

  // A nonsense override is a spec error, not a floor.
  cryo::FloodedJetSpec bad = refSpec(1.0);
  bad.chfMultiplier = std::numeric_limits<double>::quiet_NaN();
  const JetChfResult rn = cp::jetChfMultiplier(bad, sat);
  check(!rn.applied && rn.multiplier == 1.0 && hasReason(rn, JetChfReason::SpecInvalid),
        "escape hatch: non-finite override ⇒ SpecInvalid, credit dropped", reasonsOf(rn));
}

// --- 11. drive resolution -----------------------------------------------------------------------
// U_n = Q/(N·pi·D_n²/4) must be EXACT: N and D_n enter the correlation again downstream, so a
// sloppy conversion double-counts them.
void driveResolution() {
  const JetChfSat sat = designSat();
  const double area = 0.25 * 3.14159265358979323846 * 1e-3 * 1e-3;
  cryo::FloodedJetSpec byFlow = refSpec(1.0);
  byFlow.nozzleVelocity.reset();
  byFlow.volumetricFlow = 9.0 * area * 1.0;  // array total for 9 jets at 1 m/s
  const JetChfResult r = cp::jetChfMultiplier(byFlow, sat);
  check(relOk(r.nozzleVelocity, 1.0, REL), "drive: Q/(N·A) == 1.0 m/s", num(r.nozzleVelocity));
  check(relOk(r.multiplier, REALIZED_REF_U1, REL),
        "drive: the flow drive reproduces the velocity drive's multiplier exactly",
        num(r.multiplier));
  cryo::FloodedJetSpec both = refSpec(1.0);
  both.volumetricFlow = 9.0 * area;
  const JetChfResult rb = cp::jetChfMultiplier(both, sat);
  check(!rb.applied && hasReason(rb, JetChfReason::SpecInvalid),
        "drive: both drives ⇒ SpecInvalid (never a silent default)", reasonsOf(rb));
  cryo::FloodedJetSpec neither = refSpec(1.0);
  neither.nozzleVelocity.reset();
  const JetChfResult rn = cp::jetChfMultiplier(neither, sat);
  check(!rn.applied && hasReason(rn, JetChfReason::SpecInvalid),
        "drive: no drive ⇒ SpecInvalid", reasonsOf(rn));
}

// --- 12. the transfer-warn class fires without withdrawing the credit ------------------------------
void transferWarnClass() {
  const JetChfSat sat = designSat();
  struct Case {
    const char* what;
    cryo::FloodedJetSpec spec;
    JetChfSat sat;
    JetChfReason reason;
  };
  std::vector<Case> cases;
  {  // nozzle outside the fitted set (0.40-2.06 mm)
    cryo::FloodedJetSpec s = refSpec(1.0);
    s.nozzleDiameter = 3e-3;
    s.pitch = 12e-3;
    s.standoff = 12e-3;
    cases.push_back({"nozzle diameter", s, sat, JetChfReason::NozzleDiameterTransfer});
  }
  {  // jet-cell side below the fitted range (1.41-25.4 mm)
    cryo::FloodedJetSpec s = refSpec(1.0);
    s.nozzleDiameter = 0.4e-3;
    s.pitch = 1.2e-3;
    cases.push_back({"pitch", s, sat, JetChfReason::PitchTransfer});
  }
  {  // area ratio above the fitted ceiling (0.186)
    cryo::FloodedJetSpec s = refSpec(1.0);
    s.pitch = 2e-3;
    cases.push_back({"area ratio", s, sat, JetChfReason::AreaRatioTransfer});
  }
  {  // jet count past the fitted 36
    cryo::FloodedJetSpec s = refSpec(1.0);
    s.jets = 100;
    cases.push_back({"jet count", s, sat, JetChfReason::JetCountTransfer});
  }
  {  // in-database geometry but the product's density ratio
    cryo::FloodedJetSpec s = refSpec(2.0);
    s.nozzleDiameter = 0.79e-3;
    s.pitch = 8.47e-3;
    s.standoff = 4.724e-3;
    cases.push_back({"density ratio", s, sat, JetChfReason::DensityRatioTransfer});
  }
  for (const Case& c : cases) {
    const JetChfResult r = cp::jetChfMultiplier(c.spec, c.sat);
    const std::string tag = std::string("transfer-warn [") + c.what + "]";
    check(r.applied, tag + ": the credit SURVIVES the warning", reasonsOf(r));
    check(r.multiplier > 1.0, tag + ": a real credit was granted", num(r.multiplier));
    check(hasReason(r, c.reason), tag + ": reason " + cp::toString(c.reason), reasonsOf(r));
    check(!cp::isJetChfHardDrop(c.reason), tag + ": classified transfer-warn, not hard-drop");
  }
}

// --- 13. the hard-drop class ----------------------------------------------------------------------
void hardDropClass() {
  const JetChfSat sat = designSat();
  struct Case {
    const char* what;
    cryo::FloodedJetSpec spec;
    JetChfSat sat;
    JetChfReason reason;
  };
  std::vector<Case> cases;
  {  // Zuber unavailable (sigma invalid) — composes with the D-V4-8 chfEvaluable guard
    JetChfSat bad = sat;
    bad.sigma = std::numeric_limits<double>::quiet_NaN();
    cases.push_back({"zuber unavailable", refSpec(1.0), bad, JetChfReason::ZuberUnavailable});
  }
  {  // degenerate correlation geometry: the nozzle cannot fit its own cell
    cryo::FloodedJetSpec s = refSpec(1.0);
    s.nozzleDiameter = 8e-3;
    s.pitch = 2e-3;
    cases.push_back({"geometry degenerate", s, sat, JetChfReason::GeometryDegenerate});
  }
  {  // degenerate footprint
    cryo::FloodedJetSpec s = refSpec(1.0);
    s.target.w = 0;
    cases.push_back({"degenerate target", s, sat, JetChfReason::TargetRange});
  }
  {  // zero jets
    cryo::FloodedJetSpec s = refSpec(1.0);
    s.jets = 0;
    cases.push_back({"jet count zero", s, sat, JetChfReason::SpecInvalid});
  }
  for (const Case& c : cases) {
    const JetChfResult r = cp::jetChfMultiplier(c.spec, c.sat);
    const std::string tag = std::string("hard-drop [") + c.what + "]";
    check(!r.applied, tag + ": credit withdrawn (applied false)", reasonsOf(r));
    check(r.multiplier == 1.0, tag + ": multiplier EXACTLY 1.0 — never extrapolated",
          num(r.multiplier));
    check(hasReason(r, c.reason), tag + ": reason " + cp::toString(c.reason), reasonsOf(r));
    check(cp::isJetChfHardDrop(c.reason), tag + ": classified hard-drop");
  }
  // The override cannot resurrect a jet with nowhere to land.
  cryo::FloodedJetSpec ovNoTarget = refSpec(1.0);
  ovNoTarget.target.d = 0;
  ovNoTarget.chfMultiplier = 2.0;
  const JetChfResult r = cp::jetChfMultiplier(ovNoTarget, sat);
  check(!r.applied && hasReason(r, JetChfReason::TargetRange),
        "hard-drop: an override cannot bypass the footprint check", reasonsOf(r));
}

// --- 14. contract invariants over a wide sweep -----------------------------------------------------
void contractSweep() {
  const JetChfSat sat = designSat();
  const double velocities[] = {1e-6, 0.05, 0.2, 1.0, 2.5, 9.99, 10.08, 25.0, 1e6};
  const double diameters[] = {1e-5, 0.4e-3, 1e-3, 2.06e-3, 6e-3, 2e-2};
  const double pitches[] = {0.5e-3, 3e-3, 5e-3, 25e-3, 0.5};
  const double standoffs[] = {1e-4, 0.5e-3, 4e-3, 12e-3, 29.999e-3, 30e-3, 0.2};
  int applied = 0;
  int dropped = 0;
  for (double v : velocities)
    for (double d : diameters)
      for (double p : pitches)
        for (double h : standoffs) {
          cryo::FloodedJetSpec s = refSpec(v);
          s.nozzleDiameter = d;
          s.pitch = p;
          s.standoff = h;
          const JetChfResult r = cp::jetChfMultiplier(s, sat);
          if (!std::isfinite(r.multiplier) || r.multiplier < 1.0 ||
              r.multiplier > cp::kJetChfMultiplierCap) {
            check(false, "contract sweep: multiplier outside [1, cap] or non-finite",
                  num(r.multiplier));
            return;
          }
          if (!r.applied && r.multiplier != 1.0) {
            check(false, "contract sweep: dropped credit did not return exactly 1.0",
                  num(r.multiplier));
            return;
          }
          // applied == false ⇔ a hard-drop reason is present.
          bool anyHard = false;
          for (JetChfReason g : r.reasons) anyHard = anyHard || cp::isJetChfHardDrop(g);
          if (anyHard == r.applied) {
            check(false, "contract sweep: applied/hard-drop-reason disagreement", reasonsOf(r));
            return;
          }
          if (r.capped && r.multiplier != 3.0) {
            check(false, "contract sweep: capped flag without the capped value", num(r.multiplier));
            return;
          }
          if (r.applied) applied++;
          else dropped++;
        }
  check(true, "contract sweep: invariants hold over the whole grid");
  check(applied >= 40 && dropped >= 40,
        "contract sweep: both arms exercised (applied/dropped counts)",
        num(applied) + "/" + num(dropped));
}

// --- 15. determinism -------------------------------------------------------------------------------
void determinism() {
  const JetChfResult a = cp::jetChfMultiplier(refSpec(1.0), designSat());
  const JetChfResult b = cp::jetChfMultiplier(refSpec(1.0), designSat());
  check(a.multiplier == b.multiplier && a.applied == b.applied && a.capped == b.capped &&
            a.arrivalVelocity == b.arrivalVelocity && a.rawMultiplier == b.rawMultiplier &&
            a.reasons.size() == b.reasons.size(),
        "determinism: two evaluations are bit-identical");
}

}  // namespace

int main() {
  anchorValue();
  cleanInDatabaseCredit();
  velocityExponent();
  cellSizeDecay();
  standoffDerate();
  poolLimitGate();
  capIsLoadBearing();
  noPenaltyFloor();
  velocityCeilingClamp();
  arrivalFloorDrop();
  escapeHatch();
  driveResolution();
  transferWarnClass();
  hardDropClass();
  contractSweep();
  determinism();
  return exitCode();
}
