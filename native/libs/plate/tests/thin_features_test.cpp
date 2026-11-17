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
// determinism) of spec 2C run here in full. Test 3 runs through simprep::preparePlate and lands
// in step 2C.2; this file covers the module half of it: the same meshes and voxel sizes
// classified against the Uniform voxelizer's own grid (Lost at 1 mm, Unresolved at 0.3 mm, none
// at 0.15 mm, sheet Lost at 1 mm, samplePlate Unresolved at 2 mm and silent at 1 mm), with no
// warning code or message text. Also: the budget (skip, no partial groups), floorToTwoSigFigs
// (the moved advisor rule) and the generic cell-lookup overload.
// ============================================================================================
#include <array>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

#include "cryo/plate/sample.hpp"
#include "cryo/plate/thin_features.hpp"
#include "cryo/plate/voxelize.hpp"
#include "golden.hpp"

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
  if (ct::exitCode() == 0) std::printf("plate::thin_features: all checks passed\n");
  return ct::exitCode();
}
