// ============================================================================================
// label_test.cpp (labels cpu;plate) — bit-exact native reference gate for cryo::plate::label.
//
// Loops native/tests/fixtures/modules/label/ (5 cases). For each case we build a VoxelGrid from the
// fixture's `expected` grid block (nx/ny/nz/dx/origin + full solid mask — present for every case,
// including the samplePlate generator cases), parse the two PortRegions from `inputs`, then run
//   classifyVoidsSealed → cls;  labelComponents(grid, cls) → {compId,count};
//   resolvePorts(grid, cls, compId, count, inlet, outlet) → {fedChannelIds, inletCells,
//                                                             outletCells, warnings}.
//
// GATE (bit-exact integer arrays + warning multiset identity):
//   - cls[]      vs expected.cls      (u8, exact)
//   - compId[]   vs expected.compId   (i32, exact)
//   - count      vs expected.count
//   - fedChannelIds[] (i32, exact)
//   - inletCells / outletCells: arrays-of-arrays (per fed channel), compared structurally
//   - warnings: order-normalized multiset of (code, severity) via compareWarningSets.
// Each case runs TWICE and the raw integer outputs are memcmp'd (determinism).
//
// PortRegion is parsed locally (no reuse of the core private adapter — keeps the gate
// self-contained on the plate/conduction include paths): {shape:'box',min,max} → PortBox,
// {shape:'sphere',center,radius} → PortSphere.
// ============================================================================================
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "cryo/plate/channels/label.hpp"
#include "cryo/types.hpp"
#include "golden.hpp"

using cryo::testing::check;
using cryo::testing::compareWarningSets;
using cryo::testing::exitCode;
using cryo::testing::fail;
using cryo::testing::listModuleCaseIds;
using cryo::testing::loadI32Array;
using cryo::testing::loadModuleCase;
using cryo::testing::loadU8Array;

namespace {

// ---- local PortRegion JSON parse (spec-sanctioned small local parser) ----------------------
cryo::PortRegion parsePortRegion(const nlohmann::json& j) {
  const std::string shape = j.at("shape").get<std::string>();
  if (shape == "box") {
    cryo::PortBox b;
    b.min = j.at("min").get<std::array<double, 3>>();
    b.max = j.at("max").get<std::array<double, 3>>();
    return b;
  }
  if (shape == "sphere") {
    cryo::PortSphere s;
    s.center = j.at("center").get<std::array<double, 3>>();
    s.radius = j.at("radius").get<double>();
    return s;
  }
  throw std::runtime_error("unknown PortRegion shape: " + shape);
}
// Extract (code, severity) pairs from a fixture warnings array (message ignored).
std::vector<std::pair<std::string, std::string>> expectedWarningPairs(const nlohmann::json& arr) {
  std::vector<std::pair<std::string, std::string>> out;
  for (const auto& w : arr) {
    out.emplace_back(w.at("code").get<std::string>(), w.at("severity").get<std::string>());
  }
  return out;
}

// Extract (code, severity) pairs from actual SimWarnings (WarningSeverity → the fixture strings).
std::vector<std::pair<std::string, std::string>> actualWarningPairs(
    const std::vector<cryo::SimWarning>& ws) {
  std::vector<std::pair<std::string, std::string>> out;
  for (const cryo::SimWarning& w : ws) out.emplace_back(w.code, cryo::toString(w.severity));
  return out;
}

// One full pipeline pass, captured as plain integer buffers for memcmp + fixture compare.
struct RunOutput {
  std::vector<uint8_t> cls;
  std::vector<int32_t> compId;
  int32_t count{0};
  std::vector<int32_t> fedChannelIds;
  std::vector<std::vector<int32_t>> inletCells;
  std::vector<std::vector<int32_t>> outletCells;
  std::vector<cryo::SimWarning> warnings;
};

RunOutput runPipeline(const cryo::plate::VoxelGrid& grid, const cryo::PortRegion& inlet,
                      const cryo::PortRegion& outlet) {
  RunOutput r;
  r.cls = cryo::plate::classifyVoidsSealed(grid, inlet, outlet);
  cryo::plate::LabelComponentsResult lc = cryo::plate::labelComponents(grid, r.cls);
  r.compId = lc.compId;
  r.count = lc.count;
  cryo::plate::ResolvePortsResult rp =
      cryo::plate::resolvePorts(grid, r.cls, r.compId, r.count, inlet, outlet);
  r.fedChannelIds = rp.fedChannelIds;
  r.inletCells = rp.inletCells;
  r.outletCells = rp.outletCells;
  r.warnings = rp.warnings;
  return r;
}

bool i32Equal(const std::vector<int32_t>& a, const std::vector<int32_t>& b) {
  if (a.size() != b.size()) return false;
  return a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(int32_t)) == 0;
}
bool u8Equal(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
  if (a.size() != b.size()) return false;
  return a.empty() || std::memcmp(a.data(), b.data(), a.size()) == 0;
}
bool arrayOfArraysEqual(const std::vector<std::vector<int32_t>>& a,
                        const std::vector<std::vector<int32_t>>& b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i)
    if (!i32Equal(a[i], b[i])) return false;
  return true;
}

// Load expected inletCells/outletCells (array-of-arrays) from the fixture.
std::vector<std::vector<int32_t>> loadArrayOfI32Arrays(const nlohmann::json& arr) {
  std::vector<std::vector<int32_t>> out;
  for (const auto& sub : arr) out.push_back(loadI32Array(sub));
  return out;
}

void runCase(const std::string& caseId) {
  const nlohmann::json fixture = loadModuleCase("label", caseId);
  const nlohmann::json& in = fixture.at("inputs");
  const nlohmann::json& e = fixture.at("expected");

  // ---- build the VoxelGrid from the expected grid block (present for every case) ----------
  cryo::plate::VoxelGrid grid;
  grid.nx = e.at("nx").get<int>();
  grid.ny = e.at("ny").get<int>();
  grid.nz = e.at("nz").get<int>();
  grid.dx = e.at("dx").get<double>();
  grid.origin = e.at("origin").get<std::array<double, 3>>();
  grid.solid = loadU8Array(e.at("solid"));

  const int64_t total = static_cast<int64_t>(grid.nx) * grid.ny * grid.nz;
  check(static_cast<int64_t>(grid.solid.size()) == total,
        caseId + ": solid mask length matches grid");

  const cryo::PortRegion inlet = parsePortRegion(in.at("inlet"));
  const cryo::PortRegion outlet = parsePortRegion(in.at("outlet"));

  // ---- run twice for determinism ----------------------------------------------------------
  const RunOutput r1 = runPipeline(grid, inlet, outlet);
  const RunOutput r2 = runPipeline(grid, inlet, outlet);

  check(u8Equal(r1.cls, r2.cls), caseId + ": cls[] deterministic (memcmp)");
  check(i32Equal(r1.compId, r2.compId), caseId + ": compId[] deterministic (memcmp)");
  check(r1.count == r2.count, caseId + ": count deterministic");
  check(i32Equal(r1.fedChannelIds, r2.fedChannelIds), caseId + ": fedChannelIds deterministic");
  check(arrayOfArraysEqual(r1.inletCells, r2.inletCells), caseId + ": inletCells deterministic");
  check(arrayOfArraysEqual(r1.outletCells, r2.outletCells), caseId + ": outletCells deterministic");

  // ---- bit-exact vs fixture ----------------------------------------------------------------
  const std::vector<uint8_t> clsExp = loadU8Array(e.at("cls"));
  const std::vector<int32_t> compIdExp = loadI32Array(e.at("compId"));
  const int32_t countExp = e.at("count").get<int32_t>();
  const std::vector<int32_t> fedExp = loadI32Array(e.at("fedChannelIds"));
  const std::vector<std::vector<int32_t>> inletExp = loadArrayOfI32Arrays(e.at("inletCells"));
  const std::vector<std::vector<int32_t>> outletExp = loadArrayOfI32Arrays(e.at("outletCells"));

  check(u8Equal(r1.cls, clsExp), caseId + ": cls[] bit-exact vs fixture");
  check(i32Equal(r1.compId, compIdExp), caseId + ": compId[] bit-exact vs fixture");
  check(r1.count == countExp, caseId + ": count matches fixture",
        "got " + std::to_string(r1.count) + " expected " + std::to_string(countExp));
  check(i32Equal(r1.fedChannelIds, fedExp), caseId + ": fedChannelIds bit-exact vs fixture");
  check(arrayOfArraysEqual(r1.inletCells, inletExp),
        caseId + ": inletCells (array-of-arrays) bit-exact vs fixture");
  check(arrayOfArraysEqual(r1.outletCells, outletExp),
        caseId + ": outletCells (array-of-arrays) bit-exact vs fixture");

  // ---- warning multiset identity -----------------------------------------------------------
  const cryo::testing::WarningSetReport wrep =
      compareWarningSets(expectedWarningPairs(e.at("warnings")), actualWarningPairs(r1.warnings));
  check(wrep.pass, caseId + ": warning multiset identity", wrep.describe());
}

}  // namespace

int main() {
  try {
    const std::vector<std::string> ids = listModuleCaseIds("label");
    check(!ids.empty(), "label: at least one module golden case found");
    for (const std::string& id : ids) runCase(id);
  } catch (const std::exception& ex) {
    fail("label_test threw", ex.what());
  }
  return exitCode();
}
