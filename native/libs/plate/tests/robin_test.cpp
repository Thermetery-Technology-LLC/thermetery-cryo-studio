// ============================================================================================
// robin_test.cpp (labels cpu;plate) — E4/P2 buildFloodedRobin classification truth table on a
// tiny synthetic grid. 1:1 transliteration of src/engine/plate/flooded/robin.test.ts: pure
// math, no voxelization — cells are addressed directly by linear index c = i + nx·(j + ny·k)
// on a 2×2×nz grid with dx chosen so the pinned ties are exact in binary floating point.
// Self-contained (no module-golden consumer — the orchestrator wires that at the gate).
// ============================================================================================
#include <cstdint>
#include <string>
#include <vector>

#include "flooded.hpp"
#include "golden.hpp"

namespace cc = cryo::conduction;
namespace cp = cryo::plate;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

constexpr double TSAT = 250;

/// Linear cell index on a 2×2 XY grid.
int64_t cell(int64_t i, int64_t j, int64_t k) { return i + 2 * (j + 2 * k); }

/// One robin entry equals {cell, h, Tf} exactly (the TS toEqual is exact on these doubles).
bool entryEq(const cc::RobinFace& f, int64_t cellIdx, double h, double Tf) {
  return f.cell == cellIdx && f.h == h && f.Tf == Tf;
}

cp::FloodedRobinArgs baseArgs(const std::vector<int64_t>& wetted,
                              const std::vector<double>& hFace) {
  cp::FloodedRobinArgs a;
  a.nx = 2;
  a.ny = 2;
  a.dx = 1;
  a.wetted = &wetted;
  a.kminSolid = 0;
  a.kmaxSolid = 1;
  a.Tsat = TSAT;
  a.hFace = &hFace;
  return a;
}

void floodedZLevelSpansSolidExtent() {
  // Solid layers k = 2..3 at dx = 0.5: bottom 1.0, top 2.0.
  check(cp::floodedZLevel(2, 3, 0.5, 0) == 1.0, "floodedZLevel(level 0) = solid bottom");
  check(cp::floodedZLevel(2, 3, 0.5, 1) == 2.0, "floodedZLevel(level 1) = solid top");
  check(cp::floodedZLevel(2, 3, 0.5, 0.5) == 1.5, "floodedZLevel(level 0.5) = midpoint");
}

void truthTable() {
  // One wetted face per layer: cell (0,0,0) and cell (0,0,1).
  const std::vector<int64_t> wetted = {cell(0, 0, 0), cell(0, 0, 1)};
  const std::vector<double> hFace = {100, 200};

  // level 0 → nothing submerged; vaporH 0 → empty robin set.
  {
    cp::FloodedRobinArgs a = baseArgs(wetted, hFace);
    a.floodLevel = 0;
    a.floodVaporH = 0;
    const std::vector<cc::RobinFace> robin = cp::buildFloodedRobin(a);
    check(robin.empty(), "level 0 + vaporH 0 → empty robin set",
          "size " + std::to_string(robin.size()));
  }

  // level 0 with vaporH > 0 → every face present with h = vaporH at Tsat.
  {
    cp::FloodedRobinArgs a = baseArgs(wetted, hFace);
    a.floodLevel = 0;
    a.floodVaporH = 7;
    const std::vector<cc::RobinFace> robin = cp::buildFloodedRobin(a);
    check(robin.size() == 2 && entryEq(robin[0], wetted[0], 7, TSAT) &&
              entryEq(robin[1], wetted[1], 7, TSAT),
          "level 0 + vaporH 7 → both faces at h = vaporH, Tf = Tsat");
  }

  // level 1 → everything submerged with the per-face h at Tsat.
  {
    cp::FloodedRobinArgs a = baseArgs(wetted, hFace);
    a.floodLevel = 1;
    a.floodVaporH = 7;
    const std::vector<cc::RobinFace> robin = cp::buildFloodedRobin(a);
    check(robin.size() == 2 && entryEq(robin[0], wetted[0], 100, TSAT) &&
              entryEq(robin[1], wetted[1], 200, TSAT),
          "level 1 → per-face h at Tsat");
  }

  // exact zc == zLevel tie → submerged (liquid).
  {
    // zLevel = 0 + 0.25·(2 − 0) = 0.5 exactly; cell k=0 has zc = 0.5 → tie → liquid.
    // Cell k=1 (zc = 1.5) stays above.
    const double zLevel = cp::floodedZLevel(0, 1, 1, 0.25);
    check(zLevel == 0.5, "tie case zLevel is exactly 0.5");
    const std::vector<uint8_t> sub = cp::classifySubmerged(2, 2, 1, wetted, zLevel);
    check(sub.size() == 2 && sub[0] == 1 && sub[1] == 0,
          "tie face classifies submerged; the layer above stays dry");
    cp::FloodedRobinArgs a = baseArgs(wetted, hFace);
    a.floodLevel = 0.25;
    a.floodVaporH = 0;
    const std::vector<cc::RobinFace> robin = cp::buildFloodedRobin(a);
    // Above-level face absent at vaporH 0; the tie face carries its hFace.
    check(robin.size() == 1 && entryEq(robin[0], wetted[0], 100, TSAT),
          "tie → liquid: only the tie face, with its hFace");
  }

  // above-level faces: absent at vaporH 0, present with h = vaporH when > 0.
  {
    // zLevel = 1.0: k=0 (zc 0.5) submerged, k=1 (zc 1.5) above.
    cp::FloodedRobinArgs a = baseArgs(wetted, hFace);
    a.floodLevel = 0.5;
    a.floodVaporH = 0;
    const std::vector<cc::RobinFace> adiabatic = cp::buildFloodedRobin(a);
    check(adiabatic.size() == 1 && entryEq(adiabatic[0], wetted[0], 100, TSAT),
          "above-level face absent at vaporH 0");
    a.floodVaporH = 12.5;
    const std::vector<cc::RobinFace> vapor = cp::buildFloodedRobin(a);
    check(vapor.size() == 2 && entryEq(vapor[0], wetted[0], 100, TSAT) &&
              entryEq(vapor[1], wetted[1], 12.5, TSAT),
          "above-level face present with h = vaporH when > 0");
  }

  // submerged face with hFace == 0 emits NO entry (subcooled-face rule).
  {
    const std::vector<double> hZero = {0, 50};
    cp::FloodedRobinArgs a = baseArgs(wetted, hZero);
    a.floodLevel = 1;
    a.floodVaporH = 40;
    const std::vector<cc::RobinFace> robin = cp::buildFloodedRobin(a);
    check(robin.size() == 1 && entryEq(robin[0], wetted[1], 50, TSAT),
          "submerged hFace == 0 emits no entry (subcooled-face rule)");
  }

  // non-zero kminSolid: the level spans only the solid extent.
  {
    // Solid k = 2..3 at dx = 0.5 → zBottom 1.0, zTop 2.0; level 0.5 → 1.5.
    // Cell k=2: zc = 1.25 → submerged; cell k=3: zc = 1.75 → above.
    const std::vector<int64_t> w = {cell(1, 1, 2), cell(1, 1, 3)};
    const std::vector<double> h = {33, 44};
    cp::FloodedRobinArgs a;
    a.nx = 2;
    a.ny = 2;
    a.dx = 0.5;
    a.wetted = &w;
    a.kminSolid = 2;
    a.kmaxSolid = 3;
    a.floodLevel = 0.5;
    a.floodVaporH = 0;
    a.Tsat = TSAT;
    a.hFace = &h;
    const std::vector<cc::RobinFace> robin = cp::buildFloodedRobin(a);
    check(robin.size() == 1 && entryEq(robin[0], w[0], 33, TSAT),
          "non-zero kminSolid: level spans the solid extent only");
  }
}

}  // namespace

int main() {
  floodedZLevelSpansSolidExtent();
  truthTable();
  return exitCode();
}
