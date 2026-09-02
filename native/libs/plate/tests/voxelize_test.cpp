// ============================================================================================
// voxelize_test.cpp (plate::voxelize) — golden gate for the mesh → VoxelGrid rasterizer.
//
// Drives native/tests/fixtures/modules/voxelize/. For each case it builds the input mesh (either
// generateSamplePlate() when inputs.generator == "samplePlate", else a TriangleMesh from the
// f32 meshPositions, or — for the deliberate over-cap case whose meshPositions is null with no
// generator — makeBoxMesh([0,0,0],[1,1,1])), runs cryo::plate::voxelize, and gates the parts
// THIS module owns, BIT-EXACT:
//   ok; nx; ny; nz; origin (3 doubles bit-equal); solidCount; solidHash (FNV-1a 32-bit over the
//   solid mask, matching the retired TypeScript fixture exporter's fnv1a); warnings multiset;
//   and — for the small cases
//   that embed a full `solid` array — the solid mask byte-for-byte (loadU8Array).
// The over-cap case gates ok=false + the same error text + the same warning codes.
// Each case is run TWICE and the two VoxelGrids are memcmp'd (determinism).
//
// cls / wetted / wettedVoid / exteriorUnwetted / allExceptBase* / loadedCells are NOT gated here
// — conduction_golden_test already gates those against the SAME fixtures.
// ============================================================================================
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "cryo/plate/sample.hpp"
#include "cryo/plate/voxelize.hpp"
#include "golden.hpp"

using cryo::testing::bitEqualF64;
using cryo::testing::check;
using cryo::testing::compareWarningSets;
using cryo::testing::exitCode;
using cryo::testing::fail;
using cryo::testing::listModuleCaseIds;
using cryo::testing::loadModuleCase;
using cryo::testing::loadU8Array;

namespace {

/// FNV-1a 32-bit over the solid mask — bit-for-bit port of the retired TypeScript fixture
/// exporter's `fnv1a`:
///   h = 0x811c9dc5; for each byte: h ^= byte; h = Math.imul(h, 0x01000193);
///   return (h >>> 0).toString(16).padStart(8, '0');
/// uint32 arithmetic wraps mod 2^32 exactly as Math.imul's low 32 bits do.
std::string fnv1a(const std::vector<uint8_t>& bytes) {
  uint32_t h = 0x811c9dc5u;
  for (uint8_t b : bytes) {
    h ^= b;
    h = h * 0x01000193u;
  }
  char buf[9];
  std::snprintf(buf, sizeof(buf), "%08x", h);
  return std::string(buf);
}

/// Warning (code, severity) pairs from a native outcome, for compareWarningSets.
std::vector<std::pair<std::string, std::string>> nativeWarnings(
    const std::vector<cryo::SimWarning>& ws) {
  std::vector<std::pair<std::string, std::string>> out;
  for (const auto& w : ws) out.emplace_back(w.code, cryo::toString(w.severity));
  return out;
}

/// Expected warning (code, severity) pairs from a fixture's `warnings` block.
std::vector<std::pair<std::string, std::string>> expectedWarnings(const nlohmann::json& e) {
  std::vector<std::pair<std::string, std::string>> out;
  if (e.contains("warnings") && e.at("warnings").is_array()) {
    for (const auto& w : e.at("warnings")) {
      out.emplace_back(w.at("code").get<std::string>(), w.at("severity").get<std::string>());
    }
  }
  return out;
}

/// Build the input mesh for a case exactly as the retired TypeScript fixture exporter did.
cryo::TriangleMesh buildMesh(const nlohmann::json& inputs) {
  const bool hasGenerator = inputs.contains("generator") && !inputs.at("generator").is_null();
  if (hasGenerator && inputs.at("generator").get<std::string>() == "samplePlate") {
    return cryo::plate::generateSamplePlate();
  }
  const nlohmann::json& mp = inputs.at("meshPositions");
  if (mp.is_null()) {
    // The over-cap case: meshPositions null, no generator — makeBoxMesh([0,0,0],[1,1,1]).
    return cryo::plate::makeBoxMesh({0, 0, 0}, {1, 1, 1});
  }
  cryo::TriangleMesh mesh;
  mesh.positions.reserve(mp.size());
  for (const auto& v : mp) mesh.positions.push_back(static_cast<float>(v.get<double>()));
  return mesh;
}
/// Bit-exact equality of two VoxelGrids (the determinism memcmp).
bool sameGrid(const cryo::plate::VoxelizeOutcome& a, const cryo::plate::VoxelizeOutcome& b) {
  if (a.ok != b.ok) return false;
  if (a.error != b.error) return false;
  if (a.solidCount != b.solidCount) return false;
  if (a.grid.nx != b.grid.nx || a.grid.ny != b.grid.ny || a.grid.nz != b.grid.nz) return false;
  if (a.grid.dx != b.grid.dx) return false;
  for (int i = 0; i < 3; i++)
    if (!bitEqualF64({a.grid.origin[i]}, {b.grid.origin[i]})) return false;
  return a.grid.solid == b.grid.solid;
}

void runCase(const std::string& caseId) {
  const nlohmann::json j = loadModuleCase("voxelize", caseId);
  const nlohmann::json& inputs = j.at("inputs");
  const nlohmann::json& e = j.at("expected");
  const double voxelSize = inputs.at("voxelSize").get<double>();

  const cryo::TriangleMesh mesh = buildMesh(inputs);
  const cryo::plate::VoxelizeOutcome out = cryo::plate::voxelize(mesh, voxelSize);

  const bool okExp = e.at("ok").get<bool>();
  check(out.ok == okExp, caseId + ": ok matches fixture",
        "got " + std::to_string(out.ok) + " expected " + std::to_string(okExp));

  // Warnings multiset (both branches).
  const auto wr = compareWarningSets(expectedWarnings(e), nativeWarnings(out.warnings));
  check(wr.pass, caseId + ": warnings multiset matches", wr.describe());

  if (!okExp) {
    // Over-cap error path: same error text.
    const std::string errExp = e.at("error").get<std::string>();
    check(out.error == errExp, caseId + ": error text matches",
          "got '" + out.error + "' expected '" + errExp + "'");
  } else {
    check(out.ok, caseId + ": voxelize ok", out.error);
    if (out.ok) {
      const int64_t nx = e.at("nx").get<int64_t>();
      const int64_t ny = e.at("ny").get<int64_t>();
      const int64_t nz = e.at("nz").get<int64_t>();
      check(out.grid.nx == nx, caseId + ": nx",
            "got " + std::to_string(out.grid.nx) + " expected " + std::to_string(nx));
      check(out.grid.ny == ny, caseId + ": ny",
            "got " + std::to_string(out.grid.ny) + " expected " + std::to_string(ny));
      check(out.grid.nz == nz, caseId + ": nz",
            "got " + std::to_string(out.grid.nz) + " expected " + std::to_string(nz));

      // origin: 3 doubles, bit-equal.
      std::vector<double> originExp;
      for (const auto& v : e.at("origin")) originExp.push_back(v.get<double>());
      std::vector<double> originAct = {out.grid.origin[0], out.grid.origin[1], out.grid.origin[2]};
      check(bitEqualF64(originExp, originAct), caseId + ": origin[] bit-equal");

      const int64_t solidCount = e.at("solidCount").get<int64_t>();
      check(out.solidCount == solidCount, caseId + ": solidCount",
            "got " + std::to_string(out.solidCount) + " expected " + std::to_string(solidCount));

      // solidHash: FNV-1a over the mask.
      const std::string hashExp = e.at("solidHash").get<std::string>();
      const std::string hashAct = fnv1a(out.grid.solid);
      check(hashAct == hashExp, caseId + ": solidHash (FNV-1a) matches",
            "got " + hashAct + " expected " + hashExp);

      // Full solid array when the fixture embeds it (small cases).
      if (e.contains("solid") && e.at("solid").is_array()) {
        const std::vector<uint8_t> solidExp = loadU8Array(e.at("solid"));
        check(out.grid.solid == solidExp, caseId + ": solid[] byte-exact vs fixture");
      }
    }
  }

  // Determinism: re-run, memcmp the two grids.
  const cryo::plate::VoxelizeOutcome out2 = cryo::plate::voxelize(mesh, voxelSize);
  check(sameGrid(out, out2), caseId + ": deterministic across repeated voxelize()");
}

// -------------------------------------------------------------------------------------------
// Native (non-golden) assertion pinning voxelize()'s invalid-voxelSize guard. Every fixture feeds a
// finite, positive voxelSize, so the `!isfinite(voxelSize) || voxelSize <= 0` early-out is never
// exercised by the goldens — a mutation dropping that guard would slip past them. A valid box mesh
// with voxelSize = -1.0 (≤ 0) must return ok==false with a non-empty error. We deliberately do NOT
// match the exact error text: it embeds std::to_string(voxelSize), which differs from the JS
// template and is report-only in gated cases — asserting ok==false pins the guard itself.
void runInvalidVoxelSizeGuardAssert() {
  const cryo::TriangleMesh mesh = cryo::plate::makeBoxMesh({0, 0, 0}, {1, 1, 1});
  const cryo::plate::VoxelizeOutcome out = cryo::plate::voxelize(mesh, -1.0);
  check(!out.ok, "native: voxelize(validMesh, voxelSize=-1) returns ok==false (invalid-size guard)",
        std::string("got ok=") + std::to_string(out.ok));
  check(!out.error.empty(), "native: invalid-size guard sets a non-empty error message",
        "error='" + out.error + "'");
}

void runGridEstimateAssert() {
  const cryo::plate::VoxelGridEstimate estimate =
      cryo::plate::voxelGridEstimate({0.06000000238418579, 0.04, 0.01}, 0.001);
  check(estimate.nx == 60 && estimate.ny == 40 && estimate.nz == 10 &&
            estimate.total == 24'000,
        "native: presentation grid estimate shares voxelizer epsilon rule");
}

void runGridEstimateOverflowAssert() {
  const int64_t overflow = cryo::plate::MAX_STRUCTURAL_CELLS + 1;
  const cryo::plate::VoxelGridEstimate estimate =
      cryo::plate::voxelGridEstimate({1.0, 1.0, 1.0}, 1e-300);
  check(estimate.nx == overflow && estimate.ny == overflow && estimate.nz == overflow &&
            estimate.total == overflow,
        "native: arbitrarily fine grid estimate saturates without integer overflow");
  const cryo::plate::VoxelizeOutcome out =
      cryo::plate::voxelize(cryo::plate::makeBoxMesh({0, 0, 0}, {1, 1, 1}), 1e-300);
  bool gridTooLarge = false;
  for (const auto& warning : out.warnings)
    if (warning.code == "GRID_TOO_LARGE") gridTooLarge = true;
  check(!out.ok && gridTooLarge,
        "native: saturated fine-grid estimate reaches the normal total-cell cap refusal");
}

// D-V4-2: the maxTotalCells override honored identically to the web engine, and the structural
// int32 ceiling refusal (GRID_CAP_UNSUPPORTED). Mirror of voxelize.test.ts's D-V4-2 cases.
void runCellCapAssert() {
  using cryo::plate::MAX_STRUCTURAL_CELLS;
  using cryo::plate::MAX_TOTAL_CELLS;
  const cryo::TriangleMesh big = cryo::plate::makeBoxMesh({0, 0, 0}, {0.15, 0.15, 0.15});  // 3.375M @1mm
  auto hasCode = [](const cryo::plate::VoxelizeOutcome& o, const char* c) {
    for (const auto& w : o.warnings)
      if (w.code == c) return true;
    return false;
  };
  check(hasCode(cryo::plate::voxelize(big, 1e-3), "GRID_TOO_LARGE"),
        "native: default 2.5M cap refuses a 3.375M-cell grid on the total gate");
  check(!hasCode(cryo::plate::voxelize(big, 1e-3, 4'000'000), "GRID_TOO_LARGE"),
        "native: maxTotalCells raises the total-cell gate (GRID_TOO_LARGE clears)");
  check(MAX_STRUCTURAL_CELLS == 2'147'483'647,
        "native: structural ceiling is INT32_MAX (linear index must fit int32)");
  const cryo::TriangleMesh tiny = cryo::plate::makeBoxMesh({0, 0, 0}, {0.01, 0.01, 0.01});
  check(cryo::plate::voxelize(tiny, 1e-3, MAX_STRUCTURAL_CELLS).ok,
        "native: a cap exactly at the structural ceiling is allowed");
  const cryo::plate::VoxelizeOutcome over = cryo::plate::voxelize(tiny, 1e-3, MAX_STRUCTURAL_CELLS + 1);
  check(!over.ok && hasCode(over, "GRID_CAP_UNSUPPORTED"),
        "native: a cap above the structural ceiling is refused (GRID_CAP_UNSUPPORTED)");
  check(MAX_TOTAL_CELLS == 2'500'000, "native: default cap unchanged at 2.5M");
}

// D-V4-7: the maxSolidCells override parameterizes TOO_MANY_SOLID_CELLS identically to the web
// engine, and an over-structural solid cap refuses with GRID_CAP_UNSUPPORTED. Mirror of
// voxelize.test.ts's D-V4-7 cases (native messages are code-only for parity).
void runSolidCapAssert() {
  using cryo::plate::MAX_SOLID_CELLS;
  using cryo::plate::MAX_STRUCTURAL_CELLS;
  auto hasCode = [](const cryo::plate::VoxelizeOutcome& o, const char* c) {
    for (const auto& w : o.warnings)
      if (w.code == c) return true;
    return false;
  };
  const cryo::TriangleMesh box = cryo::plate::makeBoxMesh({0, 0, 0}, {0.01, 0.01, 0.01});  // 1000 solid
  check(cryo::plate::voxelize(box, 1e-3).ok,
        "native: absent maxSolidCells ⇒ default 600k accepts a 1000-solid grid");
  const cryo::plate::VoxelizeOutcome down = cryo::plate::voxelize(box, 1e-3, std::nullopt, 100);
  check(!down.ok && hasCode(down, "TOO_MANY_SOLID_CELLS"),
        "native: maxSolidCells=100 refuses a 1000-solid grid (parameterized)");
  check(cryo::plate::voxelize(box, 1e-3, std::nullopt, 2000).ok,
        "native: an upward maxSolidCells override clears the refusal on the same small grid");
  // A REAL >600k-solid box: the default 600k cap refuses; a raised cap clears (upward acceptance).
  const cryo::TriangleMesh big = cryo::plate::makeBoxMesh({0, 0, 0}, {0.09, 0.09, 0.09});  // 729k solid
  check(hasCode(cryo::plate::voxelize(big, 1e-3), "TOO_MANY_SOLID_CELLS"),
        "native: default 600k cap refuses a 729k-solid grid");
  check(cryo::plate::voxelize(big, 1e-3, std::nullopt, 800'000).ok,
        "native: maxSolidCells=800k clears the 729k-solid grid");
  check(MAX_SOLID_CELLS == 600'000, "native: default solid cap unchanged at 600k");
  check(cryo::plate::voxelize(box, 1e-3, std::nullopt, MAX_STRUCTURAL_CELLS).ok,
        "native: a solid cap exactly at the structural ceiling is allowed");
  const cryo::plate::VoxelizeOutcome over =
      cryo::plate::voxelize(box, 1e-3, std::nullopt, MAX_STRUCTURAL_CELLS + 1);
  check(!over.ok && hasCode(over, "GRID_CAP_UNSUPPORTED"),
        "native: a solid cap above the structural ceiling is refused (GRID_CAP_UNSUPPORTED)");
}

}  // namespace

int main() {
  try {
    const std::vector<std::string> ids = listModuleCaseIds("voxelize");
    check(!ids.empty(), "voxelize: module fixtures present");
    for (const std::string& id : ids) runCase(id);

    // Native (non-golden) assertion pinning the invalid-voxelSize guard.
    runInvalidVoxelSizeGuardAssert();
    runGridEstimateAssert();
    runGridEstimateOverflowAssert();
    runCellCapAssert();  // D-V4-2
    runSolidCapAssert();  // D-V4-7
  } catch (const std::exception& ex) {
    fail("plate::voxelize threw", ex.what());
  }
  return exitCode();
}
