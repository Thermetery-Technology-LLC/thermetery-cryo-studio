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
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "cryo/plate/sample.hpp"
#include "cryo/plate/voxelize.hpp"
#include "golden.hpp"
#include "parallel.hpp"  // cryo::conduction::BlockedFor — the partition the M3 replay reports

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

      // dx: bit-equal to the fixture (E14/M3 acceptance (i) names dx explicitly; the extraction
      // must not let the edge length drift through the wrapper).
      check(bitEqualF64({e.at("dx").get<double>()}, {out.grid.dx}), caseId + ": dx bit-equal");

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
  check(hasCode(cryo::plate::voxelize(big, 6.5e-4), "GRID_TOO_LARGE"),
        "native: default 10M cap refuses a 12.3M-cell grid on the total gate");
  check(!hasCode(cryo::plate::voxelize(big, 6.5e-4, 13'000'000), "GRID_TOO_LARGE"),
        "native: maxTotalCells raises the total-cell gate (GRID_TOO_LARGE clears)");
  check(MAX_STRUCTURAL_CELLS == 2'147'483'647,
        "native: structural ceiling is INT32_MAX (linear index must fit int32)");
  const cryo::TriangleMesh tiny = cryo::plate::makeBoxMesh({0, 0, 0}, {0.01, 0.01, 0.01});
  check(cryo::plate::voxelize(tiny, 1e-3, MAX_STRUCTURAL_CELLS).ok,
        "native: a cap exactly at the structural ceiling is allowed");
  const cryo::plate::VoxelizeOutcome over = cryo::plate::voxelize(tiny, 1e-3, MAX_STRUCTURAL_CELLS + 1);
  check(!over.ok && hasCode(over, "GRID_CAP_UNSUPPORTED"),
        "native: a cap above the structural ceiling is refused (GRID_CAP_UNSUPPORTED)");
  check(MAX_TOTAL_CELLS == 10'000'000, "native: default cap is 10M (E19 cap amendment)");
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
        "native: absent maxSolidCells ⇒ default 5M accepts a 1000-solid grid");
  const cryo::plate::VoxelizeOutcome down = cryo::plate::voxelize(box, 1e-3, std::nullopt, 100);
  check(!down.ok && hasCode(down, "TOO_MANY_SOLID_CELLS"),
        "native: maxSolidCells=100 refuses a 1000-solid grid (parameterized)");
  check(cryo::plate::voxelize(box, 1e-3, std::nullopt, 2000).ok,
        "native: an upward maxSolidCells override clears the refusal on the same small grid");
  // A REAL >5M-solid box: the default 5M cap refuses; a raised cap clears (upward acceptance).
  const cryo::TriangleMesh big = cryo::plate::makeBoxMesh({0, 0, 0}, {0.09, 0.09, 0.09});  // 729k solid
  check(hasCode(cryo::plate::voxelize(big, 5e-4), "TOO_MANY_SOLID_CELLS"),
        "native: default 5M cap refuses a 5.832M-solid grid");
  check(cryo::plate::voxelize(big, 5e-4, std::nullopt, 6'000'000).ok,
        "native: maxSolidCells=6M clears the 5.832M-solid grid");
  check(MAX_SOLID_CELLS == 5'000'000, "native: default solid cap is 5M (E19 cap amendment)");
  check(cryo::plate::voxelize(box, 1e-3, std::nullopt, MAX_STRUCTURAL_CELLS).ok,
        "native: a solid cap exactly at the structural ceiling is allowed");
  const cryo::plate::VoxelizeOutcome over =
      cryo::plate::voxelize(box, 1e-3, std::nullopt, MAX_STRUCTURAL_CELLS + 1);
  check(!over.ok && hasCode(over, "GRID_CAP_UNSUPPORTED"),
        "native: a solid cap above the structural ceiling is refused (GRID_CAP_UNSUPPORTED)");
}

// ===========================================================================================
// E14/M3 (D-E14-13) — rasterizeMeshInto: the extraction whose entire acceptance is "nothing
// moved". The five module cases above already pin voxelize()'s own output bit-exactly; what
// follows pins the HELPER against that same output, and then the two properties M4 will rely on
// that voxelize() alone cannot express: more than one mesh into one mask, and a mesh rasterized
// into a grid LARGER than its own bbox.
// ===========================================================================================

/// Acceptance (ii) — the direct differential. For every fixture case that voxelizes ok, running
/// rasterizeMeshInto over voxelize()'s OWN derived shape/origin into a fresh zero mask must
/// reproduce voxelize()'s solid mask byte-for-byte and its solidCount exactly.
void runRasterizeIntoDifferentialCase(const std::string& caseId) {
  const nlohmann::json j = loadModuleCase("voxelize", caseId);
  const nlohmann::json& inputs = j.at("inputs");
  const double voxelSize = inputs.at("voxelSize").get<double>();
  const cryo::TriangleMesh mesh = buildMesh(inputs);
  const cryo::plate::VoxelizeOutcome out = cryo::plate::voxelize(mesh, voxelSize);
  if (!out.ok) return;  // the deliberate refusal case owns no grid; runCase gates its error path.

  const int64_t nx = out.grid.nx, ny = out.grid.ny, nz = out.grid.nz;
  std::vector<uint8_t> mask(static_cast<size_t>(nx * ny * nz), 0);
  const cryo::plate::RasterizeStats st =
      cryo::plate::rasterizeMeshInto(mask, mesh, out.grid.origin[0], out.grid.origin[1],
                                     out.grid.origin[2], nx, ny, nz, out.grid.dx);
  check(mask == out.grid.solid,
        caseId + ": rasterizeMeshInto(voxelize-derived shape) solid[] == voxelize() solid[]");
  check(st.solidCount == out.solidCount,
        caseId + ": rasterizeMeshInto solidCount == voxelize() solidCount",
        "got " + std::to_string(st.solidCount) + " expected " + std::to_string(out.solidCount));
  check(st.parityColumns == 0, caseId + ": rasterizeMeshInto reports no unbalanced columns",
        "got " + std::to_string(st.parityColumns));
}

/// Acceptance (ii), the two sample-plate solid counts named in the M3 bullet. REALIZED VALUES —
/// they are the `solidCount` the committed fixtures
/// native/tests/fixtures/modules/voxelize/voxelize-sample-plate-{1mm,0_5mm}.json have carried
/// since the port, re-asserted here through the HELPER rather than through voxelize().
constexpr int64_t kSamplePlate1mmSolid = 23'200;
constexpr int64_t kSamplePlate0_5mmSolid = 185'600;

void runSamplePlateThroughHelperAssert() {
  const cryo::TriangleMesh plate = cryo::plate::generateSamplePlate();
  const double sizes[2] = {1e-3, 5e-4};
  const int64_t expect[2] = {kSamplePlate1mmSolid, kSamplePlate0_5mmSolid};
  for (int s = 0; s < 2; s++) {
    const cryo::plate::VoxelizeOutcome out = cryo::plate::voxelize(plate, sizes[s]);
    check(out.ok, "native: sample plate voxelizes at the M3 differential resolutions", out.error);
    if (!out.ok) continue;
    std::vector<uint8_t> mask(
        static_cast<size_t>(out.grid.nx * out.grid.ny * out.grid.nz), 0);
    const cryo::plate::RasterizeStats st = cryo::plate::rasterizeMeshInto(
        mask, plate, out.grid.origin[0], out.grid.origin[1], out.grid.origin[2], out.grid.nx,
        out.grid.ny, out.grid.nz, out.grid.dx);
    check(st.solidCount == expect[s],
          std::string("native: rasterizeMeshInto sample plate solidCount == ") +
              std::to_string(expect[s]) + " (realized, fixture-pinned)",
          "got " + std::to_string(st.solidCount));
    check(mask == out.grid.solid,
          "native: rasterizeMeshInto sample-plate mask == voxelize() mask byte-for-byte");
  }
}

// The two-mesh rig (acceptance (iii)): a 10 mm box at the origin and a DISJOINT 4 mm box, both
// rasterized into ONE 24x10x10 grid at dx = 1 mm. Chosen so the 4 mm box's own voxelize() grid
// (4x4x4, origin 0.02/0/0) is a pure translation of where it lands in the shared grid — which is
// how the D-E14-13 trap gets a behavioural gate: if xyScale/denomEps were derived from the GRID
// extent (0.024 m) instead of the MESH bbox (0.004 m), the small box's vertical-wall threshold
// would grow 36x the moment it shared a grid with the big one.
constexpr int64_t kUnionNx = 24, kUnionNy = 10, kUnionNz = 10;
constexpr double kUnionDx = 1e-3;
constexpr int64_t kBigBoxSolid = 1000;    // 10 mm cube at 1 mm
constexpr int64_t kSmallBoxSolid = 64;    // 4 mm cube at 1 mm
constexpr int64_t kSmallBoxI0 = 20;       // the small box's column offset in the shared grid

cryo::TriangleMesh bigBoxMesh() { return cryo::plate::makeBoxMesh({0, 0, 0}, {0.01, 0.01, 0.01}); }
cryo::TriangleMesh smallBoxMesh() {
  return cryo::plate::makeBoxMesh({0.02, 0, 0}, {0.024, 0.004, 0.004});
}

void runTwoMeshUnionAssert() {
  const cryo::TriangleMesh big = bigBoxMesh();
  const cryo::TriangleMesh smallBox = smallBoxMesh();
  const size_t n = static_cast<size_t>(kUnionNx * kUnionNy * kUnionNz);

  std::vector<uint8_t> maskBig(n, 0), maskSmall(n, 0), maskUnion(n, 0), maskReverse(n, 0);
  const cryo::plate::RasterizeStats sb = cryo::plate::rasterizeMeshInto(
      maskBig, big, 0.0, 0.0, 0.0, kUnionNx, kUnionNy, kUnionNz, kUnionDx);
  const cryo::plate::RasterizeStats ss = cryo::plate::rasterizeMeshInto(
      maskSmall, smallBox, 0.0, 0.0, 0.0, kUnionNx, kUnionNy, kUnionNz, kUnionDx);
  check(sb.solidCount == kBigBoxSolid, "native: 10 mm box alone in the shared grid == 1000 cells",
        "got " + std::to_string(sb.solidCount));
  check(ss.solidCount == kSmallBoxSolid, "native: 4 mm box alone in the shared grid == 64 cells",
        "got " + std::to_string(ss.solidCount));

  const cryo::plate::RasterizeStats u1 = cryo::plate::rasterizeMeshInto(
      maskUnion, big, 0.0, 0.0, 0.0, kUnionNx, kUnionNy, kUnionNz, kUnionDx);
  const cryo::plate::RasterizeStats u2 = cryo::plate::rasterizeMeshInto(
      maskUnion, smallBox, 0.0, 0.0, 0.0, kUnionNx, kUnionNy, kUnionNz, kUnionDx);
  check(u1.solidCount + u2.solidCount == kBigBoxSolid + kSmallBoxSolid,
        "native: two disjoint meshes into one mask == 1000 + 64 newly-set cells",
        "got " + std::to_string(u1.solidCount + u2.solidCount));

  std::vector<uint8_t> orMask(n, 0);
  for (size_t i = 0; i < n; i++) orMask[i] = static_cast<uint8_t>(maskBig[i] | maskSmall[i]);
  check(maskUnion == orMask, "native: the two-mesh union mask == OR of the two single-mesh masks");

  // Order-free: the same two meshes in the other order produce the identical mask.
  cryo::plate::rasterizeMeshInto(maskReverse, smallBox, 0.0, 0.0, 0.0, kUnionNx, kUnionNy, kUnionNz,
                                 kUnionDx);
  cryo::plate::rasterizeMeshInto(maskReverse, big, 0.0, 0.0, 0.0, kUnionNx, kUnionNy, kUnionNz,
                                 kUnionDx);
  check(maskReverse == maskUnion, "native: the union mask does not depend on mesh order");

  // D-E14-13 trap: the 4 mm box in the SHARED grid occupies exactly the cells its own voxelize()
  // grid does, translated by kSmallBoxI0 columns in x. A grid-derived denomEps would make the
  // threshold a function of the company a mesh keeps; a mesh-derived one cannot.
  const cryo::plate::VoxelizeOutcome own = cryo::plate::voxelize(smallBox, kUnionDx);
  check(own.ok && own.grid.nx == 4 && own.grid.ny == 4 && own.grid.nz == 4 &&
            own.solidCount == kSmallBoxSolid,
        "native: the 4 mm box's own voxelize() grid is 4x4x4 with 64 solid");
  bool translated = true;
  for (int64_t k = 0; k < kUnionNz && translated; k++)
    for (int64_t j = 0; j < kUnionNy && translated; j++)
      for (int64_t i = 0; i < kUnionNx; i++) {
        const bool inOwn = own.ok && i >= kSmallBoxI0 && i < kSmallBoxI0 + own.grid.nx &&
                           j < own.grid.ny && k < own.grid.nz &&
                           own.grid.solid[static_cast<size_t>((i - kSmallBoxI0) +
                                                              own.grid.nx * j +
                                                              own.grid.nx * own.grid.ny * k)] == 1;
        if ((maskSmall[static_cast<size_t>(i + kUnionNx * j + kUnionNx * kUnionNy * k)] == 1) !=
            inOwn) {
          translated = false;
          break;
        }
      }
  check(translated,
        "native: a mesh rasterized into a LARGER given grid lands exactly where its own grid puts "
        "it, translated (D-E14-13: xyScale/denomEps stay MESH-bbox-derived)");
}

// -------------------------------------------------------------------------------------------
// Acceptance (iv) — CRYO_HOST_THREADS=1 vs =4 byte-equal on a two-mesh case. hostParallelWidth()
// latches on first use, so the two widths must be separate PROCESSES: this binary re-execs itself
// with CRYO_VOX_CHILD set (the conduction_floodfill_test idiom). The rig is deliberately WIDER
// than the 10 mm one above — 140x130 columns = 18,200 >= kColumnGrain (16,384) — so the column
// pass actually partitions at width 4 instead of collapsing to one block and gating nothing; the
// child reports its block count and the parent asserts it exceeded 1.
// -------------------------------------------------------------------------------------------
constexpr int64_t kWideNx = 140, kWideNy = 130, kWideNz = 6;
constexpr double kWideDx = 1e-3;
/// REALIZED on the first run of this test and pinned: 130*130*5 (the 130 mm x 130 mm x 5 mm bar)
/// + 4*4*4 (the disjoint 4 mm box) = 84,564 newly-set cells.
constexpr int64_t kWideSolid = 84'564;

std::vector<uint8_t> runWideTwoMeshRig(cryo::plate::RasterizeStats& stats) {
  const cryo::TriangleMesh bar = cryo::plate::makeBoxMesh({0, 0, 0}, {0.13, 0.13, 0.005});
  const cryo::TriangleMesh box = cryo::plate::makeBoxMesh({0.134, 0, 0}, {0.138, 0.004, 0.004});
  std::vector<uint8_t> mask(static_cast<size_t>(kWideNx * kWideNy * kWideNz), 0);
  const cryo::plate::RasterizeStats a = cryo::plate::rasterizeMeshInto(
      mask, bar, 0.0, 0.0, 0.0, kWideNx, kWideNy, kWideNz, kWideDx);
  const cryo::plate::RasterizeStats b = cryo::plate::rasterizeMeshInto(
      mask, box, 0.0, 0.0, 0.0, kWideNx, kWideNy, kWideNz, kWideDx);
  stats.solidCount = a.solidCount + b.solidCount;
  stats.parityColumns = a.parityColumns + b.parityColumns;
  return mask;
}

/// Child leg: run the wide rig, write `<out>` = solidCount + parityColumns + the raw mask, and
/// `<out>.meta` = the latched width and the block count the column pass actually used.
int runThreadReplayChild(const std::string& outPath) {
  cryo::plate::RasterizeStats stats;
  const std::vector<uint8_t> mask = runWideTwoMeshRig(stats);
  std::ofstream f(outPath, std::ios::binary);
  f.write(reinterpret_cast<const char*>(&stats.solidCount), sizeof(stats.solidCount));
  f.write(reinterpret_cast<const char*>(&stats.parityColumns), sizeof(stats.parityColumns));
  f.write(reinterpret_cast<const char*>(mask.data()), static_cast<std::streamsize>(mask.size()));
  const bool ok = f.good();
  f.close();
  const cryo::conduction::BlockedFor probe(static_cast<std::size_t>(kWideNx * kWideNy), 1u << 14);
  std::ofstream m(outPath + ".meta");
  m << "width=" << cryo::conduction::hostParallelWidth() << " blocks=" << probe.blocks() << "\n";
  m.close();
  return ok && m.good() ? 0 : 1;
}

std::string ownExePath(const char* argv0) {
#ifdef _WIN32
  char buf[MAX_PATH];
  const DWORD n = GetModuleFileNameA(nullptr, buf, MAX_PATH);
  if (n > 0 && n < MAX_PATH) return std::string(buf, n);
#else
  char buf[4096];
  const ssize_t n = ::readlink("/proc/self/exe", buf, sizeof(buf) - 1);
  if (n > 0) return std::string(buf, static_cast<size_t>(n));
#endif
  return argv0 != nullptr ? std::string(argv0) : std::string();
}

int spawnChild(const std::string& exePath, const std::string& outPath, const char* width,
               const char* restoreThreads) {
#ifdef _WIN32
  std::string cmd = std::string("\"") + exePath + "\"";
  std::vector<char> cmdBuf(cmd.begin(), cmd.end());
  cmdBuf.push_back('\0');
  SetEnvironmentVariableA("CRYO_VOX_CHILD", outPath.c_str());
  SetEnvironmentVariableA("CRYO_HOST_THREADS", width);
  STARTUPINFOA si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  const BOOL spawned = CreateProcessA(exePath.c_str(), cmdBuf.data(), nullptr, nullptr, FALSE, 0,
                                      nullptr, nullptr, &si, &pi);
  DWORD code = 1;
  if (spawned) {
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
  }
  SetEnvironmentVariableA("CRYO_VOX_CHILD", nullptr);
  SetEnvironmentVariableA("CRYO_HOST_THREADS", restoreThreads);
  return spawned ? static_cast<int>(code) : -1;
#else
  setenv("CRYO_VOX_CHILD", outPath.c_str(), 1);
  setenv("CRYO_HOST_THREADS", width, 1);
  const std::string cmd = std::string("\"") + exePath + "\"";
  const int rc = std::system(cmd.c_str());
  unsetenv("CRYO_VOX_CHILD");
  if (restoreThreads != nullptr)
    setenv("CRYO_HOST_THREADS", restoreThreads, 1);
  else
    unsetenv("CRYO_HOST_THREADS");
  return rc;  // POSIX wait status; 0 still means "exited 0", which is all this caller tests.
#endif
}

std::vector<char> readAll(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  return std::vector<char>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

void runThreadReplayAssert(const char* argv0) {
  // The in-process leg first, so the realized solid count is pinned even if a spawn is refused.
  cryo::plate::RasterizeStats stats;
  const std::vector<uint8_t> mask = runWideTwoMeshRig(stats);
  check(stats.solidCount == kWideSolid,
        "native: wide two-mesh rig solidCount == 84564 (realized, pinned)",
        "got " + std::to_string(stats.solidCount));
  check(stats.parityColumns == 0, "native: wide two-mesh rig has no unbalanced columns",
        "got " + std::to_string(stats.parityColumns));
  (void)mask;

  const std::string exe = ownExePath(argv0);
  check(!exe.empty(), "native: own executable path resolvable for the thread-count replay");
  if (exe.empty()) return;
  const char* restore = std::getenv("CRYO_HOST_THREADS");
  const std::string restoreCopy = restore != nullptr ? std::string(restore) : std::string();

  const char* widths[2] = {"1", "4"};
  std::vector<char> first;
  for (int i = 0; i < 2; i++) {
    const std::string out = std::string("vox_m3_child_w") + widths[i] + ".bin";
    const int rc =
        spawnChild(exe, out, widths[i], restore != nullptr ? restoreCopy.c_str() : nullptr);
    check(rc == 0, std::string("native: replay child at CRYO_HOST_THREADS=") + widths[i] +
                       " succeeded",
          "exit status " + std::to_string(rc));
    if (rc != 0) continue;
    const std::vector<char> meta = readAll(out + ".meta");
    const std::string metaStr(meta.begin(), meta.end());
    std::printf("[m3] replay child w=%s %s", widths[i], metaStr.c_str());
    check(metaStr.rfind(std::string("width=") + widths[i] + " ", 0) == 0,
          std::string("native: replay child latched CRYO_HOST_THREADS=") + widths[i],
          "meta: " + metaStr);
    if (i == 1) {
      const std::size_t bp = metaStr.find("blocks=");
      const long long blocks = bp == std::string::npos ? 0 : std::atoll(metaStr.c_str() + bp + 7);
      check(blocks > 1,
            "native: the wide rig actually partitions at width 4 (the replay is not vacuous)",
            "blocks=" + std::to_string(blocks));
    }
    std::vector<char> got = readAll(out);
    check(!got.empty(), std::string("native: replay payload at width ") + widths[i] + " non-empty");
    if (i == 0)
      first = std::move(got);
    else
      check(got == first,
            "native: rasterizeMeshInto two-mesh output is byte-identical at CRYO_HOST_THREADS 1 "
            "vs 4 (D-N5)");
    std::remove(out.c_str());
    std::remove((out + ".meta").c_str());
  }
}

}  // namespace

int main(int argc, char** argv) {
  (void)argc;
  // E14/M3 replay child leg: one rig, one file, no assertions (the parent compares the files).
  if (const char* childOut = std::getenv("CRYO_VOX_CHILD");
      childOut != nullptr && childOut[0] != '\0') {
    return runThreadReplayChild(childOut);
  }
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

    // E14/M3 (D-E14-13) — the extraction gates.
    for (const std::string& id : ids) runRasterizeIntoDifferentialCase(id);  // (ii)
    runSamplePlateThroughHelperAssert();                                     // (ii)
    runTwoMeshUnionAssert();                                                 // (iii)
    runThreadReplayAssert(argv != nullptr ? argv[0] : nullptr);              // (iv)
  } catch (const std::exception& ex) {
    fail("plate::voxelize threw", ex.what());
  }
  return exitCode();
}
