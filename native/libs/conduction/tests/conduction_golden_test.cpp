// ============================================================================================
// conduction_golden_test.cpp (labels cpu;golden) — end-to-end parity vs the WASM goldens.
//
// Two gates:
//
//  A. FACES cross-check (bit-exact) against native/tests/fixtures/modules/voxelize/ for the
//     sample-plate cases that embed full arrays: classifyVoids → cls; collectBoundaryFaces →
//     wetted/wettedVoid/exteriorUnwetted (internalChannels) and allExceptBaseWetted/
//     allExceptBaseExteriorUnwetted (allExceptBase); findLoadedCells → loadedCells. The solid
//     mask for those cases comes from the plate-e0 expected fixture (same 1 mm sample plate);
//     we reconstruct it and confirm solidCount == the voxelize fixture's recorded count first.
//
//  B. END-TO-END solve vs validation/golden/expected/wasm-cpu/plate-e0-sample-200w.json.
//     Grid + solid are consumed FROM THE EXPECTED FIXTURE (self-contained; no voxelization).
//     BCs are rebuilt with the faces port + the case inputs (hCoolant/Tcoolant/wettedMode/load).
//     Gate: |ΔT|∞ ≤ 1e-3 K over solid cells (NaN==NaN void rule) and Rjc within ±0.05%.
//     Iteration count vs the fixture's recorded iterations is reported (not gated).
// ============================================================================================
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#include "cryo/conduction.hpp"
#include "faces.hpp"
#include "golden.hpp"

using namespace cryo::conduction;
using cryo::testing::check;
using cryo::testing::compareF64Arrays;
using cryo::testing::exitCode;
using cryo::testing::fail;
using cryo::testing::loadF64Array;
using cryo::testing::loadI32Array;
using cryo::testing::loadU8Array;
using cryo::testing::loadModuleCase;
using cryo::testing::loadSystemCase;
using cryo::testing::loadSystemExpected;

namespace {

// int64 array loader (the fixtures encode cell indices as plain integers; loadI32Array is the
// closest support loader — indices fit in i32 for these grids). We widen to int64 to compare
// against the faces-port output.
std::vector<int64_t> loadIndexArray(const nlohmann::json& arr) {
  std::vector<int32_t> i32 = loadI32Array(arr);
  return std::vector<int64_t>(i32.begin(), i32.end());
}

bool exactIndexMatch(const std::vector<int64_t>& a, const std::vector<int64_t>& b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i)
    if (a[i] != b[i]) return false;
  return true;
}

// ---- Gate A: faces cross-check against a native voxelize fixture with full arrays. ---------
// The voxelize fixture records cls/wetted/... but NOT `solid`; we pass in the solid mask
// reconstructed from the plate-e0 expected fixture (same sample plate at 1 mm).
void facesCrossCheck(const std::string& voxCaseId, const std::vector<uint8_t>& solid) {
  const nlohmann::json vox = loadModuleCase("voxelize", voxCaseId);
  const nlohmann::json& e = vox.at("expected");

  const int64_t nx = e.at("nx").get<int64_t>();
  const int64_t ny = e.at("ny").get<int64_t>();
  const int64_t nz = e.at("nz").get<int64_t>();
  const double dx = e.at("dx").get<double>();
  const int64_t solidCount = e.at("solidCount").get<int64_t>();

  // Confirm the reconstructed mask matches the fixture (same geometry) before comparing faces.
  int64_t sc = 0;
  for (uint8_t v : solid) sc += v;
  check(static_cast<int64_t>(solid.size()) == nx * ny * nz,
        voxCaseId + ": solid mask length matches grid");
  check(sc == solidCount, voxCaseId + ": reconstructed solidCount matches fixture",
        "got " + std::to_string(sc) + " expected " + std::to_string(solidCount));

  GridView grid;
  grid.nx = nx;
  grid.ny = ny;
  grid.nz = nz;
  grid.dx = dx;
  grid.solid = &solid;

  // classifyVoids → cls (bit-exact vs fixture).
  const std::vector<uint8_t> cls = classifyVoids(grid);
  const std::vector<uint8_t> clsExp = loadU8Array(e.at("cls"));
  bool clsEq = cls.size() == clsExp.size();
  if (clsEq)
    for (size_t i = 0; i < cls.size(); ++i)
      if (cls[i] != clsExp[i]) {
        clsEq = false;
        break;
      }
  check(clsEq, voxCaseId + ": classifyVoids cls[] bit-exact vs fixture");

  // internalChannels: wetted / wettedVoid / exteriorUnwetted.
  const BoundaryFaces ic = collectBoundaryFaces(grid, cls, WettedMode::InternalChannels);
  check(exactIndexMatch(ic.wetted, loadIndexArray(e.at("wetted"))),
        voxCaseId + ": wetted[] (internalChannels) bit-exact");
  check(exactIndexMatch(ic.wettedVoid, loadIndexArray(e.at("wettedVoid"))),
        voxCaseId + ": wettedVoid[] (internalChannels) bit-exact");
  check(exactIndexMatch(ic.exteriorUnwetted, loadIndexArray(e.at("exteriorUnwetted"))),
        voxCaseId + ": exteriorUnwetted[] (internalChannels) bit-exact");

  // allExceptBase: wetted / exteriorUnwetted.
  const BoundaryFaces ab = collectBoundaryFaces(grid, cls, WettedMode::AllExceptBase);
  check(exactIndexMatch(ab.wetted, loadIndexArray(e.at("allExceptBaseWetted"))),
        voxCaseId + ": wetted[] (allExceptBase) bit-exact");
  check(exactIndexMatch(ab.exteriorUnwetted, loadIndexArray(e.at("allExceptBaseExteriorUnwetted"))),
        voxCaseId + ": exteriorUnwetted[] (allExceptBase) bit-exact");

  // findLoadedCells for the fixture's own rect.
  const nlohmann::json& rj = e.at("findLoadedCellsRect");
  LoadRect rect;
  rect.x = rj.at("x").get<double>();
  rect.y = rj.at("y").get<double>();
  rect.w = rj.at("w").get<double>();
  rect.d = rj.at("d").get<double>();
  const std::vector<int64_t> loaded = findLoadedCells(grid, rect);
  check(exactIndexMatch(loaded, loadIndexArray(e.at("loadedCells"))),
        voxCaseId + ": findLoadedCells[] bit-exact");
}
}  // namespace

int main() {
  try {
    // ---- load the plate-e0 case + expected --------------------------------------------------
    const nlohmann::json caseJson = loadSystemCase("plate-e0-sample-200w");
    const nlohmann::json expJson = loadSystemExpected("plate-e0-sample-200w");
    const nlohmann::json& input = caseJson.at("input");
    const nlohmann::json& result = expJson.at("result");

    const int64_t nx = result.at("grid").at("nx").get<int64_t>();
    const int64_t ny = result.at("grid").at("ny").get<int64_t>();
    const int64_t nz = result.at("grid").at("nz").get<int64_t>();
    const double dx = result.at("grid").at("dx").get<double>();
    const std::vector<uint8_t> solid = loadU8Array(result.at("solid"));
    const std::vector<double> Texp = loadF64Array(result.at("T"));  // f32 values widened; null→NaN

    const double k = input.at("material").at("k").get<double>();
    const double hCoolant = input.at("hCoolant").get<double>();
    const double Tcoolant = input.at("Tcoolant").get<double>();
    const std::string wettedModeStr = input.at("wettedMode").get<std::string>();
    const WettedMode wettedMode =
        wettedModeStr == "internalChannels" ? WettedMode::InternalChannels : WettedMode::AllExceptBase;

    // ---- Gate A: faces cross-check for the sample-plate cases -------------------------------
    // Both sample-plate voxelize fixtures are the SAME geometry at their own dx; the plate-e0
    // solid mask is the 1 mm sample plate, so it cross-checks the 1 mm voxelize fixture.
    facesCrossCheck("voxelize-sample-plate-1mm", solid);

    // ---- rebuild BCs via the faces port + case inputs --------------------------------------
    GridView grid;
    grid.nx = nx;
    grid.ny = ny;
    grid.nz = nz;
    grid.dx = dx;
    grid.solid = &solid;

    const std::vector<uint8_t> cls = classifyVoids(grid);
    const BoundaryFaces faces = collectBoundaryFaces(grid, cls, wettedMode);
    check(!faces.wetted.empty(), "plate-e0: wetted faces found");

    ConductionProblem prob;
    prob.nx = nx;
    prob.ny = ny;
    prob.nz = nz;
    prob.dx = dx;
    prob.k = k;
    prob.solid = std::make_shared<const std::vector<uint8_t>>(solid);
    prob.tolerance = 1e-6;      // case does not override; matches fdm.ts default (fixture used it)
    prob.maxIterations = 5000;  // fdm.ts default

    for (int64_t cell : faces.wetted) prob.robin.push_back({cell, hCoolant, Tcoolant});

    // Loads: one rect from the case; per-cell power = rect.power / cells.length (index.ts).
    double appliedPower = 0;
    std::vector<int64_t> loadedCells;  // distinct-loaded set for TbaseAvg
    for (const auto& rect : input.at("load").at("sources")) {
      LoadRect r;
      r.x = rect.at("x").get<double>();
      r.y = rect.at("y").get<double>();
      r.w = rect.at("w").get<double>();
      r.d = rect.at("d").get<double>();
      const double power = rect.at("power").get<double>();
      const std::vector<int64_t> cells = findLoadedCells(grid, r);
      if (cells.empty()) continue;
      const double perCell = power / static_cast<double>(cells.size());
      for (int64_t c : cells) {
        prob.neumann.push_back({c, perCell});
        loadedCells.push_back(c);
      }
      appliedPower += power;
    }
    check(appliedPower > 0, "plate-e0: some load applied", "applied=" + std::to_string(appliedPower));

    // ---- solve (single-threaded for the parity gate; determinism proven separately) --------
    const ConductionSolution sol = solveConduction(prob, 1);
    check(sol.ok, "plate-e0: solve converged", sol.error);

    // ---- Gate B1: |ΔT|∞ ≤ 1e-3 K over solid cells (NaN==NaN void rule) ----------------------
    // compareF64Arrays with absTol=1e-3, relTol=0 gives the void NaN==NaN rule for free and
    // reports the worst offender. Both arrays are length nx·ny·nz; voids are NaN in both.
    const cryo::testing::ArrayCompareReport rep = compareF64Arrays(Texp, sol.T, 0.0, 1e-3);
    check(rep.pass, "plate-e0: |ΔT|∞ ≤ 1e-3 K over solid cells", rep.describe());

    // ---- Gate B2: Rjc within ±0.05% --------------------------------------------------------
    // Rjc = (TbaseAvg − Tcoolant) / appliedPower, TbaseAvg = mean over DISTINCT loaded cells
    // with finite T (index.ts finalizeResult). Dedup while preserving the loadedCellPower keys.
    double baseSum = 0;
    int64_t baseN = 0;
    {
      // distinct cells, order-independent for a mean; use a simple seen check.
      std::vector<uint8_t> seen(static_cast<size_t>(nx * ny * nz), 0);
      for (int64_t c : loadedCells) {
        if (seen[static_cast<size_t>(c)]) continue;
        seen[static_cast<size_t>(c)] = 1;
        const double v = sol.T[static_cast<size_t>(c)];
        if (std::isfinite(v)) {
          baseSum += v;
          ++baseN;
        }
      }
    }
    const double TbaseAvg = baseN > 0 ? baseSum / static_cast<double>(baseN) : std::nan("");
    const double Rjc = appliedPower > 0 ? (TbaseAvg - Tcoolant) / appliedPower : std::nan("");
    const double RjcExp = result.at("Rjc").get<double>();
    const double rjcRelErr = std::fabs(Rjc - RjcExp) / std::fabs(RjcExp);
    check(rjcRelErr <= 5e-4, "plate-e0: Rjc within ±0.05%",
          "Rjc=" + std::to_string(Rjc) + " expected=" + std::to_string(RjcExp) +
              " relErr=" + std::to_string(rjcRelErr));

    // ---- report-only: iteration count vs the fixture's recorded iterations -----------------
    const int64_t itExp = result.at("iterations").get<int64_t>();
    // Emit to stdout so the ctest --output-on-failure / -V log carries the numbers.
    std::printf("[golden] worst |dT| = %.3e K (index %zu); Rjc = %.10g (expected %.10g, relErr %.3e)\n",
                rep.worstAbsErr, rep.worstIndex, Rjc, RjcExp, rjcRelErr);
    std::printf("[golden] iterations native = %lld, fixture = %lld (report-only)\n",
                static_cast<long long>(sol.iterations), static_cast<long long>(itExp));
    std::printf("[golden] final residual native = %.6e, fixture = %.6e\n", sol.residual,
                result.at("residual").get<double>());
  } catch (const std::exception& ex) {
    fail("conduction_golden_test threw", ex.what());
  }
  return exitCode();
}
