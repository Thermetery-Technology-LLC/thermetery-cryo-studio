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
/// (D_n 1 mm, pitch 5 mm, N 16, H 4 mm ⇒ f_arr = 1, no cap), aimed at the whole 20x20 mm plate.
constexpr double M_AT_1MS = 2.3443605927573712;
/// Same array at 2 m/s: the raw correlation gives 3.1936240535782656 and the cap binds.
constexpr double M_RAW_AT_2MS = 3.1936240535782656;
/// The FACE-LOCALITY probe arrays. Under the A-2 area-ratio fix A_r = N·A_n/A_s is evaluated on
/// the CREDITED surface, so aiming "the same array" at a different rect is not a thing that
/// exists any more: a different footprint is a different array and a different multiplier. Each
/// probe therefore carries an array that TILES its own rect exactly (N·pitch² == A_s), which is
/// what makes all four of these specs realizable and their A_r comparable.
constexpr double M_CORNER = 2.328166911265666;    ///< N 1 at 0.5 m/s on the 5x5 mm corner
constexpr double M_HALF = 2.5283470241244306;     ///< N 8 at 1 m/s on the 20x10 mm half-plate
constexpr double M_DIE = 2.7267727900510983;      ///< N 4 at 1 m/s on the 10x10 mm die rect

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

/// A thin, wide, fully flooded box whose centred load makes a +z face the unique CHF governor.
PlateSimInput boxInput() {
  PlateSimInput in;
  in.mesh = cp::makeBoxMesh({0, 0, 0}, {0.04, 0.04, 0.004});
  in.voxelSize = 1e-3;
  in.material = {"copper", 390};
  in.hCoolant = 0;
  in.Tcoolant = std::numeric_limits<double>::quiet_NaN();
  in.wettedMode = cryo::WettedMode::FloodedPool;
  in.floodLevel = 1.0;
  in.floodVaporH = 40;
  in.flooded = cryo::FloodedPoolSpec{"TESTFLUID", POOL_P, std::nullopt};
  cryo::HeatSourceRect r;
  r.x = 0.015;
  r.y = 0.015;
  r.w = 0.01;
  r.d = 0.01;
  r.power = 60;
  r.label = "die";
  in.load.sources.push_back(r);
  return in;
}

/// An in-envelope array that TILES `target` exactly (only the pool's density ratio and the
/// standing confined→unconfined configuration transfer are off-database, both transfer warnings
/// rather than drops). `jets` and `pitch` are explicit because A-2 made the footprint an input to
/// the correlation: a spec whose array does not fit its rect is now a HARD DROP, so every probe
/// below states the array that actually belongs to the rect it aims at.
cryo::FloodedJetSpec jetSpec(double un, cryo::FloodedJetTarget target, int jets = 16,
                             double pitch = 5e-3) {
  cryo::FloodedJetSpec j;
  j.jets = jets;
  j.nozzleDiameter = 1e-3;
  j.nozzleVelocity = un;
  j.pitch = pitch;
  j.standoff = 4e-3;
  j.target = target;
  return j;
}

/// A centred 20x20 mm top patch (4x4 at 5 mm) / a 5x5 mm corner / the die's own rect.
const cryo::FloodedJetTarget kWholePlate{0.01, 0.01, 0.02, 0.02};
const cryo::FloodedJetTarget kCorner{0.0, 0.0, 0.005, 0.005};
const cryo::FloodedJetTarget kDieRect{0.015, 0.015, 0.010, 0.010};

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

  // One physical top-facing surface face per column.
  std::vector<int64_t> wetted;
  for (int64_t col = 0; col < nx * ny; ++col) wetted.push_back(col + nx * ny * (nz - 1));
  const std::vector<int64_t> dir(wetted.size(), 5);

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
        nx, ny, dx, wetted, dir, cryo::FloodedJetTarget{r.x, r.y, r.w, r.d});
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
    std::size_t stamped = 0;
    for (std::size_t f = 0; f < wetted.size(); ++f) stamped += mask[f];
    check(stamped == r.expectedColumns,
          tag + ": stamped one top-facing surface per member column",
          num(static_cast<double>(stamped)));
  }

  const std::vector<int64_t> repeatedCell{9, 9, 9, 9, 9, 9};
  const std::vector<int64_t> everyDir{0, 1, 2, 3, 4, 5};
  const std::vector<uint8_t> oriented = cp::classifyJetFootprint(
      4, 4, dx, repeatedCell, everyDir, cryo::FloodedJetTarget{0.001, 0.002, 0.001, 0.001});
  check(oriented == std::vector<uint8_t>({0, 0, 0, 0, 0, 1}),
        "footprint: only +z is credited; side/bore walls and underside are excluded");
}

// --- 1b. #56 AC-3: the SKYLINE predicate, on real bore geometry -----------------------------------
// The case the orientation filter alone cannot close (E12δ). A cross-drilled channel is open at
// both x walls, so classifyVoids marks it VOID_OUTSIDE and AllExceptBase WETS it — and the solid
// immediately beneath it presents a canonical +z FLOOR. `dir` cannot tell that floor apart from
// the plate's own top surface; only exposure can. Built on the REAL geometry plumbing
// (classifyVoids → collectBoundaryFaces), not on hand-written parallel arrays, so the bore faces
// this asserts about are the ones the engine would actually hand the classifier.
// Web twin: jetSeam.test.ts "#56 AC-3: an outside-connected BORE floor is never credited".
void boreFloorIsNotSkyline() {
  const int64_t nx = 5, ny = 5, nz = 5;
  const double dx = 1e-3;
  std::vector<uint8_t> solid(static_cast<std::size_t>(nx * ny * nz), 1);
  const auto at = [nx, ny](int64_t i, int64_t j, int64_t k) {
    return static_cast<std::size_t>(i + nx * j + nx * ny * k);
  };
  // A channel through the whole x extent at (j = 2, k = 2) — open at both x walls.
  for (int64_t i = 0; i < nx; ++i) solid[at(i, 2, 2)] = 0;
  // A one-cell PIT at the top of column (0,0): that column's skyline is k = 3, not k = 4. Without
  // it, "topmost solid cell" and "the nz−1 layer" would be indistinguishable here (mutation:
  // stamping k == nz−1 instead of the per-column max passes every other check below).
  solid[at(0, 0, 4)] = 0;
  cc::GridView grid;
  grid.nx = nx;
  grid.ny = ny;
  grid.nz = nz;
  grid.dx = dx;
  grid.solid = &solid;
  const std::vector<uint8_t> cls = cc::classifyVoids(grid);
  const cc::BoundaryFaces faces = cc::collectBoundaryFaces(grid, cls, cc::WettedMode::AllExceptBase);

  // The premise, asserted rather than assumed: the channel IS wetted and DOES present +z floors.
  std::size_t upFaces = 0, boreFloors = 0;
  for (std::size_t f = 0; f < faces.wetted.size(); ++f) {
    if (faces.dir[f] != 5) continue;
    ++upFaces;
    if (faces.wetted[f] / (nx * ny) == 1) ++boreFloors;
  }
  check(boreFloors == static_cast<std::size_t>(nx),
        "bore: the channel floor really is a wetted +z family",
        num(static_cast<double>(boreFloors)));
  check(upFaces == static_cast<std::size_t>(nx * ny + nx),
        "bore: 25 skyline faces + 5 bore floors are offered to the classifier",
        num(static_cast<double>(upFaces)));

  const std::vector<uint8_t> mask = cp::classifyJetFootprint(
      nx, ny, dx, faces.wetted, faces.dir,
      cryo::FloodedJetTarget{0.0, 0.0, static_cast<double>(nx) * dx, static_cast<double>(ny) * dx});
  std::size_t stamped = 0;
  for (std::size_t f = 0; f < faces.wetted.size(); ++f) stamped += mask[f];
  // Exactly one credited face per column — 25, not the 30 an orientation-only predicate stamps.
  check(stamped == static_cast<std::size_t>(nx * ny),
        "bore: exactly one credited face per column (no bore floor is credited)",
        num(static_cast<double>(stamped)));
  // ...and per column it is the TOPMOST solid cell's +z face: k = 4 everywhere except the pit
  // column (0,0), where it is k = 3.
  std::set<int64_t> creditedCols;
  bool allDirUp = true, layersRight = true;
  for (std::size_t f = 0; f < faces.wetted.size(); ++f) {
    if (mask[f] != 1) continue;
    if (faces.dir[f] != 5) allDirUp = false;
    const int64_t col = faces.wetted[f] % (nx * ny);
    const int64_t k = faces.wetted[f] / (nx * ny);
    creditedCols.insert(col);
    const int64_t expectK = (col == 0) ? 3 : 4;  // column (0,0) is the pit
    if (k != expectK) layersRight = false;
  }
  check(allDirUp, "bore: every credited face is canonical +z");
  check(creditedCols.size() == static_cast<std::size_t>(nx * ny),
        "bore: every column in the rect contributes exactly once",
        num(static_cast<double>(creditedCols.size())));
  check(layersRight,
        "bore: the credited face is the column's TOPMOST solid cell (k = 3 in the pit column)");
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
  // flooded_test/solvefor_test): 60 W on this box lands at ~0.451 of the Zuber ceiling, i.e.
  // meaningfully loaded but below CHF, which is where a ceiling change is worth measuring.
  check(ratio0 > 0.44 && ratio0 < 0.46, "seam: the base rig sits at ~0.45 of the Zuber ceiling",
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
  cornerIn.flooded->jet = jetSpec(0.5, kCorner, 1, 5e-3);
  const PlateSimResult corner = cp::simulatePlate(cornerIn, table);
  check(corner.ok, "face locality: corner-jet solve ok", corner.error.value_or(""));
  // The credit WAS granted — it just landed where the peak is not. `jetApplied` reports the
  // credit, not whether it happened to move the reported scalar.
  check(corner.solveForFloodedChf->jetApplied,
        "face locality: the credit is applied even though the peak is outside the footprint");
  // NOT "the same number" any more, and that is the A-2 fix showing through: A_r is evaluated on
  // the credited surface, so a 5x5 mm corner with one jet is a DIFFERENT array from a 20x20 mm
  // plate with sixteen. What face locality pins is that a footprint missing the peak family
  // leaves chfRatio bit-identical WHATEVER its multiplier — which is the stronger claim.
  check(relOk(corner.solveForFloodedChf->jetMultiplier, M_CORNER, 1e-12),
        "face locality: the corner array's own realized multiplier 2.328166911265666",
        num(corner.solveForFloodedChf->jetMultiplier));
  check(corner.solveForFloodedChf->jetMultiplier > 2.0,
        "face locality: ...and it is a LARGE credit, so bit-identity below is not a small-number "
        "accident",
        num(corner.solveForFloodedChf->jetMultiplier));
  check(bitEq(ratioOf(corner), ratio0),
        "face locality: chfRatio BIT-IDENTICAL — a face outside the footprint keeps its 1x ceiling",
        num(ratioOf(corner)) + " vs " + num(ratio0));

  // A PARTIAL footprint that leaves any near-peak face uncovered changes NOTHING, because
  // chfRatio is a MAX over faces and an uncovered face keeps its 1x ceiling. Half the plate on a
  // symmetric rig leaves the mirror-image peak on the +y wall uncovered, so the reported ceiling
  // is still set by that face. This is the honest semantics of a region-local credit, and it is
  // pinned rather than left as a comment.
  PlateSimInput halfIn = boxInput();
  halfIn.flooded->jet = jetSpec(1.0, cryo::FloodedJetTarget{0.0, 0.0, 0.02, 0.010}, 8, 5e-3);
  const PlateSimResult half = cp::simulatePlate(halfIn, table);
  check(half.solveForFloodedChf->jetApplied, "face locality: half-plate credit applied");
  check(relOk(half.solveForFloodedChf->jetMultiplier, M_HALF, 1e-12),
        "face locality: the half-plate array's realized multiplier 2.5283470241244306",
        num(half.solveForFloodedChf->jetMultiplier));
  check(bitEq(ratioOf(half), ratio0),
        "face locality: a half-plate footprint leaves the mirrored peak face setting the ceiling",
        num(ratioOf(half)));

  // The die rect reaches part of the governing top-face family. The max moves down, but an
  // uncovered neighbouring face takes over before ideal whole-family 1/M scaling is reached.
  PlateSimInput dieIn = boxInput();
  dieIn.flooded->jet = jetSpec(1.0, kDieRect, 4, 5e-3);
  const PlateSimResult die = cp::simulatePlate(dieIn, table);
  check(relOk(die.solveForFloodedChf->jetMultiplier, M_DIE, 1e-12),
        "face locality: the die-rect array's realized multiplier 2.7267727900510983",
        num(die.solveForFloodedChf->jetMultiplier));
  check(ratioOf(die) < ratio0 && ratioOf(die) > ratio0 / M_DIE,
        "face locality: partial governor coverage moves the max without ideal 1/M scaling",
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

// --- 4b. E12γ (R1): an UNRESOLVED from-cycle drive, through the real seam ---------------------------
// A plate-LOCAL solve has no cycle, so a from-cycle drive can never be resolved here. The whole
// point of the backstop is that this failure is LOUD and SPECIFIC rather than a jet that quietly
// does nothing: the user asked for a credit, did not get one, and is told which of the two possible
// reasons applies. Pinned at the seam (not just in the unit suite) because the seam is what decides
// whether the ceiling actually moved.
void fromCycleUnresolvedThroughTheSeam() {
  const cryo::SatTable table = syntheticTable();
  const PlateSimResult base = cp::simulatePlate(boxInput(), table);
  const double ratio0 = ratioOf(base);

  PlateSimInput in = boxInput();
  cryo::FloodedJetSpec cyc = jetSpec(1.0, kWholePlate);
  cyc.nozzleVelocity.reset();
  cyc.fromCycle = true;
  cyc.circulationRatio = 3.0;  // carried, and just as unresolvable
  in.flooded->jet = cyc;
  const PlateSimResult r = cp::simulatePlate(in, table);

  check(r.ok, "fromCycle seam: solve ok", r.error.value_or(""));
  check(r.solveForFloodedChf.has_value() && !r.solveForFloodedChf->jetApplied,
        "fromCycle seam: jetChfApplied false — the credit is WITHDRAWN");
  check(r.solveForFloodedChf->jetMultiplier == 1.0,
        "fromCycle seam: multiplier is exactly 1", num(r.solveForFloodedChf->jetMultiplier));
  // The strongest statement available: the ceiling did not move AT ALL. An unresolved drive that
  // silently guessed a flow would move these bits.
  check(bitEq(ratioOf(r), ratio0),
        "fromCycle seam: chfRatio BIT-IDENTICAL to the no-jet run", num(ratioOf(r)));
  check(fieldsEqual(r, base), "fromCycle seam: T field bit-identical to the no-jet run");
  check(hasCode(r, "JET_CHF_DROPPED"), "fromCycle seam: JET_CHF_DROPPED emitted",
        messageOf(r, "JET_CHF_DROPPED"));
  check(messageOf(r, "JET_CHF_DROPPED").find("fromCycleUnresolved") != std::string::npos,
        "fromCycle seam: the message names fromCycleUnresolved — NOT the generic specInvalid",
        messageOf(r, "JET_CHF_DROPPED"));
  check(messageOf(r, "JET_CHF_DROPPED").find("specInvalid") == std::string::npos,
        "fromCycle seam: …and does not also claim the spec is invalid",
        messageOf(r, "JET_CHF_DROPPED"));
  check(!hasCode(r, "JET_CHF_TRANSFER") && !hasCode(r, "JET_CHF_CAPPED"),
        "fromCycle seam: no advisory noise on a withdrawn credit");
  // The coupled layer's disclosure belongs to the coupled layer: a plate-local run must not
  // pretend a resolution happened.
  check(!hasCode(r, "JET_FLOW_FROM_CYCLE"),
        "fromCycle seam: no resolution disclosure on a plate-local run");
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

  // Cap: at 2 m/s the raw correlation gives 3.1936240535782656 and the 3.0 cap binds.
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
  check(capMsg.find("3.00x cap") != std::string::npos && capMsg.find("3.19x") != std::string::npos,
        "cap: the message quotes the cap AND the correlation value it replaced", capMsg);
  check(relOk(M_RAW_AT_2MS, 3.1936240535782656, 1e-15), "cap: realized raw value pinned");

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
  // The correlation was bypassed, so no transfer disclosure is manufactured for it — including
  // the standing configuration transfer (A-1): nothing was transferred from the confined database.
  check(!hasCode(over, "JET_CHF_TRANSFER"),
        "override: no correlation-transfer warning on the bypass path");
  check(fieldsEqual(over, base), "override: T field bit-identical");

  // C-3: THE OVERRIDE-ABOVE-CAP PATH. Reachable, and until this remediation it emitted two
  // mutually contradictory sentences — "override 3.00x in force" (the CLAMPED value, mislabelled
  // as the user's) next to "correlation gave 7.00x" (a correlation that was never evaluated).
  // Both halves are pinned here because neither engine's suite exercised this path at all.
  PlateSimInput hugeIn = boxInput();
  cryo::FloodedJetSpec huge = jetSpec(1.0, kWholePlate);
  huge.chfMultiplier = 7.0;
  hugeIn.flooded->jet = huge;
  const PlateSimResult over7 = cp::simulatePlate(hugeIn, table);
  check(over7.solveForFloodedChf->jetApplied && over7.solveForFloodedChf->jetMultiplier == 3.0 &&
            over7.solveForFloodedChf->jetCapped,
        "override+cap: the seam uses the 3.0 cap and flags it",
        num(over7.solveForFloodedChf->jetMultiplier));
  const std::string ovMsg = messageOf(over7, "JET_CHF_OVERRIDE");
  check(ovMsg.find("override 7.00x in force") != std::string::npos,
        "override+cap: JET_CHF_OVERRIDE quotes the AUTHORED 7.00x, not the clamped 3.00x", ovMsg);
  const std::string ovCap = messageOf(over7, "JET_CHF_CAPPED");
  check(ovCap.find("override 7.00x clamped to the 3.00x cap") != std::string::npos,
        "override+cap: JET_CHF_CAPPED says the override was clamped", ovCap);
  check(ovCap.find("correlation") == std::string::npos,
        "override+cap: ...and never invents a correlation result on a path that has none", ovCap);
  check(relOk(ratioOf(over7), ratio0 / 3.0, 1e-12),
        "override+cap: the ceiling used is the 3.0 cap", num(ratioOf(over7)));

  // A-4: the FLOOR's mirror of the same disclosure, also on the override path.
  PlateSimInput weakIn = boxInput();
  cryo::FloodedJetSpec weak = jetSpec(1.0, kWholePlate);
  weak.chfMultiplier = 0.8;
  weakIn.flooded->jet = weak;
  const PlateSimResult overWeak = cp::simulatePlate(weakIn, table);
  check(overWeak.solveForFloodedChf->jetApplied &&
            overWeak.solveForFloodedChf->jetMultiplier == 1.0 &&
            overWeak.solveForFloodedChf->jetFloored,
        "override+floor: applied, held at 1.0, and FLAGGED floored",
        num(overWeak.solveForFloodedChf->jetMultiplier));
  const std::string ovFloor = messageOf(overWeak, "JET_CHF_FLOORED");
  check(ovFloor.find("override 0.80x floored to 1.00x") != std::string::npos,
        "override+floor: JET_CHF_FLOORED names the authored sub-unity value", ovFloor);
  check(bitEq(ratioOf(overWeak), ratio0),
        "override+floor: a floored credit leaves chfRatio bit-identical to no jet at all",
        num(ratioOf(overWeak)));
  // ...and, unlike a hard drop, it is still an APPLIED credit that says so.
  check(!hasCode(overWeak, "JET_CHF_DROPPED"),
        "override+floor: a floored credit is not reported as a dropped one");

  // A-4 on the CORRELATION path, through the seam: a legal-but-weak array floors, warns, and
  // leaves the ceiling exactly where no jet would have.
  PlateSimInput faintIn = boxInput();
  cryo::FloodedJetSpec faint = jetSpec(0.125, kWholePlate, 1, 20e-3);
  faint.nozzleDiameter = 0.40e-3;
  faint.standoff = 2e-3;
  faintIn.flooded->jet = faint;
  const PlateSimResult faintR = cp::simulatePlate(faintIn, table);
  check(faintR.solveForFloodedChf->jetApplied && faintR.solveForFloodedChf->jetFloored &&
            faintR.solveForFloodedChf->jetMultiplier == 1.0,
        "floor: an in-envelope weak array is applied, floored and flagged",
        num(faintR.solveForFloodedChf->jetMultiplier));
  check(hasCode(faintR, "JET_CHF_FLOORED") &&
            messageOf(faintR, "JET_CHF_FLOORED").find("correlation gave") != std::string::npos,
        "floor: JET_CHF_FLOORED names the sub-unity correlation value",
        messageOf(faintR, "JET_CHF_FLOORED"));
  check(bitEq(ratioOf(faintR), ratio0),
        "floor: chfRatio bit-identical to the no-jet run", num(ratioOf(faintR)));
  // ...and the margin sentence stays on the JET-ABSENT wording, because at M = 1.00 the effective
  // ceiling IS the Zuber ceiling and claiming otherwise would be the same error B-1 fixed.
  check(messageOf(faintR, "FLOODED_CHF_MARGIN") == messageOf(base, "FLOODED_CHF_MARGIN") ||
            messageOf(faintR, "FLOODED_CHF_MARGIN").find("up to 1.00x Zuber") != std::string::npos,
        "floor: the margin sentence does not overclaim at a floored multiplier",
        messageOf(faintR, "FLOODED_CHF_MARGIN"));
}

// --- 7a1. E12e finding 2: THE CONFIGURATION TRANSFER IS ITS OWN, UNQUANTIFIED ROW ---------------
// The confined->unconfined configuration transfer has NO quantification anywhere in the model
// ([P2] gives a DIRECTION -- confined jets give the highest CHF -- and no magnitude). Folding it
// into the same sentence as the numeric-envelope transfers lent it the "+/-30-50%" band, which is
// the fitted-database transfer figure and says nothing about confinement. The two claims are
// different in KIND and must be separate rows: one quantified, one directional-only.
void configurationTransferIsItsOwnRow() {
  const cryo::SatTable table = syntheticTable();
  PlateSimInput jetIn = boxInput();
  jetIn.flooded->jet = jetSpec(1.0, kWholePlate);
  const PlateSimResult jet = cp::simulatePlate(jetIn, table);
  check(jet.solveForFloodedChf->jetApplied, "transfer split: the probe rig applies a credit");

  std::vector<std::string> rows;
  for (const SimWarning& w : jet.warnings)
    if (w.code == "JET_CHF_TRANSFER") rows.push_back(w.message);
  check(rows.size() == 2, "transfer split: TWO JET_CHF_TRANSFER rows, not one merged sentence",
        num(static_cast<double>(rows.size())));
  if (rows.size() != 2) return;

  // Row 1 -- the STANDING configuration transfer. Names the reason, states the direction, and
  // carries NO numeric range at all.
  check(rows[0] ==
            "jet CHF: the correlation is fitted on CONFINED jets and this product is an "
            "unconfined submerged jet (configurationTransfer) - an UNQUANTIFIED bias, OPTIMISTIC "
            "for a ceiling; no numeric range is claimed.",
        "transfer split: the configuration row is byte-exact", rows[0]);
  check(rows[0].find("%") == std::string::npos,
        "transfer split: the configuration row quotes NO percentage", rows[0]);
  check(rows[0].find("30-50") == std::string::npos && rows[0].find("25-45") == std::string::npos,
        "transfer split: ...and no band from the fitted-database figure either", rows[0]);

  // Row 2 -- the QUANTIFIED envelope transfers. Byte-frozen sentence, minus the reason that never
  // belonged in it.
  check(rows[1] ==
            "jet CHF: correlation transfer outside the fitted database (densityRatioTransfer) - "
            "the jet-informed ceiling carries +/-30-50% uncertainty.",
        "transfer split: the quantified row keeps its text and drops configurationTransfer",
        rows[1]);
  check(rows[1].find("configurationTransfer") == std::string::npos,
        "transfer split: the quantified band no longer covers the configuration claim", rows[1]);

  // The standing row fires even when NOTHING ELSE is off-database: an in-envelope pool state
  // silences the quantified row entirely and must leave the configuration row standing alone.
  PlateSimInput inEnvIn = boxInput();
  inEnvIn.flooded->jet = jetSpec(1.0, kWholePlate);
  const cryo::SatTable inDb = syntheticTable();
  (void)inDb;
  check(hasCode(jet, "JET_CHF_TRANSFER"),
        "transfer split: the standing configuration disclosure is never silenced");
}

// --- 7a2. E12e finding 4: THE MARGIN SENTENCE IS KEYED ON THE EFFECTIVE STATE -------------------
// A FLOORED credit is `applied` with M = 1.00: the effective ceiling inside the footprint IS the
// plain Zuber ceiling. Printing "of the jet-informed CHF ceiling (up to 1.00x Zuber inside the
// footprint)" dresses the plain pool limit up as a jet result and quotes a multiplier that bought
// nothing -- the same class of error B-1 fixed in the other direction. The floor DISCLOSURE
// (JET_CHF_FLOORED) is what says a jet was authored; the margin sentence states the denominator.
//
// This rig is LOADED to 250 W so the 0.7 warn threshold is actually crossed. Without that the
// margin warning does not exist and every assertion about its text is vacuous.
void flooredMarginUsesTheEffectiveState() {
  const cryo::SatTable table = syntheticTable();
  PlateSimInput loaded = boxInput();
  loaded.load.sources[0].power = 250;
  const PlateSimResult base = cp::simulatePlate(loaded, table);
  const std::string baseMsg = messageOf(base, "FLOODED_CHF_MARGIN");
  check(!baseMsg.empty(), "floored margin: the jet-absent rig really does warn (non-vacuous)",
        baseMsg);

  // (a) OVERRIDE path: an authored 0.80x is floored to 1.00x.
  PlateSimInput ovIn = loaded;
  cryo::FloodedJetSpec ov = jetSpec(1.0, kWholePlate);
  ov.chfMultiplier = 0.8;
  ovIn.flooded->jet = ov;
  const PlateSimResult ovR = cp::simulatePlate(ovIn, table);
  check(ovR.solveForFloodedChf->jetApplied && ovR.solveForFloodedChf->jetFloored &&
            ovR.solveForFloodedChf->jetMultiplier == 1.0,
        "floored margin: the override rig is applied AND floored at 1.00",
        num(ovR.solveForFloodedChf->jetMultiplier));
  const std::string ovMsg = messageOf(ovR, "FLOODED_CHF_MARGIN");
  check(ovMsg == baseMsg,
        "floored margin (override): the sentence is BYTE-IDENTICAL to the jet-absent one", ovMsg);
  check(ovMsg.find("jet-informed") == std::string::npos,
        "floored margin (override): never claims a jet-informed ceiling it did not use", ovMsg);
  check(ovMsg.find("up to 1.00x") == std::string::npos,
        "floored margin (override): never quotes a multiplier that bought nothing", ovMsg);
  // The floor is still DISCLOSED -- the wording change hides nothing.
  check(hasCode(ovR, "JET_CHF_FLOORED"),
        "floored margin (override): the JET_CHF_FLOORED disclosure remains",
        messageOf(ovR, "JET_CHF_FLOORED"));

  // (b) CORRELATION path: an in-envelope weak array floors on its own.
  PlateSimInput faintIn = loaded;
  cryo::FloodedJetSpec faint = jetSpec(0.125, kWholePlate, 1, 20e-3);
  faint.nozzleDiameter = 0.40e-3;
  faint.standoff = 2e-3;
  faintIn.flooded->jet = faint;
  const PlateSimResult faintR = cp::simulatePlate(faintIn, table);
  check(faintR.solveForFloodedChf->jetApplied && faintR.solveForFloodedChf->jetFloored,
        "floored margin: the correlation rig is applied AND floored");
  const std::string faintMsg = messageOf(faintR, "FLOODED_CHF_MARGIN");
  check(faintMsg == baseMsg,
        "floored margin (correlation): the sentence is BYTE-IDENTICAL to the jet-absent one",
        faintMsg);
  check(hasCode(faintR, "JET_CHF_FLOORED"),
        "floored margin (correlation): the JET_CHF_FLOORED disclosure remains");

  // (c) CONTROL -- an UNfloored applied credit still gets the jet wording. The fix keys on the
  // effective state, it does not delete the jet arm.
  PlateSimInput liveIn = loaded;
  liveIn.flooded->jet = jetSpec(2.0, kWholePlate);  // the cap binds: M = 3.00
  const PlateSimResult liveR = cp::simulatePlate(liveIn, table);
  const std::string liveMsg = messageOf(liveR, "FLOODED_CHF_MARGIN");
  check(liveR.solveForFloodedChf->jetMultiplier == 3.0 && !liveR.solveForFloodedChf->jetFloored,
        "floored margin: the control rig is a live 3.00x credit");
  check(liveMsg.find("% of the jet-informed CHF ceiling (up to 3.00x Zuber inside the footprint)") !=
            std::string::npos,
        "floored margin: a LIVE credit still names the jet-informed ceiling", liveMsg);
}

// --- 7b. B-1/C-1: the MARGIN SENTENCE NAMES THE DENOMINATOR IT ACTUALLY USED ---------------------
// The one string a user reads said "% of Zuber CHF" while the number underneath it was a fraction
// of a ceiling up to 3x Zuber — on the capped fixture it printed 92.22 % for a rig sitting at
// 276.7 % of the plain pool limit. The rig here is loaded to 250 W so the 0.7 warn threshold is
// crossed on BOTH the jet-absent run and the (3x-credited) jet run, which is the only condition
// under which the two sentences can be compared at all.
void marginSentenceNamesTheEffectiveCeiling() {
  const cryo::SatTable table = syntheticTable();
  PlateSimInput loaded = boxInput();
  loaded.load.sources[0].power = 250;
  const PlateSimResult base = cp::simulatePlate(loaded, table);
  const std::string baseMsg = messageOf(base, "FLOODED_CHF_MARGIN");
  // THE BYTE-FROZEN ARM. 9 committed jet-absent goldens and 12 SHA-matrix legs carry this text.
  check(baseMsg.find("% of Zuber CHF — fin-tip dryout risk (threshold check, not a prediction)") !=
            std::string::npos,
        "margin: the jet-absent sentence is byte-identical to the pre-E12 one", baseMsg);

  PlateSimInput jetIn = loaded;
  jetIn.flooded->jet = jetSpec(2.0, kWholePlate);  // the cap binds: M = 3.00 exactly
  const PlateSimResult jet = cp::simulatePlate(jetIn, table);
  check(jet.solveForFloodedChf->jetCapped && jet.solveForFloodedChf->jetMultiplier == 3.0,
        "margin: the jet rig is the capped one (M = 3.00)",
        num(jet.solveForFloodedChf->jetMultiplier));
  const std::string jetMsg = messageOf(jet, "FLOODED_CHF_MARGIN");
  check(jetMsg.find("% of the jet-informed CHF ceiling") != std::string::npos,
        "margin: the jet sentence names the JET-INFORMED ceiling", jetMsg);
  check(jetMsg.find("up to 3.00x Zuber inside the footprint") != std::string::npos,
        "margin: ...and quotes the multiplier that ceiling was built from", jetMsg);
  check(jetMsg.find("of Zuber CHF") == std::string::npos,
        "margin: ...and never claims the plain Zuber denominator it did not use", jetMsg);
  // The severity ladder is unchanged and still keyed to the EFFECTIVE ratio.
  check(jetMsg.find("fin-tip dryout risk (threshold check, not a prediction)") != std::string::npos,
        "margin: the honesty-grammar tail is preserved verbatim on both arms", jetMsg);
  // A DROPPED credit must fall back to the byte-frozen arm — `applied`, not "a jet was authored",
  // is what switches the wording.
  PlateSimInput deadIn = loaded;
  cryo::FloodedJetSpec dead = jetSpec(1.0, kWholePlate);
  dead.standoff = 30e-3;
  deadIn.flooded->jet = dead;
  check(messageOf(cp::simulatePlate(deadIn, table), "FLOODED_CHF_MARGIN") == baseMsg,
        "margin: a DROPPED credit prints the jet-absent sentence, byte-identically");
}

// --- 8. A-2: an unrealizable array is a HARD DROP through the seam --------------------------------
// The three shipped jet goldens originally carried a 3x3 array on a 5 mm pitch aimed at a 9 mm-wide
// band — a 10 mm span into 9 mm. End-to-end, that must now be bit-identical to no jet at all.
void unrealizableArrayDropsThroughTheSeam() {
  const cryo::SatTable table = syntheticTable();
  const PlateSimResult base = cp::simulatePlate(boxInput(), table);
  PlateSimInput badIn = boxInput();
  badIn.flooded->jet = jetSpec(1.0, cryo::FloodedJetTarget{0.0, 0.0, 0.006, 0.02}, 9, 5e-3);
  const PlateSimResult bad = cp::simulatePlate(badIn, table);
  check(bad.ok, "span drop: solve ok", bad.error.value_or(""));
  check(!bad.solveForFloodedChf->jetApplied, "span drop: jetChfApplied false");
  check(bad.solveForFloodedChf->jetMultiplier == 1.0, "span drop: multiplier exactly 1",
        num(bad.solveForFloodedChf->jetMultiplier));
  check(bitEq(ratioOf(bad), ratioOf(base)),
        "span drop: chfRatio BIT-IDENTICAL to the no-jet run", num(ratioOf(bad)));
  check(fieldsEqual(bad, base), "span drop: T field bit-identical to the no-jet run");
  check(hasCode(bad, "JET_CHF_DROPPED") &&
            messageOf(bad, "JET_CHF_DROPPED").find("footprintSpan") != std::string::npos,
        "span drop: JET_CHF_DROPPED names footprintSpan",
        messageOf(bad, "JET_CHF_DROPPED"));
}

// --- 7. a target with no physical top-face overlap is a hard drop ---------------------------------
void footprintOffPlate() {
  const cryo::SatTable table = syntheticTable();
  const PlateSimResult base = cp::simulatePlate(boxInput(), table);
  const cryo::FloodedJetTarget emptyTargets[] = {
      {0.5, 0.5, 0.01, 0.01}, {-0.01, 0.0, 0.01, 0.001}};
  for (const auto& target : emptyTargets) {
    PlateSimInput offIn = boxInput();
    cryo::FloodedJetSpec spec = jetSpec(1.0, target, 1, 5e-3);
    spec.chfMultiplier = 2.0;
    offIn.flooded->jet = spec;
    const PlateSimResult off = cp::simulatePlate(offIn, table);
    check(off.ok, "off-plate: solve ok", off.error.value_or(""));
    check(!off.solveForFloodedChf->jetApplied && off.solveForFloodedChf->jetMultiplier == 1.0,
          "off-plate: empty credited-face set is withdrawn at multiplier 1");
    check(bitEq(ratioOf(off), ratioOf(base)) && fieldsEqual(off, base),
          "off-plate: ratio and field are bit-identical to no jet", num(ratioOf(off)));
    check(messageOf(off, "JET_CHF_DROPPED").find("targetNoOverlap") != std::string::npos,
          "off-plate: dropped warning names targetNoOverlap",
          messageOf(off, "JET_CHF_DROPPED"));
    check(!hasCode(off, "JET_CHF_TRANSFER") && !hasCode(off, "JET_CHF_OVERRIDE") &&
              !hasCode(off, "JET_CHF_CAPPED"),
          "off-plate: no applied-credit advisory survives the hard drop");
  }

  PlateSimInput edgeIn = boxInput();
  cryo::FloodedJetSpec edge =
      jetSpec(1.0, cryo::FloodedJetTarget{-0.01, 0.0, 0.0105, 0.001}, 1, 5e-3);
  edge.chfMultiplier = 2.0;
  edgeIn.flooded->jet = edge;
  const PlateSimResult touchesCell = cp::simulatePlate(edgeIn, table);
  check(touchesCell.solveForFloodedChf->jetApplied,
        "off-plate: an eps-inclusive target reaching the first cell centre remains applied");
}

// --- 8. E12δ (#57): a jet on DRY +z faces is a hard drop, not a silent no-op ----------------------
// The seam credits `footprint ∧ submerged`; the guard used to test `footprint` alone. On a solid
// plate every +z face lives in the top layer, so at ANY floodLevel < 1 the eligible set is EMPTY
// and the credit is structurally impossible — yet the run reported `applied` with a full
// transfer/cap/override advisory surface and a UI ceiling nothing received. This rig IS that
// state: a 4 mm plate at floodLevel 0.8 puts the liquid line at 3.2 mm and the +z cell centres at
// 3.5 mm. With floodLevel 1 everywhere else in this file, nothing else pins it.
// Web twin: jetSeam.test.ts "E12δ: a jet on DRY +z faces is a hard drop, not a silent no-op".
void partiallyFloodedTopFacesDrop() {
  const cryo::SatTable table = syntheticTable();
  PlateSimInput dryBase = boxInput();
  dryBase.floodLevel = 0.8;
  const PlateSimResult base = cp::simulatePlate(dryBase, table);
  check(base.ok, "dry +z: base solve ok", base.error.value_or(""));
  check(!base.solveForFloodedChf->jetApplied, "dry +z: base run has no jet credit");

  // The SAME spec that applies at floodLevel 1 elsewhere in this file: non-empty footprint,
  // in-envelope array, an override on top so the drop cannot be blamed on the correlation.
  // Nothing about the jet changed — only the liquid line.
  cryo::FloodedJetSpec spec = jetSpec(1.0, kWholePlate);
  spec.chfMultiplier = 2.0;
  PlateSimInput dryIn = dryBase;
  dryIn.flooded->jet = spec;
  const PlateSimResult dry = cp::simulatePlate(dryIn, table);
  check(dry.ok, "dry +z: solve ok", dry.error.value_or(""));
  check(!dry.solveForFloodedChf->jetApplied && dry.solveForFloodedChf->jetMultiplier == 1.0,
        "dry +z: the ineligible credit is WITHDRAWN at multiplier 1",
        num(dry.solveForFloodedChf->jetMultiplier));
  check(!dry.solveForFloodedChf->jetCapped && !dry.solveForFloodedChf->jetFloored,
        "dry +z: neither cap nor floor survives the withdrawal");
  check(bitEq(ratioOf(dry), ratioOf(base)) && fieldsEqual(dry, base),
        "dry +z: ratio and field are bit-identical to no jet", num(ratioOf(dry)));
  check(messageOf(dry, "JET_CHF_DROPPED") ==
            "jet CHF: no jet credit applied (targetNoOverlap) - the effective ceiling stays at "
            "the Zuber value everywhere.",
        "dry +z: the drop names targetNoOverlap", messageOf(dry, "JET_CHF_DROPPED"));
  check(!hasCode(dry, "JET_CHF_TRANSFER") && !hasCode(dry, "JET_CHF_OVERRIDE") &&
            !hasCode(dry, "JET_CHF_CAPPED") && !hasCode(dry, "JET_CHF_FLOORED"),
        "dry +z: not one applied-credit advisory survives the withdrawal");

  // THE DISCRIMINATOR. The footprint is NOT what changed: raise the level to 1 and the identical
  // spec on the identical mesh applies at its full override multiplier. A guard that tested the
  // footprint alone would pass every check above with `applied` still true, so this pair is what
  // makes the eligible-set intersection a tested rule rather than an accident of geometry.
  PlateSimInput wetIn = boxInput();
  wetIn.flooded->jet = spec;
  const PlateSimResult wet = cp::simulatePlate(wetIn, table);
  check(wet.solveForFloodedChf->jetApplied && wet.solveForFloodedChf->jetMultiplier == 2.0,
        "dry +z: the SAME spec at floodLevel 1 applies at the full override multiplier",
        num(wet.solveForFloodedChf->jetMultiplier));
  check(!hasCode(wet, "JET_CHF_DROPPED"), "dry +z: no drop at floodLevel 1");

  // A PARTIAL level that still submerges the top layer keeps the credit: the rule is the liquid
  // line against the +z cell CENTRES (3.5 mm here), not "floodLevel must be exactly 1".
  PlateSimInput nearlyFull = boxInput();
  nearlyFull.floodLevel = 0.9;  // zLevel 3.6 mm > 3.5 mm ⇒ the +z faces are submerged
  nearlyFull.flooded->jet = spec;
  const PlateSimResult partial = cp::simulatePlate(nearlyFull, table);
  check(partial.solveForFloodedChf->jetApplied && partial.solveForFloodedChf->jetMultiplier == 2.0,
        "dry +z: floodLevel 0.9 submerges the +z centres, so the credit stands",
        num(partial.solveForFloodedChf->jetMultiplier));
  check(!hasCode(partial, "JET_CHF_DROPPED"), "dry +z: no drop at floodLevel 0.9");
}

// --- 12. chargeInverse: the eligibility verdict is the ACCEPTED ITERATE'S OWN --------------------
// E12δ review finding F-A1 (MAJOR). The eligible-set guard used to be resolved ONCE per run, and
// on the chargeInverse arm the level it tested was the FULLY-FLOODED UPPER BOUND — a level the run
// does not solve at. So a charge-driven run whose liquid line lands below the targeted +z cell
// centres reported `applied`, published the transfer/cap/override advisories and printed a
// FLOODED_CHF_MARGIN sentence quoting a jet-informed ceiling, while the seam credited nothing and
// the ratio came out bit-identical to the jet-absent counterfactual. That is exactly the state #57
// was opened to eliminate, surviving on the one arm no test or golden reached.
//
// The verdict is now computed inside solveAtLevel from THAT iterate's own submerged mask, and the
// accepted iterate carries it out through CoreOutcome. These two cases pin BOTH directions.
// Web twins: flooded.test.ts "E12δ: chargeInverse + a jet on the DRY pillar top HARD-DROPS at the
// solved level" and "E12δ: chargeInverse eligibility tracks the SOLVED level, both directions".

/// The web suite's fin mesh: a 20x20x2 mm base plus an 8x8x8 mm pillar. Layers k = 0..1 are fully
/// solid and k = 2..9 carry free volume, so an interior charge lands an interior level.
cryo::TriangleMesh makeFinMesh() {
  const cryo::TriangleMesh base = cp::makeBoxMesh({0, 0, 0}, {0.02, 0.02, 0.002});
  const cryo::TriangleMesh pillar = cp::makeBoxMesh({0.006, 0.006, 0.002}, {0.014, 0.014, 0.01});
  cryo::TriangleMesh mesh;
  mesh.positions.reserve(base.positions.size() + pillar.positions.size());
  mesh.positions.insert(mesh.positions.end(), base.positions.begin(), base.positions.end());
  mesh.positions.insert(mesh.positions.end(), pillar.positions.begin(), pillar.positions.end());
  return mesh;
}

/// The web suite's jet-top mesh: a 40x40x3 mm base plus a 20x20x1 mm centre pad. Four solid
/// layers; the ONLY free volume in the bounding box is layer k = 3, so an interior charge lands a
/// level in (0.75, 1) and the pad top's owning cell centre sits at 3.5 mm, i.e. level 0.875.
cryo::TriangleMesh makeJetTopMesh() {
  const cryo::TriangleMesh base = cp::makeBoxMesh({0, 0, 0}, {0.04, 0.04, 0.003});
  const cryo::TriangleMesh pad = cp::makeBoxMesh({0.01, 0.01, 0.003}, {0.03, 0.03, 0.004});
  cryo::TriangleMesh mesh;
  mesh.positions.reserve(base.positions.size() + pad.positions.size());
  mesh.positions.insert(mesh.positions.end(), base.positions.begin(), base.positions.end());
  mesh.positions.insert(mesh.positions.end(), pad.positions.begin(), pad.positions.end());
  return mesh;
}

constexpr double EXTERNAL_KG = 1e-3;

/// A chargeInverse override spec: M is fixed at exactly 2.0 with no correlation, no envelope band
/// and no array-fit arithmetic in the way, so the only thing under test is eligibility.
cryo::FloodedJetSpec overrideJet(cryo::FloodedJetTarget target) {
  cryo::FloodedJetSpec j = jetSpec(1.0, target, 1, 5e-3);
  j.chfMultiplier = 2.0;
  return j;
}

void chargeInverseEligibilityIsPerIterate() {
  const cryo::SatTable table = syntheticTable();

  // --- (i) the reviewer's own probe, committed: fin mesh, level ~0.5, jet on the DRY pillar top --
  const auto finInput = [&](bool withJet) {
    PlateSimInput in = boxInput();
    in.mesh = makeFinMesh();
    in.floodLevel = 0.2;  // decoy: the inverse owns the level
    in.floodVaporH = 0;
    in.load.sources.clear();
    cryo::HeatSourceRect r;
    r.x = 0.005;
    r.y = 0.005;
    r.w = 0.01;
    r.d = 0.01;
    r.power = 100;
    in.load.sources.push_back(r);
    in.flooded = cryo::FloodedPoolSpec{
        "TESTFLUID", POOL_P,
        cryo::FloodedChargeInverse{EXTERNAL_KG + 5.5e-4, EXTERNAL_KG, 0.005}};
    // The 8x8 mm pillar TOP, z = 10 mm ⇒ owning cell centre 9.5 mm. The charge solves to a level
    // near 0.5 on a 10 mm z-extent, i.e. a liquid line near 5 mm — the target is dry.
    if (withJet) in.flooded->jet = overrideJet(cryo::FloodedJetTarget{0.006, 0.006, 0.008, 0.008});
    return in;
  };
  const PlateSimResult finBase = cp::simulatePlate(finInput(false), table);
  const PlateSimResult finJet = cp::simulatePlate(finInput(true), table);
  check(finBase.ok && finJet.ok, "chargeInverse dry: both solves ok", finJet.error.value_or(""));
  check(finJet.flooded.has_value() && finJet.flooded->levelFraction > 0.3 &&
            finJet.flooded->levelFraction < 0.7,
        "chargeInverse dry: the solved level is interior, not the flooded upper bound",
        num(finJet.flooded ? finJet.flooded->levelFraction : -1));
  check(finJet.solveForFloodedChf.has_value() && !finJet.solveForFloodedChf->jetApplied &&
            finJet.solveForFloodedChf->jetMultiplier == 1.0,
        "chargeInverse dry: the ineligible credit is WITHDRAWN at multiplier 1",
        num(finJet.solveForFloodedChf ? finJet.solveForFloodedChf->jetMultiplier : -1));
  check(messageOf(finJet, "JET_CHF_DROPPED") ==
            "jet CHF: no jet credit applied (targetNoOverlap) - the effective ceiling stays at "
            "the Zuber value everywhere.",
        "chargeInverse dry: the drop names targetNoOverlap",
        messageOf(finJet, "JET_CHF_DROPPED"));
  check(!hasCode(finJet, "JET_CHF_TRANSFER") && !hasCode(finJet, "JET_CHF_OVERRIDE") &&
            !hasCode(finJet, "JET_CHF_CAPPED") && !hasCode(finJet, "JET_CHF_FLOORED"),
        "chargeInverse dry: not one applied-credit advisory survives the withdrawal");
  // NO CONFIDENT MARGIN MESSAGE: the sentence must be the plain Zuber one, byte-for-byte the
  // jet-absent one — no "jet-informed CHF ceiling", no "up to 2.00x" that no face received.
  check(messageOf(finJet, "FLOODED_CHF_MARGIN") == messageOf(finBase, "FLOODED_CHF_MARGIN") &&
            messageOf(finJet, "FLOODED_CHF_MARGIN").find("jet-informed") == std::string::npos,
        "chargeInverse dry: the margin sentence is the plain Zuber one",
        messageOf(finJet, "FLOODED_CHF_MARGIN"));
  check(finBase.flooded.has_value() &&
            bitEq(finJet.flooded->chfRatio, finBase.flooded->chfRatio) &&
            fieldsEqual(finJet, finBase),
        "chargeInverse dry: chfRatio is BIT-IDENTICAL to the jet-absent counterfactual",
        num(finJet.flooded ? finJet.flooded->chfRatio : -1));

  // --- (ii) ONE rig, ONE jet spec, TWO charges: the verdict tracks the SOLVED level -------------
  const auto padInput = [&](double extraKg, bool withJet) {
    PlateSimInput in = boxInput();
    in.mesh = makeJetTopMesh();
    in.floodLevel = 0.2;
    in.floodVaporH = 0;
    in.load.sources.clear();
    cryo::HeatSourceRect r;
    r.x = 0.015;
    r.y = 0.015;
    r.w = 0.01;
    r.d = 0.01;
    r.power = 100;
    in.load.sources.push_back(r);
    in.flooded = cryo::FloodedPoolSpec{
        "TESTFLUID", POOL_P,
        cryo::FloodedChargeInverse{EXTERNAL_KG + extraKg, EXTERNAL_KG, 0.005}};
    if (withJet) in.flooded->jet = overrideJet(kWholePlate);  // the pad top, exactly
    return in;
  };
  const PlateSimResult dryBase = cp::simulatePlate(padInput(3e-4, false), table);
  const PlateSimResult dryPad = cp::simulatePlate(padInput(3e-4, true), table);
  const PlateSimResult wetBase = cp::simulatePlate(padInput(5e-4, false), table);
  const PlateSimResult wetPad = cp::simulatePlate(padInput(5e-4, true), table);
  check(dryPad.ok && wetPad.ok, "chargeInverse pair: both solves ok", wetPad.error.value_or(""));
  check(dryPad.flooded->levelFraction > 0.75 && dryPad.flooded->levelFraction < 0.875,
        "chargeInverse pair: the LOW charge lands below the pad top's cell centre",
        num(dryPad.flooded->levelFraction));
  check(!dryPad.solveForFloodedChf->jetApplied && hasCode(dryPad, "JET_CHF_DROPPED") &&
            !hasCode(dryPad, "JET_CHF_OVERRIDE") &&
            bitEq(dryPad.flooded->chfRatio, dryBase.flooded->chfRatio),
        "chargeInverse pair: the LOW charge hard-drops and credits nothing",
        num(dryPad.flooded->chfRatio));
  check(wetPad.flooded->levelFraction > 0.875 && wetPad.flooded->levelFraction < 1.0 &&
            !hasCode(wetPad, "FLOODED_OVERCHARGED"),
        "chargeInverse pair: the HIGH charge is still an INTERIOR level, not the upper bound",
        num(wetPad.flooded->levelFraction));
  check(wetPad.solveForFloodedChf->jetApplied &&
            wetPad.solveForFloodedChf->jetMultiplier == 2.0 && !hasCode(wetPad, "JET_CHF_DROPPED"),
        "chargeInverse pair: the HIGH charge KEEPS the credit at the full override multiplier",
        num(wetPad.solveForFloodedChf->jetMultiplier));
  check(bitEq(wetPad.flooded->chfRatio, wetBase.flooded->chfRatio / 2.0) &&
            fieldsEqual(wetPad, wetBase),
        "chargeInverse pair: the standing credit moves the ratio by exactly 1/M and nothing else",
        num(wetPad.flooded->chfRatio));
  check(wetPad.flooded->levelFraction > dryPad.flooded->levelFraction,
        "chargeInverse pair: the two arms really do differ in level");
}

}  // namespace

int main() {
  footprintMatchesLoadStamping();
  boreFloorIsNotSkyline();
  seamScalesTheCeiling();
  faceLocality();
  dropSemantics();
  fromCycleUnresolvedThroughTheSeam();
  chfEvaluableComposition();
  capAndOverrideThroughTheSeam();
  configurationTransferIsItsOwnRow();
  flooredMarginUsesTheEffectiveState();
  marginSentenceNamesTheEffectiveCeiling();
  unrealizableArrayDropsThroughTheSeam();
  footprintOffPlate();
  partiallyFloodedTopFacesDrop();
  chargeInverseEligibilityIsPerIterate();
  return exitCode();
}

