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
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "cryo/conduction.hpp"  // SolveCancelled (E19 run window, P9)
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

// E19 run window (P9): classifyVoidsSealed's cancel predicate. With no plateTopLayer the seal
// loop and the seed loop poll once per k-layer each, and the fill once per 65,536 pops: 2·nz +
// ceil(outside / 65,536) polls, every one on the calling thread. A true answer at poll j throws
// SolveCancelled and is the last poll.
void sealedCancelPredicate(const std::string& caseId, const cryo::plate::VoxelGrid& grid,
                           const cryo::PortRegion& inlet, const cryo::PortRegion& outlet,
                           const std::vector<uint8_t>& plain) {
  struct Counting {
    std::thread::id owner{std::this_thread::get_id()};
    int64_t calls{0}, foreign{0}, trueAt{0};
    std::function<bool()> predicate() {
      return [this] {
        ++calls;
        if (std::this_thread::get_id() != owner) ++foreign;
        return trueAt > 0 && calls >= trueAt;
      };
    }
  };
  const int64_t nz = grid.nz;
  int64_t outside = 0;
  for (const uint8_t c : plain) outside += c == 1 ? 1 : 0;  // VOID_OUTSIDE
  const int64_t expected = 2 * nz + (outside + 65'535) / 65'536;
  Counting never;
  const std::vector<uint8_t> polled =
      cryo::plate::classifyVoidsSealed(grid, inlet, outlet, std::nullopt, never.predicate());
  check(u8Equal(polled, plain), caseId + ": P9 a never-true predicate leaves cls[] byte-identical");
  check(never.calls == expected && never.foreign == 0,
        caseId + ": P9 classifyVoidsSealed polls once per k-layer of the seal and seed loops and "
                 "once per 65,536 pops of the fill, on the calling thread",
        "polls=" + std::to_string(never.calls) + " expected=" + std::to_string(expected) +
            " foreign=" + std::to_string(never.foreign));
  std::vector<int64_t> stops{2, nz + 1};
  if (outside > 0) stops.push_back(2 * nz + 1);
  for (const int64_t j : stops) {
    Counting stopAt;
    stopAt.trueAt = j;
    bool thrown = false;
    try {
      (void)cryo::plate::classifyVoidsSealed(grid, inlet, outlet, std::nullopt, stopAt.predicate());
    } catch (const cryo::conduction::SolveCancelled&) {
      thrown = true;
    }
    check(thrown && stopAt.calls == j,
          caseId + ": P9 a true answer at poll " + std::to_string(j) +
              " throws SolveCancelled and polls no more",
          "thrown=" + std::to_string(thrown) + " polls=" + std::to_string(stopAt.calls));
  }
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
  sealedCancelPredicate(caseId, grid, inlet, outlet, r1.cls);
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

// ---- E18 2B.1, spec 2B acceptance test 1: ports resolve on an offset grid ---------------------
// A 32×16×8 grid at dx = 2^-10 m (every centre and bound below is exact in binary), solid except
// one enclosed channel along x (i 4..27, j 6..9, k 3..4). The plate-local end-wall boxes reach
// two cells into the channel at each end. Moving the grid origin to (64dx, 64dx, 16dx), as a
// centred or offset import does, must not move the result when resolveChannelPorts is given the
// mesh minimum; given (0,0,0) instead, the ports land off the grid and resolve to nothing.
cryo::plate::VoxelGrid offsetChannelGrid(const std::array<double, 3>& origin) {
  cryo::plate::VoxelGrid g;
  g.nx = 32;
  g.ny = 16;
  g.nz = 8;
  g.dx = 1.0 / 1024.0;
  g.origin = origin;
  g.solid.assign(static_cast<std::size_t>(g.nx * g.ny * g.nz), 1);
  for (int k = 3; k <= 4; ++k)
    for (int j = 6; j <= 9; ++j)
      for (int i = 4; i <= 27; ++i)
        g.solid[static_cast<std::size_t>(i + g.nx * (j + g.ny * k))] = 0;
  return g;
}

bool hasCritical(const std::vector<cryo::SimWarning>& ws) {
  for (const cryo::SimWarning& w : ws)
    if (w.severity == cryo::WarningSeverity::Critical) return true;
  return false;
}

bool hasCode(const std::vector<cryo::SimWarning>& ws, const std::string& code) {
  for (const cryo::SimWarning& w : ws)
    if (w.code == code) return true;
  return false;
}

void offsetGridPortsResolve() {
  const double dx = 1.0 / 1024.0;
  cryo::PortBox inlet;
  inlet.min = {2 * dx, 0, 0};
  inlet.max = {6 * dx, 16 * dx, 8 * dx};
  cryo::PortBox outlet;
  outlet.min = {26 * dx, 0, 0};
  outlet.max = {30 * dx, 16 * dx, 8 * dx};
  const std::array<double, 3> zero{0, 0, 0};
  const std::array<double, 3> offset{64 * dx, 64 * dx, 16 * dx};

  // Reference: the grid at the origin. resolveChannelPorts with meshMin 0 is the shipped trio.
  const cryo::plate::VoxelGrid g0 = offsetChannelGrid(zero);
  const cryo::plate::ResolveChannelPortsResult ref =
      cryo::plate::resolveChannelPorts(g0, inlet, outlet, zero);
  const RunOutput trio = runPipeline(g0, inlet, outlet);
  check(u8Equal(ref.cls, trio.cls) && i32Equal(ref.labeled.compId, trio.compId) &&
            ref.labeled.count == trio.count && i32Equal(ref.ports.fedChannelIds, trio.fedChannelIds) &&
            arrayOfArraysEqual(ref.ports.inletCells, trio.inletCells) &&
            arrayOfArraysEqual(ref.ports.outletCells, trio.outletCells),
        "offset grid: meshMin (0,0,0) is byte-identical to the unshifted trio");
  check(ref.ports.fedChannelIds == std::vector<int32_t>{0} && !hasCritical(ref.ports.warnings),
        "offset grid: origin-(0,0,0) run feeds channel 0");

  // The same plate with its mesh minimum at the offset: ports shifted by meshMin.
  const cryo::plate::VoxelGrid g1 = offsetChannelGrid(offset);
  const cryo::plate::ResolveChannelPortsResult moved =
      cryo::plate::resolveChannelPorts(g1, inlet, outlet, offset);
  check(moved.ports.fedChannelIds == std::vector<int32_t>{0},
        "offset grid: meshMin = origin feeds channel 0");
  check(!hasCritical(moved.ports.warnings), "offset grid: meshMin = origin raises no critical warning");
  const bool countsEqual =
      moved.ports.inletCells.size() == 1 && ref.ports.inletCells.size() == 1 &&
      moved.ports.outletCells.size() == 1 && ref.ports.outletCells.size() == 1 &&
      moved.ports.inletCells[0].size() == ref.ports.inletCells[0].size() &&
      moved.ports.outletCells[0].size() == ref.ports.outletCells[0].size() &&
      !ref.ports.inletCells[0].empty() && !ref.ports.outletCells[0].empty();
  check(countsEqual, "offset grid: mouth counts equal the origin-(0,0,0) run");
  check(u8Equal(moved.cls, ref.cls) && i32Equal(moved.labeled.compId, ref.labeled.compId) &&
            arrayOfArraysEqual(moved.ports.inletCells, ref.ports.inletCells) &&
            arrayOfArraysEqual(moved.ports.outletCells, ref.ports.outletCells),
        "offset grid: classification and mouths equal the origin-(0,0,0) run cell for cell");

  // The pre-fix frame: plate-local ports read against the offset grid without the shift.
  const cryo::plate::ResolveChannelPortsResult unshifted =
      cryo::plate::resolveChannelPorts(g1, inlet, outlet, zero);
  check(hasCode(unshifted.ports.warnings, "CHANNEL_PORT_UNMATCHED"),
        "offset grid: meshMin = 0 on the offset grid gives CHANNEL_PORT_UNMATCHED");
}

}  // namespace

int main() {
  try {
    const std::vector<std::string> ids = listModuleCaseIds("label");
    check(!ids.empty(), "label: at least one module golden case found");
    for (const std::string& id : ids) runCase(id);
    offsetGridPortsResolve();  // E18 2B.1, spec 2B test 1
  } catch (const std::exception& ex) {
    fail("label_test threw", ex.what());
  }
  return exitCode();
}
