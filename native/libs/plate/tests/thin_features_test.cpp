// ============================================================================================
// thin_features_test (plate::thin_features) — E18 / spec 2C, step 2C.1: the measurement module.
//
// Synthetic meshes built in code (metres, f32 like an imported STL):
//   fin        20 x 20 x 3 mm base with a 0.4 mm fin, x 9.8-10.2 mm, y 0-20 mm, z 3-9 mm, one
//              watertight extruded shell;
//   slot       two 3 mm blocks with a 0.3 mm slot between them (x 9.85-10.15 mm);
//   rotated    the fin rotated 45 degrees about z;
//   box        a plain 20 x 20 x 3 mm box;
//   sheet      a 20 x 20 x 0.4 mm sheet plate;
//   samplePlate the reference sample plate (2 mm floor).
//
// Acceptance test 1 (Fin measured as one group) and test 2 (Gap, rotated fin, plain box,
// determinism) of spec 2C run here in full. Test 3 (Uniform Lost, Unresolved, clean, refusal)
// runs in two halves: the module half (step 2C.1) classifies the same meshes against the Uniform
// voxelizer's own grid, and the integration half (step 2C.2) runs them through
// simprep::preparePlate and reads the warning codes and text off the prepared warnings or the
// refusal (fin: one THIN_FEATURE_LOST naming 0.2 mm at 1 mm, one UNRESOLVED at 0.3 mm, none at
// 0.15 mm; sheet: NO_SOLID_VOXELS beside THIN_FEATURE_LOST; samplePlate: UNRESOLVED at 2 mm, none
// at 1 mm). Also: the cap/Adaptive text, CHECK_SKIPPED, the budget (skip, no partial groups),
// floorToTwoSigFigs (the moved advisor rule), the generic cell-lookup overload, and the
// nearest-hit tie rule under a permuted triangle order (2C.1 review carry-over).
//
// Step 2C.5b: the measurement cache (its key, a different mesh or cell size never served a stale
// entry, warnings byte-identical with and without it on cpu-evap.stl and the 2C.4 thin-fin
// fixture, one measurement per solve-for), the one mm formatter (no exponent form), the saturated
// cap sentence that names no cap, and the cap clause that checks the total cap only.
// ============================================================================================
#include <array>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <tuple>

#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "cryo/plate/stl.hpp"
#include "cryo/plate/thin_features.hpp"
#include "cryo/plate/voxelize.hpp"
#include "golden.hpp"
#include "simulate_prep.hpp"

namespace ct = cryo::testing;
using cryo::plate::ThinFeatureCell;
using cryo::plate::ThinFeatureGroup;
using cryo::plate::ThinFeatureKind;
using cryo::plate::ThinFeatureMeasurement;

namespace {

constexpr double kMm = 1e-3;
using D3 = std::array<double, 3>;

struct Soup {
  std::vector<D3> v;  // 3 per triangle, double until narrowed
  void tri(const D3& a, const D3& b, const D3& c) {
    v.push_back(a);
    v.push_back(b);
    v.push_back(c);
  }
  /// (a, b, c, d) counter-clockwise seen from outside, like sample.cpp's quad().
  void quad(const D3& a, const D3& b, const D3& c, const D3& d) {
    tri(a, b, c);
    tri(a, c, d);
  }
  cryo::TriangleMesh mesh() const {
    cryo::TriangleMesh m;
    for (const D3& p : v)
      for (double x : p) m.positions.push_back(static_cast<float>(x));
    return m;
  }
};

/// Extrude a profile polygon in the (x, z) plane along y in [y0, y1]. `profile` is
/// counter-clockwise in (x right, z up); `caps` are rectangles {x0, z0, x1, z1} that tile the
/// polygon with every corner a profile vertex (no T-junction), so the shell is watertight.
Soup extrudeXZ(const std::vector<std::array<double, 2>>& profile,
               const std::vector<std::array<double, 4>>& caps, double y0, double y1) {
  Soup s;
  for (std::size_t i = 0; i < profile.size(); ++i) {
    const auto& a = profile[i];
    const auto& b = profile[(i + 1) % profile.size()];
    s.quad({a[0], y0, a[1]}, {a[0], y1, a[1]}, {b[0], y1, b[1]}, {b[0], y0, b[1]});
  }
  for (const auto& r : caps) {
    s.quad({r[0], y0, r[1]}, {r[2], y0, r[1]}, {r[2], y0, r[3]}, {r[0], y0, r[3]});
    s.quad({r[0], y1, r[1]}, {r[0], y1, r[3]}, {r[2], y1, r[3]}, {r[2], y1, r[1]});
  }
  return s;
}

/// The 2C fin: 20 x 20 x 3 mm base, fin x 9.8-10.2 mm, y 0-20 mm, z 3-9 mm (watertight).
Soup finSoup() {
  const double a = 9.8 * kMm, b = 10.2 * kMm, w = 20 * kMm, h = 3 * kMm, top = 9 * kMm;
  return extrudeXZ({{0, 0}, {a, 0}, {b, 0}, {w, 0}, {w, h}, {b, h}, {b, top}, {a, top}, {a, h}, {0, h}},
                   {{0, 0, a, h}, {a, 0, b, h}, {b, 0, w, h}, {a, h, b, top}}, 0, w);
}

Soup boxSoup(const D3& lo, const D3& hi) {
  return extrudeXZ({{lo[0], lo[2]}, {hi[0], lo[2]}, {hi[0], hi[2]}, {lo[0], hi[2]}},
                   {{lo[0], lo[2], hi[0], hi[2]}}, lo[1], hi[1]);
}

/// Divergence-theorem volume; positive iff the winding is outward.
double signedVolume(const cryo::TriangleMesh& m) {
  double vol = 0;
  for (std::size_t t = 0; t + 9 <= m.positions.size(); t += 9) {
    const double ax = m.positions[t], ay = m.positions[t + 1], az = m.positions[t + 2];
    const double bx = m.positions[t + 3], by = m.positions[t + 4], bz = m.positions[t + 5];
    const double cx = m.positions[t + 6], cy = m.positions[t + 7], cz = m.positions[t + 8];
    vol += ax * (by * cz - bz * cy) - ay * (bx * cz - bz * cx) + az * (bx * cy - by * cx);
  }
  return vol / 6.0;
}

std::string mm(double m) {
  char buf[64];
  std::snprintf(buf, sizeof buf, "%.9g mm", m * 1e3);
  return buf;
}

std::size_t countKind(const std::vector<ThinFeatureGroup>& g, ThinFeatureKind k) {
  std::size_t n = 0;
  for (const auto& x : g) n += x.kind == k ? 1 : 0;
  return n;
}

/// Every cell h, all solid (or all void): exercises the generic lookup overload.
cryo::plate::ThinFeatureCellLookup uniformCells(double h, bool solid) {
  return [h, solid](const std::array<double, 3>&) -> std::optional<ThinFeatureCell> {
    return ThinFeatureCell{h, solid};
  };
}

/// Triangles whose winding normal is (sign * axis) and whose vertices all sit on that plane.
std::vector<std::size_t> facesOnPlane(const cryo::TriangleMesh& m, int axis, float plane, int sign) {
  std::vector<std::size_t> out;
  for (std::size_t t = 0; t * 9 < m.positions.size(); ++t) {
    const float* p = m.positions.data() + 9 * t;
    if (p[axis] != plane || p[3 + axis] != plane || p[6 + axis] != plane) continue;
    const double e1[3] = {double(p[3]) - p[0], double(p[4]) - p[1], double(p[5]) - p[2]};
    const double e2[3] = {double(p[6]) - p[0], double(p[7]) - p[1], double(p[8]) - p[2]};
    const double n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2],
                         e1[0] * e2[1] - e1[1] * e2[0]};
    if ((n[axis] > 0 ? 1 : -1) == sign) out.push_back(t);
  }
  return out;
}

bool containsAll(const std::vector<std::size_t>& set, const std::vector<std::size_t>& items) {
  for (std::size_t x : items) {
    bool found = false;
    for (std::size_t y : set) found = found || x == y;
    if (!found) return false;
  }
  return !items.empty();
}

// ---- floorToTwoSigFigs: the rule moved from the E14 advisor -----------------------------------
void testFloorToTwoSigFigs() {
  using cryo::plate::floorToTwoSigFigs;
  ct::check(cryo::plate::kMinCellsAcross == 2, "kMinCellsAcross is 2 (D-E18-4)");
  // Bit-exact against the exact-power-of-ten reconstruction (the E14 0.00045 trap).
  ct::check(floorToTwoSigFigs(0.000456) == 45.0 / 1e5, "floor2sf 0.000456 -> 45/1e5 bit-exact");
  ct::check(floorToTwoSigFigs(0.00061) == 61.0 / 1e5, "floor2sf 0.00061 -> 61/1e5 bit-exact");
  ct::check(floorToTwoSigFigs(0.0002 + 1e-9) == 20.0 / 1e5, "floor2sf 0.2 mm + tol -> 0.2 mm");
  ct::check(floorToTwoSigFigs(0.0015) == 15.0 / 1e4, "floor2sf 0.0015 stays 0.0015");
  ct::check(floorToTwoSigFigs(123.0) == 120.0, "floor2sf 123 -> 120");
  ct::check(floorToTwoSigFigs(0.0) == 0.0 && floorToTwoSigFigs(-1.0) == 0.0 &&
                floorToTwoSigFigs(std::nan("")) == 0.0 && floorToTwoSigFigs(INFINITY) == 0.0,
            "floor2sf non-positive / non-finite -> 0");
  for (double v : {0.000999999, 0.0001, 0.00099, 0.0333, 7.77e-5, 0.0004000001})
    ct::check(floorToTwoSigFigs(v) <= v && floorToTwoSigFigs(v) > 0.9 * v,
              "floor2sf never exceeds its input and keeps 2 figures", std::to_string(v));
}

// ---- Acceptance test 1: fin measured as one group --------------------------------------------
void testFinOneGroup() {
  const cryo::TriangleMesh fin = finSoup().mesh();
  const double expectedVol = (20 * 20 * 3 + 0.4 * 6 * 20) * 1e-9;
  ct::check(std::abs(signedVolume(fin) - expectedVol) < 1e-12, "fixture: fin shell is outward-wound",
            std::to_string(signedVolume(fin)));

  const ThinFeatureMeasurement m = cryo::plate::measureThinFeatures(fin);
  ct::check(!m.skipped, "fin: measurement not skipped");
  ct::check(m.triangleCount == fin.positions.size() / 9, "fin: triangle count");
  ct::check(m.triangleTests > 0 && m.triangleTests < cryo::plate::kThinFeatureTriangleTestBudget,
            "fin: triangle tests spent within budget", std::to_string(m.triangleTests));
  ct::check(m.tolerance == 4.0 * double(FLT_EPSILON) * double(20 * kMm) ||
                m.tolerance == 4.0 * double(FLT_EPSILON) * double(static_cast<float>(20 * kMm)),
            "fin: tolerance = 4 FLT_EPSILON x largest |coordinate|");

  // Classify at h = 1 mm against the Uniform voxelizer's own grid.
  const auto vox = cryo::plate::voxelize(fin, 1 * kMm);
  ct::check(vox.ok, "fin: voxelize 1 mm ok");
  const auto groups = cryo::plate::classifyThinFeatures(m, vox.grid);
  ct::check(groups.size() == 1, "test 1: exactly one group at h = 1 mm", std::to_string(groups.size()));
  if (groups.size() != 1) return;
  const ThinFeatureGroup& g = groups[0];
  ct::check(g.kind == ThinFeatureKind::Wall, "test 1: the group is a Wall");
  ct::check(std::abs(g.thickness - 4.0e-4) <= 1e-8, "test 1: minimum t within 1e-8 m of 0.4 mm",
            mm(g.thickness));
  ct::check(g.location[0] >= 9.8 * kMm && g.location[0] <= 10.2 * kMm,
            "test 1: location x within 9.8-10.2 mm", mm(g.location[0]));
  const auto left = facesOnPlane(fin, 0, static_cast<float>(9.8 * kMm), -1);
  const auto right = facesOnPlane(fin, 0, static_cast<float>(10.2 * kMm), +1);
  ct::check(containsAll(g.triangles, left) && containsAll(g.triangles, right),
            "test 1: the group contains both fin side faces",
            std::to_string(left.size()) + "+" + std::to_string(right.size()) + " in " +
                std::to_string(g.triangles.size()));
  ct::check(g.triangles.size() == left.size() + right.size(),
            "test 1: the group holds the fin side faces and nothing else");
  ct::check(g.cellSize == 1 * kMm, "test 1: h reported is the grid's 1 mm");
  ct::check(std::abs(g.area - 2 * 6 * 20 * 1e-6) < 1e-6 * 2.4e-4, "test 1: group area = both fin sides",
            std::to_string(g.area * 1e6) + " mm^2");
  // Module half of test 3: no voxel centre lies in x 9.8-10.2 at 1 mm, so the fin is LOST, and
  // the recommendation is floorToTwoSigFigs((t + tol)/2) = 0.2 mm.
  ct::check(g.lost, "fin @1 mm: Lost (midpoints in void cells)");
  ct::check(g.recommendedCellSize == 20.0 / 1e5, "fin @1 mm: recommendation 0.2 mm",
            mm(g.recommendedCellSize));
  ct::check(g.recommendedCellSize ==
                cryo::plate::floorToTwoSigFigs((g.thickness + m.tolerance) / cryo::plate::kMinCellsAcross),
            "fin @1 mm: recommendation is the shared rule");

  // Generic lookup overload: same grouping; occupancy decides Lost vs Unresolved.
  const auto solid = cryo::plate::classifyThinFeatures(m, uniformCells(1 * kMm, true));
  const auto voids = cryo::plate::classifyThinFeatures(m, uniformCells(1 * kMm, false));
  ct::check(solid.size() == 1 && !solid[0].lost && solid[0].triangles == g.triangles,
            "lookup: all-solid cells -> one Unresolved Wall group, same triangles");
  ct::check(voids.size() == 1 && voids[0].lost, "lookup: all-void cells -> one Lost Wall group");
  // The 2-cell rule's edge: t + tol < 2h fails at h = 0.2 mm exactly (silent), fires just above.
  ct::check(cryo::plate::classifyThinFeatures(m, uniformCells(0.2 * kMm, true)).empty(),
            "rule: t = 2h stays silent through tol");
  ct::check(cryo::plate::classifyThinFeatures(m, uniformCells(0.21 * kMm, true)).size() == 1,
            "rule: t < 2h fires");
  ct::check(cryo::plate::classifyThinFeatures(
                m, [](const std::array<double, 3>&) -> std::optional<ThinFeatureCell> {
                  return std::nullopt;
                }).empty(),
            "lookup: probes outside the grid are ignored");
}

// ---- Module half of test 3: the fin at 0.3 and 0.15 mm voxels -------------------------------
void testFinUniformLevels() {
  const cryo::TriangleMesh fin = finSoup().mesh();
  const ThinFeatureMeasurement m = cryo::plate::measureThinFeatures(fin);
  const auto v03 = cryo::plate::voxelize(fin, 0.3 * kMm);
  ct::check(v03.ok, "fin: voxelize 0.3 mm ok");
  const auto g03 = cryo::plate::classifyThinFeatures(m, v03.grid);
  ct::check(g03.size() == 1 && g03[0].kind == ThinFeatureKind::Wall && !g03[0].lost,
            "fin @0.3 mm: one Unresolved Wall group", std::to_string(g03.size()));
  const auto v015 = cryo::plate::voxelize(fin, 0.15 * kMm);
  ct::check(v015.ok, "fin: voxelize 0.15 mm ok");
  const auto g015 = cryo::plate::classifyThinFeatures(m, v015.grid);
  ct::check(g015.empty(), "fin @0.15 mm: no group", std::to_string(g015.size()));
}

// ---- Acceptance test 2: gap, rotated fin, plain box, determinism ----------------------------
void testGap() {
  Soup s = boxSoup({0, 0, 0}, {9.85 * kMm, 20 * kMm, 3 * kMm});
  const Soup b = boxSoup({10.15 * kMm, 0, 0}, {20 * kMm, 20 * kMm, 3 * kMm});
  s.v.insert(s.v.end(), b.v.begin(), b.v.end());
  const cryo::TriangleMesh slot = s.mesh();
  ct::check(signedVolume(slot) > 0, "fixture: slot blocks are outward-wound");
  const ThinFeatureMeasurement m = cryo::plate::measureThinFeatures(slot);
  const auto vox = cryo::plate::voxelize(slot, 1 * kMm);
  ct::check(vox.ok, "slot: voxelize 1 mm ok");
  const auto groups = cryo::plate::classifyThinFeatures(m, vox.grid);
  ct::check(groups.size() == 1 && groups[0].kind == ThinFeatureKind::Gap,
            "test 2: one Gap group for the 0.3 mm slot", std::to_string(groups.size()));
  if (groups.empty()) return;
  ct::check(std::abs(groups[0].thickness - 3.0e-4) <= 1e-8, "test 2: gap t within 1e-8 m of 0.3 mm",
            mm(groups[0].thickness));
  ct::check(groups[0].location[0] >= 9.85 * kMm && groups[0].location[0] <= 10.15 * kMm,
            "slot: location inside the slot", mm(groups[0].location[0]));
  // Voxel centres at 9.5 / 10.5 mm sit in the blocks, so the 1 mm grid closes the slot: Lost.
  ct::check(groups[0].lost, "slot @1 mm: Lost (midpoints in solid cells)");
}

void testRotatedFin() {
  Soup s = finSoup();
  const double c = std::cos(std::numbers::pi / 4), sn = std::sin(std::numbers::pi / 4);
  for (D3& p : s.v) {
    const double x = p[0] - 10 * kMm, y = p[1] - 10 * kMm;
    p[0] = 20 * kMm + c * x - sn * y;
    p[1] = 20 * kMm + sn * x + c * y;
  }
  const cryo::TriangleMesh rot = s.mesh();
  const ThinFeatureMeasurement m = cryo::plate::measureThinFeatures(rot);
  const auto groups = cryo::plate::classifyThinFeatures(m, uniformCells(1 * kMm, true));
  ct::check(countKind(groups, ThinFeatureKind::Wall) == 1 && groups.size() == 1,
            "test 2: rotated fin gives one Wall group", std::to_string(groups.size()));
  if (groups.empty()) return;
  ct::check(std::abs(groups[0].thickness - 4.0e-4) <= 0.01 * 4.0e-4,
            "test 2: rotated Wall within 1 percent of 0.4 mm", mm(groups[0].thickness));
  // Also against a real Uniform grid of the rotated mesh (the fin crosses voxel centres
  // diagonally, so only the group count is asserted).
  const auto vox = cryo::plate::voxelize(rot, 1 * kMm);
  ct::check(vox.ok, "rotated: voxelize 1 mm ok");
  const auto onGrid = cryo::plate::classifyThinFeatures(m, vox.grid);
  ct::check(onGrid.size() == 1 && onGrid[0].kind == ThinFeatureKind::Wall,
            "rotated @1 mm grid: one Wall group", std::to_string(onGrid.size()));
}

void testPlainBox() {
  const cryo::TriangleMesh box = cryo::plate::makeBoxMesh({0, 0, 0}, {20 * kMm, 20 * kMm, 3 * kMm});
  const ThinFeatureMeasurement m = cryo::plate::measureThinFeatures(box);
  ct::check(!m.skipped && !m.probes.empty(), "box: wall probes measured");
  const auto vox = cryo::plate::voxelize(box, 1 * kMm);
  ct::check(vox.ok, "box: voxelize 1 mm ok");
  ct::check(cryo::plate::classifyThinFeatures(m, vox.grid).empty(), "test 2: zero groups for the box");
  ct::check(cryo::plate::classifyThinFeatures(m, uniformCells(1 * kMm, true)).empty(),
            "test 2: zero groups for the box (lookup)");
  bool thicknessOk = true;
  for (const auto& p : m.probes)
    thicknessOk = thicknessOk && p.kind == ThinFeatureKind::Wall &&
                  (std::abs(p.thickness - 3 * kMm) < 1e-9 || std::abs(p.thickness - 20 * kMm) < 1e-9);
  ct::check(thicknessOk, "box: every probe is a 3 mm or 20 mm wall, no gap probe");
}

void testDeterminism() {
  const cryo::TriangleMesh fin = finSoup().mesh();
  const ThinFeatureMeasurement a = cryo::plate::measureThinFeatures(fin);
  const ThinFeatureMeasurement b = cryo::plate::measureThinFeatures(fin);
  ct::check(!a.probes.empty() && a.probes == b.probes, "test 2: the two probe vectors compare equal");
  ct::check(a.triangleTests == b.triangleTests && a.adjacency == b.adjacency &&
                a.adjacencyOffset == b.adjacencyOffset && a.triangleArea == b.triangleArea &&
                a.tolerance == b.tolerance,
            "determinism: whole measurement repeats");
  for (std::size_t i = 1; i < a.probes.size(); ++i)
    if (a.probes[i - 1].source > a.probes[i].source) {
      ct::fail("determinism: probes ascend by source", std::to_string(i));
      break;
    }
}

// ---- Module half of test 3: sheet plate and samplePlate --------------------------------------
void testSheetPlate() {
  const cryo::TriangleMesh sheet =
      cryo::plate::makeBoxMesh({0, 0, 0}, {20 * kMm, 20 * kMm, 0.4 * kMm});
  const auto vox = cryo::plate::voxelize(sheet, 1 * kMm);
  ct::check(vox.ok && vox.solidCount == 0, "sheet @1 mm: voxelizes to no solid voxel",
            std::to_string(vox.solidCount));
  const auto groups =
      cryo::plate::classifyThinFeatures(cryo::plate::measureThinFeatures(sheet), vox.grid);
  ct::check(groups.size() == 1 && groups[0].kind == ThinFeatureKind::Wall && groups[0].lost,
            "sheet @1 mm: one Lost Wall group", std::to_string(groups.size()));
  if (!groups.empty())
    ct::check(groups[0].recommendedCellSize == 20.0 / 1e5, "sheet: recommendation 0.2 mm",
              mm(groups[0].recommendedCellSize));
}

void testSamplePlate() {
  const cryo::TriangleMesh plate = cryo::plate::generateSamplePlate();
  const ThinFeatureMeasurement m = cryo::plate::measureThinFeatures(plate);
  ct::check(!m.skipped, "samplePlate: measured");
  const auto v2 = cryo::plate::voxelize(plate, 2 * kMm);
  ct::check(v2.ok, "samplePlate: voxelize 2 mm ok");
  const auto g2 = cryo::plate::classifyThinFeatures(m, v2.grid);
  bool allUnresolved = !g2.empty();
  for (const auto& g : g2) allUnresolved = allUnresolved && !g.lost;
  ct::check(allUnresolved, "samplePlate @2 mm: Unresolved groups, none Lost",
            std::to_string(g2.size()));
  if (!g2.empty())
    ct::check(std::abs(g2[0].thickness - 2 * kMm) < 1e-8 && g2[0].kind == ThinFeatureKind::Wall,
              "samplePlate @2 mm: thinnest is the 2 mm wall", mm(g2[0].thickness));
  const auto v1 = cryo::plate::voxelize(plate, 1 * kMm);
  ct::check(v1.ok, "samplePlate: voxelize 1 mm ok");
  const auto g1 = cryo::plate::classifyThinFeatures(m, v1.grid);
  ct::check(g1.empty(), "samplePlate @1 mm: the 2 mm floor stays silent", std::to_string(g1.size()));
}

// ---- Budget: skip, never partial -------------------------------------------------------------
void testBudget() {
  const cryo::TriangleMesh fin = finSoup().mesh();
  const ThinFeatureMeasurement full = cryo::plate::measureThinFeatures(fin);
  const ThinFeatureMeasurement cut = cryo::plate::measureThinFeatures(fin, full.triangleTests / 2);
  ct::check(cut.skipped, "budget: half the needed tests -> skipped");
  ct::check(cut.probes.empty(), "budget: no partial probes");
  ct::check(cut.triangleTests == full.triangleTests / 2, "budget: stops exactly at the budget");
  ct::check(cryo::plate::classifyThinFeatures(cut, uniformCells(1 * kMm, false)).empty(),
            "budget: a skipped measurement classifies to no group");
  const ThinFeatureMeasurement exact = cryo::plate::measureThinFeatures(fin, full.triangleTests);
  ct::check(!exact.skipped && exact.probes == full.probes, "budget: exactly enough tests completes");
}

void testDegenerate() {
  const ThinFeatureMeasurement empty = cryo::plate::measureThinFeatures(cryo::TriangleMesh{});
  ct::check(!empty.skipped && empty.probes.empty() && empty.triangleCount == 0,
            "empty mesh: nothing measured, not skipped");
  cryo::TriangleMesh bad;
  bad.positions = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, NAN, 0, 0, 1, 1, 1};
  const ThinFeatureMeasurement m = cryo::plate::measureThinFeatures(bad);
  ct::check(m.probes.empty() && m.triangleCount == 2, "degenerate / NaN triangles: no probe");
}

// ---- Tie rule: the chosen hit does not depend on triangle order or BVH layout -----------------
// A 12 x 12 x 0.4 mm slab whose bottom face is tiled in 3 mm squares split along the anti-diagonal
// and whose top face is tiled in 1 mm squares split along the diagonal. Every bottom centroid,
// (x0 + 1, y0 + 1) or (x0 + 2, y0 + 2) mm, lands on a VERTEX of the top tiling (six triangles meet
// there), and the top centroids at (x0 + 2/3, y0 + 1/3) and (x0 + 1/3, y0 + 2/3) mm with a sum of
// coordinates divisible by 3 land on a bottom anti-diagonal EDGE: the barycentric slack makes the
// ray hit every triangle at the shared point, at distances equal to rounding, and the tie rule
// picks the smallest index. The second measurement moves the faces into another order (sides, then
// top, then bottom) while keeping each face's own triangle order, so every tie set keeps its
// relative index order and the rule must pick the same triangle; but bottom and top triangles
// whose bounding-box midpoints tie now sort the other way, so the BVH leaves differ.
void testTieRulePermutation() {
  const double L = 12 * kMm, t = 0.4 * kMm;
  Soup bottom, top, sides;
  for (int i = 0; i < 4; ++i)
    for (int j = 0; j < 4; ++j) {
      const double x0 = 3 * i * kMm, y0 = 3 * j * kMm, x1 = x0 + 3 * kMm, y1 = y0 + 3 * kMm;
      bottom.tri({x0, y0, 0}, {x0, y1, 0}, {x1, y0, 0});  // -z
      bottom.tri({x1, y0, 0}, {x0, y1, 0}, {x1, y1, 0});
    }
  for (int i = 0; i < 12; ++i)
    for (int j = 0; j < 12; ++j) {
      const double x0 = i * kMm, y0 = j * kMm, x1 = x0 + kMm, y1 = y0 + kMm;
      top.tri({x0, y0, t}, {x1, y0, t}, {x1, y1, t});  // +z
      top.tri({x0, y0, t}, {x1, y1, t}, {x0, y1, t});
    }
  sides.quad({0, 0, 0}, {L, 0, 0}, {L, 0, t}, {0, 0, t});  // -y
  sides.quad({L, L, 0}, {0, L, 0}, {0, L, t}, {L, L, t});  // +y
  sides.quad({0, L, 0}, {0, 0, 0}, {0, 0, t}, {0, L, t});  // -x
  sides.quad({L, 0, 0}, {L, L, 0}, {L, L, t}, {L, 0, t});  // +x

  Soup a;  // bottom, top, sides
  for (const Soup* f : {&bottom, &top, &sides}) a.v.insert(a.v.end(), f->v.begin(), f->v.end());
  Soup b;  // sides, top, bottom: each face keeps its own order
  for (const Soup* f : {&sides, &top, &bottom}) b.v.insert(b.v.end(), f->v.begin(), f->v.end());
  const std::size_t nb = bottom.v.size() / 3, nt = top.v.size() / 3, ns = sides.v.size() / 3;
  // origOf[index in b] = index in a.
  std::vector<std::size_t> origOf;
  for (std::size_t k = 0; k < ns; ++k) origOf.push_back(nb + nt + k);
  for (std::size_t k = 0; k < nt; ++k) origOf.push_back(nb + k);
  for (std::size_t k = 0; k < nb; ++k) origOf.push_back(k);

  const cryo::TriangleMesh ma = a.mesh(), mb = b.mesh();
  ct::check(signedVolume(ma) > 0, "tie fixture: slab is outward-wound", std::to_string(signedVolume(ma)));
  const ThinFeatureMeasurement A = cryo::plate::measureThinFeatures(ma);
  const ThinFeatureMeasurement B = cryo::plate::measureThinFeatures(mb);
  ct::check(!A.skipped && !B.skipped, "tie: both measured");

  // Every bottom and top triangle sends one wall probe across the slab; count the ones whose
  // hit point sits on a shared vertex or edge of the opposite tiling (the tie cases).
  std::size_t onVertex = 0, onEdge = 0, across = 0;
  for (const auto& p : A.probes) {
    if (p.source >= nb + nt || p.kind != ThinFeatureKind::Wall) continue;
    ++across;
    const double x = p.midpoint[0] / kMm, y = p.midpoint[1] / kMm;
    if (p.source < nb) {
      onVertex += std::abs(x - std::round(x)) < 1e-6 && std::abs(y - std::round(y)) < 1e-6;
    } else {
      const double sum = x - 3 * std::floor(x / 3) + y - 3 * std::floor(y / 3);
      onEdge += std::abs(sum - 3) < 1e-6;
    }
  }
  ct::check(across == nb + nt, "tie: every face triangle probes across the slab", std::to_string(across));
  ct::check(onVertex == nb, "tie: every bottom probe hits a shared top vertex", std::to_string(onVertex));
  // 96 of the 288 top centroids have a coordinate sum of 3 within their 3 mm bottom square.
  ct::check(onEdge == 96, "tie: 96 top probes hit a shared bottom edge", std::to_string(onEdge));

  // Map B back to A's indices and order, then require identical measurements.
  std::vector<cryo::plate::ThinFeatureProbe> mapped = B.probes;
  for (auto& p : mapped) {
    p.source = origOf[p.source];
    p.hit = origOf[p.hit];
  }
  std::stable_sort(mapped.begin(), mapped.end(), [](const auto& x, const auto& y) {
    return std::tie(x.source, x.kind) < std::tie(y.source, y.kind);
  });
  ct::check(!A.probes.empty() && mapped == A.probes,
            "tie: permuted triangle order gives the same probes (hits mapped back)",
            std::to_string(A.probes.size()) + " vs " + std::to_string(mapped.size()));
  std::size_t firstDiff = A.probes.size();
  for (std::size_t i = 0; i < std::min(A.probes.size(), mapped.size()); ++i)
    if (!(A.probes[i] == mapped[i])) {
      firstDiff = i;
      break;
    }
  if (firstDiff < A.probes.size() && firstDiff < mapped.size())
    ct::fail("tie: first differing probe",
             "source " + std::to_string(A.probes[firstDiff].source) + " hit " +
                 std::to_string(A.probes[firstDiff].hit) + " vs " + std::to_string(mapped[firstDiff].hit));
  ct::check(A.tolerance == B.tolerance, "tie: same tolerance");
  bool areas = A.triangleArea.size() == B.triangleArea.size();
  for (std::size_t k = 0; areas && k < B.triangleArea.size(); ++k)
    areas = B.triangleArea[k] == A.triangleArea[origOf[k]];
  ct::check(areas, "tie: same triangle areas under the permutation");
  // The layouts really differ: the traversal spends a different number of triangle tests.
  ct::check(A.triangleTests != B.triangleTests, "tie: the permuted mesh builds a different BVH",
            std::to_string(A.triangleTests) + " vs " + std::to_string(B.triangleTests));
  // And the grouping agrees once mapped back: one Lost wall (the 0.4 mm slab at 1 mm voxels,
  // every triangle of both faces) with the same minimum thickness. Its `location` is not compared:
  // among probes of equal thickness classifyThinFeatures names the one with the smallest SOURCE
  // index, which is a property of the triangle order by contract, not of the hit choice.
  const auto ga = cryo::plate::classifyThinFeatures(A, uniformCells(1 * kMm, false));
  auto gb = cryo::plate::classifyThinFeatures(B, uniformCells(1 * kMm, false));
  for (auto& g : gb) {
    for (auto& tri : g.triangles) tri = origOf[tri];
    std::sort(g.triangles.begin(), g.triangles.end());
  }
  ct::check(ga.size() == 1 && gb.size() == 1 && ga[0].triangles == gb[0].triangles &&
                ga[0].thickness == gb[0].thickness,
            "tie: same group under the permutation", std::to_string(ga.size()) + "/" + std::to_string(gb.size()));
}

// ---- Acceptance test 3 (integration half): simprep::preparePlate ----------------------------
cryo::PlateSimInput plateInput(cryo::TriangleMesh mesh, double dx) {
  cryo::PlateSimInput in;
  in.mesh = std::move(mesh);
  in.voxelSize = dx;
  in.material = cryo::PlateMaterial{"Copper", 390.0};
  in.hCoolant = 5000.0;
  in.Tcoolant = 300.0;
  in.wettedMode = cryo::WettedMode::AllExceptBase;
  return in;
}

struct Prepared {
  bool refused{false};
  std::vector<cryo::SimWarning> warnings;
};

Prepared prepare(const cryo::PlateSimInput& in) {
  cryo::plate::simprep::PreparedPlate p =
      cryo::plate::simprep::preparePlate(in, std::nullopt, [](double, const std::string&) {});
  Prepared out;
  out.refused = p.refusal.has_value();
  out.warnings = out.refused ? p.refusal->warnings : p.warnings;
  return out;
}

std::vector<const cryo::SimWarning*> withCode(const Prepared& p, const std::string& code) {
  std::vector<const cryo::SimWarning*> out;
  for (const auto& w : p.warnings)
    if (w.code == code) out.push_back(&w);
  return out;
}

std::size_t thinCount(const Prepared& p) {
  std::size_t n = 0;
  for (const auto& w : p.warnings) n += w.code.rfind("THIN_FEATURE_", 0) == 0 ? 1 : 0;
  return n;
}

bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

std::string codes(const Prepared& p) {
  std::string s;
  for (const auto& w : p.warnings) s += w.code + " ";
  return s;
}

void testUniformPreparePlate() {
  using cryo::plate::kThinFeatureLostCode;
  using cryo::plate::kThinFeatureUnresolvedCode;
  const cryo::TriangleMesh fin = finSoup().mesh();

  // 1 mm: one THIN_FEATURE_LOST naming the 0.4 mm wall near x = 10 mm and 0.2 mm.
  const Prepared p1 = prepare(plateInput(fin, 1 * kMm));
  ct::check(!p1.refused, "test 3: fin @1 mm prepares (no refusal)", codes(p1));
  const auto lost1 = withCode(p1, kThinFeatureLostCode);
  ct::check(lost1.size() == 1 && thinCount(p1) == 1, "test 3: fin @1 mm gives exactly one THIN_FEATURE_LOST",
            codes(p1));
  if (lost1.size() == 1) {
    const cryo::SimWarning& w = *lost1[0];
    ct::check(w.severity == cryo::WarningSeverity::Warning, "test 3: THIN_FEATURE_LOST is a Warning");
    ct::check(has(w.message, "0.2 mm"), "test 3: the LOST message names 0.2 mm", w.message);
    ct::check(has(w.message, "0.4 mm wall"), "test 3: the LOST message names the 0.4 mm wall", w.message);
    ct::check(has(w.message, "at (10, "), "test 3: the LOST message locates the fin at x = 10 mm", w.message);
    ct::check(has(w.message, "voxel size of 1 mm"), "test 3: the LOST message names the 1 mm voxel", w.message);
    ct::check(!has(w.message, "cap") && !has(w.message, "other thin"),
              "test 3: no cap text and no other group at 1 mm", w.message);
    std::printf("fin @1 mm: %s\n", w.message.c_str());
  }

  // 0.3 mm: one THIN_FEATURE_UNRESOLVED.
  const Prepared p03 = prepare(plateInput(fin, 0.3 * kMm));
  const auto unres = withCode(p03, kThinFeatureUnresolvedCode);
  ct::check(!p03.refused && unres.size() == 1 && thinCount(p03) == 1,
            "test 3: fin @0.3 mm gives exactly one THIN_FEATURE_UNRESOLVED", codes(p03));
  if (unres.size() == 1) {
    ct::check(unres[0]->severity == cryo::WarningSeverity::Warning, "test 3: UNRESOLVED is a Warning");
    ct::check(has(unres[0]->message, "0.2 mm") && has(unres[0]->message, "0.3 mm"),
              "test 3: the UNRESOLVED message names 0.3 mm voxels and 0.2 mm", unres[0]->message);
    std::printf("fin @0.3 mm: %s\n", unres[0]->message.c_str());
  }

  // 0.15 mm: none.
  const Prepared p015 = prepare(plateInput(fin, 0.15 * kMm));
  ct::check(!p015.refused && thinCount(p015) == 0, "test 3: fin @0.15 mm gives no THIN_FEATURE warning",
            codes(p015));

  // Sheet: the refusal holds NO_SOLID_VOXELS and THIN_FEATURE_LOST.
  const Prepared sheet =
      prepare(plateInput(cryo::plate::makeBoxMesh({0, 0, 0}, {20 * kMm, 20 * kMm, 0.4 * kMm}), 1 * kMm));
  const auto sheetLost = withCode(sheet, kThinFeatureLostCode);
  ct::check(sheet.refused && withCode(sheet, "NO_SOLID_VOXELS").size() == 1 && sheetLost.size() == 1,
            "test 3: sheet @1 mm refuses with NO_SOLID_VOXELS and THIN_FEATURE_LOST", codes(sheet));
  if (sheetLost.size() == 1) {
    ct::check(has(sheetLost[0]->message, "0.4 mm wall") && has(sheetLost[0]->message, "0.2 mm"),
              "test 3: the sheet refusal names the thickness and a voxel size", sheetLost[0]->message);
    std::printf("sheet @1 mm: %s\n", sheetLost[0]->message.c_str());
  }
  // The thin warning sits before the refusal's own code (measured before the guard).
  if (sheet.warnings.size() >= 2)
    ct::check(sheet.warnings.back().code == "NO_SOLID_VOXELS", "test 3: NO_SOLID_VOXELS stays the last entry",
              codes(sheet));

  // samplePlate: UNRESOLVED at 2 mm, none at 1 mm.
  const cryo::TriangleMesh sample = cryo::plate::generateSamplePlate();
  const Prepared s2 = prepare(plateInput(sample, 2 * kMm));
  ct::check(withCode(s2, kThinFeatureUnresolvedCode).size() == 1 && withCode(s2, kThinFeatureLostCode).empty(),
            "test 3: samplePlate @2 mm gives THIN_FEATURE_UNRESOLVED and no LOST", codes(s2));
  for (const auto* w : withCode(s2, kThinFeatureUnresolvedCode))
    std::printf("samplePlate @2 mm: %s\n", w->message.c_str());
  const Prepared s1 = prepare(plateInput(sample, 1 * kMm));
  ct::check(thinCount(s1) == 0, "test 3: samplePlate @1 mm gives no THIN_FEATURE warning", codes(s1));

  // Determinism: the same input prepares to the same warnings, text included.
  const Prepared again = prepare(plateInput(fin, 1 * kMm));
  bool same = again.warnings.size() == p1.warnings.size();
  for (std::size_t i = 0; same && i < again.warnings.size(); ++i)
    same = again.warnings[i].code == p1.warnings[i].code && again.warnings[i].message == p1.warnings[i].message &&
           again.warnings[i].severity == p1.warnings[i].severity;
  ct::check(same, "test 3: a rerun gives the same warnings, text included");
}

// The cap clause and the Adaptive offer of the Uniform text, and CHECK_SKIPPED.
void testUniformWarningText() {
  using cryo::plate::uniformThinFeatureWarnings;
  const cryo::TriangleMesh fin = finSoup().mesh();
  const ThinFeatureMeasurement m = cryo::plate::measureThinFeatures(fin);

  // A 5000-cell cap admits the 1 mm grid but not the 0.2 mm one: the line says so and, with no
  // TEC, IHS pool or source body in the composition, offers Adaptive.
  cryo::PlateSimInput capped = plateInput(fin, 1 * kMm);
  capped.maxTotalCells = 5000;
  const Prepared pc = prepare(capped);
  const auto lostCapped = withCode(pc, cryo::plate::kThinFeatureLostCode);
  ct::check(!pc.refused && lostCapped.size() == 1, "cap: fin @1 mm under a 5000-cell cap still warns", codes(pc));
  if (lostCapped.size() == 1) {
    const std::string& msg = lostCapped[0]->message;
    ct::check(has(msg, "total cell cap of 5000"), "cap: the line names the total cell cap", msg);
    ct::check(has(msg, "Adaptive meshing with a minimum cell size of 0.2 mm refines only near the feature"),
              "cap: the line offers Adaptive", msg);
    ct::check(!has(msg, "within the cap"), "cap: the Adaptive offer promises nothing about the cap", msg);
    ct::check(has(msg, "needs 450000 grid cells, over"), "cap: an unsaturated estimate prints its count", msg);
    std::printf("fin @1 mm, cap 5000: %s\n", msg.c_str());
  }
  // A TEC source makes adaptivePlateCapabilityIssue non-null: no Adaptive offer.
  cryo::PlateSimInput tec = capped;
  cryo::HeatSourceRect rect;
  rect.x = 1 * kMm;
  rect.y = 1 * kMm;
  rect.w = 5 * kMm;
  rect.d = 5 * kMm;
  rect.power = 10;
  rect.tec = cryo::TecStageSpec{};
  tec.load.sources.push_back(rect);
  const auto vox = cryo::plate::voxelize(fin, 1 * kMm);
  const auto tecWarnings = uniformThinFeatureWarnings(tec, m, cryo::plate::classifyThinFeatures(m, vox.grid));
  ct::check(tecWarnings.size() == 1 && has(tecWarnings[0].message, "total cell cap of 5000") &&
                !has(tecWarnings[0].message, "Adaptive"),
            "cap: an Adaptive-unsupported composition gets no Adaptive offer",
            tecWarnings.empty() ? "" : tecWarnings[0].message);
  // A recommendation fine enough to saturate voxelGridEstimate (a 0.02 mm gap across a
  // 100 x 100 x 5 mm plate wants 0.01 mm cells: 5e10 in all, past MAX_STRUCTURAL_CELLS) while the
  // 1 mm grid stays under the solid-cell cap: the line never prints the sentinel.
  {
    const double L = 100 * kMm, H = 5 * kMm, g0 = 49.99 * kMm, g1 = 50.01 * kMm;
    Soup gs = boxSoup({0, 0, 0}, {g0, L, H});
    const Soup upper = boxSoup({g1, 0, 0}, {L, L, H});
    gs.v.insert(gs.v.end(), upper.v.begin(), upper.v.end());
    const cryo::TriangleMesh gapMesh = gs.mesh();
    const ThinFeatureMeasurement mg = cryo::plate::measureThinFeatures(gapMesh);
    const auto gapVox = cryo::plate::voxelize(gapMesh, 1 * kMm);
    ct::check(gapVox.ok, "saturate: the 1 mm grid voxelizes");
    const auto gapWarnings = uniformThinFeatureWarnings(plateInput(gapMesh, 1 * kMm), mg,
                                                        cryo::plate::classifyThinFeatures(mg, gapVox.grid));
    const cryo::plate::VoxelGridEstimate sat = cryo::plate::voxelGridEstimate({L, L, H}, 0.01 * kMm);
    ct::check(sat.total > cryo::plate::MAX_STRUCTURAL_CELLS, "saturate: the test's estimate does saturate");
    ct::check(gapWarnings.size() == 1, "saturate: a 0.02 mm gap in a 100 mm plate warns once at 1 mm");
    for (const cryo::SimWarning& w : gapWarnings) {
      ct::check(has(w.message, "0.01 mm"), "saturate: the line recommends 0.01 mm", w.message);
      ct::check(has(w.message, "more grid cells than the solver supports"),
                "saturate: the line says the grid is past what the solver supports", w.message);
      ct::check(!has(w.message, "2147483648") && !has(w.message, "2147483647"),
                "saturate: the sentinel never appears in the text", w.message);
      // 2C.5b ([F] ruling 18): past the structural limit is past every cap, so the sentence
      // names no cap; the Adaptive offer still follows it.
      ct::check(has(w.message, "That voxel size needs more grid cells than the solver supports. Adaptive meshing"),
                "saturate: the sentence ends at the solver limit and names no cap", w.message);
      ct::check(!has(w.message, "total cell cap"), "saturate: no redundant cap clause", w.message);
      std::printf("gap 0.02 mm in a 100 mm plate @1 mm: %s\n", w.message.c_str());
    }
  }
  // E19 no-cap: with no key there is no default cap. A 0.2 mm gap across a 100 x 100 x 5 mm plate
  // wants 0.1 mm cells, 50,000,000 in all: past the removed 10,000,000 default and under the
  // structural limit, so the line names no cap and no limit.
  {
    const double L = 100 * kMm, H = 5 * kMm, g0 = 49.9 * kMm, g1 = 50.1 * kMm;
    Soup gs = boxSoup({0, 0, 0}, {g0, L, H});
    const Soup upper = boxSoup({g1, 0, 0}, {L, L, H});
    gs.v.insert(gs.v.end(), upper.v.begin(), upper.v.end());
    const cryo::TriangleMesh gapMesh = gs.mesh();
    const ThinFeatureMeasurement mg = cryo::plate::measureThinFeatures(gapMesh);
    const auto gapVox = cryo::plate::voxelize(gapMesh, 1 * kMm);
    ct::check(gapVox.ok, "no cap: the 1 mm grid voxelizes");
    const auto gapWarnings = uniformThinFeatureWarnings(plateInput(gapMesh, 1 * kMm), mg,
                                                        cryo::plate::classifyThinFeatures(mg, gapVox.grid));
    const cryo::plate::VoxelGridEstimate est = cryo::plate::voxelGridEstimate({L, L, H}, 0.1 * kMm);
    ct::check(est.total > 10'000'000 && est.total <= cryo::plate::MAX_STRUCTURAL_CELLS,
              "no cap: the 0.1 mm grid is past 10M cells and under the structural limit",
              std::to_string(est.total));
    ct::check(gapWarnings.size() == 1, "no cap: a 0.2 mm gap in a 100 mm plate warns once at 1 mm");
    for (const cryo::SimWarning& w : gapWarnings) {
      ct::check(has(w.message, "0.1 mm"), "no cap: the line recommends 0.1 mm", w.message);
      ct::check(!has(w.message, "cap") && !has(w.message, "grid cells"),
                "no cap: with no key the line names no cap and no cell count", w.message);
    }
  }
  // The default cap admits the 0.2 mm grid: no cap clause.
  const auto plain = uniformThinFeatureWarnings(plateInput(fin, 1 * kMm), m,
                                                cryo::plate::classifyThinFeatures(m, vox.grid));
  ct::check(plain.size() == 1 && !has(plain[0].message, "cap"), "cap: none under the default cap");

  // Two thin features: the thinnest is named and the other counted.
  Soup s = finSoup();
  const Soup second = extrudeXZ({{14 * kMm, 3 * kMm}, {14.6 * kMm, 3 * kMm}, {14.6 * kMm, 9 * kMm}, {14 * kMm, 9 * kMm}},
                                {{14 * kMm, 3 * kMm, 14.6 * kMm, 9 * kMm}}, 0, 20 * kMm);
  s.v.insert(s.v.end(), second.v.begin(), second.v.end());
  const cryo::TriangleMesh two = s.mesh();
  const ThinFeatureMeasurement m2 = cryo::plate::measureThinFeatures(two);
  const auto twoWarnings =
      uniformThinFeatureWarnings(plateInput(two, 1 * kMm), m2, cryo::plate::classifyThinFeatures(m2, uniformCells(1 * kMm, false)));
  ct::check(twoWarnings.size() == 1 && has(twoWarnings[0].message, "0.4 mm wall") &&
                has(twoWarnings[0].message, "1 other thin feature is also lost"),
            "text: the thinnest group is named and the other counted",
            twoWarnings.empty() ? "" : twoWarnings[0].message);

  // Budget spent: CHECK_SKIPPED (Info) only, no partial groups.
  const ThinFeatureMeasurement cut = cryo::plate::measureThinFeatures(fin, 100);
  const auto skipped = uniformThinFeatureWarnings(plateInput(fin, 1 * kMm), cut,
                                                  cryo::plate::classifyThinFeatures(cut, vox.grid));
  ct::check(skipped.size() == 1 && skipped[0].code == cryo::plate::kThinFeatureCheckSkippedCode &&
                skipped[0].severity == cryo::WarningSeverity::Info && has(skipped[0].message, "100 "),
            "skip: one THIN_FEATURE_CHECK_SKIPPED Info, nothing else",
            skipped.empty() ? "" : skipped[0].message);
  // Nothing thin: no warning.
  const cryo::TriangleMesh box = cryo::plate::makeBoxMesh({0, 0, 0}, {20 * kMm, 20 * kMm, 3 * kMm});
  const ThinFeatureMeasurement mb = cryo::plate::measureThinFeatures(box);
  ct::check(uniformThinFeatureWarnings(plateInput(box, 1 * kMm), mb,
                                       cryo::plate::classifyThinFeatures(mb, cryo::plate::voxelize(box, 1 * kMm).grid))
                .empty(),
            "text: a clean box gives no warning");
}

// ---- Step 2C.5b: the cache, the one formatter, the cap clause -----------------------------------
namespace dt = cryo::plate::detail;
using cryo::plate::ThinFeatureMeasurementCache;

std::vector<std::uint8_t> readBytes(const std::filesystem::path& p) {
  std::ifstream f(p, std::ios::binary);
  ct::check(static_cast<bool>(f), "2C.5b: the mesh file opens", p.string());
  return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

/// cpu-evap.stl as the coupled rig and 2C.5's false-alarm count read it: mm to m, rotated for load
/// face -y, body 0 hidden (coupled_test.cpp loadRigMesh).
cryo::TriangleMesh cpuEvapMesh() {
  const cryo::TriangleMesh raw = cryo::plate::scaleMesh(
      cryo::plate::parseSTL(readBytes(ct::validationRoot() / "meshes" / "cpu-evap.stl")), 0.001);
  const cryo::TriangleMesh rotated = cryo::plate::rotateMesh90(raw, cryo::plate::RotAxis::X, 1);
  const std::vector<cryo::TriangleMesh> comps = cryo::plate::splitComponents(rotated);
  cryo::TriangleMesh merged;
  for (std::size_t i = 1; i < comps.size(); ++i)
    merged.positions.insert(merged.positions.end(), comps[i].positions.begin(), comps[i].positions.end());
  return merged;
}

/// The 2C.4 fixture in its own frame (its design saves load face -z and no centring), mm to m.
cryo::TriangleMesh thinFinFixtureMesh() {
  return cryo::plate::scaleMesh(
      cryo::plate::parseSTL(readBytes(ct::nativeFixturesRoot() / "plate-2c-thin-fin.stl")), 0.001);
}

Prepared prepareWith(const cryo::PlateSimInput& in, ThinFeatureMeasurementCache& cache) {
  cryo::plate::simprep::PreparedPlate p =
      cryo::plate::simprep::preparePlate(in, std::nullopt, [](double, const std::string&) {}, &cache);
  Prepared out;
  out.refused = p.refusal.has_value();
  out.warnings = out.refused ? p.refusal->warnings : p.warnings;
  return out;
}

/// Same entries in the same order, code, severity and text byte for byte.
bool sameWarnings(const std::vector<cryo::SimWarning>& a, const std::vector<cryo::SimWarning>& b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i)
    if (a[i].code != b[i].code || a[i].severity != b[i].severity || a[i].message != b[i].message) return false;
  return true;
}

std::size_t thinEntries(const std::vector<cryo::SimWarning>& w) {
  std::size_t n = 0;
  for (const auto& x : w) n += x.code.rfind("THIN_FEATURE_", 0) == 0 ? 1 : 0;
  return n;
}

std::uint64_t measured() { return dt::thinFeatureMeasurementCount(); }

/// Bit identity of two fields (void cells hold NaN, which == never matches).
template <class T>
bool sameBits(const std::vector<T>& a, const std::vector<T>& b) {
  return a.size() == b.size() && (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(T)) == 0);
}

// (c) One formatter, never an exponent. Values where %g prints fixed notation keep its bytes, so no
// existing message changes; the others print the same rounded digits in fixed notation.
void testMmText() {
  using cryo::plate::thinFeatureMmText;
  struct Case {
    double metres;
    int sig;
    std::string want;
  };
  const Case cases[] = {
      {0.4e-3, 3, "0.4"},
      {13.3333e-3, 4, "13.33"},
      {10e-3, 4, "10"},
      {0.0, 4, "0"},
      {-0.0, 4, "0"},
      {0.9994, 3, "999"},
      {0.0999999, 3, "100"},
      {1e-7, 3, "0.0001"},                                             // X = -4: %g's own fixed form
      {1.2e-9, 4, "0.0000012"},                                        // %g: 1.2e-06
      {-3.456789e-8, 4, "-0.00003457"},                                // %g: -3.457e-05
      {2.7105054e-20, 4, "0." + std::string(16, '0') + "2711"},        // %g: 2.711e-17
      {12.3456, 4, "12350"},                                           // %g: 1.235e+04
      {1.0, 3, "1000"},                                                // %g: 1e+03
      {0.9996, 3, "1000"},                                             // rounds up into %g's exponent range
      {-123456.0, 4, "-123500000"},                                    // %g: -1.235e+08
  };
  for (const Case& c : cases) {
    const std::string got = thinFeatureMmText(c.metres, c.sig);
    ct::check(got == c.want, "2C.5b mm text: " + c.want, got);
  }
  ct::check(thinFeatureMmText(std::numeric_limits<double>::infinity(), 3) == "inf",
            "2C.5b mm text: a non-finite value prints as %g prints it");
  ct::check(cryo::plate::thinFeatureLocationText({1.2e-9, 13.3333e-3, -12.3456}) == "(0.0000012, 13.33, -12350) mm",
            "2C.5b mm text: the location uses the same formatter", cryo::plate::thinFeatureLocationText({1.2e-9, 13.3333e-3, -12.3456}));
  // A sweep over 60 decades: never an exponent, and byte-equal to %g wherever %g has none.
  std::size_t fixedForm = 0, rewritten = 0;
  for (int k = -30; k <= 30; ++k)
    for (const double m : {1.0, 1.5, 2.345, 7.77777, 9.99, 9.995, 9.9996})
      for (const int sig : {3, 4})
        for (const double sign : {1.0, -1.0}) {
          const double metres = sign * m * std::pow(10.0, k);
          char g[48];
          std::snprintf(g, sizeof g, "%.*g", sig, metres * 1e3 + 0.0);
          const std::string got = thinFeatureMmText(metres, sig);
          ct::check(got.find_first_of("eE") == std::string::npos, "2C.5b mm text: no exponent", got);
          if (std::string(g).find_first_of("eE") == std::string::npos) {
            ++fixedForm;
            ct::check(got == g, "2C.5b mm text: byte-equal to %g in its fixed range", got + " vs " + g);
          } else {
            ++rewritten;
            // The same value: parsing the fixed text gives what %g's rounded text gives.
            ct::check(std::strtod(got.c_str(), nullptr) == std::strtod(g, nullptr),
                      "2C.5b mm text: the fixed form carries %g's rounded value", got + " vs " + g);
          }
        }
  ct::check(fixedForm > 0 && rewritten > 0, "2C.5b mm text: the sweep covers both ranges");
  // A Uniform warning on a fin centred on x = 0, where the probe midpoint's x is a rounding residue.
  Soup centred = finSoup();
  for (D3& v : centred.v) v[0] -= 10 * kMm;
  const Prepared pc = prepare(plateInput(centred.mesh(), 1 * kMm));
  for (const auto* w : withCode(pc, cryo::plate::kThinFeatureLostCode)) {
    const std::size_t open = w->message.find("at ("), close = w->message.find(") mm", open);
    const std::string location = open == std::string::npos ? "" : w->message.substr(open, close - open);
    ct::check(!location.empty() && location.find_first_of("eE") == std::string::npos,
              "2C.5b mm text: a centred fin's location prints without an exponent", w->message);
    std::printf("2C.5b centred fin @1 mm: %s\n", w->message.c_str());
  }
}

// The cache's key: everything the measurement reads (the bits of mesh.positions and the budget).
void testMeasurementCache() {
  const cryo::TriangleMesh fin = finSoup().mesh();
  ThinFeatureMeasurementCache cache;
  const std::uint64_t start = measured();
  // One mesh at three cell sizes: measured once, and every preparation still classifies against
  // its own grid, so each gives the uncached warnings for its size (LOST, UNRESOLVED, none).
  std::size_t thinSeen = 0;
  for (const double dx : {1 * kMm, 0.3 * kMm, 0.15 * kMm}) {
    const Prepared plain = prepare(plateInput(fin, dx));
    const Prepared cached = prepareWith(plateInput(fin, dx), cache);
    ct::check(plain.refused == cached.refused && sameWarnings(plain.warnings, cached.warnings),
              "2C.5b cache: a different cell size is classified afresh (same warnings as uncached)", mm(dx));
    thinSeen += thinEntries(cached.warnings);
  }
  ct::check(thinSeen == 2, "2C.5b cache: LOST at 1 mm, UNRESOLVED at 0.3 mm, none at 0.15 mm");
  ct::check(cache.measurements() == 1 && cache.reuses() == 2, "2C.5b cache: one mesh, three sizes, one measurement",
            std::to_string(cache.measurements()) + "/" + std::to_string(cache.reuses()));
  ct::check(measured() - start == 4, "2C.5b cache: three uncached preparations measured three times, the cache once",
            std::to_string(measured() - start));
  // A different mesh is a miss and gets its own warnings (the sheet refuses beside LOST).
  const cryo::TriangleMesh sheet = cryo::plate::makeBoxMesh({0, 0, 0}, {20 * kMm, 20 * kMm, 0.4 * kMm});
  const Prepared sheetPlain = prepare(plateInput(sheet, 1 * kMm));
  const Prepared sheetCached = prepareWith(plateInput(sheet, 1 * kMm), cache);
  ct::check(cache.measurements() == 2 && sheetCached.refused && sameWarnings(sheetPlain.warnings, sheetCached.warnings),
            "2C.5b cache: a different mesh measures afresh, never the stale entry");
  // One entry: going back to the fin measures again; then it is held.
  const auto a = cache.measure(fin);
  const auto b = cache.measure(fin);
  ct::check(cache.measurements() == 3 && a.get() == b.get() && a->probes == cryo::plate::measureThinFeatures(fin).probes, "2C.5b cache: one entry, replaced on a miss");
  // One float one ulp away, and the same value with another sign bit, are different keys.
  cryo::TriangleMesh nudged = fin;
  nudged.positions[0] = std::nextafter(nudged.positions[0], 1.0f);
  const auto n1 = cache.measure(nudged);
  ct::check(cache.measurements() == 4 && n1->probes == cryo::plate::measureThinFeatures(nudged).probes,
            "2C.5b cache: a one-ulp change of one coordinate is a miss, measured from the new mesh");
  cryo::TriangleMesh signed0 = fin;
  std::size_t zero = 0;
  while (zero < signed0.positions.size() && signed0.positions[zero] != 0.0f) ++zero;
  ct::check(zero < signed0.positions.size(), "2C.5b cache: the fin has a zero coordinate");
  cache.measure(fin);
  signed0.positions[zero] = -0.0f;
  cache.measure(signed0);
  ct::check(cache.measurements() == 6, "2C.5b cache: -0 and +0 are different keys (bytes, not values)");
  // The budget is in the key.
  const auto cut = cache.measure(signed0, 100);
  ct::check(cache.measurements() == 7 && cut->skipped, "2C.5b cache: a different budget is a miss");
  cache.measure(signed0, 100);
  ct::check(cache.measurements() == 7 && cache.reuses() == 4, "2C.5b cache: the same key with that budget is a hit");
  // The key is a copy: editing the caller's mesh in place after a lookup is a miss.
  ThinFeatureMeasurementCache local;
  cryo::TriangleMesh edited = fin;
  local.measure(edited);
  edited.positions[4] += 1e-3f;
  local.measure(edited);
  ct::check(local.measurements() == 2 && local.reuses() == 0, "2C.5b cache: an in-place edit of the mesh is a miss");
  // The test switch: off, every lookup measures and nothing is held.
  dt::setThinFeatureCacheForTesting(false);
  ThinFeatureMeasurementCache off;
  off.measure(fin);
  off.measure(fin);
  dt::setThinFeatureCacheForTesting(true);
  ct::check(off.measurements() == 2 && off.reuses() == 0, "2C.5b cache: the test switch forces a fresh measurement");
}

// Warnings byte-identical with and without the cache on cpu-evap.stl and the 2C.4 fixture.
void testCachedPreparationsMatch() {
  struct MeshCase {
    const char* name;
    cryo::TriangleMesh mesh;
    std::vector<double> sizes;
  };
  const MeshCase meshes[] = {{"cpu-evap.stl", cpuEvapMesh(), {1 * kMm, 2 * kMm, 3 * kMm}},
                             {"plate-2c-thin-fin.stl", thinFinFixtureMesh(), {1 * kMm, 0.3 * kMm, 0.2 * kMm}}};
  for (const MeshCase& mc : meshes) {
    ct::check(!mc.mesh.positions.empty(), std::string("2C.5b: ") + mc.name + " loads");
    ThinFeatureMeasurementCache cache;
    std::size_t thin = 0;
    for (const double dx : mc.sizes) {
      const Prepared plain = prepare(plateInput(mc.mesh, dx));
      const Prepared cached = prepareWith(plateInput(mc.mesh, dx), cache);
      ct::check(plain.refused == cached.refused && sameWarnings(plain.warnings, cached.warnings),
                std::string("2C.5b: ") + mc.name + " warnings byte-identical with and without the cache at " + mm(dx));
      thin += thinEntries(cached.warnings);
      for (const auto& w : cached.warnings)
        if (w.code.rfind("THIN_FEATURE_", 0) == 0)
          std::printf("2C.5b %s @%s: %s %s\n", mc.name, mm(dx).c_str(), w.code.c_str(), w.message.c_str());
    }
    ct::check(thin > 0, std::string("2C.5b: ") + mc.name + " raises thin warnings to compare");
    ct::check(cache.measurements() == 1 && cache.reuses() == mc.sizes.size() - 1,
              std::string("2C.5b: ") + mc.name + " measured once for every size");
  }
}

cryo::HeatSourceRect source(double x, double y, double w, double d, double power, const char* label) {
  cryo::HeatSourceRect r;
  r.x = x;
  r.y = y;
  r.w = w;
  r.d = d;
  r.power = power;
  r.label = label;
  return r;
}

// One solve-for, several probes, one measurement; the result unchanged by the cache.
void solveForCase(const char* name, const cryo::PlateSimInput& in) {
  std::uint64_t c0 = measured();
  const cryo::PlateSimResult byDefault = cryo::plate::simulatePlate(in, std::nullopt);
  const std::uint64_t measuredDefault = measured() - c0;
  ThinFeatureMeasurementCache cache;
  c0 = measured();
  const cryo::PlateSimResult withCache =
      cryo::plate::simulatePlate(in, std::nullopt, nullptr, {}, std::nullopt, std::nullopt, {}, &cache);
  const std::uint64_t measuredCache = measured() - c0;
  dt::setThinFeatureCacheForTesting(false);
  c0 = measured();
  const cryo::PlateSimResult off = cryo::plate::simulatePlate(in, std::nullopt);
  const std::uint64_t measuredOff = measured() - c0;
  dt::setThinFeatureCacheForTesting(true);
  const int solves = off.solveForResult ? off.solveForResult->solves : -1;
  std::printf("2C.5b solve-for %s: solves=%d measurements default=%llu cache=%llu off=%llu thin=%zu\n", name, solves,
              static_cast<unsigned long long>(measuredDefault), static_cast<unsigned long long>(measuredCache),
              static_cast<unsigned long long>(measuredOff), thinEntries(off.warnings));
  ct::check(off.ok && solves >= 3, std::string("2C.5b solve-for ") + name + ": several probes", std::to_string(solves));
  ct::check(thinEntries(off.warnings) > 0, std::string("2C.5b solve-for ") + name + ": the result carries thin warnings");
  ct::check(measuredOff == static_cast<std::uint64_t>(solves),
            std::string("2C.5b solve-for ") + name + ": without the cache every preparation measures");
  ct::check(measuredDefault == 1, std::string("2C.5b solve-for ") + name + ": one measurement by default");
  ct::check(measuredCache == 1 && cache.measurements() == 1 &&
                cache.reuses() == static_cast<std::size_t>(solves) - 1,
            std::string("2C.5b solve-for ") + name + ": a caller's cache serves every probe after the first");
  for (const cryo::PlateSimResult* r : {&byDefault, &withCache}) {
    ct::check(sameWarnings(r->warnings, off.warnings),
              std::string("2C.5b solve-for ") + name + ": warnings byte-identical with and without the cache");
    ct::check(sameBits(r->T, off.T) && sameBits(std::vector<double>{r->Tmax, r->Rjc}, std::vector<double>{off.Tmax, off.Rjc}) &&
                  r->solveForResult && off.solveForResult &&
                  r->solveForResult->solves == off.solveForResult->solves &&
                  r->solveForResult->allowablePower == off.solveForResult->allowablePower &&
                  r->solveForResult->achievedJunctionTemp == off.solveForResult->achievedJunctionTemp,
              std::string("2C.5b solve-for ") + name + ": field and allowable power unchanged by the cache");
  }
}

void testSolveForMeasuresOnce() {
  {  // The 2C.4 fixture at 1 mm (one THIN_FEATURE_LOST), two powered sources: the bisection path.
    cryo::PlateSimInput in = plateInput(thinFinFixtureMesh(), 1 * kMm);
    in.Tcoolant = 253.15;
    in.load.sources = {source(5 * kMm, 5 * kMm, 10 * kMm, 10 * kMm, 50, "die"),
                       source(14 * kMm, 14 * kMm, 4 * kMm, 4 * kMm, 5, "aux")};
    in.solveFor = cryo::SolveForSpec{"die", 300.0};
    solveForCase("thin fin @1 mm", in);
  }
  {  // cpu-evap.stl at 3 mm: 2C.5's plate-only solve-for (sf_evap), 19 solves before the cache.
    cryo::PlateSimInput in = plateInput(cpuEvapMesh(), 3 * kMm);
    in.hCoolant = 6000;
    in.Tcoolant = 253.15;
    in.load.sources = {source(0.02, 0.0165, 0.026, 0.033, 340, "GPU die"),
                       source(0.01125, 0.0155, 0.00775, 0.011, 10, "HBM1"),
                       source(0.047, 0.0155, 0.00775, 0.011, 10, "HBM4")};
    in.solveFor = cryo::SolveForSpec{"GPU die", 358.15};
    solveForCase("cpu-evap @3 mm", in);
  }
  {  // A forward solve without a cache keeps the behaviour before it: one measurement per call.
    const std::uint64_t c0 = measured();
    cryo::plate::simulatePlate(plateInput(finSoup().mesh(), 1 * kMm), std::nullopt);
    cryo::plate::simulatePlate(plateInput(finSoup().mesh(), 1 * kMm), std::nullopt);
    ct::check(measured() - c0 == 2, "2C.5b: a forward solve with no cache measures in place, every call");
  }
}

// (b) The cap clause checks the total cap only. A recommendation inside the total cap but over the
// solid-cell cap gets no cap clause; voxelize refuses that grid with its own solid-cell message.
void testCapClauseTotalOnly() {
  const cryo::TriangleMesh fin = finSoup().mesh();
  cryo::PlateSimInput in = plateInput(fin, 1 * kMm);
  in.maxSolidCells = 2000;  // the 1 mm grid fits (1,200 solid cells), the 0.2 mm one does not
  const Prepared p = prepare(in);
  const auto lost = withCode(p, cryo::plate::kThinFeatureLostCode);
  ct::check(!p.refused && lost.size() == 1, "2C.5b cap: the fin warns under a 2000-cell solid cap", codes(p));
  for (const auto* w : lost) {
    ct::check(has(w->message, "0.2 mm or finer") && !has(w->message, "cap") && !has(w->message, "Adaptive"),
              "2C.5b cap: the solid cap adds no clause (total cap only)", w->message);
    std::printf("2C.5b fin @1 mm, solid cap 2000: %s\n", w->message.c_str());
  }
  const auto fine = cryo::plate::voxelize(fin, 0.2 * kMm, std::nullopt, in.maxSolidCells);
  bool solidRefusal = false;
  for (const auto& w : fine.warnings) solidRefusal = solidRefusal || w.code == "TOO_MANY_SOLID_CELLS";
  ct::check(!fine.ok && solidRefusal, "2C.5b cap: the recommended grid is refused by voxelize's own solid-cell check",
            fine.error);
}

}  // namespace

int main() {
  testFloorToTwoSigFigs();
  testFinOneGroup();
  testFinUniformLevels();
  testGap();
  testRotatedFin();
  testPlainBox();
  testDeterminism();
  testSheetPlate();
  testSamplePlate();
  testBudget();
  testDegenerate();
  testTieRulePermutation();
  testUniformPreparePlate();
  testUniformWarningText();
  testMmText();
  testMeasurementCache();
  testCachedPreparationsMatch();
  testSolveForMeasuresOnce();
  testCapClauseTotalOnly();
  if (ct::exitCode() == 0) std::printf("plate::thin_features: all checks passed\n");
  return ct::exitCode();
}
