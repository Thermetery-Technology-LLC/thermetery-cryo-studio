// ============================================================================================
// load_face_test — E14/M2: loads on any faceS, SIMULTANEOUSLY (D-E14-5..11, D-E14-18/20/21).
//
// The owner's ask B, in his own corrected wording: "if you cool RAM with anything that's not
// stagnate air, the cooling takes place over the RAM sticks from above, and the load from the
// ICs are from the side of the sticks". N loads on N DIFFERENT faces must compose in ONE solve,
// so the two gates that carry the lane are (ii) exact degeneracy at dir = 4 and (xii) the RAM
// case — 40 W on NegX and 40 W on PosX at once with +z still wetted.
//
// Gates, numbered as in PLAN-E14-kickoff.md "## Lanes" → M2:
//   (ii)   dir = 4 is findLoadedCells ORDER-EQUAL (element for element), on the four
//          modules/voxelize grids that carry the key and on all five jet_seam rect cases.
//   (iii)  ±X and ±Y mirror isotropy at the plate layer.
//   (iv)   ±Z (and all six) closed form at the conduction layer, Robin list built by hand.
//   (v)    the wetting delta is MEASURED (mask on vs off), not asserted.
//   (vi)   side-face datum stability with and without a source body (D-E14-7).
//   (vii)  depth / skyline on a non-flat side face: LOAD_FACE_NON_PLANAR + depthSpanCells.
//   (viii) an overhanging rect reports landedArea < authored and raises LOAD_FOOTPRINT_QUANTIZED.
//   (x)    thread-count byte-replay on a +x case.
//   (xi)   absent ⇒ byte-identical, and explicit NegZ ⇒ byte-identical to absent (D-E14-10).
//   (xii)  the RAM case.
//   (xiii) corner ownership: one cell, one loaded face, one wetted face — once in each list.
//
// REALIZED PINS. Every number marked "REALIZED" below was produced by the first green run of
// this file on the DGX Spark (aarch64, gcc 13.3, -ffp-contract=off) and pinned here as a named
// constant, per the lane's "realize on first run then pin" rule. They are gates, not
// documentation: a change that moves them must move them deliberately.
//
// ONE DEVIATION, stated loudly. The plan's (iii)/(xii) mirror bands read "≤ 1e-9 K over every
// finite cell". PlateSimResult::T is f32 BY CONTRACT (types.hpp: "f32 BY CONTRACT (matches the
// TS Float32Array; the f64 solve rounds on publish)"), so one ULP at 300 K is already ~3e-5 K
// and 1e-9 K is not expressible in the published field, let alone achievable. This file
// therefore gates the published field in f32 ULPs (the tightest gate the contract admits) and
// gates the f64 scalars the result DOES carry at full precision — Rjc, Tmax, TbaseAvg — at
// 1e-9 relative, which is where the plan's intent actually lives.
// ============================================================================================
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/conduction.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "cryo/plate/voxelize.hpp"
#include "faces.hpp"
#include "golden.hpp"
#include "json_adapters.hpp"
#include "simulate_prep.hpp"

namespace ct = cryo::testing;
namespace cc = cryo::conduction;
namespace cp = cryo::plate;
namespace sp = cryo::plate::simprep;

using ct::check;

namespace {

// --------------------------------------------------------------------------------------------
// Small helpers
// --------------------------------------------------------------------------------------------

std::string num(double v) { return std::to_string(v); }
/// std::to_string truncates to 6 decimals, which hides exactly the magnitudes this file gates.
std::string num17(double v) {
  char buf[40];
  std::snprintf(buf, sizeof(buf), "%.17g", v);
  return std::string(buf);
}

int countCode(const std::vector<cryo::SimWarning>& ws, const std::string& code) {
  int n = 0;
  for (const cryo::SimWarning& w : ws)
    if (w.code == code) n++;
  return n;
}
int countCode(const cryo::PlateSimResult& r, const std::string& code) {
  return countCode(r.warnings, code);
}

// The results panel (ui/platelab/results_panel_model.cpp, loadPlacements rows) ties a placement
// row to its warnings by finding `region "<key>"` (a heat region) or `source "<key>"` (a rect)
// inside the MESSAGE of SOURCE_BODY_REGION_EMPTY / LOAD_FOOTPRINT_QUANTIZED. These pins hold the
// engine's wording to that contract, so a reworded message fails here and not silently there.
bool messageHas(const cryo::PlateSimResult& r, const std::string& code, const std::string& needle) {
  for (const cryo::SimWarning& w : r.warnings)
    if (w.code == code && w.message.find(needle) != std::string::npos) return true;
  return false;
}

/// |a−b| in f32 ULPs, with NaN==NaN treated as 0 ULPs (void voxels compare equal).
int64_t ulpF32(float a, float b) {
  if (std::isnan(a) && std::isnan(b)) return 0;
  if (std::isnan(a) != std::isnan(b)) return INT64_MAX;
  int32_t ia, ib;
  std::memcpy(&ia, &a, 4);
  std::memcpy(&ib, &b, 4);
  if (ia < 0) ia = static_cast<int32_t>(0x80000000u) - ia;
  if (ib < 0) ib = static_cast<int32_t>(0x80000000u) - ib;
  return std::llabs(static_cast<int64_t>(ia) - static_cast<int64_t>(ib));
}

cryo::PlateSimInput boxInput(double lx, double ly, double lz, double dx) {
  cryo::PlateSimInput in;
  in.mesh = cp::makeBoxMesh({0, 0, 0}, {lx, ly, lz});
  in.voxelSize = dx;
  in.material = cryo::PlateMaterial{"Copper", 390.0};
  in.hCoolant = 5000.0;
  in.Tcoolant = 300.0;
  in.wettedMode = cryo::WettedMode::AllExceptBase;
  return in;
}

/// A HeatSourceRect on a named face. NOTE the in-plane parameterisation (D-E14-7): (x,w) is the
/// LOWER-numbered remaining world axis and (y,d) the higher — so for ±x the pair is (y, z), for
/// ±y it is (x, z), and for ±z it is the shipped (x, y).
cryo::HeatSourceRect faceRect(cryo::LoadFaceDir face, double u, double v, double w, double d,
                              double power, const char* label) {
  cryo::HeatSourceRect r;
  r.x = u;
  r.y = v;
  r.w = w;
  r.d = d;
  r.power = power;
  r.label = std::string(label);
  r.face = face;
  return r;
}

sp::PreparedPlate prep(const cryo::PlateSimInput& in) {
  return sp::preparePlate(in, std::nullopt, [](double, const std::string&) {});
}

// --------------------------------------------------------------------------------------------
// (ii) EXACT DEGENERACY — dir = 4 is findLoadedCells element for element.
// --------------------------------------------------------------------------------------------
// This is the gate that makes D-E14-5 ("a SIBLING, never an edit") safe: findLoadedCells is
// pinned by four modules/voxelize fixtures, jet_seam_test.cpp:203-212 and the 48-case
// fail-closed ledger, so the sibling has to reproduce it, not merely agree with it as a set.

void degeneracyOnFixtureGrids() {
  const std::vector<std::string> ids = ct::listModuleCaseIds("voxelize");
  check(!ids.empty(), "(ii) voxelize module fixtures present");
  int grids = 0;
  int shippedGrids = 0;   // the FOUR pre-E14 committed grids that carry loadedCells
  int faceCaseGrids = 0;  // the E14 pedestal case, which also pins all six face walks
  for (const std::string& id : ids) {
    const nlohmann::json j = ct::loadModuleCase("voxelize", id);
    const nlohmann::json& e = j.at("expected");
    if (!e.value("ok", false) || !e.contains("loadedCells")) continue;  // the refusal case
    const nlohmann::json& inputs = j.at("inputs");

    cryo::TriangleMesh mesh;
    const bool hasGen = inputs.contains("generator") && !inputs.at("generator").is_null();
    if (hasGen && inputs.at("generator").get<std::string>() == "samplePlate") {
      mesh = cp::generateSamplePlate();
    } else {
      for (const auto& v : inputs.at("meshPositions"))
        mesh.positions.push_back(static_cast<float>(v.get<double>()));
    }
    const cp::VoxelizeOutcome out = cp::voxelize(mesh, inputs.at("voxelSize").get<double>());
    check(out.ok, std::string("(ii) ") + id + ": voxelize ok", out.error);
    if (!out.ok) continue;

    cc::GridView gv{out.grid.nx, out.grid.ny, out.grid.nz, out.grid.dx, &out.grid.solid};
    const nlohmann::json& rj = e.at("findLoadedCellsRect");
    const cc::LoadRect rect{rj.at("x").get<double>(), rj.at("y").get<double>(),
                            rj.at("w").get<double>(), rj.at("d").get<double>()};
    const bool preE14 = id.rfind("voxelize-face-load-", 0) != 0;
    if (preE14) shippedGrids++;
    const std::vector<int64_t> shipped = cc::findLoadedCells(gv, rect);
    const std::vector<int64_t> sibling = cc::findLoadedCellsOnFace(gv, rect, 4);
    check(shipped == sibling,
          std::string("(ii) ") + id + ": findLoadedCellsOnFace(dir=4) is ORDER-EQUAL to "
                                      "findLoadedCells (element for element)",
          num(static_cast<double>(shipped.size())) + " vs " +
              num(static_cast<double>(sibling.size())));
    // And both still equal the pinned fixture array, so the gate is anchored to the ledger and
    // not merely to the sibling agreeing with a drifted shipped function.
    std::vector<int64_t> pinned;
    for (const auto& v : e.at("loadedCells")) pinned.push_back(v.get<int64_t>());
    check(sibling == pinned,
          std::string("(ii) ") + id + ": findLoadedCellsOnFace(dir=4) reproduces the pinned "
                                      "loadedCells[] fixture array");
    grids++;

    // (vii) D-E14-22: the pedestal case additionally pins ALL SIX face walks and their
    // depth spans on a NON-FLAT-UNDERSIDE grid — the only geometry in the tree where the
    // skyline walk's divergence from a naive face slab is visible.
    if (!e.contains("faceLoadCases")) continue;
    faceCaseGrids++;
    for (const nlohmann::json& fc : e.at("faceLoadCases")) {
      const int64_t dir = fc.at("dir").get<int64_t>();
      const nlohmann::json& fr = fc.at("rect");
      const std::vector<int64_t> got = cc::findLoadedCellsOnFace(
          gv,
          cc::LoadRect{fr.at("x").get<double>(), fr.at("y").get<double>(),
                       fr.at("w").get<double>(), fr.at("d").get<double>()},
          dir);
      std::vector<int64_t> want;
      for (const auto& v : fc.at("cells")) want.push_back(v.get<int64_t>());
      const std::string tag = std::string("(vii) ") + id + " dir=" + std::to_string(dir);
      check(got == want, tag + ": the landed cell list is ORDER-EQUAL to the pinned fixture",
            num(static_cast<double>(got.size())) + " vs " + num(static_cast<double>(want.size())));
      check(static_cast<int64_t>(got.size()) == fc.at("cellCount").get<int64_t>(),
            tag + ": pinned cellCount (==)");
      // Every landed cell is the FIRST solid along the sweep, from the dir side inward.
      const int64_t axis = dir / 2;
      const int64_t stride[3] = {1, out.grid.nx, static_cast<int64_t>(out.grid.nx) * out.grid.ny};
      const int64_t n[3] = {out.grid.nx, out.grid.ny, out.grid.nz};
      const bool fromLow = (dir % 2) == 0;
      bool firstSolid = true;
      for (int64_t c : got) {
        const int64_t a = axis == 0 ? c % out.grid.nx
                                    : (axis == 1 ? (c / out.grid.nx) % out.grid.ny
                                                 : c / stride[2]);
        if (out.grid.solid[static_cast<std::size_t>(c)] != 1) firstSolid = false;
        for (int64_t s = 0; s < n[axis]; ++s) {
          const int64_t aa = fromLow ? s : (n[axis] - 1 - s);
          if (aa == a) break;
          if (out.grid.solid[static_cast<std::size_t>(c + stride[axis] * (aa - a))] == 1)
            firstSolid = false;
        }
      }
      check(firstSolid, tag + ": every landed cell is the FIRST solid along the sweep");
    }
  }
  check(shippedGrids == 4,
        "(ii) all FOUR pre-E14 modules/voxelize grids carrying loadedCells were exercised",
        num(static_cast<double>(shippedGrids)));
  check(faceCaseGrids == 1, "(vii) the pedestal face-load fixture was exercised",
        num(static_cast<double>(faceCaseGrids)));
  check(grids == 5, "(ii) five grids in total (the four shipped + the E14 pedestal)",
        num(static_cast<double>(grids)));
}

void degeneracyOnJetSeamRects() {
  // The five jet_seam_test.cpp:203-212 rect cases, verbatim — including the
  // "cell-centre-aligned corners" case, the only shape where the eps-INCLUSIVE rule differs
  // from an eps-EXCLUSIVE one on BOTH edges at once (mutation-verified there).
  const int64_t nx = 8, ny = 8, nz = 3;
  const std::vector<uint8_t> solid(static_cast<std::size_t>(nx * ny * nz), 1);
  cc::GridView grid{nx, ny, nz, 1e-3, &solid};
  struct Rect {
    const char* what;
    double x, y, w, d;
  };
  const Rect rects[] = {
      {"die-shaped 3x3 columns", 0.002, 0.002, 0.003, 0.003},
      {"single column", 0.002, 0.002, 0.001, 0.001},
      {"whole grid", 0.0, 0.0, 0.008, 0.008},
      {"cell-centre-aligned corners", 0.0025, 0.0025, 0.003, 0.003},
      {"off-grid", 0.020, 0.020, 0.002, 0.002},
  };
  for (const Rect& r : rects) {
    const cc::LoadRect lr{r.x, r.y, r.w, r.d};
    check(cc::findLoadedCells(grid, lr) == cc::findLoadedCellsOnFace(grid, lr, 4),
          std::string("(ii) jet_seam rect [") + r.what + "]: dir=4 ORDER-EQUAL to findLoadedCells");
  }
  // Out-of-range dir is inert rather than undefined (defensive; prep never produces one).
  check(cc::findLoadedCellsOnFace(grid, cc::LoadRect{0, 0, 0.008, 0.008}, 6).empty(),
        "(ii) dir out of range selects nothing");
  check(cc::findLoadedCellsOnFace(grid, cc::LoadRect{0, 0, 0.008, 0.008}, -1).empty(),
        "(ii) negative dir selects nothing");
}

void sixFaceSelectionOnASolidBlock() {
  // A solid 8×8×3 block: each face walk must select the whole face, exactly once per column,
  // in the in-plane scan order (v outer, u inner) and with the correct end of the sweep axis.
  const int64_t nx = 8, ny = 8, nz = 3;
  const std::vector<uint8_t> solid(static_cast<std::size_t>(nx * ny * nz), 1);
  cc::GridView grid{nx, ny, nz, 1e-3, &solid};
  const int64_t nxny = nx * ny;
  const struct { int64_t dir; int64_t expect; } cases[] = {
      {0, ny * nz}, {1, ny * nz}, {2, nx * nz}, {3, nx * nz}, {4, nx * ny}, {5, nx * ny}};
  for (const auto& c : cases) {
    const std::vector<int64_t> cells =
        cc::findLoadedCellsOnFace(grid, cc::LoadRect{0, 0, 0.008, 0.008}, c.dir);
    check(static_cast<int64_t>(cells.size()) == c.expect,
          "(ii) solid block dir=" + std::to_string(c.dir) + ": one cell per face column",
          num(static_cast<double>(cells.size())) + " expected " + num(static_cast<double>(c.expect)));
    bool onFace = true;
    for (int64_t idx : cells) {
      const int64_t i = idx % nx, j = (idx / nx) % ny, k = idx / nxny;
      const int64_t coord[3] = {i, j, k};
      const int64_t n[3] = {nx, ny, nz};
      const int64_t a = c.dir / 2;
      const int64_t want = (c.dir % 2 == 0) ? 0 : n[a] - 1;
      if (coord[a] != want) onFace = false;
    }
    check(onFace, "(ii) solid block dir=" + std::to_string(c.dir) +
                      ": every selected cell sits on that face");
    std::set<int64_t> uniq(cells.begin(), cells.end());
    check(uniq.size() == cells.size(),
          "(ii) solid block dir=" + std::to_string(c.dir) + ": no duplicate cells");
  }
}

// --------------------------------------------------------------------------------------------
// (iv) CLOSED FORM AT THE CONDUCTION LAYER — the six rotations of one 1-D column.
// --------------------------------------------------------------------------------------------
// The Robin list is built BY HAND here, so `faces.cpp:147`'s unconditional base-plane rule (which
// would make a NegZ/PosZ pair not-a-mirror at the plate layer — the reason (iii) excludes ±Z)
// never enters. Analytic chain: N cells, Q into the loaded end, one Robin face h·A at the other:
//   T_loaded − T_f = Q·(N−1)·dx/(k·A) + Q/(h·A).

constexpr double kSixRotationAnalyticTolK = 1e-6;  // the shipped cpu::conduction_perface tier
// REALIZED on the first green run: the spread between a forward rotation and its REVERSED twin
// (dir 1/3/5), which is FP reduction order, not physics. Pinned so a real drift cannot hide.
constexpr double kSixRotationReversedBandK = 0.0;  // REALIZED: exactly 0 — bit-identical.

void sixRotationClosedForm() {
  const int64_t N = 8;
  const double dx = 1e-3, kMat = 390.0, h = 5000.0, Tf = 300.0, Q = 5.0;
  const double A = dx * dx;
  const double analytic = Tf + Q * static_cast<double>(N - 1) * dx / (kMat * A) + Q / (h * A);
  double worst = 0.0;
  std::vector<std::vector<double>> sequences;
  for (int64_t dir = 0; dir < 6; ++dir) {
    const int64_t axis = dir / 2;
    int64_t n[3] = {1, 1, 1};
    n[axis] = N;
    const int64_t nx = n[0], ny = n[1], nz = n[2];
    const int64_t total = nx * ny * nz;
    std::vector<uint8_t> solid(static_cast<std::size_t>(total), 1);
    cc::GridView gv{nx, ny, nz, dx, &solid};

    // The load walk supplies the loaded cell; the rect covers the whole (1 cell) cross-section.
    const std::vector<int64_t> loaded =
        cc::findLoadedCellsOnFace(gv, cc::LoadRect{0, 0, dx, dx}, dir);
    check(loaded.size() == 1, "(iv) dir=" + std::to_string(dir) + ": one loaded cell",
          num(static_cast<double>(loaded.size())));
    if (loaded.size() != 1) continue;
    const int64_t stride[3] = {1, nx, nx * ny};
    const int64_t loadedEnd = (dir % 2 == 0) ? 0 : N - 1;
    const int64_t wettedEnd = (dir % 2 == 0) ? N - 1 : 0;
    check(loaded[0] == stride[axis] * loadedEnd,
          "(iv) dir=" + std::to_string(dir) + ": the walk landed on the dir-side end cell");

    cc::ConductionProblem pr;
    pr.nx = nx;
    pr.ny = ny;
    pr.nz = nz;
    pr.dx = dx;
    pr.solid = std::make_shared<const std::vector<uint8_t>>(solid);
    pr.k = kMat;
    pr.robin.push_back({stride[axis] * wettedEnd, h, Tf});
    pr.neumann.push_back({loaded[0], Q});
    pr.tolerance = 1e-12;
    const cc::ConductionSolution sol = cc::solveConduction(pr, 1);
    check(sol.ok, "(iv) dir=" + std::to_string(dir) + ": solve ok", sol.error);
    if (!sol.ok) continue;

    // The sequence from the LOADED end toward the wetted end — the index permutation that makes
    // the six rotations comparable.
    std::vector<double> seq;
    for (int64_t s = 0; s < N; ++s) {
      const int64_t a = (dir % 2 == 0) ? s : (N - 1 - s);
      seq.push_back(sol.T[static_cast<std::size_t>(stride[axis] * a)]);
    }
    sequences.push_back(seq);
    const double err = std::abs(seq.front() - analytic);
    if (err > worst) worst = err;
    check(err <= kSixRotationAnalyticTolK,
          "(iv) dir=" + std::to_string(dir) +
              ": loaded-face T matches Q(N-1)dx/(kA) + Q/(hA) to 1e-6 K",
          "err " + num(err) + " K (T " + num(seq.front()) + " analytic " + num(analytic) + ")");
  }
  // Identity of the six sequences after the permutation above. dir 0/2/4 are the SAME linear
  // system (load at chain index 0, Robin at N−1) laid out along three different strides, so they
  // must be BIT-identical; dir 1/3/5 are the reversed system, whose CG reductions sum the same
  // multiset in reverse index order, so they are equal only to a realized FP band.
  check(sequences.size() == 6, "(iv) all six rotations solved",
        num(static_cast<double>(sequences.size())));
  double worstEvenBit = 0.0, worstOddAbs = 0.0;
  for (std::size_t s = 1; s < sequences.size(); ++s)
    for (std::size_t i = 0; i < sequences[0].size(); ++i) {
      const double d = std::abs(sequences[s][i] - sequences[0][i]);
      if (s % 2 == 0) {
        worstEvenBit = std::max(worstEvenBit, d);
        check(sequences[s][i] == sequences[0][i],
              "(iv) rotation " + std::to_string(s) + " cell " + std::to_string(i) +
                  ": T sequence BIT-identical to the dir=0 rotation after index permutation",
              num(sequences[s][i]) + " vs " + num(sequences[0][i]));
      } else {
        worstOddAbs = std::max(worstOddAbs, d);
      }
    }
  std::fprintf(stderr,
               "REALIZED (iv) worst |T_face - analytic| = %.17g K; even-rotation spread = %.17g K; "
               "odd(reversed)-rotation spread = %.17g K\n",
               worst, worstEvenBit, worstOddAbs);
  check(worstOddAbs <= kSixRotationReversedBandK,
        "(iv) the reversed rotations agree with the forward ones inside the pinned realized band",
        num(worstOddAbs));
  check(worst <= kSixRotationAnalyticTolK, "(iv) worst analytic error over all six rotations",
        num(worst));
}

// --------------------------------------------------------------------------------------------
// (xi) ABSENT ⇒ BYTE-IDENTICAL, and explicit NegZ ⇒ byte-identical to absent (D-E14-10).
// --------------------------------------------------------------------------------------------

void absentAndDegenerateNegZAreByteIdentical() {
  cryo::PlateSimInput bare = boxInput(0.012, 0.012, 0.006, 1e-3);
  cryo::HeatSourceRect r;
  r.x = 0.004;
  r.y = 0.004;
  r.w = 0.004;
  r.d = 0.004;
  r.power = 100.0;
  r.label = std::string("die");
  bare.load.sources.push_back(r);

  cryo::PlateSimInput tagged = bare;
  tagged.load.sources[0].face = cryo::LoadFaceDir::NegZ;  // the degenerate spelling

  const cryo::PlateSimResult a = cp::simulatePlate(bare, std::nullopt);
  const cryo::PlateSimResult b = cp::simulatePlate(tagged, std::nullopt);
  check(a.ok && b.ok, "(xi) both spellings solve");
  check(!a.loadPlacements.has_value(),
        "(xi) face absent ⇒ NO loadPlacements block (present-IFF, absent ⇒ byte-identical)");
  check(!b.loadPlacements.has_value(),
        "(xi) explicit NegZ ⇒ NO loadPlacements block either (D-E14-10)");
  check(ct::bitEqualF32(a.T, b.T), "(xi) explicit NegZ field is bitEqualF32 to absent");
  check(a.Tmax == b.Tmax && a.TbaseAvg == b.TbaseAvg && a.Rjc == b.Rjc &&
            a.wettedArea == b.wettedArea && a.totalPower == b.totalPower,
        "(xi) explicit NegZ scalars are bit-equal to absent");
  check(a.warnings.size() == b.warnings.size(),
        "(xi) warnings vector identical in SIZE (the pre-pass emits nothing)");
  bool sameOrder = a.warnings.size() == b.warnings.size();
  for (std::size_t i = 0; sameOrder && i < a.warnings.size(); ++i)
    sameOrder = a.warnings[i].code == b.warnings[i].code &&
                a.warnings[i].severity == b.warnings[i].severity &&
                a.warnings[i].message == b.warnings[i].message;
  check(sameOrder, "(xi) warnings vector identical in CONTENT AND ORDER");

  // The prep's own surfaces: no mask allocated, no placements recorded.
  const sp::PreparedPlate p = prep(tagged);
  check(!p.anyFaceLoad && p.loadFaceMask.empty(),
        "(xi) explicit NegZ allocates NO exclusion mask (D-E14-9: nothing when there are none)");
  check(p.loadPlacements.empty(), "(xi) explicit NegZ records no placement");
}

void faceArraysAreBitFrozenOnTheSamplePlate() {
  // (i): the wetted / wettedVoid / dir / exteriorUnwetted arrays on the sample plate under BOTH
  // AllExceptBase and InternalChannels, with no face load anywhere, must be exactly what the
  // shipped three-argument call produces — i.e. the new fourth parameter is inert at nullptr.
  const cp::VoxelizeOutcome out = cp::voxelize(cp::generateSamplePlate(), 1e-3);
  check(out.ok, "(i) sample plate voxelizes", out.error);
  if (!out.ok) return;
  cc::GridView gv{out.grid.nx, out.grid.ny, out.grid.nz, out.grid.dx, &out.grid.solid};
  const std::vector<uint8_t> cls = cc::classifyVoids(gv);
  const std::vector<uint8_t> emptyMask(out.grid.solid.size(), 0);
  for (const cc::WettedMode mode : {cc::WettedMode::AllExceptBase, cc::WettedMode::InternalChannels}) {
    const std::string tag = mode == cc::WettedMode::AllExceptBase ? "allExceptBase" : "internalChannels";
    const cc::BoundaryFaces shipped = cc::collectBoundaryFaces(gv, cls, mode, 0);
    const cc::BoundaryFaces nullMask = cc::collectBoundaryFaces(gv, cls, mode, 0, nullptr);
    const cc::BoundaryFaces zeroMask = cc::collectBoundaryFaces(gv, cls, mode, 0, &emptyMask);
    check(shipped.wetted == nullMask.wetted && shipped.wettedVoid == nullMask.wettedVoid &&
              shipped.dir == nullMask.dir && shipped.exteriorUnwetted == nullMask.exteriorUnwetted,
          "(i) " + tag + ": nullptr mask is bit-identical to the shipped 3-arg call");
    check(shipped.wetted == zeroMask.wetted && shipped.wettedVoid == zeroMask.wettedVoid &&
              shipped.dir == zeroMask.dir && shipped.exteriorUnwetted == zeroMask.exteriorUnwetted,
          "(i) " + tag + ": an ALL-ZERO mask is bit-identical too (the predicate is additive)");
  }
}

// --------------------------------------------------------------------------------------------
// (iii) ±X and ±Y MIRROR ISOTROPY AT THE PLATE LAYER.
// --------------------------------------------------------------------------------------------
// On an x-symmetric plate with uniform h, a load on NegX and its mirror on PosX must produce
// mirror-image fields. ±Z is deliberately EXCLUDED and covered by (iv) instead: faces.cpp:147
// unconditionally unwets the base plane in every mode, so a NegZ/PosZ pair is NOT a mirror image
// and the assertion could not hold.

// REALIZED on the first green run (see the deviation note at the top of this file): the worst
// f32 ULP distance between a field and its mirror, and the worst relative Rjc gap.
constexpr int64_t kMirrorWorstUlp = 0;        // REALIZED: 0 ULP — the mirror is BIT-exact.
constexpr double kMirrorRjcRelTol = 1e-9;

void mirrorIsotropy(int axis) {
  const char* tag = axis == 0 ? "(iii) ±X" : "(iii) ±Y";
  cryo::PlateSimInput a = boxInput(0.012, 0.012, 0.006, 1e-3);
  cryo::PlateSimInput b = a;
  // (u, v) are (y, z) for ±x and (x, z) for ±y — both of which are mirror-invariant under the
  // axis being mirrored, so the SAME (u, v) rect is the mirror rect.
  const cryo::LoadFaceDir lo = axis == 0 ? cryo::LoadFaceDir::NegX : cryo::LoadFaceDir::NegY;
  const cryo::LoadFaceDir hi = axis == 0 ? cryo::LoadFaceDir::PosX : cryo::LoadFaceDir::PosY;
  a.load.sources.push_back(faceRect(lo, 0.004, 0.002, 0.004, 0.002, 200.0, "side"));
  b.load.sources.push_back(faceRect(hi, 0.004, 0.002, 0.004, 0.002, 200.0, "side"));

  const cryo::PlateSimResult ra = cp::simulatePlate(a, std::nullopt);
  const cryo::PlateSimResult rb = cp::simulatePlate(b, std::nullopt);
  check(ra.ok && rb.ok, std::string(tag) + ": both solves ok");
  if (!ra.ok || !rb.ok) return;
  check(ra.totalPower == 200.0 && rb.totalPower == 200.0,
        std::string(tag) + ": 200 W applied on each side");

  const int64_t nx = ra.grid.nx, ny = ra.grid.ny, nz = ra.grid.nz;
  const int64_t nxny = nx * ny;
  int64_t worstUlp = 0;
  std::size_t nanMismatch = 0;
  for (int64_t k = 0; k < nz; ++k)
    for (int64_t j = 0; j < ny; ++j)
      for (int64_t i = 0; i < nx; ++i) {
        const int64_t idx = i + nx * j + nxny * k;
        const int64_t mi = axis == 0 ? (nx - 1 - i) : i;
        const int64_t mj = axis == 0 ? j : (ny - 1 - j);
        const int64_t mirror = mi + nx * mj + nxny * k;
        const float va = ra.T[static_cast<std::size_t>(idx)];
        const float vb = rb.T[static_cast<std::size_t>(mirror)];
        if (std::isnan(va) != std::isnan(vb)) nanMismatch++;
        const int64_t u = ulpF32(va, vb);
        if (u != INT64_MAX && u > worstUlp) worstUlp = u;
      }
  check(nanMismatch == 0, std::string(tag) + ": identical NaN masks under the mirror",
        num(static_cast<double>(nanMismatch)));
  std::fprintf(stderr, "REALIZED %s worst mirror ULP = %lld\n", tag,
               static_cast<long long>(worstUlp));
  check(worstUlp <= kMirrorWorstUlp,
        std::string(tag) + ": mirrored field agrees to the pinned f32 ULP band",
        num(static_cast<double>(worstUlp)));
  const double rjcRel = std::abs(ra.Rjc - rb.Rjc) / std::abs(ra.Rjc);
  std::fprintf(stderr, "REALIZED %s Rjc rel gap = %.17g (Rjc %.17g)\n", tag, rjcRel, ra.Rjc);
  check(rjcRel <= kMirrorRjcRelTol, std::string(tag) + ": |Rjc_a − Rjc_b| ≤ 1e-9·Rjc_a",
        num(rjcRel));
  const double tmaxRel = std::abs(ra.Tmax - rb.Tmax) / std::abs(ra.Tmax);
  check(tmaxRel <= kMirrorRjcRelTol, std::string(tag) + ": Tmax agrees to 1e-9 relative",
        num(tmaxRel));
}

// --------------------------------------------------------------------------------------------
// (v) THE WETTING DELTA IS MEASURED, NOT ASSERTED (D-E14-8).
// --------------------------------------------------------------------------------------------
// A 200 W +z load on the sample plate under AllExceptBase. The same case is run once with the
// mask DISABLED (the "debug switch" is the nullptr the parameter already takes), its ΔTmax is
// REALIZED and pinned exact, and the test asserts only its SIGN — masked is hotter, because a
// die pressed against a face blocks coolant there. The honest magnitude is modest: at h = 5000
// and dx = 1 mm copper one Robin face is h·dx² = 5e-3 W/K against a conduction face's k·dx =
// 0.39 W/K, about 1.3 %.

// REALIZED on the first run: masking the loaded +z face of the sample plate under
// AllExceptBase raises Tmax by this much (330.42546764308247 K masked vs 324.12473975559453 K
// open). ~1.9 % of the 330 K peak and ~24 % of the 25 K rise — the conservative and physically
// correct direction, and a real number instead of the order-of-magnitude claim the effect is
// sometimes given.
constexpr double kWettingDeltaTmaxK = 6.3007278874879376;
constexpr double kWettingDeltaRelTol = 1e-6;

void wettingDeltaMeasured() {
  cryo::PlateSimInput in;
  in.mesh = cp::generateSamplePlate();
  in.voxelSize = 1e-3;
  in.material = cryo::PlateMaterial{"Copper", 390.0};
  in.hCoolant = 5000.0;
  in.Tcoolant = 300.0;
  in.wettedMode = cryo::WettedMode::AllExceptBase;
  // The plan's energy band for this gate is relError < 1e-8, which is below the shipped default
  // CG stop (1e-6 relative residual) — so the rig asks for the residual the gate needs.
  in.tolerance = 1e-12;
  in.load.sources.push_back(
      faceRect(cryo::LoadFaceDir::PosZ, 0.020, 0.010, 0.020, 0.020, 200.0, "top"));

  const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
  check(r.ok, "(v) +z load on the sample plate solves", r.error.value_or(""));
  if (!r.ok) return;
  check(r.energyBalance.relError < 1e-8, "(v) energy conserved to relError < 1e-8",
        num17(r.energyBalance.relError));
  check(countCode(r, "LOAD_FACE_UNWETTED") == 1,
        "(v) LOAD_FACE_UNWETTED states the wetted-area delta exactly once");
  check(r.loadPlacements.has_value() && r.loadPlacements->size() == 1,
        "(v) one placement recorded");

  // The A/B. Both runs share the prep and every solver knob; only the Robin set differs.
  const sp::PreparedPlate p = prep(in);
  check(p.anyFaceLoad && !p.loadFaceMask.empty(), "(v) the exclusion mask was allocated");
  if (p.refusal.has_value()) return;
  const cryo::plate::VoxelGrid& g = p.grid();
  cc::GridView gv{g.nx, g.ny, g.nz, g.dx, &g.solid};
  const cc::BoundaryFaces unmasked =
      cc::collectBoundaryFaces(gv, p.cls, cc::WettedMode::AllExceptBase, p.addedLayers);
  check(unmasked.wetted.size() > p.faces.wetted.size(),
        "(v) the mask removed wetted faces",
        num(static_cast<double>(unmasked.wetted.size())) + " -> " +
            num(static_cast<double>(p.faces.wetted.size())));

  auto solveWith = [&](const cc::BoundaryFaces& faces) {
    cc::ConductionProblem pr;
    pr.nx = g.nx;
    pr.ny = g.ny;
    pr.nz = g.nz;
    pr.dx = g.dx;
    pr.solid = std::make_shared<const std::vector<uint8_t>>(g.solid);
    pr.k = in.material.k;
    for (int64_t c : faces.wetted) pr.robin.push_back({c, in.hCoolant, in.Tcoolant});
    pr.neumann = p.neumann;
    pr.tolerance = 1e-10;
    return cc::solveConduction(pr, 1);
  };
  const cc::ConductionSolution masked = solveWith(p.faces);
  const cc::ConductionSolution open = solveWith(unmasked);
  check(masked.ok && open.ok, "(v) both A/B solves ok");
  if (!masked.ok || !open.ok) return;
  double tMasked = -1e300, tOpen = -1e300;
  for (std::size_t i = 0; i < masked.T.size(); ++i) {
    if (std::isfinite(masked.T[i]) && masked.T[i] > tMasked) tMasked = masked.T[i];
    if (std::isfinite(open.T[i]) && open.T[i] > tOpen) tOpen = open.T[i];
  }
  const double delta = tMasked - tOpen;
  std::fprintf(stderr, "REALIZED (v) masked-minus-unmasked dTmax = %.17g K (Tmax %.17g / %.17g)\n",
               delta, tMasked, tOpen);
  check(delta > 0,
        "(v) SIGN: masking the loaded face is HOTTER (a die blocks coolant there) — the only "
        "thing asserted; the magnitude is realized, not fabricated",
        num(delta) + " K");
  check(std::abs(delta - kWettingDeltaTmaxK) <=
            kWettingDeltaRelTol * std::max(std::abs(kWettingDeltaTmaxK), 1e-30),
        "(v) the realized ΔTmax is pinned EXACT at 1e-6 relative", num(delta));
}

// --------------------------------------------------------------------------------------------
// (vi) SIDE-FACE DATUM STABILITY (D-E14-7).
// --------------------------------------------------------------------------------------------
// The same ±x rect, with and without a source body, must select an IDENTICAL cell set. Without
// the addedLayers·dx compensation this fails silently: augmentGridForBodies shifts origin[2]
// down while leaving origin x/y alone, so a side-face rect would slide the moment a body is
// added, and no existing test would catch it.

void sideFaceDatumStability() {
  auto rig = [](bool withBody) {
    cryo::PlateSimInput in;
    in.mesh = cp::generateWaterblockMesh(0.02, 0.02, 0.006, 0.004, 0.002, 0.018, 0.002, 0.004);
    in.voxelSize = 1e-3;
    in.material = cryo::PlateMaterial{"Copper", 390.0};
    in.hCoolant = 10000.0;
    in.Tcoolant = 300.0;
    in.wettedMode = cryo::WettedMode::InternalChannels;
    // (u, v) = (y, z); z is PLATE-local, measured from the plate's bottom bbox plane.
    in.load.sources.push_back(
        faceRect(cryo::LoadFaceDir::NegX, 0.006, 0.004, 0.008, 0.002, 50.0, "side"));
    if (withBody) {
      cryo::SourceBodySpec b;
      b.id = "die";
      b.x = 0.007;
      b.y = 0.007;
      b.w = 0.006;
      b.d = 0.006;
      b.h = 0.003;
      b.power = 50.0;
      in.sourceBodies.push_back(b);
    }
    return in;
  };
  const sp::PreparedPlate bare = prep(rig(false));
  const sp::PreparedPlate withBody = prep(rig(true));
  check(!bare.refusal.has_value() && !withBody.refusal.has_value(),
        "(vi) neither rig refuses");
  if (bare.refusal.has_value() || withBody.refusal.has_value()) return;
  check(bare.addedLayers == 0 && withBody.addedLayers == 3,
        "(vi) the body augmented the grid by 3 layers (the datum shift under test)",
        num(static_cast<double>(withBody.addedLayers)));
  check(bare.loadTracks.size() == 1 && withBody.loadTracks.size() == 1,
        "(vi) the side load placed in both rigs");
  if (bare.loadTracks.empty() || withBody.loadTracks.empty()) return;

  // Compare in PLATE-local (i, j, k − addedLayers) so the two grids are comparable at all.
  auto plateLocal = [](const sp::PreparedPlate& p) {
    const cryo::plate::VoxelGrid& g = p.grid();
    const int64_t nxny = static_cast<int64_t>(g.nx) * static_cast<int64_t>(g.ny);
    std::set<std::array<int64_t, 3>> s;
    for (int64_t c : p.loadTracks[0].cells)
      s.insert({c % g.nx, (c / g.nx) % g.ny, c / nxny - p.addedLayers});
    return s;
  };
  const auto a = plateLocal(bare);
  const auto b = plateLocal(withBody);
  check(!a.empty(), "(vi) the side rect selected cells at all",
        num(static_cast<double>(a.size())));
  check(a == b,
        "(vi) the SAME ±x rect selects an IDENTICAL cell set with and without a source body "
        "(set equality, not count equality)",
        num(static_cast<double>(a.size())) + " vs " + num(static_cast<double>(b.size())));
  check(countCode(withBody.warnings, "LOAD_FACE_UNSUPPORTED") == 0,
        "(vi) a plate-row side load beside a body is NOT refused");
}

void sideFaceOnABodyRowIsRefused() {
  // D-E14-18: an analytic box body's faces stay ±z (M4 retired the refusal for component-owned
  // faces only). A side rect authored BELOW the plate's bottom bbox plane is the only way to
  // reach one, and the shipped plan-view SOURCE_BODY_RECT_OVERLAP refusal cannot see it — so it
  // must refuse here, loudly, rather than land heat on a face the operator has no mating model for.
  cryo::PlateSimInput in;
  in.mesh = cp::generateWaterblockMesh(0.02, 0.02, 0.006, 0.004, 0.002, 0.018, 0.002, 0.004);
  in.voxelSize = 1e-3;
  in.material = cryo::PlateMaterial{"Copper", 390.0};
  in.hCoolant = 10000.0;
  in.Tcoolant = 300.0;
  in.wettedMode = cryo::WettedMode::InternalChannels;
  in.load.sources.push_back(
      faceRect(cryo::LoadFaceDir::NegX, 0.007, -0.002, 0.006, 0.001, 50.0, "die-side"));
  cryo::SourceBodySpec b;
  b.id = "die";
  b.x = 0.007;
  b.y = 0.007;
  b.w = 0.006;
  b.d = 0.006;
  b.h = 0.003;
  b.power = 50.0;
  in.sourceBodies.push_back(b);
  const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
  check(!r.ok, "(vi/D-E14-18) a body-row side load REFUSES");
  check(countCode(r, "LOAD_FACE_UNSUPPORTED") == 1,
        "(vi/D-E14-18) exactly one LOAD_FACE_UNSUPPORTED, Critical");
  bool crit = false;
  for (const cryo::SimWarning& w : r.warnings)
    if (w.code == "LOAD_FACE_UNSUPPORTED" && w.severity == cryo::WarningSeverity::Critical)
      crit = true;
  check(crit, "(vi/D-E14-18) the code is registered Critical");
}

void faceLoadsAboveAnUndersideBody() {
  for (const cryo::LoadFaceDir face : {cryo::LoadFaceDir::PosZ, cryo::LoadFaceDir::NegX}) {
    cryo::PlateSimInput in = boxInput(0.020, 0.020, 0.010, 1e-3);
    cryo::SourceBodySpec body;
    body.id = "underside-die";
    body.x = body.y = 0.007;
    body.w = body.d = 0.006;
    body.h = 0.003;
    body.power = 20.0;
    in.sourceBodies.push_back(body);
    // On +z these are (x,y); on -x they are (y,z). Both are on the PLATE, with
    // no physical overlap with the body below z=0, despite overlapping as XY boxes.
    in.load.sources.push_back(faceRect(face, 0.007, 0.007, 0.006,
                                       face == cryo::LoadFaceDir::PosZ ? 0.006 : 0.002,
                                       30.0, "plate-face"));
    const sp::PreparedPlate p = prep(in);
    check(!p.refusal.has_value(), "face/body: a plate top or side load can sit above an underside die");
    check(countCode(p.warnings, "SOURCE_BODY_RECT_OVERLAP") == 0,
          "face/body: the underside-only overlap guard does not reinterpret face coordinates as XY");
    check(p.appliedPower == 50.0, "face/body: body and face load both apply their authored watts");
  }
}

// Observe the actual Robin sets delivered by every channel Picard/polish solve. An
// interior +z patch has just one exterior face per cell; a side patch also touches
// the top edge, so compare face MULTIPLICITIES rather than excluding whole cells.
class AmbientFaceAuditBackend final : public cc::ConductionBackend {
 public:
  explicit AmbientFaceAuditBackend(const sp::PreparedPlate& p)
      : cpu_(cc::makeConductionBackend(cc::BackendPreference::Cpu)) {
    for (const cc::RobinFace& f : p.robin)
      if (f.h == 100.0 && f.Tf == 290.0) expected_[f.cell]++;
  }
  cc::ConductionSolution solve(const cc::ConductionProblem& problem, int = 0) override {
    std::map<int64_t, int> actual;
    for (const cc::RobinFace& f : problem.robin)
      if (f.h == 100.0 && f.Tf == 290.0) actual[f.cell]++;
    matches = matches && actual == expected_;
    solves++;
    return cpu_->solve(problem, 1);
  }
  const char* kind() const override { return cpu_->kind(); }
  const std::string& fallbackReason() const override { return cpu_->fallbackReason(); }
  bool matches{true};
  int solves{0};

 private:
  std::unique_ptr<cc::ConductionBackend> cpu_;
  std::map<int64_t, int> expected_;
};

// The E1 sample-plate rig in all three channel phases, CoolProp-free: the committed fixture
// SatTable for two-phase, and constant properties shared by the single-phase and supercritical
// tables. Only boundary ownership is under test; no correlation pins change.
struct ChannelRig {
  nlohmann::json fixture;
  cryo::SatTable sat;
  cryo::LiquidPropTable liquid;
  cryo::SupercriticalPropTable sc;
};

ChannelRig channelRig() {
  ChannelRig rig;
  rig.fixture = ct::loadModuleCase("couple", "couple-sample-plate-synthetic").at("inputs");
  rig.sat = rig.fixture.at("satTable").get<cryo::SatTable>();
  cryo::LiquidPropTable& liquid = rig.liquid;
  liquid.fluid = "TESTLIQUID";
  liquid.pressure = 300000.0;
  liquid.Tsat = 372.76;
  for (int i = 0; i < 8; ++i) {
    const double T = 290.0 + 10.0 * i;
    liquid.T.push_back(T);
    liquid.h.push_back(100000.0 + 4180.0 * (T - 290.0));
    liquid.rho.push_back(1000.0);
    liquid.mu.push_back(1e-3);
    liquid.k.push_back(0.6);
    liquid.cp.push_back(4180.0);
  }
  cryo::SupercriticalPropTable& sc = rig.sc;
  sc.fluid = "TESTSC";
  sc.pressure = 8e6;
  sc.Pcrit = 7.3773e6;
  sc.Tpc = 310.0;
  sc.cpMax = 4180.0;
  sc.ipc = 183600.0;
  sc.T = liquid.T;
  sc.h = liquid.h;
  sc.rho = liquid.rho;
  sc.mu = liquid.mu;
  sc.k = liquid.k;
  sc.cp = liquid.cp;
  return rig;
}

cryo::PlateSimInput channelRigInput(const ChannelRig& rig, cryo::ChannelPhase phase) {
  cryo::PlateSimInput in;
  in.mesh = cp::generateSamplePlate();
  in.voxelSize = 1e-3;
  in.material = cryo::PlateMaterial{"Copper", 390.0};
  in.hCoolant = 5000.0;
  in.Tcoolant = phase == cryo::ChannelPhase::TwoPhase ? 250.0 : 300.0;
  in.wettedMode = cryo::WettedMode::InternalChannels;
  in.hAmbient = 100.0;
  in.Tambient = 290.0;
  in.channels = rig.fixture.at("channels").get<cryo::ChannelFlowSpec>();
  in.channels->phase = phase;
  if (phase != cryo::ChannelPhase::TwoPhase) {
    in.channels->refrigerant = rig.liquid.fluid;
    in.channels->inletTemperature = 300.0;
    in.channels->inletEnthalpy = 141800.0;
  }
  if (phase == cryo::ChannelPhase::Supercritical) {
    in.channels->refrigerant = rig.sc.fluid;
    in.channels->inletPressure = rig.sc.pressure;
  }
  return in;
}

void channelFaceLoadsExcludeAmbient() {
  const ChannelRig rig = channelRig();
  const cryo::SatTable& sat = rig.sat;
  const cryo::LiquidPropTable& liquid = rig.liquid;
  const cryo::SupercriticalPropTable& sc = rig.sc;
  for (const cryo::ChannelPhase phase : {cryo::ChannelPhase::TwoPhase,
                                        cryo::ChannelPhase::SinglePhase,
                                        cryo::ChannelPhase::Supercritical}) {
    for (const cryo::LoadFaceDir face : {cryo::LoadFaceDir::PosZ, cryo::LoadFaceDir::NegX}) {
      cryo::PlateSimInput in = channelRigInput(rig, phase);
      in.load.sources.push_back(
          face == cryo::LoadFaceDir::PosZ
              ? faceRect(face, 0.010, 0.010, 0.040, 0.040, 100.0, "top")
              : faceRect(face, 0.010, 0.006, 0.040, 0.002, 100.0, "side"));
      const sp::PreparedPlate p = prep(in);
      check(!p.refusal.has_value(), "channels/face: preparation succeeds");
      if (p.refusal.has_value()) continue;
      AmbientFaceAuditBackend backend(p);
      const cryo::PlateSimResult r = cp::simulatePlate(in, sat, &backend, {}, liquid, sc);
      check(r.ok && r.channels.has_value() && r.channels->phase.value_or(cryo::ChannelPhase::TwoPhase) == phase,
            "channels/face: the requested coupled phase solves (no E0 fallback)");
      check(backend.solves > 1 && backend.matches,
            "channels/face: every coupled Robin set preserves the prep's per-face ambient exclusion");
      check(r.loadPlacements.has_value() && r.loadPlacements->size() == 1 && r.totalPower == 100.0,
            "channels/face: footprint reporting and applied power survive dispatch");
    }
  }
}

// E14/M4: an upper component adds room-air rows above the sample ports, which are authored
// flush with the plate top. The original plate's upper bound reaches the port seal and the leak
// scan through a SEPARATE assignment and call per phase (simulate.cpp, then each orchestrator),
// so every phase is pinned here — source_body_test covers the single-phase branch alone. Three
// cases per phase: flush ports (the leak scan), ports reaching ABOVE the plate (the seal), and a
// component that DROPS yet leaves its room-air rows behind (the bound is set for any placed body).
void channelsUpperComponentAllPhases() {
  const ChannelRig rig = channelRig();
  const auto solve = [&rig](const cryo::PlateSimInput& in) {
    return cp::simulatePlate(in, rig.sat, nullptr, {}, rig.liquid, rig.sc);
  };
  const auto upperComponent = [](cryo::PlateSimInput& in) {
    cryo::SourceBodySpec body{"gpu", 0.020, 0.020, 0.020, 0.020, 0.002, 100.0};
    body.component = 0;
    body.material = cryo::PlateMaterial{"Silicon", 150.0};
    in.sourceBodies.push_back(body);
    in.sourceBodyComponents.push_back(cp::makeBoxMesh({0.020, 0.020, 0.008}, {0.040, 0.040, 0.010}));
    in.interfaces.push_back({"gpu", "plate", 20.0});
  };
  for (const cryo::ChannelPhase phase : {cryo::ChannelPhase::TwoPhase,
                                        cryo::ChannelPhase::SinglePhase,
                                        cryo::ChannelPhase::Supercritical}) {
    const std::string tag = "m4/" + std::string(phase == cryo::ChannelPhase::TwoPhase       ? "two-phase"
                                                : phase == cryo::ChannelPhase::SinglePhase ? "single-phase"
                                                                                           : "supercritical");
    const auto ranPhase = [phase](const cryo::PlateSimResult& r) {
      return r.ok && r.channels.has_value() &&
             r.channels->phase.value_or(cryo::ChannelPhase::TwoPhase) == phase;
    };
    cryo::PlateSimInput in = channelRigInput(rig, phase);
    upperComponent(in);
    const cryo::PlateSimResult r = solve(in);
    check(countCode(r, "CHANNEL_PORT_LEAK") == 0,
          tag + ": room air above an upper component is not a port leak");
    check(ranPhase(r), tag + ": the requested coupled phase solves (no E0 fallback)");
    check(r.grid.nz == 10 && r.sourceBodies.has_value() && r.sourceBodies->at(0).cellCount == 800,
          tag + ": 800 component cells above the eight plate layers");

    // Ports authored to z = 9.5 mm reach into that room air: the seal stops at the plate top, so
    // the air stays outside — no unfed pocket, and the same wetted area as without the component.
    cryo::PlateSimInput tallPlain = channelRigInput(rig, phase);
    std::get<cryo::PortBox>(tallPlain.channels->inlet).max[2] = 0.0095;
    std::get<cryo::PortBox>(tallPlain.channels->outlet).max[2] = 0.0095;
    cryo::PlateSimInput tall = tallPlain;
    upperComponent(tall);
    const cryo::PlateSimResult tallBase = solve(tallPlain);
    const cryo::PlateSimResult tallRun = solve(tall);
    check(ranPhase(tallBase) && ranPhase(tallRun) && tallRun.grid.nz == 10,
          tag + ": tall ports solve with and without the component", tallRun.error.value_or(""));
    check(countCode(tallRun, "CHANNEL_UNFED") == 0 && countCode(tallRun, "CHANNEL_PORT_LEAK") == 0,
          tag + ": region air above the plate is never sealed into an unfed channel pocket");
    check(tallRun.wettedArea == tallBase.wettedArea,
          tag + ": the component leaves the channel-wetted area unchanged",
          num17(tallRun.wettedArea) + " vs " + num17(tallBase.wettedArea));

    // A riser that overlaps the box body DROPS, but its column already raised the grid two rows
    // above the plate (the detached lattice's 60..65 mm gap lets it clear the plate): the bound
    // must reach the leak scan although no component is placed.
    cryo::PlateSimInput dropped = channelRigInput(rig, phase);
    dropped.mesh = cp::generateSamplePlateDetached();
    dropped.sourceBodies.push_back({"gpu", 0.020, 0.020, 0.020, 0.020, 0.002, 100.0});
    cryo::SourceBodySpec riser{"riser", 0.020, 0.020, 0.020, 0.020, 0.002, 10.0};
    riser.component = 0;
    dropped.sourceBodies.push_back(riser);
    cryo::TriangleMesh riserMesh = cp::makeBoxMesh({0.025, 0.025, -0.002}, {0.030, 0.030, 0});  // in the box
    const cryo::TriangleMesh column = cp::makeBoxMesh({0.061, 0.010, -0.002}, {0.064, 0.015, 0.010});
    riserMesh.positions.insert(riserMesh.positions.end(), column.positions.begin(), column.positions.end());
    dropped.sourceBodyComponents.push_back(riserMesh);
    const cryo::PlateSimResult d = solve(dropped);
    check(countCode(d, "SOURCE_BODY_OVERLAP") == 1 && d.grid.nz == 12 && d.sourceBodies.has_value() &&
              d.sourceBodies->size() == 1 && d.sourceBodies->at(0).id == "gpu",
          tag + ": the riser drops, the box places, and two room-air rows remain above the plate");
    check(countCode(d, "CHANNEL_PORT_LEAK") == 0,
          tag + ": room air left by a dropped component is not a port leak");
    check(ranPhase(d), tag + ": the requested coupled phase still runs (no E0 fallback)",
          d.error.value_or(""));
  }
}

// --------------------------------------------------------------------------------------------
// (vii) DEPTH / SKYLINE and (viii) FOOTPRINT QUANTIZATION.
// --------------------------------------------------------------------------------------------

/// A stepped block: a 10×12×6 mm slab with a 2×4×6 mm boss on its +x side. The +x walk therefore
/// finds solid at i = 11 over the boss rows and at i = 9 everywhere else — a per-column skyline,
/// which no existing fixture provides and which is the only way the walk's divergence from a
/// naive face slab becomes visible.
cryo::TriangleMesh steppedBlock() {
  cryo::TriangleMesh m = cp::makeBoxMesh({0, 0, 0}, {0.010, 0.012, 0.006});
  const cryo::TriangleMesh boss = cp::makeBoxMesh({0.010, 0.004, 0}, {0.012, 0.008, 0.006});
  m.positions.insert(m.positions.end(), boss.positions.begin(), boss.positions.end());
  return m;
}

void skylineOnASteppedFace() {
  cryo::PlateSimInput in;
  in.mesh = steppedBlock();
  in.voxelSize = 1e-3;
  in.material = cryo::PlateMaterial{"Copper", 390.0};
  in.hCoolant = 5000.0;
  in.Tcoolant = 300.0;
  in.wettedMode = cryo::WettedMode::AllExceptBase;
  // (u, v) = (y, z) for a +x face; cover the whole y span and the middle of z.
  in.load.sources.push_back(
      faceRect(cryo::LoadFaceDir::PosX, 0.002, 0.002, 0.008, 0.002, 100.0, "skyline"));
  const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
  check(r.ok, "(vii) stepped-face solve ok", r.error.value_or(""));
  if (!r.ok) return;
  check(r.loadPlacements.has_value() && r.loadPlacements->size() == 1,
        "(vii) one placement recorded");
  if (!r.loadPlacements.has_value() || r.loadPlacements->empty()) return;
  const cryo::LoadPlacementResult& lp = (*r.loadPlacements)[0];
  std::fprintf(stderr, "REALIZED (vii) skyline cellCount=%lld depthSpanCells=%d landedArea=%.17g\n",
               static_cast<long long>(lp.cellCount), lp.depthSpanCells, lp.landedArea);
  // REALIZED: 8 y-columns x 2 z-rows = 16 cells, standing off at i = 9 over the slab and
  // i = 11 over the boss, so the sweep spans 3 cells in x.
  check(lp.cellCount == 16, "(vii) 16 cells land on the stepped +x face (==)",
        num(static_cast<double>(lp.cellCount)));
  check(lp.depthSpanCells == 3,
        "(vii) depthSpanCells == 3 — the landed cells follow the per-column skyline (REALIZED)",
        num(static_cast<double>(lp.depthSpanCells)));
  check(countCode(r, "LOAD_FACE_NON_PLANAR") == 1, "(vii) LOAD_FACE_NON_PLANAR (info) fires");

  // The skyline itself, cell by cell, against a hand walk of the solid mask.
  const sp::PreparedPlate p = prep(in);
  if (p.refusal.has_value() || p.loadTracks.empty()) {
    check(false, "(vii) prep placed the skyline load");
    return;
  }
  const cryo::plate::VoxelGrid& g = p.grid();
  const int64_t nx = g.nx, ny = g.ny, nxny = static_cast<int64_t>(nx) * ny;
  bool everyCellIsTheFirstSolidFromHighX = true;
  for (int64_t c : p.loadTracks[0].cells) {
    const int64_t i = c % nx, j = (c / nx) % ny, k = c / nxny;
    for (int64_t ii = nx - 1; ii > i; --ii)
      if (g.solid[static_cast<std::size_t>(ii + nx * j + nxny * k)] == 1)
        everyCellIsTheFirstSolidFromHighX = false;
    if (g.solid[static_cast<std::size_t>(c)] != 1) everyCellIsTheFirstSolidFromHighX = false;
  }
  check(everyCellIsTheFirstSolidFromHighX,
        "(vii) every landed cell is the FIRST solid walking inward from +x (the skyline rule)");
}

void overhangReportsQuantization() {
  // The shipped silent-clip hazard, finally visible: findLoadedCells clamps i/j and renormalises
  // perCell while appliedPower books the full amount, so a half-off-plate rect runs at 2× the
  // authored flux with no warning today.
  cryo::PlateSimInput in = boxInput(0.012, 0.012, 0.006, 1e-3);
  in.load.sources.push_back(
      faceRect(cryo::LoadFaceDir::PosZ, 0.010, 0.004, 0.004, 0.004, 100.0, "overhang"));
  const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
  check(r.ok, "(viii) overhanging +z rect solves", r.error.value_or(""));
  if (!r.ok || !r.loadPlacements.has_value() || r.loadPlacements->empty()) {
    check(false, "(viii) a placement was recorded");
    return;
  }
  const cryo::LoadPlacementResult& lp = (*r.loadPlacements)[0];
  const double authored = 0.004 * 0.004;
  std::fprintf(stderr,
               "REALIZED (viii) overhang cellCount=%lld landedArea=%.17g authored=%.17g "
               "fluxDensity=%.17g\n",
               static_cast<long long>(lp.cellCount), lp.landedArea, authored, lp.fluxDensity);
  check(lp.cellCount == 8, "(viii) 2 clipped columns × 4 rows land (==)",
        num(static_cast<double>(lp.cellCount)));
  check(lp.landedArea < authored, "(viii) landedArea < authored",
        num(lp.landedArea) + " < " + num(authored));
  check(lp.fluxDensity == lp.appliedPower / lp.landedArea,
        "(viii) fluxDensity is the REALIZED q\" (power over landed area), not the authored one");
  check(countCode(r, "LOAD_FOOTPRINT_QUANTIZED") == 1, "(viii) LOAD_FOOTPRINT_QUANTIZED fires");
  check(messageHas(r, "LOAD_FOOTPRINT_QUANTIZED", "source \"overhang\""),
        "(viii) the rect's quantization text carries `source \"<key>\"` (the UI row match)");
  check(lp.depthSpanCells == 1, "(viii) a flat +z face has depthSpanCells == 1");
  check(countCode(r, "LOAD_FACE_NON_PLANAR") == 0, "(viii) and no NON_PLANAR on a flat face");
}

// --------------------------------------------------------------------------------------------
// (xii) THE RAM CASE — the lane's reason for existing.
// --------------------------------------------------------------------------------------------
// A 120 × 30 × 8 mm bar wetted on +z under AllExceptBase, carrying 40 W on NegX and 40 W on PosX
// SIMULTANEOUSLY. The +z wetted-face COUNT must be IDENTICAL to the same design with no loads at
// all — the mask unwets only the two loaded dirs, asserted on the face set, not inferred.

void ramCase() {
  auto rig = [](bool loaded) {
    cryo::PlateSimInput in = boxInput(0.120, 0.030, 0.008, 1e-3);
    in.hCoolant = 5000.0;
    in.tolerance = 1e-12;  // the plan's relError < 1e-8 band (see (v))
    if (loaded) {
      // (u, v) = (y, z). The ICs sit on the sides over the full bar height's middle band.
      in.load.sources.push_back(
          faceRect(cryo::LoadFaceDir::NegX, 0.005, 0.004, 0.020, 0.004, 40.0, "ic-left"));
      in.load.sources.push_back(
          faceRect(cryo::LoadFaceDir::PosX, 0.005, 0.004, 0.020, 0.004, 40.0, "ic-right"));
    }
    return in;
  };
  const sp::PreparedPlate bare = prep(rig(false));
  const sp::PreparedPlate hot = prep(rig(true));
  check(!bare.refusal.has_value() && !hot.refusal.has_value(), "(xii) neither rig refuses");
  if (bare.refusal.has_value() || hot.refusal.has_value()) return;

  auto countDir = [](const cc::BoundaryFaces& f, int64_t want) {
    int64_t n = 0;
    for (std::size_t i = 0; i < f.dir.size(); ++i)
      if (f.dir[i] == want) n++;
    return n;
  };
  const int64_t plusZBare = countDir(bare.faces, 5);
  const int64_t plusZHot = countDir(hot.faces, 5);
  std::fprintf(stderr, "REALIZED (xii) +z wetted faces bare=%lld loaded=%lld; -x %lld->%lld, "
                       "+x %lld->%lld\n",
               static_cast<long long>(plusZBare), static_cast<long long>(plusZHot),
               static_cast<long long>(countDir(bare.faces, 0)),
               static_cast<long long>(countDir(hot.faces, 0)),
               static_cast<long long>(countDir(bare.faces, 1)),
               static_cast<long long>(countDir(hot.faces, 1)));
  // REALIZED: 120 x 30 = 3600 top faces, unchanged; the two loaded side faces drop 240 -> 160
  // each (20 y-columns x 4 z-rows removed per side).
  check(plusZBare == 3600 && plusZHot == 3600,
        "(xii) the realized +z wetted-face count is 3600 both ways (REALIZED, pinned ==)",
        num(static_cast<double>(plusZHot)));
  check(countDir(bare.faces, 0) == 240 && countDir(hot.faces, 0) == 160,
        "(xii) the -x face drops 240 -> 160 wetted faces (REALIZED, pinned ==)",
        num(static_cast<double>(countDir(hot.faces, 0))));
  check(countDir(bare.faces, 1) == 240 && countDir(hot.faces, 1) == 160,
        "(xii) and +x drops 240 -> 160 (REALIZED, pinned ==)",
        num(static_cast<double>(countDir(hot.faces, 1))));
  check(plusZHot == plusZBare,
        "(xii) the +z WETTED-FACE COUNT is IDENTICAL with 40 W on NegX and 40 W on PosX — the "
        "mask is per (cell, dir), so cooling from above survives loading from the sides",
        num(static_cast<double>(plusZHot)) + " vs " + num(static_cast<double>(plusZBare)));
  // Asserted on the face SET, not just the count.
  std::set<int64_t> zBare, zHot;
  for (std::size_t i = 0; i < bare.faces.dir.size(); ++i)
    if (bare.faces.dir[i] == 5) zBare.insert(bare.faces.wetted[i]);
  for (std::size_t i = 0; i < hot.faces.dir.size(); ++i)
    if (hot.faces.dir[i] == 5) zHot.insert(hot.faces.wetted[i]);
  check(zBare == zHot, "(xii) and the +z wetted CELL SET is identical, not merely its size");
  check(countDir(hot.faces, 0) < countDir(bare.faces, 0),
        "(xii) the −x loaded face DID lose wetted faces");
  check(countDir(hot.faces, 1) < countDir(bare.faces, 1),
        "(xii) and so did +x");

  const cryo::PlateSimResult r = cp::simulatePlate(rig(true), std::nullopt);
  check(r.ok, "(xii) the RAM solve is ok", r.error.value_or(""));
  if (!r.ok) return;
  check(r.totalPower == 80.0, "(xii) appliedPower == 80.0 (==)", num(r.totalPower));
  check(r.energyBalance.relError < 1e-8, "(xii) energyBalance.relError < 1e-8",
        num17(r.energyBalance.relError));
  check(r.loadPlacements.has_value() && r.loadPlacements->size() == 2,
        "(xii) a loadPlacements block of EXACTLY two entries");
  if (r.loadPlacements.has_value() && r.loadPlacements->size() == 2) {
    const cryo::LoadPlacementResult& a = (*r.loadPlacements)[0];
    const cryo::LoadPlacementResult& b = (*r.loadPlacements)[1];
    check(a.key == "ic-left" && b.key == "ic-right", "(xii) placement keys in source order");
    check(a.cellCount == b.cellCount && a.appliedPower == 40.0 && b.appliedPower == 40.0,
          "(xii) both sides land the same cell count at 40 W each",
          num(static_cast<double>(a.cellCount)) + " / " + num(static_cast<double>(b.cellCount)));
    check(a.landedArea == b.landedArea && a.fluxDensity == b.fluxDensity,
          "(xii) and the same realized area and flux");
    check(a.depthSpanCells == 1 && b.depthSpanCells == 1,
          "(xii) both faces are flat ⇒ depthSpanCells == 1");
  }
  check(countCode(r, "LOAD_FACE_UNSUPPORTED") == 0, "(xii) nothing is refused");
  check(countCode(r, "LOAD_FACE_UNWETTED") == 1, "(xii) the wetted-area delta is stated once");

  // Mirror symmetry of the ONE solve (see the f32 deviation note at the top).
  const int64_t nx = r.grid.nx, ny = r.grid.ny, nz = r.grid.nz, nxny = nx * ny;
  int64_t worstUlp = 0;
  std::size_t nanMismatch = 0;
  for (int64_t k = 0; k < nz; ++k)
    for (int64_t j = 0; j < ny; ++j)
      for (int64_t i = 0; i < nx; ++i) {
        const float va = r.T[static_cast<std::size_t>(i + nx * j + nxny * k)];
        const float vb = r.T[static_cast<std::size_t>((nx - 1 - i) + nx * j + nxny * k)];
        if (std::isnan(va) != std::isnan(vb)) nanMismatch++;
        const int64_t u = ulpF32(va, vb);
        if (u != INT64_MAX && u > worstUlp) worstUlp = u;
      }
  check(nanMismatch == 0, "(xii) identical NaN masks under mirror_x");
  std::fprintf(stderr, "REALIZED (xii) worst mirror_x ULP = %lld\n",
               static_cast<long long>(worstUlp));
  check(worstUlp <= kMirrorWorstUlp, "(xii) mirror_x symmetry within the pinned f32 ULP band",
        num(static_cast<double>(worstUlp)));
}

// --------------------------------------------------------------------------------------------
// PLURAL, all the way: SIX faces loaded in ONE solve.
// --------------------------------------------------------------------------------------------
// The RAM case (xii) proves two faces compose. This proves the general claim the lane is named
// for, and it is the gated twin of the CLI demo
// (native/tests/fixtures/plate-e14-six-faces.design.json through --dump-plate-json).

void sixFacesInOneSolve() {
  cryo::PlateSimInput in = boxInput(0.020, 0.020, 0.010, 1e-3);
  in.tolerance = 1e-12;
  const cryo::LoadFaceDir all[6] = {cryo::LoadFaceDir::NegX, cryo::LoadFaceDir::PosX,
                                    cryo::LoadFaceDir::NegY, cryo::LoadFaceDir::PosY,
                                    cryo::LoadFaceDir::NegZ, cryo::LoadFaceDir::PosZ};
  const char* names[6] = {"negx", "posx", "negy", "posy", "negz", "posz"};
  for (int f = 0; f < 6; ++f)
    in.load.sources.push_back(faceRect(all[f], 0.006, 0.004, 0.008, 0.004, 30.0, names[f]));
  const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
  check(r.ok, "(plural) six faces loaded in ONE solve", r.error.value_or(""));
  if (!r.ok) return;
  check(r.totalPower == 180.0, "(plural) appliedPower == 180.0 (==)", num17(r.totalPower));
  check(r.energyBalance.relError < 1e-8, "(plural) energy conserved to relError < 1e-8",
        num17(r.energyBalance.relError));
  check(r.loadPlacements.has_value() && r.loadPlacements->size() == 6,
        "(plural) six placement rows — including the explicit NegZ one, because the design as a "
        "whole opted in");
  if (!r.loadPlacements.has_value() || r.loadPlacements->size() != 6) return;
  // The four SIDE faces are congruent on a square-section bar: same cell count, same realized
  // area, same q\". The two ±z faces see the other in-plane pair.
  const std::vector<cryo::LoadPlacementResult>& lp = *r.loadPlacements;
  for (int f = 1; f < 4; ++f)
    check(lp[static_cast<std::size_t>(f)].cellCount == lp[0].cellCount &&
              lp[static_cast<std::size_t>(f)].landedArea == lp[0].landedArea,
          std::string("(plural) side face ") + names[f] +
              " lands congruently with -x (isotropy of the walk itself)",
          num(static_cast<double>(lp[static_cast<std::size_t>(f)].cellCount)));
  check(lp[4].cellCount == lp[5].cellCount && lp[4].landedArea == lp[5].landedArea,
        "(plural) and the ±z pair lands congruently too");
  std::fprintf(stderr, "REALIZED (plural) six-face cellCounts %lld/%lld/%lld/%lld/%lld/%lld, "
                       "Tmax %.17g K, Rjc %.17g K/W\n",
               static_cast<long long>(lp[0].cellCount), static_cast<long long>(lp[1].cellCount),
               static_cast<long long>(lp[2].cellCount), static_cast<long long>(lp[3].cellCount),
               static_cast<long long>(lp[4].cellCount), static_cast<long long>(lp[5].cellCount),
               r.Tmax, r.Rjc);
  // REALIZED: the same authored 8 mm x 4 mm patch lands 8 x 4 = 32 cells on EVERY face of the
  // 20x20x10 mm bar — the walk itself is isotropic, which is the property a per-face
  // reimplementation would be most likely to break.
  bool allThirtyTwo = true;
  for (const cryo::LoadPlacementResult& e : lp) allThirtyTwo = allThirtyTwo && e.cellCount == 32;
  check(allThirtyTwo, "(plural) REALIZED: 8 x 4 = 32 cells on each of the six faces (pinned ==)",
        num(static_cast<double>(lp[0].cellCount)));
  check(countCode(r, "LOAD_FACE_UNSUPPORTED") == 0, "(plural) nothing refuses");
}

// --------------------------------------------------------------------------------------------
// (xiii) CORNER OWNERSHIP.
// --------------------------------------------------------------------------------------------
// A single cell carrying one loaded face and one wetted face must appear EXACTLY ONCE in the
// Neumann list and EXACTLY ONCE in the Robin list. The RAM bar's four x-edge cells are exactly
// that: loaded on ±x, wetted on +z.

void cornerOwnership() {
  cryo::PlateSimInput in = boxInput(0.020, 0.010, 0.006, 1e-3);
  in.load.sources.push_back(
      faceRect(cryo::LoadFaceDir::NegX, 0.002, 0.004, 0.004, 0.002, 40.0, "left"));
  const sp::PreparedPlate p = prep(in);
  check(!p.refusal.has_value(), "(xiii) the corner rig solves");
  if (p.refusal.has_value() || p.loadTracks.empty()) return;

  std::map<int64_t, int> neumannCount, robinCount;
  for (const cc::NeumannSource& n : p.neumann) neumannCount[n.cell]++;
  for (const cc::RobinFace& f : p.robin) robinCount[f.cell]++;

  // The loaded cell at the TOP of the -x face is the corner: its -x face is loaded (and therefore
  // unwetted) while its +z face is still wetted.
  const cryo::plate::VoxelGrid& g = p.grid();
  const int64_t nx = g.nx, ny = g.ny, nxny = static_cast<int64_t>(nx) * ny;
  int64_t corner = -1, cornerK = -1;
  for (int64_t c : p.loadTracks[0].cells) {
    const int64_t k = c / nxny;
    if (k > cornerK) {
      cornerK = k;
      corner = c;
    }
  }
  check(corner >= 0, "(xiii) found the top row of the loaded face");
  if (corner < 0) return;
  check(neumannCount[corner] == 1, "(xiii) the corner cell appears EXACTLY ONCE in the Neumann list",
        num(static_cast<double>(neumannCount[corner])));
  // It is the top layer, so its +z face is exterior and wetted; count its Robin entries.
  const int64_t topK = g.nz - 1;
  int64_t topCornerCell = -1;
  for (int64_t c : p.loadTracks[0].cells)
    if (c / nxny == topK) topCornerCell = c;
  if (topCornerCell >= 0) {
    check(robinCount[topCornerCell] == 1,
          "(xiii) the same cell appears EXACTLY ONCE in the Robin list (its +z face is still "
          "cooled while its −x face is loaded)",
          num(static_cast<double>(robinCount[topCornerCell])));
    check(neumannCount[topCornerCell] == 1,
          "(xiii) and exactly once in the Neumann list — one loaded face, one wetted face");
    // And its OWN −x face is gone from the wetted set.
    bool minusXStillWetted = false;
    for (std::size_t i = 0; i < p.faces.dir.size(); ++i)
      if (p.faces.wetted[i] == topCornerCell && p.faces.dir[i] == 0) minusXStillWetted = true;
    check(!minusXStillWetted, "(xiii) its loaded −x face is NOT in the wetted set");
    check((p.loadFaceMask[static_cast<std::size_t>(topCornerCell)] & 1u) != 0,
          "(xiii) and the mask records exactly that (bit 0 set)");
  } else {
    check(false, "(xiii) the loaded face reached the top layer");
  }
}

// --------------------------------------------------------------------------------------------
// (x) THREAD-COUNT BYTE-REPLAY on a +x case (D-N5).
// --------------------------------------------------------------------------------------------

void threadCountByteReplay() {
  cryo::PlateSimInput in = boxInput(0.020, 0.020, 0.008, 1e-3);
  in.load.sources.push_back(
      faceRect(cryo::LoadFaceDir::PosX, 0.004, 0.002, 0.012, 0.004, 150.0, "plusx"));
  const char* previous = std::getenv("CRYO_HOST_THREADS");
  const std::string saved = previous != nullptr ? std::string(previous) : std::string();
#if defined(_WIN32)
  _putenv_s("CRYO_HOST_THREADS", "1");
#else
  setenv("CRYO_HOST_THREADS", "1", 1);
#endif
  const cryo::PlateSimResult one = cp::simulatePlate(in, std::nullopt);
#if defined(_WIN32)
  _putenv_s("CRYO_HOST_THREADS", "4");
#else
  setenv("CRYO_HOST_THREADS", "4", 1);
#endif
  const cryo::PlateSimResult four = cp::simulatePlate(in, std::nullopt);
#if defined(_WIN32)
  _putenv_s("CRYO_HOST_THREADS", saved.c_str());
#else
  if (previous != nullptr)
    setenv("CRYO_HOST_THREADS", saved.c_str(), 1);
  else
    unsetenv("CRYO_HOST_THREADS");
#endif
  check(one.ok && four.ok, "(x) +x case solves at both widths");
  if (!one.ok || !four.ok) return;
  check(ct::bitEqualF32(one.T, four.T),
        "(x) CRYO_HOST_THREADS=1 vs =4 fields are BYTE-equal on a +x face load");
  check(one.Tmax == four.Tmax && one.Rjc == four.Rjc && one.wettedArea == four.wettedArea &&
            one.iterations == four.iterations,
        "(x) and so are Tmax / Rjc / wettedArea / iterations");
  check(one.loadPlacements.has_value() && four.loadPlacements.has_value() &&
            one.loadPlacements->size() == four.loadPlacements->size() &&
            (*one.loadPlacements)[0].cellCount == (*four.loadPlacements)[0].cellCount &&
            (*one.loadPlacements)[0].landedArea == (*four.loadPlacements)[0].landedArea,
        "(x) the placement readouts replay byte-for-byte too");
  // A second in-process run is bit-identical (no hidden scratch reuse across rects, D-E14-2).
  const cryo::PlateSimResult again = cp::simulatePlate(in, std::nullopt);
  check(ct::bitEqualF32(four.T, again.T), "(x) a second in-process run is bitEqualF32");
}

// --------------------------------------------------------------------------------------------
// D-E14-6: the "face" key round-trips through the native design-file adapters, present-IFF.
// --------------------------------------------------------------------------------------------

void faceKeyRoundTrips() {
  cryo::HeatSourceRect bare;
  bare.x = 1e-3;
  bare.y = 2e-3;
  bare.w = 3e-3;
  bare.d = 4e-3;
  bare.power = 50.0;
  nlohmann::json jb = bare;
  check(!jb.contains("face"), "(D-E14-6) an untagged rect emits NO face key (byte-identical)");
  for (const auto& spelling : std::vector<std::pair<cryo::LoadFaceDir, const char*>>{
           {cryo::LoadFaceDir::NegX, "-x"}, {cryo::LoadFaceDir::PosX, "+x"},
           {cryo::LoadFaceDir::NegY, "-y"}, {cryo::LoadFaceDir::PosY, "+y"},
           {cryo::LoadFaceDir::NegZ, "-z"}, {cryo::LoadFaceDir::PosZ, "+z"}}) {
    cryo::HeatSourceRect r = bare;
    r.face = spelling.first;
    const nlohmann::json j = r;
    check(j.value("face", std::string()) == spelling.second,
          std::string("(D-E14-6) face writes as \"") + spelling.second + "\"");
    const cryo::HeatSourceRect back = j.get<cryo::HeatSourceRect>();
    check(back.face.has_value() && *back.face == spelling.first,
          std::string("(D-E14-6) face \"") + spelling.second + "\" round-trips");
  }
  nlohmann::json bad = jb;
  bad["face"] = "sideways";
  const cryo::HeatSourceRect parsed = bad.get<cryo::HeatSourceRect>();
  check(!parsed.face.has_value(),
        "(D-E14-6) an unknown spelling leaves face ABSENT (the shipped underside) rather than "
        "guessing a direction");
}

}  // namespace

int main() {
  try {
    degeneracyOnFixtureGrids();
    degeneracyOnJetSeamRects();
    sixFaceSelectionOnASolidBlock();
    sixRotationClosedForm();
    absentAndDegenerateNegZAreByteIdentical();
    faceArraysAreBitFrozenOnTheSamplePlate();
    mirrorIsotropy(0);
    mirrorIsotropy(1);
    wettingDeltaMeasured();
    sideFaceDatumStability();
    sideFaceOnABodyRowIsRefused();
    faceLoadsAboveAnUndersideBody();
    channelFaceLoadsExcludeAmbient();
    channelsUpperComponentAllPhases();
    skylineOnASteppedFace();
    overhangReportsQuantization();
    ramCase();
    sixFacesInOneSolve();
    cornerOwnership();
    threadCountByteReplay();
    faceKeyRoundTrips();
  } catch (const std::exception& ex) {
    ct::fail("plate::load_face threw", ex.what());
  }
  return ct::exitCode();
}
