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

void testLoadStackOverlay() {
  using cryostudio::renderCadPreview3D;
  using cryostudio::RenderBox3D;
  using cryostudio::renderSurface3D;

  const int w = 200, h = 160;
  RenderBox3D previewIhs;
  previewIhs.bounds = {{{-0.3, -0.25, -0.08}, {0.3, 0.25, 0.0}}};
  previewIhs.colorRgb = {0x53, 0xd7, 0xf0};
  previewIhs.opacity = 0.28;
  previewIhs.layer = 1;
  RenderBox3D previewSource = previewIhs;
  previewSource.colorRgb = {0xff, 0x8a, 0x2a};
  previewSource.opacity = 0.72;
  previewSource.layer = 2;
  const std::vector<RenderBox3D> ihsOnlyStack{previewIhs};
  const std::vector<RenderBox3D> layeredStack{previewIhs, previewSource};
  const std::vector<RenderBox3D> reversedStack{previewSource, previewIhs};
  const std::array<double, 3> mn{-0.5, -0.5, -0.1};
  const std::array<double, 3> mx{0.5, 0.5, 0.05};
  const auto ihsOnly = renderCadPreview3D({}, mn, mx, w, h, 35.0, 33.0, &ihsOnlyStack);
  const auto layered = renderCadPreview3D({}, mn, mx, w, h, 35.0, 33.0, &layeredStack);
  const auto reversed = renderCadPreview3D({}, mn, mx, w, h, 35.0, 33.0, &reversedStack);
  check(std::any_of(ihsOnly.begin(), ihsOnly.end(), [](const auto& pixel) { return !isBg(pixel); }),
        "IHS preview: a box renders without requiring CAD surfaces");
  check(ihsOnly != layered,
        "load-stack preview: the source/hot footprint remains visible over the IHS");
  check(layered == reversed,
        "load-stack preview: explicit layers make IHS/source composition order-independent");

  // Post-solve thermal path, not merely the CAD preview: the IHS sits immediately below the
  // opaque temperature grid and a covered source/hot footprint below that. Both remain visible
  // in the heat-map composition, with deterministic bytes on repeat.
  const cryo::PlateSimResult block = solidBlock(4, 4, 4, 0.001);
  RenderBox3D solvedIhs;
  solvedIhs.bounds = {{{0.00025, 0.00025, -0.003}, {0.00375, 0.00375, 0.0}}};
  solvedIhs.colorRgb = previewIhs.colorRgb;
  solvedIhs.opacity = previewIhs.opacity;
  solvedIhs.layer = previewIhs.layer;
  RenderBox3D solvedSource;
  solvedSource.bounds = {{{0.00075, 0.00075, -0.004}, {0.00325, 0.00325, -0.003}}};
  solvedSource.colorRgb = previewSource.colorRgb;
  solvedSource.opacity = previewSource.opacity;
  solvedSource.layer = previewSource.layer;
  const std::vector<RenderBox3D> solvedIhsOnly{solvedIhs};
  const std::vector<RenderBox3D> solvedStack{solvedIhs, solvedSource};
  const auto plain = renderSurface3D(block, w, h, 35.0, 33.0, -1, nullptr, nullptr);
  const auto withIhs =
      renderSurface3D(block, w, h, 35.0, 33.0, -1, nullptr, &solvedIhsOnly);
  const auto withStack =
      renderSurface3D(block, w, h, 35.0, 33.0, -1, nullptr, &solvedStack);
  const auto withStackAgain =
      renderSurface3D(block, w, h, 35.0, 33.0, -1, nullptr, &solvedStack);
  check(plain != withIhs,
        "solved thermal heat map: the below-plate IHS remains visible over field pixels");
  check(withIhs != withStack,
        "solved thermal heat map: the source/hot footprint remains visible with IHS underneath");
  check(withStack == withStackAgain,
        "solved thermal heat map: repeated field/load-stack depth composition is deterministic");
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

}  // namespace

int main() {
  testBuildCadPlan();
  testOrbitCameraBelow();
  testProjection();
  testCadPreview();
  testLoadStackOverlay();
  testSurfaceOverlayAndUnderside();
  testCursorRayCenter();
  testPickVoxelRay();
  testPickSurfaceVoxelAlignsWithRender();
  if (failures == 0) std::printf("render3d_test: OK\n");
  return failures == 0 ? 0 : 1;
}
