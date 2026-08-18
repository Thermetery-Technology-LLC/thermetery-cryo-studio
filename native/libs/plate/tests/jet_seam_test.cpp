// ============================================================================================
// jet_seam_test.cpp (labels cpu;plate) — E12 seam gate: the jet-impingement effective-CHF
// multiplier applied FACE-LOCALLY inside the jet footprint at exactly one place in the flooded
// post-solve peak walk (flooded.cpp), driven end-to-end through simulatePlate.
//
// What this file exists to pin, beyond "a number changed":
//   * FOOTPRINT EQUIVALENCE — classifyJetFootprint stamps EXACTLY the columns findLoadedCells
//     stamps for the same rect, compared against the real conduction function rather than
//     against a re-derivation of its arithmetic.
//   * FACE LOCALITY — a footprint that misses the peak face leaves chfRatio BIT-IDENTICAL.
//   * COOPER UNTOUCHED (D-E12-2) — an APPLIED jet leaves the whole temperature field and Tmax
//     bit-identical; only the ceiling moves. This is the pin that would catch a multiplier that
//     leaked into the Robin build or the Picard closure.
//   * DROP SEMANTICS — a hard-dropped credit is bit-identical to no jet at all, everywhere.
//   * chfEvaluable COMPOSITION (D-V4-8) — an unenforceable Zuber bound stays unenforceable and
//     takes the jet credit down with it, rather than scaling a bogus number.
//   * The exact ratio arithmetic — chfRatio scales by 1/M when the peak is inside the footprint.
//
// Doctrine: realized-value pins, mutation-verified. The synthetic TESTFLUID pool (the same one
// flooded_test and solvefor_test use; rhoF 1200, rhoG 10, hfg 2e5, sigma 0.01, Zuber
// 272336.1436905426 W/m2) makes every number here reproducible by hand.
// ============================================================================================
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <set>
#include <string>
#include <vector>

#include "cryo/plate/channels/jetChf.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "faces.hpp"    // conduction private src: findLoadedCells / GridView / LoadRect
#include "flooded.hpp"  // classifyJetFootprint + the jet warning factories
#include "golden.hpp"

namespace cp = cryo::plate;
namespace cc = cryo::conduction;
using cryo::PlateSimInput;
using cryo::PlateSimResult;
using cryo::SimWarning;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

constexpr double TSAT = 250;
constexpr double POOL_P = 3e5;
/// Realized: the jet multiplier for the reference array on the TESTFLUID pool at U_n = 1 m/s
/// (D_n 1 mm, pitch 5 mm, N 9, H 4 mm ⇒ f_arr = 1, no cap).
constexpr double M_AT_1MS = 2.4960946942231366;
/// Same array at 2 m/s: the raw correlation gives 3.4003250524289594 and the cap binds.
constexpr double M_RAW_AT_2MS = 3.4003250524289594;

cryo::SatTable syntheticTable() {
  const int n = 16;
  cryo::SatTable t;
  t.fluid = "TESTFLUID";
  t.Pcrit = 4e6;
  t.Tcrit = 374;
  t.molarMass = 0.102;
  t.P.resize(n);
  const double pLo = 5e4;
  const double pHi = 5e5;
  for (int i = 0; i < n; ++i)
    t.P[static_cast<std::size_t>(i)] =
        std::exp(std::log(pLo) + ((std::log(pHi) - std::log(pLo)) * i) / (n - 1));
  const auto c = [n](double v) { return std::vector<double>(static_cast<std::size_t>(n), v); };
  t.Tbubble = c(TSAT);
  t.Tdew = c(TSAT);
  t.hF = c(200000);
  t.hG = c(400000);
  t.rhoF = c(1200);
  t.rhoG = c(10);
  t.muF = c(2e-4);
  t.muG = c(1e-5);
  t.kF = c(0.09);
  t.kG = c(0.012);
  t.cpF = c(1400);
  t.cpG = c(900);
  t.sigma = c(0.01);
  return t;
}

/// The flooded_test / solvefor_test box: a 10x10 mm die centred on a 20x20x10 mm block,
/// submerged to half depth.
PlateSimInput boxInput() {
  PlateSimInput in;
  in.mesh = cp::makeBoxMesh({0, 0, 0}, {0.02, 0.02, 0.01});
  in.voxelSize = 1e-3;
  in.material = {"copper", 390};
  in.hCoolant = 0;
  in.Tcoolant = std::numeric_limits<double>::quiet_NaN();
  in.wettedMode = cryo::WettedMode::FloodedPool;
  in.floodLevel = 0.5;
  in.floodVaporH = 40;
  in.flooded = cryo::FloodedPoolSpec{"TESTFLUID", POOL_P, std::nullopt};
  cryo::HeatSourceRect r;
  r.x = 0.005;
  r.y = 0.005;
  r.w = 0.01;
  r.d = 0.01;
  r.power = 60;
  r.label = "die";
  in.load.sources.push_back(r);
  return in;
}

/// The reference in-envelope array (only the pool's density ratio is off-database, which is a
/// transfer warning, not a drop), aimed at `target`.
cryo::FloodedJetSpec jetSpec(double un, cryo::FloodedJetTarget target) {
  cryo::FloodedJetSpec j;
  j.jets = 9;
  j.nozzleDiameter = 1e-3;
  j.nozzleVelocity = un;
  j.pitch = 5e-3;
  j.standoff = 4e-3;
  j.target = target;
  return j;
}

/// The whole plate footprint / a 4x4 mm corner far from the die.
const cryo::FloodedJetTarget kWholePlate{0.0, 0.0, 0.02, 0.02};
const cryo::FloodedJetTarget kCorner{0.0, 0.0, 0.004, 0.004};
const cryo::FloodedJetTarget kDieRect{0.005, 0.005, 0.010, 0.010};

bool hasCode(const PlateSimResult& r, const std::string& code) {
  for (const SimWarning& w : r.warnings)
    if (w.code == code) return true;
  return false;
}

std::string messageOf(const PlateSimResult& r, const std::string& code) {
  for (const SimWarning& w : r.warnings)
    if (w.code == code) return w.message;
  return "(absent)";
}

bool fieldsEqual(const PlateSimResult& a, const PlateSimResult& b) {
  return a.T.size() == b.T.size() &&
         (a.T.empty() || std::memcmp(a.T.data(), b.T.data(), a.T.size() * sizeof(float)) == 0);
}

double ratioOf(const PlateSimResult& r) {
  return r.solveForFloodedChf.has_value() ? r.solveForFloodedChf->ratio
                                          : std::numeric_limits<double>::quiet_NaN();
}
bool bitEq(double a, double b) { return std::memcmp(&a, &b, sizeof(double)) == 0; }
bool relOk(double a, double e, double rel) {
  return std::isfinite(a) && std::isfinite(e) &&
         std::abs(a - e) / std::max(std::abs(e), 1e-300) <= rel;
}
std::string num(double v) { return std::to_string(v); }

// --- 1. footprint stamping equals the heat-source stamping ---------------------------------------
// The claim in flooded.hpp is that "aim the jet at the die's rect" covers exactly the columns
// that die loads. It is checked against the REAL findLoadedCells, not a re-derivation of its
// arithmetic — a copied-but-drifted formula would pass the latter and fail this.
void footprintMatchesLoadStamping() {
  const int64_t nx = 8, ny = 8, nz = 3;
  const double dx = 1e-3;
  const std::vector<uint8_t> solid(static_cast<std::size_t>(nx * ny * nz), 1);
  cc::GridView grid;
  grid.nx = nx;
  grid.ny = ny;
  grid.nz = nz;
  grid.dx = dx;
  grid.solid = &solid;

  // A synthetic face list covering every cell, so the mask has to discriminate by column alone.
  std::vector<int64_t> wetted;
  for (int64_t c = 0; c < nx * ny * nz; ++c) wetted.push_back(c);

  struct Rect {
    const char* what;
    double x, y, w, d;
    std::size_t expectedColumns;
  };
  const Rect rects[] = {
      {"die-shaped 3x3 columns", 0.002, 0.002, 0.003, 0.003, 9},
      {"single column", 0.002, 0.002, 0.001, 0.001, 1},
      {"whole grid", 0.0, 0.0, 0.008, 0.008, 64},
      // Corners landing EXACTLY on cell centres (x/dx - 0.5 integral) — the only shape where the
      // eps-inclusive rule differs from an eps-exclusive one, on BOTH edges at once. Without this
      // case an inclusive/exclusive drift is invisible (mutation-verified).
      {"cell-centre-aligned corners", 0.0025, 0.0025, 0.003, 0.003, 16},
      {"off-grid", 0.020, 0.020, 0.002, 0.002, 0},
  };
  for (const Rect& r : rects) {
    const std::vector<uint8_t> mask = cp::classifyJetFootprint(
        nx, ny, dx, wetted, cryo::FloodedJetTarget{r.x, r.y, r.w, r.d});
    const std::vector<int64_t> loaded = cc::findLoadedCells(grid, cc::LoadRect{r.x, r.y, r.w, r.d});
    std::set<int64_t> maskCols;
    for (std::size_t f = 0; f < wetted.size(); ++f)
      if (mask[f] == 1) maskCols.insert(wetted[f] % (nx * ny));
    std::set<int64_t> loadCols;
    for (int64_t c : loaded) loadCols.insert(c % (nx * ny));
    const std::string tag = std::string("footprint [") + r.what + "]";
    check(maskCols == loadCols, tag + ": stamps exactly the findLoadedCells columns",
          num(static_cast<double>(maskCols.size())) + " vs " +
              num(static_cast<double>(loadCols.size())));
    check(maskCols.size() == r.expectedColumns, tag + ": realized column count",
          num(static_cast<double>(maskCols.size())));
    // Every LAYER of a member column is stamped — the mask is purely lateral (submergence is
    // classifySubmerged's job, and the two masks compose at the seam).
    std::size_t stamped = 0;
    for (std::size_t f = 0; f < wetted.size(); ++f) stamped += mask[f];
    check(stamped == r.expectedColumns * static_cast<std::size_t>(nz),
          tag + ": stamped every layer of each member column (mask is lateral)",
          num(static_cast<double>(stamped)));
  }
}

// --- 2. the seam scales chfRatio by exactly 1/M, and touches nothing else -----------------------
void seamScalesTheCeiling() {
  const cryo::SatTable table = syntheticTable();
  const PlateSimResult base = cp::simulatePlate(boxInput(), table);
  check(base.ok, "seam: base solve ok", base.error.value_or(""));
  check(base.solveForFloodedChf.has_value() && base.solveForFloodedChf->evaluable,
        "seam: base CHF is evaluable");
  check(!base.solveForFloodedChf->jetApplied, "seam: base run has no jet credit");
  check(base.solveForFloodedChf->jetMultiplier == 1.0,
        "seam: base run's jet multiplier is exactly 1", num(base.solveForFloodedChf->jetMultiplier));
  const double ratio0 = ratioOf(base);
  // Rig sanity band (NOT a physics pin — the incumbent base ratio is already gated by
  // flooded_test/solvefor_test): 60 W on this box lands at ~0.628 of the Zuber ceiling, i.e.
  // meaningfully loaded but below CHF, which is where a ceiling change is worth measuring.
  check(ratio0 > 0.62 && ratio0 < 0.64, "seam: the base rig sits at ~0.63 of the Zuber ceiling",
        num(ratio0));

  PlateSimInput jetIn = boxInput();
  jetIn.flooded->jet = jetSpec(1.0, kWholePlate);
  const PlateSimResult jet = cp::simulatePlate(jetIn, table);
  check(jet.ok, "seam: jet solve ok", jet.error.value_or(""));
  check(jet.solveForFloodedChf->jetApplied, "seam: jet credit applied");
  check(relOk(jet.solveForFloodedChf->jetMultiplier, M_AT_1MS, 1e-12),
        "seam: multiplier == 2.4960946942231366", num(jet.solveForFloodedChf->jetMultiplier));
  check(!jet.solveForFloodedChf->jetCapped, "seam: the cap did not bind at 1 m/s");
  // THE seam arithmetic: every submerged face is inside the footprint, so the peak face's own
  // ceiling is M*qCHF and the ratio scales by exactly 1/M.
  check(relOk(ratioOf(jet), ratio0 / M_AT_1MS, 1e-12),
        "seam: chfRatio == base / M (whole-plate footprint)",
        num(ratioOf(jet)) + " vs " + num(ratio0 / M_AT_1MS));

  // D-E12-2, THE pin that catches a multiplier leaking into the closure: the temperature field
  // and every thermal readout are BIT-IDENTICAL. The jet moves a ceiling, not a solve.
  check(fieldsEqual(jet, base), "seam: T field BIT-IDENTICAL under an applied jet");
  check(bitEq(jet.Tmax, base.Tmax), "seam: Tmax bit-identical under an applied jet");
  check(bitEq(jet.TbaseAvg, base.TbaseAvg), "seam: TbaseAvg bit-identical under an applied jet");
  check(bitEq(jet.Rjc, base.Rjc), "seam: Rjc bit-identical under an applied jet");
  check(bitEq(jet.totalPower, base.totalPower), "seam: totalPower bit-identical");
  // The transfer disclosure fires (this pool's rhoF/rhoG is 120, off-database) and no drop did.
  check(hasCode(jet, "JET_CHF_TRANSFER"), "seam: JET_CHF_TRANSFER disclosed",
        messageOf(jet, "JET_CHF_TRANSFER"));
  check(!hasCode(jet, "JET_CHF_DROPPED"), "seam: no drop warning on an applied credit");
}

// --- 3. FACE LOCALITY: a footprint that misses the peak changes nothing --------------------------
void faceLocality() {
  const cryo::SatTable table = syntheticTable();
  const PlateSimResult base = cp::simulatePlate(boxInput(), table);
  const double ratio0 = ratioOf(base);

  PlateSimInput cornerIn = boxInput();
  cornerIn.flooded->jet = jetSpec(1.0, kCorner);
  const PlateSimResult corner = cp::simulatePlate(cornerIn, table);
  check(corner.ok, "face locality: corner-jet solve ok", corner.error.value_or(""));
  // The credit WAS granted — it just landed where the peak is not. `jetApplied` reports the
  // credit, not whether it happened to move the reported scalar.
  check(corner.solveForFloodedChf->jetApplied,
        "face locality: the credit is applied even though the peak is outside the footprint");
  check(relOk(corner.solveForFloodedChf->jetMultiplier, M_AT_1MS, 1e-12),
        "face locality: the multiplier is the same number", num(corner.solveForFloodedChf->jetMultiplier));
  check(bitEq(ratioOf(corner), ratio0),
        "face locality: chfRatio BIT-IDENTICAL — a face outside the footprint keeps its 1x ceiling",
        num(ratioOf(corner)) + " vs " + num(ratio0));

  // A PARTIAL footprint that leaves any near-peak face uncovered changes NOTHING, because
  // chfRatio is a MAX over faces and an uncovered face keeps its 1x ceiling. Half the plate on a
  // symmetric rig leaves the mirror-image peak on the +y wall uncovered, so the reported ceiling
  // is still set by that face. This is the honest semantics of a region-local credit, and it is
  // pinned rather than left as a comment.
  PlateSimInput halfIn = boxInput();
  halfIn.flooded->jet = jetSpec(1.0, cryo::FloodedJetTarget{0.0, 0.0, 0.02, 0.010});
  const PlateSimResult half = cp::simulatePlate(halfIn, table);
  check(half.solveForFloodedChf->jetApplied, "face locality: half-plate credit applied");
  check(bitEq(ratioOf(half), ratio0),
        "face locality: a half-plate footprint leaves the mirrored peak face setting the ceiling",
        num(ratioOf(half)));

  // A footprint aimed at the DIE's own rect also changes nothing here — and for an instructive
  // reason worth recording: floodedPool wets allExceptBase, so the submerged faces live on the
  // PERIMETER columns (i or j at the grid edge) and on the top layer, while the die rect covers
  // interior columns 5..14. A bottom-die rect therefore stamps no submerged face at all. Aiming a
  // jet "at the die" is not the same as aiming it at the faces the pool boils on.
  PlateSimInput dieIn = boxInput();
  dieIn.flooded->jet = jetSpec(1.0, kDieRect);
  const PlateSimResult die = cp::simulatePlate(dieIn, table);
  check(bitEq(ratioOf(die), ratio0),
        "face locality: an interior (die-shaped) footprint stamps no submerged perimeter face",
        num(ratioOf(die)));
}

// --- 4. jetChfApplied DROP semantics ---------------------------------------------------------------
void dropSemantics() {
  const cryo::SatTable table = syntheticTable();
  const PlateSimResult base = cp::simulatePlate(boxInput(), table);
  const double ratio0 = ratioOf(base);

  // The Katto & Kunihiro pool-boiling gate: 30 mm standoff withdraws the credit entirely.
  PlateSimInput deadIn = boxInput();
  cryo::FloodedJetSpec dead = jetSpec(1.0, kWholePlate);
  dead.standoff = 30e-3;
  deadIn.flooded->jet = dead;
  const PlateSimResult r = cp::simulatePlate(deadIn, table);
  check(r.ok, "drop: solve ok", r.error.value_or(""));
  check(!r.solveForFloodedChf->jetApplied, "drop: jetChfApplied false at the 30 mm pool gate");
  check(r.solveForFloodedChf->jetMultiplier == 1.0, "drop: multiplier is exactly 1",
        num(r.solveForFloodedChf->jetMultiplier));
  check(bitEq(ratioOf(r), ratio0),
        "drop: chfRatio BIT-IDENTICAL to the no-jet run (the credit is withdrawn, not softened)",
        num(ratioOf(r)));
  check(fieldsEqual(r, base), "drop: T field bit-identical to the no-jet run");
  check(hasCode(r, "JET_CHF_DROPPED"), "drop: JET_CHF_DROPPED emitted",
        messageOf(r, "JET_CHF_DROPPED"));
  check(messageOf(r, "JET_CHF_DROPPED").find("standoffPoolLimit") != std::string::npos,
        "drop: the message names the reason", messageOf(r, "JET_CHF_DROPPED"));
  // A withdrawn credit must not also advertise a transfer or a cap.
  check(!hasCode(r, "JET_CHF_TRANSFER") && !hasCode(r, "JET_CHF_CAPPED"),
        "drop: no advisory noise on a withdrawn credit");
}

// --- 5. chfEvaluable COMPOSITION (D-V4-8) -----------------------------------------------------------
void chfEvaluableComposition() {
  cryo::SatTable noSigma = syntheticTable();
  std::fill(noSigma.sigma.begin(), noSigma.sigma.end(),
            std::numeric_limits<double>::quiet_NaN());  // Zuber CHF -> non-finite

  const PlateSimResult base = cp::simulatePlate(boxInput(), noSigma);
  check(base.ok, "composition: base solve ok", base.error.value_or(""));
  check(base.solveForFloodedChf.has_value() && !base.solveForFloodedChf->evaluable,
        "composition: the Zuber bound is UNenforceable without sigma");
  check(base.solveForFloodedChf->ratio == 0, "composition: base ratio 0 when inevaluable");

  PlateSimInput jetIn = boxInput();
  jetIn.flooded->jet = jetSpec(1.0, kWholePlate);
  const PlateSimResult r = cp::simulatePlate(jetIn, noSigma);
  check(r.ok, "composition: jet solve ok", r.error.value_or(""));
  // An unenforceable bound stays unenforceable AND takes the jet credit with it — there is no
  // state in which a jet-scaled bogus ceiling could be enforced.
  check(!r.solveForFloodedChf->evaluable, "composition: still inevaluable under a jet");
  check(r.solveForFloodedChf->ratio == 0, "composition: ratio stays 0 under a jet");
  check(!r.solveForFloodedChf->jetApplied,
        "composition: the jet credit is WITHDRAWN when the Zuber ceiling is unavailable");
  check(r.solveForFloodedChf->jetMultiplier == 1.0, "composition: multiplier exactly 1");
  check(hasCode(r, "JET_CHF_DROPPED") &&
            messageOf(r, "JET_CHF_DROPPED").find("zuberUnavailable") != std::string::npos,
        "composition: dropped with the zuberUnavailable reason",
        messageOf(r, "JET_CHF_DROPPED"));
  check(fieldsEqual(r, base), "composition: T field bit-identical");
}

// --- 6. the cap and the escape hatch, through the seam ------------------------------------------
void capAndOverrideThroughTheSeam() {
  const cryo::SatTable table = syntheticTable();
  const PlateSimResult base = cp::simulatePlate(boxInput(), table);
  const double ratio0 = ratioOf(base);

  // Cap: at 2 m/s the raw correlation gives 3.4003250524289594 and the 3.0 cap binds.
  PlateSimInput capIn = boxInput();
  capIn.flooded->jet = jetSpec(2.0, kWholePlate);
  const PlateSimResult capped = cp::simulatePlate(capIn, table);
  check(capped.solveForFloodedChf->jetCapped, "cap: jetChfCapped surfaced distinctly");
  check(capped.solveForFloodedChf->jetMultiplier == 3.0, "cap: the applied multiplier is the cap",
        num(capped.solveForFloodedChf->jetMultiplier));
  check(relOk(ratioOf(capped), ratio0 / 3.0, 1e-12),
        "cap: the ceiling used is 3.0x Zuber, not the correlation's 3.400x",
        num(ratioOf(capped)));
  check(hasCode(capped, "JET_CHF_CAPPED"), "cap: JET_CHF_CAPPED emitted",
        messageOf(capped, "JET_CHF_CAPPED"));
  // The message must quote BOTH the cap and the correlation value it replaced, so a reader can
  // never mistake the printed ceiling for the correlation's own answer.
  const std::string capMsg = messageOf(capped, "JET_CHF_CAPPED");
  check(capMsg.find("3.00x cap") != std::string::npos && capMsg.find("3.40x") != std::string::npos,
        "cap: the message quotes the cap AND the correlation value it replaced", capMsg);
  check(relOk(M_RAW_AT_2MS, 3.4003250524289594, 1e-15), "cap: realized raw value pinned");

  // Escape hatch: the labeled override, through the same seam.
  PlateSimInput ovIn = boxInput();
  cryo::FloodedJetSpec ov = jetSpec(1.0, kWholePlate);
  ov.chfMultiplier = 2.0;
  ovIn.flooded->jet = ov;
  const PlateSimResult over = cp::simulatePlate(ovIn, table);
  check(over.solveForFloodedChf->jetApplied && over.solveForFloodedChf->jetMultiplier == 2.0,
        "override: the explicit multiplier is what the seam uses",
        num(over.solveForFloodedChf->jetMultiplier));
  check(relOk(ratioOf(over), ratio0 / 2.0, 1e-12), "override: chfRatio == base / 2",
        num(ratioOf(over)));
  check(hasCode(over, "JET_CHF_OVERRIDE"), "override: JET_CHF_OVERRIDE emitted",
        messageOf(over, "JET_CHF_OVERRIDE"));
  // The correlation was bypassed, so no transfer disclosure is manufactured for it.
  check(!hasCode(over, "JET_CHF_TRANSFER"),
        "override: no correlation-transfer warning on the bypass path");
  check(fieldsEqual(over, base), "override: T field bit-identical");
}

// --- 7. an off-plate footprint grants a credit that lands nowhere ---------------------------------
void footprintOffPlate() {
  const cryo::SatTable table = syntheticTable();
  const PlateSimResult base = cp::simulatePlate(boxInput(), table);
  PlateSimInput offIn = boxInput();
  offIn.flooded->jet = jetSpec(1.0, cryo::FloodedJetTarget{0.5, 0.5, 0.01, 0.01});
  const PlateSimResult off = cp::simulatePlate(offIn, table);
  check(off.ok, "off-plate: solve ok", off.error.value_or(""));
  check(off.solveForFloodedChf->jetApplied,
        "off-plate: the spec is valid, so the credit is applied (it just stamps no face)");
  check(bitEq(ratioOf(off), ratioOf(base)),
        "off-plate: chfRatio bit-identical — an empty footprint changes nothing",
        num(ratioOf(off)));
}

}  // namespace

int main() {
  footprintMatchesLoadStamping();
  seamScalesTheCeiling();
  faceLocality();
  dropSemantics();
  chfEvaluableComposition();
  capAndOverrideThroughTheSeam();
  footprintOffPlate();
  return exitCode();
}
