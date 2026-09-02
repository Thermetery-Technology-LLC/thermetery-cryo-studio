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
#include <optional>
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
/// aimed at a **15x15 mm** footprint.
///
/// THE FOOTPRINT IS PART OF THE ARRAY NOW (review A-2). A_r is evaluated as N·A_n/A_s on the
/// credited surface, so the target rect is a correlation input, not decoration. 15x15 mm is the
/// array's OWN tiled area (3·5 mm square), which makes this spec REALIZABLE on three counts at
/// once: the 11 mm outer-bore envelope fits, the cells tile the rect exactly (mismatch 0), and
/// — because N·pitch² == A_s — the new A_r equals the old A_n/pitch² BIT-FOR-BIT. That last
/// property is why every realized value below is unchanged from the pre-remediation suite: the
/// numbers did not move, the geometry stopped lying. (The 10x10 mm footprint this spec used
/// before was NOT realizable: a 3x3 array of 1 mm nozzles on a 5 mm pitch has an 11 mm outer-bore
/// envelope, while its nine cells also tile 225 mm² over a 100 mm² rect, a 2.25x mismatch.)
cryo::FloodedJetSpec refSpec(double un = 1.0) {
  cryo::FloodedJetSpec s;
  s.jets = 9;
  s.nozzleDiameter = 1e-3;
  s.nozzleVelocity = un;
  s.pitch = 5e-3;
  s.standoff = 4e-3;
  s.target = cryo::FloodedJetTarget{0.005, 0.005, 0.015, 0.015};
  return s;
}

/// The footprint a square-tiling array of `jets` nozzles at `pitch` occupies — the rect that
/// makes (N, pitch, target) describe ONE array. Used by every geometry below that varies the
/// array, so no test silently re-introduces the defect A-2 found.
cryo::FloodedJetTarget tilingTarget(int jets, double pitch) {
  const cryo::plate::JetArrayShape sh = cp::jetArrayShape(jets);
  return cryo::FloodedJetTarget{0.0, 0.0, sh.rows * pitch, sh.cols * pitch};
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
// A-3: the SAME in-database jet height (H = 4.724 mm, the R-134a rig's own) at the database's
// other two nozzle diameters. These are the rows the single clean pin was missing.
constexpr double REALIZED_IN_DB_D040_RAW = 0.82904276812138089;  // D_n 0.40 mm -> f_arr 0.525
constexpr double REALIZED_IN_DB_D206 = 2.6960390584143292;       // D_n 2.06 mm -> f_arr 1
// A-4: the in-envelope floor pin. D_n 0.40 mm / pitch 20 mm / N 9 / U_n 0.125 m/s / H 2 mm, on
// the array's own 60x60 mm tiling footprint. EVERY coded band is satisfied (that is the point:
// the old pin sat at pitch 40 mm, outside kJetPitchMax, which made the floor read as a
// pathological guard rather than as normal-operation machinery).
constexpr double REALIZED_FLOOR_RAW = 0.22559147852996736;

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
  // A-1: the STANDING configuration transfer. The correlation is fitted on CONFINED jets and this
  // product is an unconfined open-pool jet, which [P2] §2.1 calls the LOWER-CHF configuration —
  // an optimistic-direction transfer that no geometry can remove.
  check(hasReason(r, JetChfReason::ConfigurationTransfer),
        "anchor: the confined->unconfined configuration transfer is disclosed", reasonsOf(r));
  check(!cp::isJetChfHardDrop(JetChfReason::ConfigurationTransfer),
        "anchor: the configuration transfer is a transfer-warn, not a hard drop");
  check(r.reasons[0] == JetChfReason::ConfigurationTransfer,
        "anchor: the configuration transfer leads the transfer list (it is the standing one)",
        reasonsOf(r));
  check(!r.floored, "anchor: the floor did not bind here", num(r.multiplier));
}

// --- 1b. the configuration transfer is STANDING, not conditional --------------------------------
// A-1's whole point is that this disclosure cannot be engineered away. Pin it on the ONE geometry
// that is otherwise completely in-envelope: if some future band-widening silences every other
// reason, this must still fire.
void configurationTransferIsStanding() {
  cryo::FloodedJetSpec s = refSpec(2.0);
  s.nozzleDiameter = 0.79e-3;
  s.pitch = 8.47e-3;
  s.standoff = 4.724e-3;
  s.target = tilingTarget(9, 8.47e-3);
  const JetChfResult r = cp::jetChfMultiplier(s, inDatabaseSat());
  check(r.applied && r.reasons.size() == 1 &&
            r.reasons[0] == JetChfReason::ConfigurationTransfer,
        "configuration transfer: fires ALONE on a fully in-database correlation credit",
        reasonsOf(r));
  // ...and it is bypassed on the escape-hatch path, where no correlation value was transferred.
  cryo::FloodedJetSpec ov = s;
  ov.chfMultiplier = 2.0;
  const JetChfResult ro = cp::jetChfMultiplier(ov, inDatabaseSat());
  check(!hasReason(ro, JetChfReason::ConfigurationTransfer),
        "configuration transfer: NOT manufactured on the override path (nothing was transferred)",
        reasonsOf(ro));
}

// --- 1c. A-2(ii) the array-shape assumption, pinned ---------------------------------------------
// The shape rule is the one assumption the span gate rests on, so it is pinned directly rather
// than inferred from which specs happen to drop.
void arrayShapeRule() {
  struct Row {
    int jets;
    int rows;
    int cols;
  };
  // Every array the D&M database used is square and must come back square; primes must degenerate
  // to the 1-D line.
  const Row rows[] = {{1, 1, 1},  {2, 1, 2},  {4, 2, 2},   {7, 1, 7},    {9, 3, 3},
                      {12, 3, 4}, {16, 4, 4}, {36, 6, 6},  {100, 10, 10}};
  for (const Row& w : rows) {
    const cp::JetArrayShape sh = cp::jetArrayShape(w.jets);
    check(sh.rows == w.rows && sh.cols == w.cols,
          "array shape: N = " + std::to_string(w.jets) + " lays out " +
              std::to_string(w.rows) + "x" + std::to_string(w.cols),
          std::to_string(sh.rows) + "x" + std::to_string(sh.cols));
    check(sh.rows * sh.cols == w.jets, "array shape: the factorization is exact");
    check(sh.rows <= sh.cols, "array shape: rows <= cols by construction");
  }
}

// --- 1d. A-2(ii) the OUTER-BORE ENVELOPE gate, and A-2(iii) cell consistency ---------------------
void footprintWellPosedness() {
  const JetChfSat sat = designSat();
  // (a) THE ENVELOPE GATE BITES at (count-1)·pitch + D_n. The reference array occupies
  // (3-1)·5 + 1 = 11 mm; equality fits and the next representable width below it does not.
  cryo::FloodedJetSpec fits = refSpec(1.0);
  const double envelope = 2.0 * fits.pitch + fits.nozzleDiameter;
  fits.target = cryo::FloodedJetTarget{0, 0, envelope, 15e-3};
  const JetChfResult rf = cp::jetChfMultiplier(fits, sat);
  check(rf.applied, "envelope gate: an exact 11 mm outer-bore envelope fits", reasonsOf(rf));
  cryo::FloodedJetSpec tooSmall = fits;
  tooSmall.target.w = std::nextafter(envelope, 0.0);
  const JetChfResult rt = cp::jetChfMultiplier(tooSmall, sat);
  check(!rt.applied && rt.multiplier == 1.0 && hasReason(rt, JetChfReason::FootprintSpan),
        "envelope gate: one ulp below the outer-bore envelope HARD-DROPS at exactly 1.0",
        reasonsOf(rt));
  check(cp::isJetChfHardDrop(JetChfReason::FootprintSpan),
        "envelope gate: footprintSpan is classified hard-drop");
  // The gate is ORIENTATION-AGNOSTIC: the longer array count takes the longer side of the rect.
  cryo::FloodedJetSpec line = refSpec(1.0);
  line.jets = 7;  // 1x7 -> outer-bore envelope 1 x 31 mm at 5 mm pitch with 1 mm nozzles
  const double lineShort = line.nozzleDiameter;
  const double lineLong = 6.0 * line.pitch + line.nozzleDiameter;
  line.target = cryo::FloodedJetTarget{0, 0, lineShort, lineLong};
  check(cp::jetChfMultiplier(line, sat).applied,
        "envelope gate: a 1x7 line fits its exact 1 x 31 mm envelope");
  line.target = cryo::FloodedJetTarget{0, 0, lineLong, lineShort};
  check(cp::jetChfMultiplier(line, sat).applied,
        "envelope gate: ...and fits the same envelope rotated 90 degrees");
  line.target.w = std::nextafter(lineLong, 0.0);
  check(hasReason(cp::jetChfMultiplier(line, sat), JetChfReason::FootprintSpan),
        "envelope gate: ...but not when the long side is one ulp short");

  // (b) ADVERSARIAL SAME-AREA CASE. Keep the paper rig's area and every scalar correlation input,
  // but squeeze one side to the 16.94 mm centre span. The old check accepted this and returned the
  // same 1.587x credit; the 0.79 mm bores actually require a 17.73 mm outer envelope.
  cryo::FloodedJetSpec tiled = refSpec(2.0);
  tiled.nozzleDiameter = 0.79e-3;
  tiled.pitch = 8.47e-3;
  tiled.standoff = 4.724e-3;
  tiled.target = tilingTarget(tiled.jets, tiled.pitch);
  const JetChfResult tiledResult = cp::jetChfMultiplier(tiled, inDatabaseSat());
  check(tiledResult.applied && relOk(tiledResult.multiplier, REALIZED_IN_DATABASE, REL),
        "same-area control: the valid tiled rig keeps its 1.587x credit",
        num(tiledResult.multiplier));

  cryo::FloodedJetSpec sameArea = tiled;
  const cp::JetArrayShape sameAreaShape = cp::jetArrayShape(sameArea.jets);
  const double tiledArea = tiled.target.w * tiled.target.d;
  sameArea.target.w = static_cast<double>(sameAreaShape.rows - 1) * sameArea.pitch;
  sameArea.target.d = tiledArea / sameArea.target.w;
  check(relOk(sameArea.target.w * sameArea.target.d, tiledArea, REL),
        "same-area adversary: target area is preserved");
  const JetChfResult sameAreaResult = cp::jetChfMultiplier(sameArea, inDatabaseSat());
  check(!sameAreaResult.applied && sameAreaResult.multiplier == 1.0 &&
            sameAreaResult.reasons ==
                std::vector<JetChfReason>{JetChfReason::FootprintSpan},
        "same-area adversary: center span fits but outer bores HARD-DROP",
        reasonsOf(sameAreaResult));

  // (c) THE THREE SHIPPED JET GOLDENS' ORIGINAL GEOMETRY. This is the concrete defect A-2 found:
  // a 3x3 array on a 5 mm pitch aimed at the 9 x 60 mm wall band. It must hard-drop.
  cryo::FloodedJetSpec oldFixture = refSpec(1.0);
  oldFixture.target = cryo::FloodedJetTarget{0, 0, 9e-3, 60e-3};
  check(hasReason(cp::jetChfMultiplier(oldFixture, sat), JetChfReason::FootprintSpan),
        "span gate: the E12 goldens' ORIGINAL 3x3-at-5mm-into-9mm array is rejected",
        reasonsOf(cp::jetChfMultiplier(oldFixture, sat)));

  // (d) THE CELL-CONSISTENCY WARN BITES at the derived tolerance. The reference array tiles
  // 225 mm²; the tolerance 0.81 puts the trip point at 225·1.81 = 407.25 mm². A 15 x 27 mm rect
  // (405 mm², mismatch 0.800) is silent; 15 x 28 mm (420 mm², mismatch 0.867) fires.
  cryo::FloodedJetSpec inTol = refSpec(1.0);
  inTol.target = cryo::FloodedJetTarget{0, 0, 15e-3, 27e-3};
  const JetChfResult ri = cp::jetChfMultiplier(inTol, sat);
  check(ri.applied && !hasReason(ri, JetChfReason::CellConsistencyTransfer),
        "cell consistency: a 0.800 mismatch is inside the MAE-derived tolerance", reasonsOf(ri));
  cryo::FloodedJetSpec outTol = refSpec(1.0);
  outTol.target = cryo::FloodedJetTarget{0, 0, 15e-3, 28e-3};
  const JetChfResult ro = cp::jetChfMultiplier(outTol, sat);
  check(ro.applied && hasReason(ro, JetChfReason::CellConsistencyTransfer),
        "cell consistency: a 0.867 mismatch fires the transfer warn (credit survives)",
        reasonsOf(ro));
  check(!cp::isJetChfHardDrop(JetChfReason::CellConsistencyTransfer),
        "cell consistency: classified transfer-warn, not hard-drop");
  // The tolerance of record, and the derivation that produced it.
  check(cp::kJetCellMismatchTolerance == 0.81,
        "cell consistency: the tolerance of record is 0.81 (= 1.1666^(1/0.259) - 1, rounded down)",
        num(cp::kJetCellMismatchTolerance));
  // THE PAPER'S OWN RIGS SIT AT ZERO. D&M define L_c = L_h/sqrt(N), so N·L_c² == A_s identically
  // — evaluated here on the 3x3 Large rig rather than asserted.
  cryo::FloodedJetSpec paper = refSpec(2.0);
  paper.nozzleDiameter = 0.79e-3;
  paper.pitch = 8.47e-3;
  paper.standoff = 4.724e-3;
  paper.target = tilingTarget(9, 8.47e-3);
  check(!hasReason(cp::jetChfMultiplier(paper, inDatabaseSat()),
                   JetChfReason::CellConsistencyTransfer),
        "cell consistency: the D&M rig itself tiles exactly and is silent");
}

// --- 2. the module can produce a CLEAN credit ----------------------------------------------------
// If every real run warns, a hardcoded-on warning would be indistinguishable from a working
// envelope test. This pin evaluates a fully in-database configuration and demands silence.
void cleanInDatabaseCredit() {
  cryo::FloodedJetSpec s = refSpec(2.0);
  s.nozzleDiameter = 0.79e-3;  // a database nozzle
  s.pitch = 8.47e-3;           // the D&M "3x3 Large" jet cell
  s.standoff = 4.724e-3;       // the database jet height (H/D_n = 5.98)
  s.target = tilingTarget(9, 8.47e-3);  // the rig's own 25.41 mm heater (A-2: A_s is an input)
  const JetChfResult r = cp::jetChfMultiplier(s, inDatabaseSat());
  check(r.applied, "in-database: credit applied", reasonsOf(r));
  // The ONLY reason that may fire here is the standing configuration transfer, which is a
  // property of the product and not of this geometry (A-1). Every NUMERIC envelope test passes.
  check(r.reasons.size() == 1 && r.reasons[0] == JetChfReason::ConfigurationTransfer,
        "in-database: no numeric envelope warning — only the standing configuration transfer",
        reasonsOf(r));
  check(relOk(r.multiplier, REALIZED_IN_DATABASE, REL),
        "in-database: M == 1.5871551192650517", num(r.multiplier));

  // A-3. THE COMPOSED DERATE DOES NOT REPRODUCE THE FITTED DATABASE, and the pin above is at the
  // one database nozzle where the derate is inert (6.2 · 0.79 = 4.898 mm > H = 4.724 mm, so
  // f_arr = 1). Evaluated at the database's OTHER two nozzles, at that same database H:
  //   D_n = 2.06 mm -> core 12.8 mm, f_arr = 1  -> the correlation passes through untouched;
  //   D_n = 0.40 mm -> core 2.48 mm, f_arr = 0.525 -> a 47.5 % velocity derate AND a 47.5 %
  //     excess fade, applied silently to a configuration the model itself declares in-database
  //     (H/D_n = 11.81 IS kJetStandoffRatioMax, i.e. 4.724/0.40 — the R-134a rig's own corner).
  // At that corner Eq. (9) itself gives 0.829 and the composed model FLOORS to 1.0: the shipped
  // composition under-predicts its own fitted database by up to ~32 % at the H/D_n edge. That is
  // the CONSERVATIVE direction for a ceiling, which is why it is disclosed rather than fixed —
  // but it is a real fidelity property and it is pinned here so it cannot drift unnoticed.
  cryo::FloodedJetSpec big = s;
  big.nozzleDiameter = 2.06e-3;
  const JetChfResult rb = cp::jetChfMultiplier(big, inDatabaseSat());
  check(relOk(rb.arrivalFraction, 1.0, REL),
        "in-database D_n 2.06 mm: f_arr == 1 at the database H (derate inert)",
        num(rb.arrivalFraction));
  check(relOk(rb.multiplier, REALIZED_IN_DB_D206, REL),
        "in-database D_n 2.06 mm: M == 2.6960390584143292", num(rb.multiplier));
  cryo::FloodedJetSpec small = s;
  small.nozzleDiameter = 0.40e-3;
  const JetChfResult rs = cp::jetChfMultiplier(small, inDatabaseSat());
  check(relOk(small.standoff / small.nozzleDiameter, cp::kJetStandoffRatioMax, 1e-9),
        "in-database D_n 0.40 mm: H/D_n IS the declared in-database edge 11.81",
        num(small.standoff / small.nozzleDiameter));
  check(!hasReason(rs, JetChfReason::StandoffRatioTransfer),
        "in-database D_n 0.40 mm: the model declares this configuration IN-database", reasonsOf(rs));
  check(relOk(rs.arrivalFraction, 6.2 * 0.40 / 4.724, 1e-12),
        "in-database D_n 0.40 mm: f_arr == 0.525 — the derate fires INSIDE the database",
        num(rs.arrivalFraction));
  check(relOk(rs.rawMultiplier, REALIZED_IN_DB_D040_RAW, REL),
        "in-database D_n 0.40 mm: Eq. (9) itself gives 0.82904276812138089", num(rs.rawMultiplier));
  check(rs.applied && rs.floored && rs.multiplier == 1.0,
        "in-database D_n 0.40 mm: the composed model FLOORS to 1.0 (under-predicts its own "
        "database, conservative direction)",
        num(rs.multiplier));
}

// --- 3. the velocity exponent (U^0.446, exact) ----------------------------------------------------
// U appears nowhere else in Eq. (9) (L_ch is U-independent), so the raw-multiplier ratio over a
// 4x velocity change is EXACTLY 4^0.446. Pinning the ratio kills a wrong C2 even if someone
// re-baselines the absolute values.
void velocityExponent() {
  const JetChfSat sat = designSat();
  // A_s = the reference array's own tiling footprint (A-2): 3·5 mm square.
  const double m2 = cp::jetChfRawMultiplier(2.0, 1e-3, 5e-3, 9, 225e-6, sat);
  const double m05 = cp::jetChfRawMultiplier(0.5, 1e-3, 5e-3, 9, 225e-6, sat);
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
  // A-2: the two arrays are compared on THEIR OWN tiling footprints (3·5 mm and 3·10 mm square),
  // which is what "the same array at a coarser pitch" physically means — a coarser array covers
  // more surface. Holding A_s fixed while stretching the pitch would compare a realizable array
  // with an unrealizable one and would silently drop the A_r decay out of the comparison.
  const double m5 = cp::jetChfRawMultiplier(1.0, 1e-3, 5e-3, 9, 225e-6, sat);
  const double m10 = cp::jetChfRawMultiplier(1.0, 1e-3, 10e-3, 9, 900e-6, sat);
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

  // (b) monotone in standoff — the credit must die AS standoff grows, not jump around. The last
  // two entries are PAST the D_n-aware pool gate (25 mm at D_n = 1 mm, A-7), so the sweep also
  // pins that the gate's discontinuity is downward.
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
  // A-7: the gate is min(30 mm, 25·D_n). At the reference D_n = 1 mm the DIMENSIONLESS arm binds
  // first, at 25 mm.
  check(cp::jetStandoffPoolLimit(1e-3) == 25e-3,
        "pool limit: at D_n = 1 mm the gate is 25 mm (the 25-diameter arm binds)",
        num(cp::jetStandoffPoolLimit(1e-3)));
  check(cp::jetStandoffPoolLimit(5e-3) == 30e-3,
        "pool limit: at D_n = 5 mm the gate is the absolute 30 mm (the observed value binds)",
        num(cp::jetStandoffPoolLimit(5e-3)));
  cryo::FloodedJetSpec dead = refSpec(2.0);
  dead.standoff = 25e-3;
  const JetChfResult rd = cp::jetChfMultiplier(dead, sat);
  check(!rd.applied, "pool limit: credit NOT applied at H = 25 mm with D_n = 1 mm", reasonsOf(rd));
  check(rd.multiplier == 1.0, "pool limit: multiplier is EXACTLY 1.0 (bit-equal to no-jet)",
        num(rd.multiplier));
  check(hasReason(rd, JetChfReason::StandoffPoolLimit), "pool limit: StandoffPoolLimit reason",
        reasonsOf(rd));
  check(cp::isJetChfHardDrop(JetChfReason::StandoffPoolLimit),
        "pool limit: classified as a HARD DROP");
  // The gate BITES: just inside it a real credit survives, so the drop above is the rule firing
  // rather than the correlation having quietly decayed to nothing on its own.
  cryo::FloodedJetSpec alive = refSpec(2.0);
  alive.standoff = 24.9e-3;
  const JetChfResult ra = cp::jetChfMultiplier(alive, sat);
  check(ra.applied && ra.multiplier > 1.15,
        "pool limit: a real credit still exists at H = 24.9 mm (the gate is doing the work)",
        num(ra.multiplier));
  // ...and the surviving credit is small, which is the whole point of the excess fade: a
  // velocity-only derate would hand out ~1.93 here.
  check(ra.multiplier < 1.30,
        "pool limit: the excess fade has the credit down to ~1.27 at the anchor condition",
        num(ra.multiplier));
  // A-7's dimensionless arm, on a nozzle where it CHANGES the answer: at D_n = 0.5 mm the gate
  // moves to 12.5 mm, so a 12.5 mm standoff that the old absolute-30 mm rule would have credited
  // is now correctly called pool boiling. Both sides pinned so the arm cannot be no-op'd.
  cryo::FloodedJetSpec fine = refSpec(2.0);
  fine.nozzleDiameter = 0.5e-3;
  fine.standoff = 12.4e-3;
  check(cp::jetChfMultiplier(fine, sat).applied,
        "pool limit: D_n 0.5 mm survives at H = 12.4 mm (just inside 25·D_n)");
  fine.standoff = 12.5e-3;
  const JetChfResult rfine = cp::jetChfMultiplier(fine, sat);
  check(!rfine.applied && hasReason(rfine, JetChfReason::StandoffPoolLimit),
        "pool limit: D_n 0.5 mm DROPS at H = 12.5 mm — the 25-diameter arm, not the 30 mm one",
        reasonsOf(rfine));
  check(12.5e-3 < cp::kJetStandoffPoolLimitM,
        "pool limit: ...and that drop is strictly inside the old absolute-only gate");
}

// --- 7. the cap is LOAD-BEARING -----------------------------------------------------------------
void capIsLoadBearing() {
  const JetChfSat sat = designSat();
  // The raw value is pinned so the test records how far the cap had to reach: a cap test whose
  // raw value never exceeds the cap is vacuous.
  const double raw = cp::jetChfRawMultiplier(5.0, 1e-3, 5e-3, 9, 225e-6, sat);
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

// --- 7b. THE FLOOR IS THE SECOND LOAD-BEARING CLAMP (review A-4) -----------------------------------
// At a coarse, slow array Eq. (9) predicts LESS than Zuber. The floor must hold the multiplier at
// exactly 1.0 with the credit still declared applied — a jet is never allowed to make the plate
// look worse than no jet at all — AND it must say so, exactly as the cap does.
//
// THE GEOMETRY IS STRICTLY IN-ENVELOPE, deliberately. The previous pin used pitch 40 mm, outside
// kJetPitchMax = 25.4 mm, which made the floor read as a pathological guard. It is not: over a
// strictly in-envelope sweep at this design pool state more than half the sampled geometries land
// here (see contractSweep's realized floored count), which is a LARGER share of the declared
// envelope than the cap covers.
void noPenaltyFloor() {
  cryo::FloodedJetSpec weakButLegal = refSpec(0.125);  // the fitted velocity FLOOR
  weakButLegal.nozzleDiameter = 0.40e-3;              // a database nozzle
  weakButLegal.pitch = 20e-3;                         // inside kJetPitchMax = 25.4 mm
  weakButLegal.standoff = 2e-3;                       // inside 6.2·D_n = 2.48 mm -> f_arr = 1
  weakButLegal.target = tilingTarget(9, 20e-3);       // its own 60 x 60 mm tiling footprint
  const JetChfResult r = cp::jetChfMultiplier(weakButLegal, designSat());
  // Every numeric band is satisfied: the ONLY reasons allowed alongside the floor are the two
  // standing ones (configuration transfer + this product's permanent density-ratio transfer).
  check(!hasReason(r, JetChfReason::PitchTransfer) &&
            !hasReason(r, JetChfReason::NozzleDiameterTransfer) &&
            !hasReason(r, JetChfReason::AreaRatioTransfer) &&
            !hasReason(r, JetChfReason::JetCountTransfer) &&
            !hasReason(r, JetChfReason::StandoffRatioTransfer) &&
            !hasReason(r, JetChfReason::CellConsistencyTransfer),
        "floor: the pin geometry is STRICTLY in-envelope (no numeric band warns)", reasonsOf(r));
  check(relOk(r.arrivalVelocity, cp::kJetVelocityFloor, REL),
        "floor: ...and it sits exactly at the fitted arrival-velocity floor", num(r.arrivalVelocity));
  check(relOk(r.rawMultiplier, REALIZED_FLOOR_RAW, REL),
        "floor: the raw correlation really is below 1 here (0.22559147852996736)",
        num(r.rawMultiplier));
  check(r.applied && r.multiplier == 1.0,
        "floor: floored to EXACTLY 1.0, credit still declared applied", num(r.multiplier));
  // The cap's machinery, mirrored — this is what A-4 asked for and what a bare clamp would fail.
  check(r.floored, "floor: the distinct `floored` flag is set (the claim is the floor, not the "
                   "correlation value)");
  check(hasReason(r, JetChfReason::Floored), "floor: Floored reason reported", reasonsOf(r));
  check(!cp::isJetChfHardDrop(JetChfReason::Floored),
        "floor: a floored credit is APPLIED, not dropped (the third state, not a hard drop)");
  // `floored` DISCRIMINATES rather than being always-on.
  const JetChfResult r1 = cp::jetChfMultiplier(refSpec(1.0), designSat());
  check(!r1.floored && !hasReason(r1, JetChfReason::Floored),
        "floor: clear on a healthy credit (flag discriminates)", num(r1.multiplier));
  // Cap and floor are mutually exclusive by construction.
  const JetChfResult rc = cp::jetChfMultiplier(refSpec(5.0), designSat());
  check(rc.capped && !rc.floored, "floor: never set together with capped");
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
  // U_n 0.4 m/s at H = 20 mm ⇒ f_arr = 0.31 ⇒ U_arr = 0.124 m/s, just under the 0.125 floor —
  // and H = 20 mm is strictly INSIDE the D_n-aware pool gate (25 mm at D_n = 1 mm, A-7), so this
  // pin exercises the arrival floor and not the gate above it.
  cryo::FloodedJetSpec faint = refSpec(0.4);
  faint.standoff = 20e-3;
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
  cryo::FloodedJetSpec justAlive = refSpec(0.41);
  justAlive.standoff = 20e-3;
  const JetChfResult ra = cp::jetChfMultiplier(justAlive, sat);
  check(ra.applied && relOk(ra.arrivalVelocity, 0.1271, 1e-12),
        "arrival floor: U_arr = 0.1271 m/s clears the floor", num(ra.arrivalVelocity));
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

  // No penalty: an override below 1 is floored, but it is still a user-declared jet — and the
  // floor reports itself here exactly as it does on the correlation path (A-4).
  cryo::FloodedJetSpec weak = refSpec(1.0);
  weak.chfMultiplier = 0.8;
  const JetChfResult rw = cp::jetChfMultiplier(weak, sat);
  check(rw.applied && rw.multiplier == 1.0,
        "escape hatch: sub-unity override floored to 1.0 (no penalty), still applied",
        num(rw.multiplier));
  check(rw.floored && hasReason(rw, JetChfReason::Floored),
        "escape hatch: a floored override reports BOTH Override and Floored", reasonsOf(rw));
  check(rw.rawMultiplier == 0,
        "escape hatch: the floored override still never evaluated the correlation",
        num(rw.rawMultiplier));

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

// --- 11b. E12γ (R1): the FROM-CYCLE drive, and the plate module's backstop against it -------------
// The plate lib never learns what a cycle is. Its ONE new piece of knowledge is that `fromCycle` is
// a drive it cannot resolve, so a spec still carrying it was not successfully resolved — and the
// honest answer is to withdraw the credit and SAY WHY, not to invent a flow.
void fromCycleBackstop() {
  const JetChfSat sat = designSat();

  // (a) THE BACKSTOP. fromCycle alone, reaching the plate module unresolved.
  cryo::FloodedJetSpec cyc = refSpec(1.0);
  cyc.nozzleVelocity.reset();
  cyc.fromCycle = true;
  const JetChfResult r = cp::jetChfMultiplier(cyc, sat);
  check(!r.applied, "fromCycle: unresolved ⇒ credit WITHDRAWN (applied false)", reasonsOf(r));
  check(r.multiplier == 1.0,
        "fromCycle: multiplier EXACTLY 1.0 — bit-equal to the no-jet ceiling", num(r.multiplier));
  check(hasReason(r, JetChfReason::FromCycleUnresolved),
        "fromCycle: reason is fromCycleUnresolved, not the generic specInvalid", reasonsOf(r));
  check(!hasReason(r, JetChfReason::SpecInvalid),
        "fromCycle: specInvalid is NOT also reported (one answer, the specific one)", reasonsOf(r));
  check(cp::isJetChfHardDrop(JetChfReason::FromCycleUnresolved),
        "fromCycle: classified HARD-DROP, not transfer-warn");
  check(std::string(cp::toString(JetChfReason::FromCycleUnresolved)) == "fromCycleUnresolved",
        "fromCycle: the machine-readable spelling the JET_CHF_DROPPED warning quotes",
        cp::toString(JetChfReason::FromCycleUnresolved));
  // The unresolved drive reports NO velocity — there was none to report.
  check(r.nozzleVelocity == 0.0 && r.arrivalVelocity == 0.0 && r.rawMultiplier == 0.0,
        "fromCycle: no velocity or correlation value is invented", num(r.nozzleVelocity));

  // (b) TWO DRIVES is a DIFFERENT failure and gets a different answer. `fromCycle` alongside an
  // authored drive is ambiguous — nothing anywhere says which wins — so it is plain specInvalid,
  // and reporting fromCycleUnresolved there would send the user hunting for a missing cycle when
  // the actual defect is in the spec they wrote.
  cryo::FloodedJetSpec cycAndVel = refSpec(1.0);  // nozzleVelocity still set
  cycAndVel.fromCycle = true;
  const JetChfResult rv = cp::jetChfMultiplier(cycAndVel, sat);
  check(!rv.applied && hasReason(rv, JetChfReason::SpecInvalid) &&
            !hasReason(rv, JetChfReason::FromCycleUnresolved),
        "fromCycle+velocity: two drives ⇒ specInvalid (the velocity does NOT silently win)",
        reasonsOf(rv));
  cryo::FloodedJetSpec cycAndFlow = refSpec(1.0);
  cycAndFlow.nozzleVelocity.reset();
  cycAndFlow.volumetricFlow = 1e-5;
  cycAndFlow.fromCycle = true;
  const JetChfResult rf = cp::jetChfMultiplier(cycAndFlow, sat);
  check(!rf.applied && hasReason(rf, JetChfReason::SpecInvalid) &&
            !hasReason(rf, JetChfReason::FromCycleUnresolved),
        "fromCycle+flow: two drives ⇒ specInvalid (the flow does NOT silently win)",
        reasonsOf(rf));

  // (c) R3 COMPOSITION, stated as a counterfactual on the SAME spec. Once the coupled layer has
  // rewritten the drive, what remains is the ORDINARY flow-driven path — no new envelope
  // machinery, no new constant, and the realized multiplier is the suite's own anchor value to
  // 1e-12. This is the pin that would fail if resolution were given a private evaluation path.
  const double area = 0.25 * 3.14159265358979323846 * 1e-3 * 1e-3;
  cryo::FloodedJetSpec resolved = cyc;  // the same authored array
  resolved.fromCycle = false;           // …as the coupled layer leaves it
  resolved.volumetricFlow = 9.0 * area * 1.0;
  const JetChfResult rr = cp::jetChfMultiplier(resolved, sat);
  check(rr.applied && relOk(rr.multiplier, REALIZED_REF_U1, REL),
        "fromCycle: the RESOLVED spec takes the ordinary flow path to the anchor 2.8674834655182933",
        num(rr.multiplier));
  check(relOk(rr.nozzleVelocity, 1.0, REL),
        "fromCycle: the resolved flow reads back as U_n = 1.0 m/s", num(rr.nozzleVelocity));

  // (d) circulationRatio is INERT ON EVERY EVALUATED PATH. It is a resolution input, consumed
  // entirely by the coupled layer, and the plate lib must not develop an opinion about it where
  // an answer is being COMPUTED. Setting it on an otherwise-ordinary velocity-driven spec must
  // not move one bit — including a value E12δ's classifier calls out of contract, which is the
  // pin that fails if (f)'s reason logic ever leaks into the applied path.
  cryo::FloodedJetSpec withCr = refSpec(1.0);
  withCr.circulationRatio = 4.0;
  const JetChfResult rc = cp::jetChfMultiplier(withCr, sat);
  check(rc.applied && rc.multiplier == cp::jetChfMultiplier(refSpec(1.0), sat).multiplier,
        "fromCycle: circulationRatio is inert in the plate module (bit-identical multiplier)",
        num(rc.multiplier));
  cryo::FloodedJetSpec withBadCr = refSpec(1.0);
  withBadCr.circulationRatio = 99.0;
  const JetChfResult rbc = cp::jetChfMultiplier(withBadCr, sat);
  check(rbc.applied && rbc.multiplier == cp::jetChfMultiplier(refSpec(1.0), sat).multiplier &&
            !hasReason(rbc, JetChfReason::CirculationRatioOutOfRange),
        "e12d #60 AC-3: an out-of-contract CR on an AUTHORED drive is still inert — the new "
        "reason is confined to the unresolved-from-cycle refusal path",
        reasonsOf(rbc));

  // (e) PRECEDENCE, unchanged: the labeled escape hatch bypasses the correlation, and the drive is
  // the correlation's input — so an override still wins over an unresolved from-cycle drive. The
  // user asked for a specific multiplier and no flow is needed to honour it. Recorded as a pin
  // rather than left implicit, because it is the one place `fromCycle` does NOT drop.
  cryo::FloodedJetSpec cycOverride = cyc;
  cycOverride.chfMultiplier = 2.5;
  const JetChfResult ro = cp::jetChfMultiplier(cycOverride, sat);
  check(ro.applied && ro.multiplier == 2.5 && hasReason(ro, JetChfReason::Override) &&
            !hasReason(ro, JetChfReason::FromCycleUnresolved),
        "fromCycle: the labeled escape hatch outranks the unresolved drive (2.50x applied)",
        num(ro.multiplier));

  // The override bypasses correlation VALUES, not the from-cycle drive's structural contract.
  // The coupled resolver leaves these malformed specs authored for this classifier to reject;
  // neither ambiguity nor an invalid public-API CR may be laundered into an applied override.
  cryo::FloodedJetSpec ambiguousOverride = cycOverride;
  ambiguousOverride.nozzleVelocity = 1.0;
  ambiguousOverride.circulationRatio = 99.0;
  const JetChfResult rao = cp::jetChfMultiplier(ambiguousOverride, sat);
  check(!rao.applied && rao.multiplier == 1.0 &&
            rao.reasons == std::vector<JetChfReason>{JetChfReason::SpecInvalid},
        "fromCycle: override cannot launder an ambiguous drive", reasonsOf(rao));
  cryo::FloodedJetSpec invalidCrOverride = cycOverride;
  invalidCrOverride.circulationRatio = 99.0;
  const JetChfResult rco = cp::jetChfMultiplier(invalidCrOverride, sat);
  check(!rco.applied && rco.multiplier == 1.0 &&
            rco.reasons ==
                std::vector<JetChfReason>{JetChfReason::CirculationRatioOutOfRange},
        "fromCycle: override cannot launder an out-of-contract circulation ratio", reasonsOf(rco));

  // (f) E12δ (#60 AC-3) THE REFUSAL SAYS WHICH REFUSAL IT WAS.
  //
  // Before this, a user who authored CR = 12 and a user whose cycle simply had no readable
  // evaporator-inlet quality received the IDENTICAL sentence — "the drive was not resolved" —
  // so the reason pointed at the wrong cause for one of them. The classifier now separates the
  // one cause that is fully diagnosable from the spec alone (an out-of-contract CR, which every
  // resolver refuses by construction and no cycle state can rescue) from the umbrella.
  //
  // The sweep is the issue's own four classes on ONE otherwise-identical spec, so the CR is the
  // only thing that varies: BELOW the minimum, AT both closed endpoints, ABOVE the maximum, and
  // NON-FINITE. Both directions are pinned — the umbrella must keep its cases, or "name the CR"
  // would have been implemented as "rename the umbrella".
  struct CrCase {
    const char* what;
    std::optional<double> cr;
    bool named;  // true ⇒ CirculationRatioOutOfRange, false ⇒ the FromCycleUnresolved umbrella
  };
  const CrCase crCases[] = {
      {"absent (⇒ the 1.0 floor)", std::nullopt, false},
      {"at the closed minimum 1.0", 1.0, false},
      {"mid-range 5.0", 5.0, false},
      {"at the closed maximum 10.0", 10.0, false},
      {"just below the minimum (0.999)", 0.999, true},
      {"just above the maximum (10.0001)", 10.0001, true},
      {"zero", 0.0, true},
      {"negative", -1.0, true},
      {"NaN", std::numeric_limits<double>::quiet_NaN(), true},
      {"+infinity", std::numeric_limits<double>::infinity(), true},
      {"-infinity", -std::numeric_limits<double>::infinity(), true},
  };
  for (const CrCase& c : crCases) {
    cryo::FloodedJetSpec s = refSpec(1.0);
    s.nozzleVelocity.reset();
    s.fromCycle = true;
    s.circulationRatio = c.cr;
    const JetChfResult rcr = cp::jetChfMultiplier(s, sat);
    check(!rcr.applied && rcr.multiplier == 1.0,
          std::string("e12d #60 AC-3: the credit is withdrawn either way: ") + c.what,
          reasonsOf(rcr));
    check(hasReason(rcr, JetChfReason::CirculationRatioOutOfRange) == c.named,
          std::string("e12d #60 AC-3: circulationRatioOutOfRange iff the CR is out of contract: ") +
              c.what,
          reasonsOf(rcr));
    check(hasReason(rcr, JetChfReason::FromCycleUnresolved) == !c.named,
          std::string("e12d #60 AC-3: the fromCycleUnresolved umbrella keeps its OTHER causes: ") +
              c.what,
          reasonsOf(rcr));
    check(!hasReason(rcr, JetChfReason::SpecInvalid),
          std::string("e12d #60 AC-3: never the generic specInvalid: ") + c.what, reasonsOf(rcr));
  }

  // …and the two registry rows the new reason has to occupy, exactly as FromCycleUnresolved does.
  check(cp::isJetChfHardDrop(JetChfReason::CirculationRatioOutOfRange),
        "e12d #60 AC-3: classified HARD-DROP, not transfer-warn");
  check(std::string(cp::toString(JetChfReason::CirculationRatioOutOfRange)) ==
            "circulationRatioOutOfRange",
        "e12d #60 AC-3: the machine-readable spelling the JET_CHF_DROPPED warning quotes",
        cp::toString(JetChfReason::CirculationRatioOutOfRange));

  // AMBIGUITY STILL OUTRANKS IT: two drives is a spec error the user can see in their own spec,
  // and it is reported as one even when the CR is also out of contract. The new reason is a
  // refinement of the from-cycle-ALONE refusal, not a new top-level classifier.
  cryo::FloodedJetSpec ambiguous = refSpec(1.0);  // nozzleVelocity still set
  ambiguous.fromCycle = true;
  ambiguous.circulationRatio = 99.0;
  const JetChfResult ramb = cp::jetChfMultiplier(ambiguous, sat);
  check(!ramb.applied && hasReason(ramb, JetChfReason::SpecInvalid) &&
            !hasReason(ramb, JetChfReason::CirculationRatioOutOfRange),
        "e12d #60 AC-3: an AMBIGUOUS drive stays specInvalid even with an out-of-contract CR",
        reasonsOf(ramb));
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
  // EVERY spec below carries its own tiling footprint (A-2): a transfer-warn case must exercise
  // the band it names, not trip the span hard-drop on the way in.
  {  // nozzle outside the fitted set (0.40-2.06 mm)
    cryo::FloodedJetSpec s = refSpec(1.0);
    s.nozzleDiameter = 3e-3;
    s.pitch = 12e-3;
    s.standoff = 12e-3;
    s.target = tilingTarget(9, 12e-3);
    cases.push_back({"nozzle diameter", s, sat, JetChfReason::NozzleDiameterTransfer});
  }
  {  // jet-cell side below the fitted range (1.41-25.4 mm)
    cryo::FloodedJetSpec s = refSpec(1.0);
    s.nozzleDiameter = 0.4e-3;
    s.pitch = 1.2e-3;
    s.target = tilingTarget(9, 1.2e-3);
    cases.push_back({"pitch", s, sat, JetChfReason::PitchTransfer});
  }
  {  // area ratio above the fitted ceiling (0.186)
    cryo::FloodedJetSpec s = refSpec(1.0);
    s.pitch = 2e-3;
    s.target = tilingTarget(9, 2e-3);
    cases.push_back({"area ratio", s, sat, JetChfReason::AreaRatioTransfer});
  }
  {  // jet count past the fitted 36
    cryo::FloodedJetSpec s = refSpec(1.0);
    s.jets = 100;
    s.target = tilingTarget(100, 5e-3);
    cases.push_back({"jet count", s, sat, JetChfReason::JetCountTransfer});
  }
  {  // in-database geometry but the product's density ratio
    cryo::FloodedJetSpec s = refSpec(2.0);
    s.nozzleDiameter = 0.79e-3;
    s.pitch = 8.47e-3;
    s.standoff = 4.724e-3;
    s.target = tilingTarget(9, 8.47e-3);
    cases.push_back({"density ratio", s, sat, JetChfReason::DensityRatioTransfer});
  }
  {  // A-2(iii): the array fits but its cells and the credited surface disagree in area
    cryo::FloodedJetSpec s = refSpec(1.0);
    s.target = cryo::FloodedJetTarget{0, 0, 15e-3, 28e-3};
    cases.push_back({"cell consistency", s, sat, JetChfReason::CellConsistencyTransfer});
  }
  {  // A-1: the standing configuration transfer, in the same class-membership loop as the rest
    cases.push_back({"configuration", refSpec(1.0), sat, JetChfReason::ConfigurationTransfer});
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

void structuralJetCountContract() {
  static_assert(cryo::FLOODED_JET_COUNT_MAX == 2'147'483'647);
  const JetChfSat sat = designSat();
  for (int jets : {0, -1}) {
    cryo::FloodedJetSpec spec = refSpec(1.0);
    spec.jets = jets;
    spec.chfMultiplier = 2.0;
    const JetChfResult r = cp::jetChfMultiplier(spec, sat);
    check(!r.applied && r.multiplier == 1.0 && hasReason(r, JetChfReason::SpecInvalid),
          "jet-count contract: a non-positive override is rejected structurally", reasonsOf(r));
  }
  for (int jets : {1, cryo::FLOODED_JET_COUNT_MAX}) {
    cryo::FloodedJetSpec spec = refSpec(1.0);
    spec.jets = jets;
    spec.chfMultiplier = 2.0;
    const JetChfResult r = cp::jetChfMultiplier(spec, sat);
    check(r.applied && r.multiplier == 2.0 && hasReason(r, JetChfReason::Override),
          "jet-count contract: inclusive native boundaries remain valid", reasonsOf(r));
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
  {  // A-2(ii): the array cannot be laid out inside the surface the credit is stamped on
    cryo::FloodedJetSpec s = refSpec(1.0);
    s.target = cryo::FloodedJetTarget{0, 0, 6e-3, 6e-3};  // outer-bore envelope is 11 mm
    cases.push_back({"footprint span", s, sat, JetChfReason::FootprintSpan});
  }
  {  // E12ε F1: overlapping bores. Inside this table so the hard-drop CONTRACT (exactly 1.0,
     // applied false, classified hard-drop) is asserted for the new reason too, not just its
     // boundary. 6 mm on a 5 mm pitch, on a footprint wide enough that A_r stays < 1.
    cryo::FloodedJetSpec s = refSpec(1.0);
    s.nozzleDiameter = 6e-3;
    s.target = cryo::FloodedJetTarget{0, 0, 60e-3, 60e-3};
    cases.push_back({"nozzle overlap", s, sat, JetChfReason::NozzleOverlap});
  }
  {  // E12ε F3: an unindexable footprint rect.
    cryo::FloodedJetSpec s = refSpec(1.0);
    s.target = cryo::FloodedJetTarget{0, 0, 1e17, 15e-3};
    cases.push_back({"unindexable target rect", s, sat, JetChfReason::TargetRange});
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

// --- 13b. E12e finding 1: OVERLAPPING NOZZLES ARE PHYSICALLY IMPOSSIBLE -------------------------
// D_n > pitch means adjacent nozzle bores intersect: the "array" does not exist as hardware, so
// Eq. (9) would be evaluated on a geometry no rig can be built to. The gate is a HARD DROP, and
// its boundary is EQUALITY-INCLUSIVE: D_n == pitch is tangent bores, which IS buildable and stays
// ALLOWED. The pair below is the boundary, tested at the tightest resolution f64 has — the pitch
// itself, and the next representable double above it.
//
// NOTE the gate this does NOT duplicate: the pre-existing `geometryDegenerate` (√2·L_c − D_n ≤ 0)
// only bites at D_n ≥ √2·pitch. The whole band pitch < D_n < √2·pitch — a 41 % window of
// physically impossible arrays — evaluated and published an applied credit before this gate.
void nozzleOverlapBoundary() {
  const JetChfSat sat = designSat();
  const double pitch = 5e-3;

  // (a) EQUALITY — tangent bores, buildable, ALLOWED.
  cryo::FloodedJetSpec tangent = refSpec(1.0);
  tangent.pitch = pitch;
  tangent.nozzleDiameter = pitch;  // D == pitch exactly
  const JetChfResult rT = cp::jetChfMultiplier(tangent, sat);
  check(rT.applied, "nozzle overlap: D == pitch (tangent bores) is ALLOWED", reasonsOf(rT));
  check(rT.multiplier > 1.0, "nozzle overlap: the tangent case still earns a real credit",
        num(rT.multiplier));

  // (b) pitch + 1 ulp — the bores now intersect, by the smallest amount f64 can express.
  cryo::FloodedJetSpec overlap = refSpec(1.0);
  overlap.pitch = pitch;
  overlap.nozzleDiameter = std::nextafter(pitch, std::numeric_limits<double>::infinity());
  check(overlap.nozzleDiameter > pitch,
        "nozzle overlap: the +ulp probe really is above the pitch");
  const JetChfResult rO = cp::jetChfMultiplier(overlap, sat);
  check(!rO.applied, "nozzle overlap: D == pitch + 1 ulp is DROPPED", reasonsOf(rO));
  check(rO.multiplier == 1.0, "nozzle overlap: the dropped credit returns EXACTLY 1.0",
        num(rO.multiplier));

  // (c) mid-band: the case the old code published a credit for. 6 mm bores on a 5 mm pitch is
  // 1.2x overlap, still short of the √2 degeneracy the old gate caught.
  cryo::FloodedJetSpec mid = refSpec(1.0);
  mid.pitch = pitch;
  mid.nozzleDiameter = 6e-3;
  mid.target = cryo::FloodedJetTarget{0, 0, 60e-3, 60e-3};  // keep A_r < 1 so ONLY overlap bites
  const JetChfResult rM = cp::jetChfMultiplier(mid, sat);
  check(std::sqrt(2.0) * mid.pitch - mid.nozzleDiameter > 0,
        "nozzle overlap: the mid-band probe passes the OLD charLength gate (so it is new coverage)");
  check(!rM.applied, "nozzle overlap: 6 mm bores on a 5 mm pitch are DROPPED", reasonsOf(rM));

  // (d) A singleton has no adjacent bore, so pitch cannot create an overlap. The diameter still
  // fits the authored target and all other correlation gates remain authoritative.
  cryo::FloodedJetSpec single = refSpec(1.0);
  single.jets = 1;
  single.pitch = 1e-3;
  single.nozzleDiameter = 1.2e-3;
  single.standoff = 1e-3;
  single.target = cryo::FloodedJetTarget{0, 0, 2e-3, 2e-3};
  const JetChfResult rS = cp::jetChfMultiplier(single, sat);
  check(rS.applied, "nozzle overlap: a singleton is not rejected by its unused pitch", reasonsOf(rS));
  check(!hasReason(rS, JetChfReason::NozzleOverlap),
        "nozzle overlap: singleton carries no overlap reason", reasonsOf(rS));
}

// --- 13c. E12e finding 3: EXTREME-BUT-FINITE FOOTPRINT RECT -------------------------------------
// The target rect's FAR EDGES (x+w, y+d) are what the footprint stamper divides by dx and casts to
// int64. `isfinite(x) && isfinite(w) && w > 0` does not bound that quotient: a finite 1e17 m width
// on a 1 mm grid produces 1e20, which is not representable as an int64_t, and the C++ conversion
// is UNDEFINED BEHAVIOUR — not a clamp, not a saturation, not a wrap. The honest answer for a rect
// no grid can hold is a hard drop at the resolver, so the stamper is never reached with it.
void extremeFootprintRect() {
  const JetChfSat sat = designSat();
  struct Case {
    const char* what;
    cryo::FloodedJetTarget target;
  };
  const std::vector<Case> cases = {
      {"width overflows the grid index", cryo::FloodedJetTarget{0.0, 0.0, 1e17, 15e-3}},
      {"depth overflows the grid index", cryo::FloodedJetTarget{0.0, 0.0, 15e-3, 1e17}},
      {"origin alone overflows", cryo::FloodedJetTarget{1e17, 1e17, 15e-3, 15e-3}},
      {"x + w overflows to non-finite",
       cryo::FloodedJetTarget{1.5e308, 0.0, 1.5e308, 15e-3}},
  };
  for (const Case& c : cases) {
    cryo::FloodedJetSpec s = refSpec(1.0);
    s.target = c.target;
    const JetChfResult r = cp::jetChfMultiplier(s, sat);
    const std::string tag = std::string("extreme rect [") + c.what + "]";
    check(!r.applied, tag + ": credit withdrawn rather than stamped through a UB cast",
          reasonsOf(r));
    check(r.multiplier == 1.0, tag + ": multiplier EXACTLY 1.0", num(r.multiplier));
    check(hasReason(r, JetChfReason::TargetRange), tag + ": reason targetRange", reasonsOf(r));
  }
  // The labeled escape hatch does not buy a pass either: the footprint contract is structural.
  cryo::FloodedJetSpec ov = refSpec(1.0);
  ov.target = cryo::FloodedJetTarget{0.0, 0.0, 1e17, 15e-3};
  ov.chfMultiplier = 2.0;
  const JetChfResult rOv = cp::jetChfMultiplier(ov, sat);
  check(!rOv.applied && hasReason(rOv, JetChfReason::TargetRange),
        "extreme rect: an override cannot bypass the far-edge bound", reasonsOf(rOv));
  // And the rect that is merely LARGE but still indexable is untouched — this gate bounds the
  // representable range, it does not invent a size policy.
  cryo::FloodedJetSpec big = refSpec(1.0);
  big.target = cryo::FloodedJetTarget{0.0, 0.0, 1.0, 1.0};  // a 1 m x 1 m rect: 1000 cells at 1 mm
  const JetChfResult rBig = cp::jetChfMultiplier(big, sat);
  check(rBig.applied, "extreme rect: a merely LARGE (1 m) rect still evaluates", reasonsOf(rBig));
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
  int capped = 0;
  int floored = 0;
  int total = 0;
  for (double v : velocities)
    for (double d : diameters)
      for (double p : pitches)
        for (double h : standoffs) {
          cryo::FloodedJetSpec s = refSpec(v);
          s.nozzleDiameter = d;
          s.pitch = p;
          s.standoff = h;
          const JetChfResult r = cp::jetChfMultiplier(s, sat);
          total++;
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
          if (r.floored && r.multiplier != 1.0) {
            check(false, "contract sweep: floored flag without the floored value",
                  num(r.multiplier));
            return;
          }
          if (r.capped && r.floored) {
            check(false, "contract sweep: capped and floored at once", reasonsOf(r));
            return;
          }
          if (r.applied) applied++;
          else dropped++;
          if (r.capped) capped++;
          if (r.floored) floored++;
        }
  // REALIZED COUNTS, not a `check(true, ...)` (review C-7). The old line reported a pass it could
  // never fail — in a house whose recurring disease is unfailable gates, that is ledger noise. The
  // in-loop check(false, ...) guards above are the real invariant coverage; these four numbers pin
  // the SHAPE of the grid the invariants were checked on, so a change that silently stops
  // exercising an arm (all-dropped, no cap, no floor) turns this red instead of staying green.
  check(total == 1890, "contract sweep: 1890 realized grid points", num(total));
  check(applied == 200 && dropped == 1690,
        "contract sweep: realized applied/dropped split 200/1690", num(applied) + "/" +
                                                                       num(dropped));
  check(capped == 136, "contract sweep: the cap bound at 136 of them", num(capped));
  check(floored == 18, "contract sweep: the floor bound at 18 of them", num(floored));
}

// --- 15. determinism -------------------------------------------------------------------------------
void determinism() {
  const JetChfResult a = cp::jetChfMultiplier(refSpec(1.0), designSat());
  const JetChfResult b = cp::jetChfMultiplier(refSpec(1.0), designSat());
  check(a.multiplier == b.multiplier && a.applied == b.applied && a.capped == b.capped &&
            a.floored == b.floored &&
            a.arrivalVelocity == b.arrivalVelocity && a.rawMultiplier == b.rawMultiplier &&
            a.reasons.size() == b.reasons.size(),
        "determinism: two evaluations are bit-identical");
}

}  // namespace

int main() {
  anchorValue();
  configurationTransferIsStanding();
  arrayShapeRule();
  footprintWellPosedness();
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
  fromCycleBackstop();
  transferWarnClass();
  structuralJetCountContract();
  hardDropClass();
  nozzleOverlapBoundary();
  extremeFootprintRect();
  contractSweep();
  determinism();
  return exitCode();
}
