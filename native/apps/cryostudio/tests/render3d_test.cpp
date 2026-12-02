// ============================================================================================
// render3d_test.cpp — E7ζ Plate-Lab CAD viz: buildCadPlan selection parity, the shared orbit
// camera (below-plate view is reachable — BUG 2), point projection, and the translucent CAD
// raster (pre-solve preview / post-solve overlay). Pure host-side; no ImGui/window.
// ============================================================================================
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "cryo/plate/viz.hpp"
#include "cryo/types.hpp"
#include "render3d.hpp"
#include "ui/platelab/cad_plan.hpp"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++failures;
}

// A single triangle's 9 floats.
cryo::TriangleMesh tri(std::array<float, 9> p) {
  cryo::TriangleMesh m;
  m.positions.assign(p.begin(), p.end());
  return m;
}

// A quad (two triangles) in a z-plane spanning [x0,x1] x [y0,y1] at height z.
cryo::TriangleMesh quad(double x0, double y0, double x1, double y1, double z) {
  const float fx0 = static_cast<float>(x0), fy0 = static_cast<float>(y0);
  const float fx1 = static_cast<float>(x1), fy1 = static_cast<float>(y1);
  const float fz = static_cast<float>(z);
  cryo::TriangleMesh m;
  m.positions = {fx0, fy0, fz, fx1, fy0, fz, fx1, fy1, fz,
                 fx0, fy0, fz, fx1, fy1, fz, fx0, fy1, fz};
  return m;
}

// Solid nx*ny*nz block with a vertical temperature gradient; every voxel solid.
cryo::PlateSimResult solidBlock(int nx, int ny, int nz, double dx) {
  cryo::PlateSimResult r;
  r.ok = true;
  r.grid = cryo::VoxelGridInfo{nx, ny, nz, dx, {0.0, 0.0, 0.0}};
  const std::size_t n = static_cast<std::size_t>(nx) * ny * nz;
  r.solid.assign(n, 1);
  r.T.resize(n);
  for (int k = 0; k < nz; ++k)
    for (int j = 0; j < ny; ++j)
      for (int i = 0; i < nx; ++i)
        r.T[static_cast<std::size_t>(i) + nx * (j + static_cast<std::size_t>(ny) * k)] =
            static_cast<float>(250.0 + 3.0 * k);
  return r;
}

constexpr std::array<std::uint8_t, 4> kBg{28, 28, 34, 255};
bool isBg(const std::array<std::uint8_t, 4>& p) { return p == kBg; }
int chanDist(const std::array<std::uint8_t, 4>& a, const std::array<std::uint8_t, 4>& b) {
  int d = 0;
  for (int c = 0; c < 3; ++c) d += std::abs(static_cast<int>(a[c]) - static_cast<int>(b[c]));
  return d;
}

void testBuildCadPlan() {
  using cryostudio::ui::buildCadPlan;
  using cryostudio::ui::CadSource;
  const std::vector<int> none;

  // No mesh, no bodies → none.
  {
    const auto plan = buildCadPlan(nullptr, {}, none);
    check(plan.source == CadSource::None && plan.surfaces.empty(), "buildCadPlan: no geometry");
  }
  // Merged mesh only.
  {
    const cryo::TriangleMesh mesh = tri({0, 0, 0, 1, 0, 0, 0, 1, 0});
    const auto plan = buildCadPlan(&mesh, {}, none);
    check(plan.source == CadSource::Merged && plan.surfaces.size() == 1 &&
              plan.surfaces[0].positions == &mesh.positions && !plan.surfaces[0].ghost,
          "buildCadPlan: merged mesh, single non-ghost surface");
  }
  // Empty merged mesh → none.
  {
    const cryo::TriangleMesh empty;
    const auto plan = buildCadPlan(&empty, {}, none);
    check(plan.source == CadSource::None && plan.surfaces.empty(),
          "buildCadPlan: empty merged mesh yields none");
  }
  // Bodies precedence + ghost from hiddenBodies.
  {
    std::vector<cryo::TriangleMesh> bodies;
    bodies.push_back(tri({0, 0, 0, 1, 0, 0, 0, 1, 0}));
    bodies.push_back(tri({0, 0, 1, 1, 0, 1, 0, 1, 1}));
    const cryo::TriangleMesh merged = tri({9, 9, 9, 9, 9, 9, 9, 9, 9});
    const auto plan = buildCadPlan(&merged, bodies, std::vector<int>{1});
    check(plan.source == CadSource::Bodies && plan.surfaces.size() == 2 &&
              !plan.surfaces[0].ghost && plan.surfaces[1].ghost,
          "buildCadPlan: bodies win over merged; hidden body flagged ghost");
  }
  // Empty bodies are skipped, but a non-empty bodies array never falls back to merged.
  {
    std::vector<cryo::TriangleMesh> bodies;
    bodies.emplace_back();                                  // empty → skipped
    bodies.push_back(tri({0, 0, 0, 1, 0, 0, 0, 1, 0}));      // kept
    const auto plan = buildCadPlan(nullptr, bodies, none);
    check(plan.source == CadSource::Bodies && plan.surfaces.size() == 1,
          "buildCadPlan: empty bodies skipped, index-1 kept");
  }
  {
    std::vector<cryo::TriangleMesh> allEmpty(2);
    const cryo::TriangleMesh merged = tri({9, 9, 9, 9, 9, 9, 9, 9, 9});
    const auto plan = buildCadPlan(&merged, allEmpty, none);
    check(plan.source == CadSource::Bodies && plan.surfaces.empty(),
          "buildCadPlan: all-empty bodies never fall back to the merged mesh");
  }
}

void testOrbitCameraBelow() {
  using cryostudio::makeOrbitCamera;
  const std::array<double, 3> center{0, 0, 0};

  const auto above = makeOrbitCamera(center, 1.0, 640, 480, 0.0, 45.0);
  const auto below = makeOrbitCamera(center, 1.0, 640, 480, 0.0, -45.0);
  check(above.eye[2] > 0.0, "positive elevation places the camera above the plate");
  // BUG 2: negative elevation must place the camera UNDER the plate (base/CPU-contact face).
  check(below.eye[2] < 0.0, "negative elevation places the camera below the plate");

  // Elevation clamp is symmetric near the pole (render3d ±89°): a huge negative request saturates.
  const auto clampLow = makeOrbitCamera(center, 1.0, 640, 480, 0.0, -400.0);
  const auto at89 = makeOrbitCamera(center, 1.0, 640, 480, 0.0, -89.0);
  check(clampLow.eye[0] == at89.eye[0] && clampLow.eye[1] == at89.eye[1] &&
            clampLow.eye[2] == at89.eye[2],
        "elevation clamps at the -89 pole guard");
  check(clampLow.eye[2] < 0.0, "clamped below-view eye stays under the plate");
}

void testProjection() {
  using cryostudio::makeOrbitCamera;
  using cryostudio::projectToScreen;
  const std::array<double, 3> center{0.002, 0.002, 0.002};
  const auto cam = makeOrbitCamera(center, 0.004, 640, 480, 35.0, 33.0);
  int px = -1, py = -1;
  double depth = 0.0;
  const bool ok = projectToScreen(cam, center, 640, 480, px, py, depth);
  check(ok, "look-at target projects in front of the camera");
  check(px >= 318 && px <= 322 && py >= 238 && py <= 242,
        "look-at target lands at the image center");
  check(depth > 0.0, "reported depth is positive in front of the camera");
}

void testCadPreview() {
  using cryostudio::CadSurfaceRef;
  using cryostudio::renderCadPreview3D;
  const cryo::TriangleMesh q = quad(-0.5, -0.5, 0.5, 0.5, 0.0);
  const std::array<double, 3> mn{-0.5, -0.5, -0.5};
  const std::array<double, 3> mx{0.5, 0.5, 0.5};

  std::vector<CadSurfaceRef> solid{CadSurfaceRef{&q.positions, false}};
  std::vector<CadSurfaceRef> ghost{CadSurfaceRef{&q.positions, true}};
  const int w = 160, h = 120;
  const auto solidImg = renderCadPreview3D(solid, mn, mx, w, h, 35.0, 45.0);
  const auto ghostImg = renderCadPreview3D(ghost, mn, mx, w, h, 35.0, 45.0);
  const auto emptyImg = renderCadPreview3D({}, mn, mx, w, h, 35.0, 45.0);

  int covered = -1;
  int coveredCount = 0;
  for (std::size_t i = 0; i < solidImg.size(); ++i) {
    if (!isBg(solidImg[i])) {
      ++coveredCount;
      if (covered < 0) covered = static_cast<int>(i);
    }
  }
  check(coveredCount > 0, "CAD preview rasterizes the surface (non-background pixels present)");
  check(std::all_of(emptyImg.begin(), emptyImg.end(), isBg),
        "empty CAD preview is a cleared background");
  // The hidden ghost (opacity 0.12) blends far less than the visible surface (0.55): at a covered
  // pixel the ghost sits closer to the background color.
  if (covered >= 0) {
    const std::size_t c = static_cast<std::size_t>(covered);
    check(chanDist(ghostImg[c], kBg) < chanDist(solidImg[c], kBg),
          "hidden-body ghost blends fainter than the visible surface");
    check(!isBg(ghostImg[c]), "ghost surface still tints the pixel");
  }
}

void testSurfaceOverlayAndUnderside() {
  using cryostudio::CadSurfaceRef;
  using cryostudio::renderSurface3D;
  const cryo::PlateSimResult block = solidBlock(4, 4, 4, 0.001);
  const int w = 200, h = 160;

  // A large translucent quad through the block extends beyond its footprint, so the overlay must
  // add blended pixels the voxel-only render lacks.
  const cryo::TriangleMesh q = quad(-0.01, -0.01, 0.014, 0.014, 0.002);
  std::vector<CadSurfaceRef> overlay{CadSurfaceRef{&q.positions, false}};

  const auto plain = renderSurface3D(block, w, h, 35.0, 33.0, -1, nullptr);
  const auto withCad = renderSurface3D(block, w, h, 35.0, 33.0, -1, &overlay);
  int diff = 0;
  for (std::size_t i = 0; i < plain.size(); ++i)
    if (plain[i] != withCad[i]) ++diff;
  check(diff > 0, "CAD overlay composites over the voxel field (pixels change)");

  // BUG 2 / candidate (b): from BELOW the plate the base voxels render (not a hollow shell). The
  // base layer (k==0) is emitted by extractSurfaceVoxels and splats are not back-face culled.
  const auto below = renderSurface3D(block, w, h, 35.0, -70.0, -1, nullptr);
  int lit = 0;
  for (const auto& p : below)
    if (!isBg(p)) ++lit;
  check(lit > 0, "the underside renders solid from a below-plate camera (base face visible)");
}

// D-V4-5 cursor pick: a uniform-dx grid of `n^3` cells at the origin, all solid by default.
cryo::PlateSimResult cubeGrid(int n, double dx) {
  cryo::PlateSimResult r;
  r.ok = true;
  r.grid = cryo::VoxelGridInfo{n, n, n, dx, {0.0, 0.0, 0.0}};
  const std::size_t total = static_cast<std::size_t>(n) * n * n;
  r.solid.assign(total, 1);
  r.T.assign(total, 300.0f);
  return r;
}

double vdot(const std::array<double, 3>& a, const std::array<double, 3>& b) {
  return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}
std::array<double, 3> vnorm(const std::array<double, 3>& a) {
  const double n = std::sqrt(vdot(a, a));
  return n > 0 ? std::array<double, 3>{a[0] / n, a[1] / n, a[2] / n} : a;
}

void testCursorRayCenter() {
  using cryostudio::cursorRay;
  using cryostudio::makeOrbitCamera;
  const std::array<double, 3> center{0.002, 0.002, 0.002};
  const int w = 640, h = 480;
  const auto cam = makeOrbitCamera(center, 0.004, w, h, 35.0, 33.0);
  // The exact center pixel (ndc 0,0) unprojects to the camera forward = normalize(center - eye).
  const auto ray = cursorRay(cam, w, h, w / 2.0, h / 2.0);
  const std::array<double, 3> toCenter =
      vnorm({center[0] - cam.eye[0], center[1] - cam.eye[1], center[2] - cam.eye[2]});
  check(ray.origin[0] == cam.eye[0] && ray.origin[1] == cam.eye[1] && ray.origin[2] == cam.eye[2],
        "cursorRay origin is the camera eye");
  check(vdot(ray.dir, toCenter) > 0.99999, "center-pixel ray points from the eye at the look-at target");
}

void testPickVoxelRay() {
  using cryostudio::pickVoxelRay;
  const auto grid = cubeGrid(4, 1.0);  // cells span [0,4]^3, dx=1
  std::vector<std::uint8_t> solid = grid.solid;

  // +x ray at (y,z)=(0.5,0.5): with cell (0,0,0) carved void, the first solid cell is (1,0,0)=idx 1.
  solid[0] = 0;
  const std::int32_t hit =
      pickVoxelRay({-5.0, 0.5, 0.5}, {1.0, 0.0, 0.0}, grid.grid, solid, -1);
  check(hit == 1, "pickVoxelRay skips the void entry cell and returns the first solid cell");

  // Same ray pointing AWAY from the box misses.
  const std::int32_t miss =
      pickVoxelRay({-5.0, 0.5, 0.5}, {-1.0, 0.0, 0.0}, grid.grid, solid, -1);
  check(miss == -1, "pickVoxelRay returns -1 when the ray points away from the grid");

  // A downward ray hits the top layer (k=3, idx 48) with no cutoff; with the top two layers cut
  // away (maxLayers=2) it passes them and lands on k=1 (idx 16) — the pick matches the cut field.
  const std::int32_t top =
      pickVoxelRay({0.5, 0.5, 10.0}, {0.0, 0.0, -1.0}, grid.grid, grid.solid, -1);
  check(top == 48, "downward ray hits the top z-layer with no cutoff");
  const std::int32_t cut =
      pickVoxelRay({0.5, 0.5, 10.0}, {0.0, 0.0, -1.0}, grid.grid, grid.solid, 2);
  check(cut == 16, "z-cutoff makes cut-away top layers non-pickable (lands below the cut)");

  // R-14: the (0.5, 0.5) column above is the ONE place the cutoff pick cannot misbehave — i == 0
  // and j == 0 make the landed cell a surface voxel regardless of the cut, so it cannot witness the
  // header's (former) claim that a cutoff pick is "by construction a SURFACE voxel". Aim at an
  // INTERIOR column instead: (1.5, 1.5) with the top two layers cut lands on cell (1,1,1) =
  // 1 + 4*(1 + 4*1) = 21, which extractSurfaceVoxels does NOT contain — a cell the renderer paints
  // zero pixels for, because renderSurface3D truncates the UNCUT solid's surface list rather than
  // re-extracting the cut solid's shell. The divergence is accepted by-design; this pins its real
  // shape so nobody re-derives the false invariant.
  const std::int32_t interiorCut =
      pickVoxelRay({1.5, 1.5, 10.0}, {0.0, 0.0, -1.0}, grid.grid, grid.solid, 2);
  check(interiorCut == 21, "z-cutoff pick on an interior column lands on cell (1,1,1)");
  const cryo::plate::viz::SurfaceVoxels shell =
      cryo::plate::viz::extractSurfaceVoxels(4, 4, 4, grid.solid);
  const bool pickedIsDrawn =
      std::find(shell.indices.begin(), shell.indices.end(), interiorCut) != shell.indices.end();
  check(!pickedIsDrawn,
        "the cutoff pick is NOT a surface voxel — the header's uncut-only invariant does not "
        "compose with maxLayers");
}

void testPickSurfaceVoxelAlignsWithRender() {
  using cryostudio::makeOrbitCamera;
  using cryostudio::pickSurfaceVoxel;
  using cryostudio::projectToScreen;
  const auto block = cubeGrid(4, 0.001);
  const int w = 640, h = 480;
  const std::array<double, 3> center{0.002, 0.002, 0.002};
  const auto cam = makeOrbitCamera(center, 0.004, w, h, 35.0, 33.0);

  // The center pixel targets the block center → the ray hits a front surface voxel of the solid.
  const std::int32_t idx =
      pickSurfaceVoxel(cam, block.grid, block.solid, w, h, w / 2.0, h / 2.0, -1);
  check(idx >= 0 && static_cast<std::size_t>(idx) < block.solid.size(),
        "center-pixel pick returns a valid cell index over the block");
  if (idx >= 0) {
    check(block.solid[static_cast<std::size_t>(idx)] != 0, "the picked cell is solid");
    const int nx = block.grid.nx, ny = block.grid.ny;
    const int i = idx % nx, j = (idx / nx) % ny, k = idx / (nx * ny);
    const std::array<double, 3> wc{block.grid.origin[0] + (i + 0.5) * block.grid.dx,
                                   block.grid.origin[1] + (j + 0.5) * block.grid.dx,
                                   block.grid.origin[2] + (k + 0.5) * block.grid.dx};
    int px = -1, py = -1;
    double depth = 0.0;
    check(projectToScreen(cam, wc, w, h, px, py, depth) && px >= 0 && px < w && py >= 0 && py < h,
          "the picked voxel projects back inside the rendered image (ray/render share the camera)");
  }

  // A pixel whose ray clearly points off the tiny block misses.
  const std::int32_t offMiss = pickSurfaceVoxel(cam, block.grid, block.solid, w, h, -5000.0, -5000.0, -1);
  check(offMiss == -1, "a far off-image pixel misses the block");
}

// --- E13/P2 (D-E13-18) 3-D source bodies -----------------------------------------------------

cryo::SourceBodySpec die(std::string id, double x, double y, double w, double d, double h) {
  cryo::SourceBodySpec b;
  b.id = std::move(id);
  b.x = x;
  b.y = y;
  b.w = w;
  b.d = d;
  b.h = h;
  b.power = 100;
  return b;
}

void testSourceBodyBoxMesh() {
  using cryostudio::ui::sourceBodyBoxMesh;
  const cryo::SourceBodySpec body = die("gpu-0", 0.012, 0.015, 0.016, 0.030, 0.002);

  // No bounds ⇒ a zero origin (plate-local == world).
  {
    const cryo::TriangleMesh m = sourceBodyBoxMesh(body, std::nullopt);
    check(m.positions.size() == 12 * 9, "sourceBodyBoxMesh: 12 triangles (108 floats)");
    float mn[3] = {1e9f, 1e9f, 1e9f};
    float mx[3] = {-1e9f, -1e9f, -1e9f};
    for (std::size_t i = 0; i + 2 < m.positions.size(); i += 3) {
      for (int a = 0; a < 3; ++a) {
        mn[a] = std::min(mn[a], m.positions[i + a]);
        mx[a] = std::max(mx[a], m.positions[i + a]);
      }
    }
    check(mn[0] == 0.012f && mx[0] == static_cast<float>(0.012 + 0.016),
          "sourceBodyBoxMesh: x spans [x, x + w]");
    check(mn[1] == 0.015f && mx[1] == static_cast<float>(0.015 + 0.030),
          "sourceBodyBoxMesh: y spans [y, y + d]");
    // The body hangs DOWNWARD from the mating plane: z ∈ [−h, 0].
    check(mn[2] == -0.002f && mx[2] == 0.0f, "sourceBodyBoxMesh: z spans [min.z - h, min.z]");
    // Every vertex is a box corner (an axis-aligned box has exactly 8 distinct positions).
    for (std::size_t i = 0; i + 2 < m.positions.size(); i += 3) {
      const bool onX = m.positions[i + 0] == mn[0] || m.positions[i + 0] == mx[0];
      const bool onY = m.positions[i + 1] == mn[1] || m.positions[i + 1] == mx[1];
      const bool onZ = m.positions[i + 2] == mn[2] || m.positions[i + 2] == mx[2];
      check(onX && onY && onZ, "sourceBodyBoxMesh: every vertex is an exact box corner");
    }
    // CCW outward: the two −z triangles have a normal pointing away from the box.
    const auto normalZ = [&m](std::size_t t) {
      const std::size_t o = t * 9;
      const double ax = m.positions[o + 3] - m.positions[o + 0];
      const double ay = m.positions[o + 4] - m.positions[o + 1];
      const double bx = m.positions[o + 6] - m.positions[o + 0];
      const double by = m.positions[o + 7] - m.positions[o + 1];
      return ax * by - ay * bx;
    };
    check(normalZ(0) < 0.0 && normalZ(1) < 0.0,
          "sourceBodyBoxMesh: the underside triangles wind CCW about the OUTWARD -z normal");
    check(normalZ(2) > 0.0 && normalZ(3) > 0.0,
          "sourceBodyBoxMesh: the mating triangles wind CCW about the OUTWARD +z normal");
  }
  // With bounds ⇒ the box is offset into world space by the bbox min corner.
  {
    const std::optional<std::array<std::array<double, 3>, 2>> bounds{
        {{{1.0, 2.0, 3.0}, {1.1, 2.1, 3.1}}}};
    const cryo::TriangleMesh m = sourceBodyBoxMesh(body, bounds);
    float mnz = 1e9f, mxz = -1e9f, mnx = 1e9f;
    for (std::size_t i = 0; i + 2 < m.positions.size(); i += 3) {
      mnx = std::min(mnx, m.positions[i + 0]);
      mnz = std::min(mnz, m.positions[i + 2]);
      mxz = std::max(mxz, m.positions[i + 2]);
    }
    check(mnx == static_cast<float>(1.0 + 0.012), "sourceBodyBoxMesh: x is offset by min.x");
    check(mxz == 3.0f && mnz == static_cast<float>(3.0 - 0.002),
          "sourceBodyBoxMesh: the box hangs from min.z downward");
  }
}

void testBuildCadPlanBodies() {
  using cryostudio::ui::buildCadPlan;
  using cryostudio::ui::CadSource;
  const std::vector<int> none;
  const cryo::TriangleMesh mesh = tri({0, 0, 0, 1, 0, 0, 0, 1, 0});
  const std::vector<cryo::SourceBodySpec> bodies{die("gpu-0", 0.0, 0.0, 0.01, 0.01, 0.002),
                                                 die("gpu-1", 0.02, 0.0, 0.01, 0.01, 0.003)};

  const auto plain = buildCadPlan(&mesh, {}, none);
  const auto withBodies = buildCadPlan(&mesh, {}, none, bodies, std::nullopt);
  check(withBodies.source == plain.source && withBodies.source == CadSource::Merged,
        "buildCadPlan(bodies): CadSource is whatever the 3-arg call produced");
  check(withBodies.owned.size() == 2, "buildCadPlan(bodies): the plan OWNS one mesh per body");
  check(withBodies.surfaces.size() == plain.surfaces.size() + 2,
        "buildCadPlan(bodies): exactly two surfaces are added");
  std::size_t addedTris = 0;
  for (std::size_t i = plain.surfaces.size(); i < withBodies.surfaces.size(); ++i) {
    const cryostudio::CadSurfaceRef& s = withBodies.surfaces[i];
    check(s.tint.has_value() && !s.ghost, "buildCadPlan(bodies): body surfaces are tinted, not ghosts");
    check(s.positions == &withBodies.owned[i - plain.surfaces.size()].positions,
          "buildCadPlan(bodies): each body surface points at its OWN owned mesh");
    addedTris += s.positions->size() / 9;
  }
  check(addedTris == 24, "buildCadPlan(bodies): two boxes add exactly 24 triangles");
  check(withBodies.surfaces[0].positions == &mesh.positions && !withBodies.surfaces[0].tint,
        "buildCadPlan(bodies): the merged mesh surface is untouched and UNtinted");
  // No bodies ⇒ the 3-arg plan exactly.
  const auto empty = buildCadPlan(&mesh, {}, none, {}, std::nullopt);
  check(empty.owned.empty() && empty.surfaces.size() == plain.surfaces.size() &&
            empty.source == plain.source,
        "buildCadPlan(bodies): an empty body list reproduces the 3-arg plan");
  // Bodies with NO mesh still preview (source stays None — there is no CAD shell to show).
  auto bodiesOnly = buildCadPlan(nullptr, {}, none, bodies, std::nullopt);
  check(bodiesOnly.source == CadSource::None && bodiesOnly.surfaces.size() == 2,
        "buildCadPlan(bodies): dies preview even without a mesh; source stays None");
  // The owned pointers survive a MOVE of the plan (the vector buffer is transferred).
  const float* before = bodiesOnly.surfaces[0].positions->data();
  const cryostudio::ui::CadPlan moved = std::move(bodiesOnly);
  check(moved.surfaces[0].positions->data() == before,
        "buildCadPlan(bodies): owned-mesh pointers stay valid across a move");
}

void testCadPreviewTint() {
  using cryostudio::CadSurfaceRef;
  using cryostudio::renderCadPreview3D;
  const cryo::TriangleMesh q = quad(-0.5, -0.5, 0.5, 0.5, 0.0);
  const std::array<double, 3> mn{-0.5, -0.5, -0.5};
  const std::array<double, 3> mx{0.5, 0.5, 0.5};
  const int w = 160, h = 120;

  const std::vector<CadSurfaceRef> plain{CadSurfaceRef{&q.positions, false}};
  std::vector<CadSurfaceRef> tinted{CadSurfaceRef{&q.positions, false}};
  tinted[0].tint = cryostudio::ui::kSourceBodyTint;

  const auto plainImg = renderCadPreview3D(plain, mn, mx, w, h, 35.0, 45.0);
  const auto tintImg = renderCadPreview3D(tinted, mn, mx, w, h, 35.0, 45.0);
  check(plainImg.size() == tintImg.size(), "tint: the two renders share a geometry/camera");

  int covered = -1;
  int differing = 0;
  for (std::size_t i = 0; i < plainImg.size(); ++i) {
    if (!isBg(plainImg[i]) && covered < 0) covered = static_cast<int>(i);
    if (plainImg[i] != tintImg[i]) ++differing;
  }
  check(covered >= 0, "tint: the untinted probe still rasterizes (the kCadColor path)");
  check(differing > 0, "tint: a tinted surface paints DIFFERENT pixels than the kCadColor one");
  if (covered >= 0) {
    const std::size_t c = static_cast<std::size_t>(covered);
    check(plainImg[c] != tintImg[c], "tint: the probe pixel itself differs");
    // The die tint is warm: more red than blue, where kCadColor (0x64809c) is the reverse.
    check(tintImg[c][0] > tintImg[c][2] && plainImg[c][0] < plainImg[c][2],
          "tint: the die reads warm while the CAD shell reads cool");
  }
  // An ABSENT tint must reproduce the pre-E13 bytes exactly — the ghost path included.
  std::vector<CadSurfaceRef> ghost{CadSurfaceRef{&q.positions, true}};
  const auto ghostImg = renderCadPreview3D(ghost, mn, mx, w, h, 35.0, 45.0);
  check(ghostImg != plainImg && ghostImg.size() == plainImg.size(),
        "tint: the untinted ghost path is unchanged (still fainter than the visible surface)");
}

// --------------------------------------------------------------------------------------------
// E14/M5 — pickVoxelFace: the sibling DDA that also names the entered face.
// --------------------------------------------------------------------------------------------
void testPickVoxelFace() {
  using cryostudio::pickVoxelFace;
  using cryostudio::pickVoxelRay;
  using cryostudio::VoxelFacePick;
  const int n = 7;
  const auto grid = cubeGrid(n, 1.0);  // a solid unit-cell box spanning [0,7]^3

  // (i) six axis-aligned camera positions x a 7x7 probe grid = 294 (face, cell) assertions, each
  // an EXACT ==, plus the sibling gate against pickVoxelRay on every one of them.
  struct View {
    std::array<double, 3> dir;
    std::int32_t face;  // the OUTWARD normal of the face the ray enters through
    int axis;           // the axis the camera is offset along
    double side;        // -1 = camera below the min face, +1 = above the max face
  };
  const View views[6] = {
      {{1, 0, 0}, 0, 0, -1}, {{-1, 0, 0}, 1, 0, +1}, {{0, 1, 0}, 2, 1, -1},
      {{0, -1, 0}, 3, 1, +1}, {{0, 0, 1}, 4, 2, -1}, {{0, 0, -1}, 5, 2, +1},
  };
  int probes = 0;
  bool faceOk = true, cellOk = true, siblingOk = true, tOk = true;
  for (const View& view : views) {
    const int a0 = (view.axis + 1) % 3;
    const int a1 = (view.axis + 2) % 3;
    for (int p = 0; p < n; ++p) {
      for (int q = 0; q < n; ++q) {
        std::array<double, 3> origin{};
        origin[static_cast<std::size_t>(view.axis)] = view.side < 0 ? -5.0 : 12.0;
        origin[static_cast<std::size_t>(a0)] = p + 0.5;
        origin[static_cast<std::size_t>(a1)] = q + 0.5;
        const VoxelFacePick hit = pickVoxelFace(origin, view.dir, grid.grid, grid.solid, -1);
        // The boundary cell of the column the probe sits in.
        std::array<int, 3> cellIjk{};
        cellIjk[static_cast<std::size_t>(view.axis)] = view.side < 0 ? 0 : n - 1;
        cellIjk[static_cast<std::size_t>(a0)] = p;
        cellIjk[static_cast<std::size_t>(a1)] = q;
        const std::int32_t expect = cellIjk[0] + n * (cellIjk[1] + n * cellIjk[2]);
        if (hit.dir != view.face) faceOk = false;
        if (hit.cell != expect) cellOk = false;
        if (hit.cell != pickVoxelRay(origin, view.dir, grid.grid, grid.solid, -1))
          siblingOk = false;
        if (std::fabs(hit.t - 5.0) > 1e-12) tOk = false;  // 5 m from -5 to 0, and 12 to 7
        ++probes;
      }
    }
  }
  check(probes == 294, "pickVoxelFace: 6 views x 7x7 probes = 294 assertions");
  check(faceOk, "pickVoxelFace: every probe returns the analytic entered face (==)");
  check(cellOk, "pickVoxelFace: every probe returns the analytic boundary cell (==)");
  check(siblingOk, "pickVoxelFace.cell is element-for-element pickVoxelRay (the sibling gate)");
  check(tOk, "pickVoxelFace: the entry parameter t is the analytic slab distance");

  // Bit-stable across reruns.
  const VoxelFacePick a = pickVoxelFace({-5.0, 3.5, 3.5}, {1, 0, 0}, grid.grid, grid.solid, -1);
  const VoxelFacePick b = pickVoxelFace({-5.0, 3.5, 3.5}, {1, 0, 0}, grid.grid, grid.solid, -1);
  check(a.cell == b.cell && a.dir == b.dir && a.t == b.t, "pickVoxelFace is bit-stable");

  // (ii) a ray entering through the +x slab returns dir == 1.
  const VoxelFacePick plusX =
      pickVoxelFace({12.0, 3.5, 3.5}, {-1, 0, 0}, grid.grid, grid.solid, -1);
  check(plusX.dir == 1, "a ray entering through the +x slab returns dir == 1");

  // (ii) a ray ORIGINATING INSIDE the AABB gets the documented no-entry-face sentinel, not a
  // wrong face — its first cell was never entered through anything.
  const VoxelFacePick inside =
      pickVoxelFace({3.5, 3.5, 3.5}, {1, 0, 0}, grid.grid, grid.solid, -1);
  check(inside.cell == 3 + n * (3 + n * 3), "inside-origin ray still returns its own cell");
  check(inside.dir == -1, "inside-origin ray returns the no-entry-face sentinel (-1)");
  check(inside.t == 0.0, "inside-origin ray enters its first cell at t = 0");

  // An inside-origin ray that has to WALK does get a face, from the first crossing it makes.
  std::vector<std::uint8_t> carved = grid.solid;
  for (int k = 0; k < n; ++k)
    for (int j = 0; j < n; ++j)
      for (int i = 0; i < n; ++i)
        if (i >= 3) carved[static_cast<std::size_t>(i + n * (j + n * k))] = 0;
  const VoxelFacePick walked =
      pickVoxelFace({3.5, 3.5, 3.5}, {-1, 0, 0}, grid.grid, carved, -1);
  check(walked.cell == 2 + n * (3 + n * 3) && walked.dir == 1,
        "an inside-origin ray that walks reports the face it crossed (+x of the next cell)");

  // A miss carries the sentinel too.
  const VoxelFacePick miss =
      pickVoxelFace({-5.0, 3.5, 3.5}, {-1, 0, 0}, grid.grid, grid.solid, -1);
  check(miss.cell == -1 && miss.dir == -1, "a miss returns {-1, -1}");

  // The cutoff behaves exactly like pickVoxelRay's (the divergence is inherited, not invented —
  // which is why the M5 readout refuses to run under a cutoff at all).
  const auto g4 = cubeGrid(4, 1.0);
  const VoxelFacePick cut = pickVoxelFace({1.5, 1.5, 10.0}, {0, 0, -1}, g4.grid, g4.solid, 2);
  check(cut.cell == pickVoxelRay({1.5, 1.5, 10.0}, {0, 0, -1}, g4.grid, g4.solid, 2),
        "pickVoxelFace inherits the cutoff behaviour of pickVoxelRay exactly");
  check(cut.dir == 5, "the cutoff pick still names the face it crossed into the cell through");
}

// (iv) CadSurfaceRef::bodyIndex is inert in the raster: an ABSENT one leaves every pixel
// unchanged, and a PRESENT one changes nothing either (the renderer never reads it).
void testBodyIndexIsInert() {
  using cryostudio::CadSurfaceRef;
  using cryostudio::renderCadPreview3D;
  const cryo::TriangleMesh q = quad(-0.5, -0.5, 0.5, 0.5, 0.0);
  const std::array<double, 3> mn{-0.5, -0.5, -0.5};
  const std::array<double, 3> mx{0.5, 0.5, 0.5};
  const int w = 160, h = 120;
  const std::vector<CadSurfaceRef> plain{CadSurfaceRef{&q.positions, false}};
  std::vector<CadSurfaceRef> tagged{CadSurfaceRef{&q.positions, false}};
  tagged[0].bodyIndex = 7;
  check(renderCadPreview3D(plain, mn, mx, w, h, 35.0, 45.0) ==
            renderCadPreview3D(tagged, mn, mx, w, h, 35.0, 45.0),
        "bodyIndex is inert: the CAD raster is byte-identical with and without it");
  // And the shipped shape is preserved: ONE owned surface per body, 12 triangles each
  // (cad_plan.cpp) — the E13/P2-GUI (v) pin, restated against the new bodyIndex tagging.
  const std::vector<cryo::SourceBodySpec> bodies{die("gpu-0", 0.0, 0.0, 0.01, 0.01, 0.002),
                                                 die("gpu-1", 0.02, 0.0, 0.01, 0.01, 0.003)};
  const auto plan = cryostudio::ui::buildCadPlan(&q, {}, {}, bodies, std::nullopt);
  check(plan.surfaces.size() == 3 && plan.sourceBodyFirst == 1,
        "bodyIndex: 2 bodies add 2 surfaces after the merged shell");
  std::size_t tris = 0;
  for (std::size_t i = plan.sourceBodyFirst; i < plan.surfaces.size(); ++i)
    tris += plan.surfaces[i].positions->size() / 9;
  check(tris == 24, "bodyIndex: 2 bodies add 24 triangles across 2 surfaces");
}

void testNavigationProjection() {
  using namespace cryostudio;
  const std::array<double, 3> center{0.02, -0.01, 0.003};
  const std::array<double, 3> anchor{0.031, -0.017, 0.008};
  for (const bool ortho : {false, true}) {
    for (const auto size : {std::array<int, 2>{1600, 900}, {600, 1200}, {3200, 1800}}) {
      OrbitNavigation nav{1.0, {}, ortho, true};
      auto cam = makeOrbitCamera(center, 0.06, size[0], size[1], 35, 33, nav);
      const auto before = projectScreenPoint(cam, anchor, size[0], size[1]);
      check(before.ok, "navigation: anchor projects before zoom");
      zoomOrbitNavigation(nav, cam, size[0], size[1], before.sx, before.sy, 1.8, anchor);
      cam = makeOrbitCamera(center, 0.06, size[0], size[1], 35, 33, nav);
      const auto after = projectScreenPoint(cam, anchor, size[0], size[1]);
      check(after.ok && std::abs(after.sx - before.sx) < 1e-8 &&
            std::abs(after.sy - before.sy) < 1e-8,
            "navigation: zoom keeps a surface world anchor under cursor at every resolution");
      const auto ray = cursorRay(cam, size[0], size[1], after.sx, after.sy);
      const auto v = std::array<double, 3>{anchor[0] - ray.origin[0],
                                           anchor[1] - ray.origin[1],
                                           anchor[2] - ray.origin[2]};
      const auto cross = std::array<double, 3>{v[1]*ray.dir[2] - v[2]*ray.dir[1],
          v[2]*ray.dir[0] - v[0]*ray.dir[2], v[0]*ray.dir[1] - v[1]*ray.dir[0]};
      check(std::hypot(cross[0], cross[1], cross[2]) < 1e-12,
            "navigation: projection and cursor ray agree after zoom");
      // Pan is calibrated at the target plane, so project the target to check exact pixels.
      const auto target = cam.target;
      const auto targetBefore = projectScreenPoint(cam, target, size[0], size[1]);
      panOrbitNavigation(nav, cam, 43.5, -21.25);
      const auto panned = makeOrbitCamera(center, 0.06, size[0], size[1], 35, 33, nav);
      const auto targetAfter = projectScreenPoint(panned, target, size[0], size[1]);
      check(std::abs(targetAfter.sx - targetBefore.sx - 43.5) < 1e-8 &&
            std::abs(targetAfter.sy - targetBefore.sy + 21.25) < 1e-8,
            "navigation: pan moves the target plane with the pointer");
      // Empty-space zoom uses a point on the target plane instead of snapping to image center.
      const double px = size[0] * 0.23, py = size[1] * 0.61;
      const auto fallbackRay = cursorRay(panned, size[0], size[1], px, py);
      const std::array<double, 3> forward{-panned.view[8], -panned.view[9], -panned.view[10]};
      double num = 0, den = 0;
      for (int a = 0; a < 3; ++a) {
        num += (panned.target[a] - fallbackRay.origin[a]) * forward[a];
        den += fallbackRay.dir[a] * forward[a];
      }
      std::array<double, 3> planePoint{};
      for (int a = 0; a < 3; ++a)
        planePoint[a] = fallbackRay.origin[a] + num / den * fallbackRay.dir[a];
      zoomOrbitNavigation(nav, panned, size[0], size[1], px, py, 0.7);
      const auto zoomed = makeOrbitCamera(center, 0.06, size[0], size[1], 35, 33, nav);
      const auto planeAfter = projectScreenPoint(zoomed, planePoint, size[0], size[1]);
      check(std::abs(planeAfter.sx - px) < 1e-8 && std::abs(planeAfter.sy - py) < 1e-8,
            "navigation: empty-space zoom remains cursor centered");
    }
  }
  for (const double elevation : {-90.0, 90.0}) {
    const auto cam = makeOrbitCamera(center, 0.06, 900, 900, 0, elevation,
                                      OrbitNavigation{1.0, {}, true, true});
    const auto p = projectScreenPoint(cam, center, 900, 900);
    check(p.ok && std::abs(p.sx - 450) < 1e-8 && std::abs(p.sy - 450) < 1e-8,
          "navigation: exact top/bottom views have a valid non-degenerate basis");
    const auto a = cursorRay(cam, 900, 900, 0, 0);
    const auto b = cursorRay(cam, 900, 900, 899, 899);
    check(a.dir == b.dir && a.origin != b.origin, "orthographic picks are parallel rays");
  }
  const auto r = solidBlock(5, 5, 3, 0.001);
  const auto legacy = renderSurface3D(r, 640, 480);
  const auto defaultCamera = makeOrbitCamera({0.0025, 0.0025, 0.0015}, 0.005, 640, 480, 35, 33);
  check(legacy == renderSurface3D(r, 640, 480, 35, 33, -1, nullptr, &defaultCamera),
        "navigation: an explicit default camera preserves the CLI raster bytes");
}

void testViewportCameraControls() {
  using namespace cryostudio;
  const std::array<double, 3> modelCenter{1.2, -0.6, 0.3};
  const std::array<double, 3> selectionCenter{1.21, -0.58, 0.305};
  const OrbitBounds selection{{{1.202, -0.584, 0.304}, {1.218, -0.576, 0.306}}};
  for (const auto size : {std::array{900, 450}, std::array{300, 800}}) {
    const auto [w, h] = size;
    for (const bool ortho : {false, true}) {
      OrbitNavigation nav{2.5, {-0.008, 0.006, -0.002}, ortho, true};
      const auto camera = [&](double az = 32, double el = 45) {
        return makeOrbitCamera(modelCenter, 0.08, w, h, az, el, nav);
      };
      const auto initial = camera();
      nudgeOrbitNavigation(nav, initial, w, h, 1, -1);
      const auto nudged = projectScreenPoint(camera(), initial.target, w, h);
      const double step = 0.06 * std::min(w, h);
      check(nudged.ok && std::abs(nudged.sx - (w * 0.5 + step)) < 1e-8 &&
            std::abs(nudged.sy - (h * 0.5 - step)) < 1e-8,
            "pan nudge moves the model one screen-relative step at the current zoom");

      check(frameOrbitSelection(nav, camera(), w, h, selection), "frame accepts world bounds");
      for (const auto angles : {std::array{32, 45}, std::array{130, -35}, std::array{0, -90}}) {
        const auto framed = camera(angles[0], angles[1]);
        const auto pivot = projectScreenPoint(framed, selectionCenter, w, h);
        check(pivot.ok && std::abs(pivot.sx - w * 0.5) < 1e-8 &&
              std::abs(pivot.sy - h * 0.5) < 1e-8,
              "orbit about translated selection keeps its center fixed");
        for (int x : {0, 1}) for (int y : {0, 1}) for (int z : {0, 1}) {
          const auto corner = projectScreenPoint(framed,
              {selection[x][0], selection[y][1], selection[z][2]}, w, h);
          check(corner.ok && corner.sx > 0 && corner.sx < w && corner.sy > 0 && corner.sy < h &&
                corner.dist > framed.nearClip && corner.dist < framed.farClip,
                "framed selection stays visible as the camera orbits");
        }
      }

      const auto original = nav;
      auto invalid = selection;
      invalid[1][0] = std::numeric_limits<double>::quiet_NaN();
      check(!frameOrbitSelection(nav, camera(), w, h, invalid) && nav == original,
            "invalid bounds leave the working view intact");
      setOrbitZoom(nav, kMaxOrbitZoom * 2);
      check(nav.zoom == kMaxOrbitZoom && nav.targetOffset == original.targetOffset,
            "zoom control clamps high and retains the framed pivot");
      setOrbitZoom(nav, kMinOrbitZoom * 0.5);
      check(nav.zoom == kMinOrbitZoom, "zoom control clamps low");
      const OrbitBounds point{selectionCenter, selectionCenter};
      check(frameOrbitSelection(nav, camera(), w, h, point) && nav.zoom == 8.0,
            "a point selection has a repeatable finite close-up");
      fitOrbitNavigation(nav);
      check(nav == OrbitNavigation{1.0, {}, ortho, true}, "Fit plate restores full-model framing");
    }
  }

  OrbitNavigation nav{1.0, {}, false, true};
  for (const int sign : {-1, 1}) {
    const auto camera = makeOrbitCamera(modelCenter, 0.08, 320, 240, 0, 90 * sign, nav);
    const auto almost = makeOrbitCamera(modelCenter, 0.08, 320, 240, 0, 89.99 * sign, nav);
    const auto x = orbitAxisInView(camera, 0), y = orbitAxisInView(camera, 1);
    const auto z = orbitAxisInView(camera, 2);
    check(std::abs(x[0] - 1) < 1e-10 && std::abs(y[1] + sign) < 1e-10 &&
          std::abs(z[2] - sign) < 1e-10, "pole axis labels match the signed view basis");
    check(std::abs(orbitAxisInView(almost, 1)[1] - y[1]) < 1e-6,
          "orbiting away from a signed pole retains its screen orientation");
  }
}

void testInteractiveClipRange() {
  using namespace cryostudio;
  const auto inClip = [](const OrbitCamera& camera, const std::array<double, 3>& world) {
    std::array<double, 4> clip{};
    for (int r = 0; r < 4; ++r)
      clip[r] = camera.vp[r * 4] * world[0] + camera.vp[r * 4 + 1] * world[1] +
                camera.vp[r * 4 + 2] * world[2] + camera.vp[r * 4 + 3];
    return std::isfinite(clip[2]) && clip[3] > 0 && clip[2] >= -clip[3] && clip[2] <= clip[3];
  };
  for (const double extent : {1e-7, 0.002, 0.2}) for (const bool ortho : {false, true}) {
    const auto camera = makeOrbitCamera({0, 0, 0}, extent, 1200, 800, 35, 33,
                                          OrbitNavigation{100, {}, ortho, true});
    check(camera.nearClip > 0 && camera.nearClip < camera.distance,
          "interactive near clip scales below the eye distance at high zoom");
    check(inClip(camera, {0, 0, 0}), "tiny and high-zoom model centers survive GPU clip depth");
    const std::array<double, 3> back{-0.5 * extent * camera.view[8],
                                     -0.5 * extent * camera.view[9],
                                     -0.5 * extent * camera.view[10]};
    check(inClip(camera, back), "high zoom keeps the model far side within GPU clip depth");
    check(projectScreenPoint(camera, {0, 0, 0}, 1200, 800).ok,
          "shared overlay projection supports tiny models with the scaled near clip");
  }
  const auto panned = makeOrbitCamera({0, 0, 0}, 0.002, 1200, 800, 0, 0,
      OrbitNavigation{100, {0, -0.5, 0}, false, true});
  check(inClip(panned, {0, 0, 0}), "far clip retains distant model geometry after a large target shift");
  const auto legacy = makeOrbitCamera({0, 0, 0}, 0.002, 640, 480, 35, 33);
  check(legacy.nearClip == 1e-4 && legacy.farClip == 10.0 * legacy.distance,
        "CLI camera preserves historical clip constants");
}

}  // namespace

int main() {
  {
    cryo::PlateSimResult result;result.ok=true;
    auto field=std::make_shared<cryo::AdaptivePlateField>();
    cryo::AdaptivePlateCell cell;cell.min={0,0,0};cell.max={.01,.01,.005};cell.temperature=320;
    field->cells.push_back(cell);
    for(uint8_t axis=0;axis<3;++axis)for(int8_t sign:{int8_t{-1},int8_t{1}}) {
      cryo::AdaptivePlatePatch patch;patch.axis=axis;patch.direction=sign;patch.min=cell.min;patch.max=cell.max;
      patch.min[axis]=patch.max[axis]=sign<0?cell.min[axis]:cell.max[axis];field->patches.push_back(patch);
    }
    result.adaptive=field;
    const auto pixels=cryostudio::renderSurface3D(result,160,120);
    const std::array<uint8_t,4> background{28,28,34,255};
    check(std::count_if(pixels.begin(),pixels.end(),[&](const auto& p){return p!=background;})>100,
          "adaptive physical exterior patches produce a nonempty software export");
    check(pixels==cryostudio::renderSurface3D(result,160,120) && result.T.empty() && result.grid.nx==0,
          "adaptive export repeats without inventing uniform solver storage");
  }
  testBuildCadPlan();
  testSourceBodyBoxMesh();
  testBuildCadPlanBodies();
  testCadPreviewTint();
  testOrbitCameraBelow();
  testProjection();
  testCadPreview();
  testSurfaceOverlayAndUnderside();
  testCursorRayCenter();
  testPickVoxelRay();
  testPickSurfaceVoxelAlignsWithRender();
  testPickVoxelFace();
  testBodyIndexIsInert();
  testNavigationProjection();
  testViewportCameraControls();
  testInteractiveClipRange();
  if (failures == 0) std::printf("render3d_test: OK\n");
  return failures == 0 ? 0 : 1;
}
