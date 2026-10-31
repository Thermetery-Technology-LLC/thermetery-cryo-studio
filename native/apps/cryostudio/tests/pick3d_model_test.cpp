// ============================================================================================
// pick3d_model_test.cpp — E14/M5: the pre-solve 3-D pick model (ray-triangle over CadSurfaceRef,
// owner attribution, the plate-local u/v readout, the cutoff refusal). Framework-free.
//
// The per-frame hover BUDGET (M5 acceptance (vii)) is measured here over the largest committed
// assembly mesh (validation/meshes/cpu-evap.stl, 5,934 triangles) — chrono is legal in tests/,
// which sits OUTSIDE the ui/platelab directory cryostudio::determinism_guard scans.
// ============================================================================================
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

#include "cryo/app/units.hpp"
#include "cryo/plate/stl.hpp"
#include "cryo/types.hpp"
#include "render3d.hpp"
#include "ui/platelab/cad_plan.hpp"
#include "ui/platelab/pick3d_model.hpp"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++failures;
}

using cryostudio::CadSurfaceRef;
using cryostudio::ui::CadPlan;
using cryostudio::ui::CadRayHit;
using cryostudio::ui::Pick3dReadout;
using cryostudio::ui::PickOwnerKind;
using cryostudio::ui::pickCadSurfaces;
using Vec3 = std::array<double, 3>;

cryo::SourceBodySpec die(const char* id, double x, double y, double w, double d, double h) {
  cryo::SourceBodySpec b;
  b.id = id;
  b.x = x;
  b.y = y;
  b.w = w;
  b.d = d;
  b.h = h;
  b.power = 100.0;
  return b;
}

// --------------------------------------------------------------------------------------------
// (iii) ray-triangle against sourceBodyBoxMesh's 12 triangles: the analytic face, and a hit `t`
// within 1e-12 of hand-computed, for all six face normals.
// --------------------------------------------------------------------------------------------
void testRayTriangleBox() {
  // A box spanning x [0.01, 0.03], y [0.02, 0.05], z [-0.004, 0]: bounds-min is the origin, so
  // sourceBodyBoxMesh hangs it from z = 0 downward (D-E13-2).
  const cryo::SourceBodySpec body = die("gpu-0", 0.01, 0.02, 0.02, 0.03, 0.004);
  const cryo::TriangleMesh box = cryostudio::ui::sourceBodyBoxMesh(body, std::nullopt);
  check(box.positions.size() == 12 * 9, "sourceBodyBoxMesh: 12 triangles");
  const std::vector<CadSurfaceRef> surfaces{CadSurfaceRef{&box.positions, false}};

  // Centre of the box, and the six axis-aligned approaches to it from 1 m away.
  const Vec3 c{0.02, 0.035, -0.002};
  // The mesh stores f32 positions, so the hand-computed distance is to the f32-ROUNDED plane —
  // that rounding is the whole reason stl.hpp pins single-rounding, and pretending the plane is
  // at the exact authored decimal would be a fabricated pin (float(0.01) = 0.00999999977648…).
  struct Probe {
    Vec3 from;
    Vec3 dir;
    std::int32_t face;
    int axis;
    double plane;  // authored coordinate of the entered plane, before the f32 store
  };
  const Probe probes[6] = {
      {{c[0] - 1.0, c[1], c[2]}, {1, 0, 0}, 0, 0, 0.01},    // enters the -x face at x = 0.01
      {{c[0] + 1.0, c[1], c[2]}, {-1, 0, 0}, 1, 0, 0.03},   // enters the +x face at x = 0.03
      {{c[0], c[1] - 1.0, c[2]}, {0, 1, 0}, 2, 1, 0.02},    // -y face at y = 0.02
      {{c[0], c[1] + 1.0, c[2]}, {0, -1, 0}, 3, 1, 0.05},   // +y face at y = 0.05
      {{c[0], c[1], c[2] - 1.0}, {0, 0, 1}, 4, 2, -0.004},  // -z face at z = -0.004
      {{c[0], c[1], c[2] + 1.0}, {0, 0, -1}, 5, 2, 0.0},    // +z face at z = 0 (the mating plane)
  };
  for (const Probe& p : probes) {
    const CadRayHit hit = pickCadSurfaces(surfaces, p.from, p.dir);
    const double planeF32 = static_cast<double>(static_cast<float>(p.plane));
    const double expectT = std::fabs(planeF32 - p.from[static_cast<std::size_t>(p.axis)]);
    check(hit.hit, "box pick: every axis-aligned approach hits");
    check(hit.dir == p.face, "box pick: the ENTERED face is the analytic one");
    check(std::fabs(hit.t - expectT) <= 1e-12, "box pick: hit t matches hand-computed to 1e-12");
    check(std::fabs(hit.point[static_cast<std::size_t>(p.axis)] - planeF32) <= 1e-12,
          "box pick: the hit point lies on the f32 face plane");
    // The oriented normal points back along the ray (outward from the entered face).
    check(hit.normal[static_cast<std::size_t>(p.face / 2)] * p.dir[static_cast<std::size_t>(
              p.face / 2)] < 0.0,
          "box pick: the normal is oriented AGAINST the ray");
  }

  // A grazing ray at 89.9 degrees from the -z face normal, aimed so it passes just OUTSIDE the
  // box rather than through it, must MISS — not name a wrong face. tan(89.9deg) = 572.96, so
  // from 1 mm below the underside plane the ray travels 0.573 m in x while rising 1 mm; started
  // 1 mm outside the -x wall it is long gone before it could reach any facet.
  const double rad = 89.9 * 3.14159265358979323846 / 180.0;
  const Vec3 grazeDir{std::sin(rad), 0.0, std::cos(rad)};
  const Vec3 grazeFrom{0.01 - 0.001, c[1], -0.004 - 0.001};
  const CadRayHit graze = pickCadSurfaces(surfaces, grazeFrom, grazeDir);
  check(!graze.hit, "grazing 89.9deg ray misses rather than naming a wrong face");

  // A ray aimed away from the box misses.
  const CadRayHit away = pickCadSurfaces(surfaces, {c[0] - 1.0, c[1], c[2]}, {-1, 0, 0});
  check(!away.hit, "a ray pointing away from the box misses");

  // Determinism: the same query twice is bit-identical.
  const CadRayHit a = pickCadSurfaces(surfaces, probes[5].from, probes[5].dir);
  const CadRayHit b = pickCadSurfaces(surfaces, probes[5].from, probes[5].dir);
  check(a.hit == b.hit && a.surface == b.surface && a.triangle == b.triangle && a.t == b.t &&
            a.dir == b.dir && a.point == b.point,
        "ray-triangle pick is bit-stable across reruns");
}

// A tilted facet has no face to author against.
void testTiltedFacet() {
  cryo::TriangleMesh m;
  m.positions = {0.0f, 0.0f, 0.0f, 0.02f, 0.0f, 0.0f, 0.0f, 0.02f, 0.02f};
  const std::vector<CadSurfaceRef> surfaces{CadSurfaceRef{&m.positions, false}};
  const CadRayHit hit = pickCadSurfaces(surfaces, {0.004, 0.004, 1.0}, {0, 0, -1});
  check(hit.hit, "tilted facet: the ray does hit it");
  check(hit.dir == -1, "tilted facet: no axis-aligned face is claimed");
  CadPlan plan;
  plan.surfaces = surfaces;
  plan.sourceBodyFirst = 1;
  const Pick3dReadout r = cryostudio::ui::cadPickReadout(plan, hit, {}, {0, 0, 0});
  check(!r.valid, "tilted facet: the readout is not valid");
  check(r.text == std::string("plate \xC2\xB7 no axis-aligned face under the cursor"),
        "tilted facet: the pinned no-face readout");
}

// --------------------------------------------------------------------------------------------
// Ghost surfaces (hidden imported bodies) are not pickable by default.
// --------------------------------------------------------------------------------------------
void testGhostSkipped() {
  cryo::TriangleMesh q;
  q.positions = {0.0f, 0.0f, 0.0f, 0.02f, 0.0f, 0.0f, 0.02f, 0.02f, 0.0f,
                 0.0f, 0.0f, 0.0f, 0.02f, 0.02f, 0.0f, 0.0f, 0.02f, 0.0f};
  const std::vector<CadSurfaceRef> hidden{CadSurfaceRef{&q.positions, true}};
  check(!pickCadSurfaces(hidden, {0.01, 0.01, 1.0}, {0, 0, -1}).hit,
        "a ghost (hidden) surface is not picked");
  check(pickCadSurfaces(hidden, {0.01, 0.01, 1.0}, {0, 0, -1}, true).hit,
        "…unless includeGhost is asked for");
}

// --------------------------------------------------------------------------------------------
// Owner attribution + (vi) the plate-local readback and its agreement with the 2-D editor.
// --------------------------------------------------------------------------------------------
void testOwnerAndReadout() {
  const cryo::TriangleMesh shell = [] {
    cryo::TriangleMesh m;  // a 60x60 mm plate top face at z = 0.008, bbox min at the origin
    m.positions = {0.0f,  0.0f,  0.008f, 0.06f, 0.0f,  0.008f, 0.06f, 0.06f, 0.008f,
                   0.0f,  0.0f,  0.008f, 0.06f, 0.06f, 0.008f, 0.0f,  0.06f, 0.008f};
    return m;
  }();
  const std::vector<cryo::SourceBodySpec> bodies{die("gpu-0", 0.01, 0.02, 0.02, 0.03, 0.004),
                                                 die("gpu-1", 0.035, 0.02, 0.01, 0.01, 0.002)};
  const CadPlan plan = cryostudio::ui::buildCadPlan(&shell, {}, {}, bodies, std::nullopt);
  check(plan.surfaces.size() == 3 && plan.sourceBodyFirst == 1,
        "plan: one merged shell then two source-body boxes");
  check(!plan.surfaces[0].bodyIndex.has_value(), "plan: the merged shell is unattributed");
  check(plan.surfaces[1].bodyIndex == 0 && plan.surfaces[2].bodyIndex == 1,
        "plan: each source-body surface carries its sourceBodies index");

  const Vec3 datum{0.0, 0.0, 0.0};  // mesh bbox min = the load map's plate-local origin

  // Straight down onto the plate's top face at (x, y) = (50, 40) mm.
  Pick3dReadout r = cryostudio::ui::cadPickReadoutFromRay(plan, bodies, datum,
                                                          {0.05, 0.04, 1.0}, {0, 0, -1}, -1);
  check(r.valid && r.owner.kind == PickOwnerKind::Plate, "readout: the plate shell is 'plate'");
  check(r.dir == 5 && r.faceText == "+z", "readout: a downward ray enters the +z face");
  check(std::fabs(r.u - 50.0) <= 1e-9 && std::fabs(r.v - 40.0) <= 1e-9,
        "readout: plate-local u/v == (world - datum)*1e3 to 1e-9");
  check(r.uAxis == 'x' && r.vAxis == 'y', "readout: a z face is parameterised (x, y)");
  // Byte-pinned line, and the mm values are exactly what the 2-D load-map editor prints for the
  // same point (both go through cryo::app::fmtMm of the SAME plate-local metre offset).
  check(r.text == std::string("plate \xC2\xB7 +z \xC2\xB7 x 50 mm, y 40 mm"),
        "readout: the pinned plate/+z line");
  check(cryo::app::fmtMm(0.05, 1) == "50 mm" && cryo::app::fmtMm(0.04, 1) == "40 mm",
        "readout: the 2-D editor's formatter agrees for the same point");

  // Straight down onto gpu-0's underside — no: downward from ABOVE hits the plate first. Come
  // from BELOW instead, entering gpu-0's -z (exposed die underside) at z = -0.004.
  r = cryostudio::ui::cadPickReadoutFromRay(plan, bodies, datum, {0.02, 0.035, -1.0}, {0, 0, 1},
                                            -1);
  check(r.valid && r.owner.kind == PickOwnerKind::SourceBody && r.owner.index == 0 &&
            r.owner.id == "gpu-0",
        "readout: a die is named by its authored id");
  check(r.dir == 4 && r.text == std::string("body gpu-0 \xC2\xB7 -z \xC2\xB7 x 20 mm, y 35 mm"),
        "readout: the pinned die/-z line");

  // A SIDE face is parameterised (y, z) per D-E14-7 ascending-world-axis order.
  r = cryostudio::ui::cadPickReadoutFromRay(plan, bodies, datum, {-1.0, 0.035, -0.002}, {1, 0, 0},
                                            -1);
  check(r.valid && r.dir == 0 && r.uAxis == 'y' && r.vAxis == 'z',
        "readout: a -x face is parameterised (y, z) — D-E14-7");
  check(std::fabs(r.u - 35.0) <= 1e-9 && std::fabs(r.v + 2.0) <= 1e-9,
        "readout: side-face u/v are the remaining axes, ascending");

  // A miss reports nothing and is not 'disabled'.
  r = cryostudio::ui::cadPickReadoutFromRay(plan, bodies, datum, {0.05, 0.04, 1.0}, {0, 0, 1}, -1);
  check(!r.valid && r.disabledReason.empty() && r.text.empty(), "readout: a miss is silent");

  // Split-component surfaces are named by component index.
  const std::vector<cryo::TriangleMesh> split{shell, shell};
  const CadPlan comps = cryostudio::ui::buildCadPlan(nullptr, split, {1});
  check(comps.surfaces.size() == 2 && comps.sourceBodyFirst == 2,
        "plan: two split components, no source bodies");
  const Pick3dReadout c =
      cryostudio::ui::cadPickReadoutFromRay(comps, {}, datum, {0.05, 0.04, 1.0}, {0, 0, -1}, -1);
  check(c.valid && c.owner.kind == PickOwnerKind::ImportedComponent && c.owner.index == 0,
        "readout: a split component is named by its index");
  check(c.text == std::string("component 0 \xC2\xB7 +z \xC2\xB7 x 50 mm, y 40 mm"),
        "readout: the pinned component line");

  // E14/M6: a TAGGED split component is drawn once, tinted, after sourceBodyFirst, and owned by
  // its SOURCE-BODY index — the only route by which Place region can pick a component die. The
  // gpu-0 box stands in for the component mesh so the pick reads back the pinned die line.
  const std::vector<cryo::TriangleMesh> parts{
      shell, cryostudio::ui::sourceBodyBoxMesh(bodies[0], std::nullopt)};
  cryo::SourceBodySpec taggedDie = bodies[0];
  taggedDie.component = 1;
  const std::vector<cryo::SourceBodySpec> tagged{taggedDie};
  const CadPlan t = cryostudio::ui::buildCadPlan(nullptr, parts, {}, tagged, std::nullopt);
  check(t.surfaces.size() == 2 && t.sourceBodyFirst == 1 && t.owned.empty(),
        "tagged plan: the plate component, then the tagged component once, no fabricated box");
  check(t.surfaces[0].positions == &parts[0].positions && t.surfaces[0].bodyIndex == 0 &&
            !t.surfaces[0].tint,
        "tagged plan: the untagged component keeps its component index and no tint");
  check(t.surfaces[1].positions == &parts[1].positions && t.surfaces[1].bodyIndex == 0 &&
            t.surfaces[1].tint == cryostudio::ui::kSourceBodyTint && !t.surfaces[1].ghost,
        "tagged plan: the tagged component is re-owned by source body 0 with the body tint");
  const Pick3dReadout tr = cryostudio::ui::cadPickReadoutFromRay(
      t, tagged, datum, {0.02, 0.035, -1.0}, {0, 0, 1}, -1);
  check(tr.valid && tr.owner.kind == PickOwnerKind::SourceBody && tr.owner.index == 0 &&
            tr.owner.id == "gpu-0" &&
            tr.text == std::string("body gpu-0 \xC2\xB7 -z \xC2\xB7 x 20 mm, y 35 mm"),
        "tagged plan: a click on the component die resolves to its source body");
  // Hidden or out of range: neither the component nor a substitute box is drawn.
  const CadPlan hiddenTagged = cryostudio::ui::buildCadPlan(nullptr, parts, {1}, tagged, std::nullopt);
  check(hiddenTagged.surfaces.size() == 1 && hiddenTagged.sourceBodyFirst == 1 &&
            hiddenTagged.owned.empty() && hiddenTagged.surfaces[0].bodyIndex == 0,
        "tagged plan: a hidden tagged component is not drawn, not ghosted, and not boxed");
  taggedDie.component = 5;
  const CadPlan stale = cryostudio::ui::buildCadPlan(nullptr, parts, {}, {taggedDie}, std::nullopt);
  check(stale.surfaces.size() == 2 && stale.sourceBodyFirst == 2 && stale.owned.empty(),
        "tagged plan: an out-of-range component erases nothing and fabricates no box");
}

// --------------------------------------------------------------------------------------------
// (v) the picker is OFF under a z-cutoff, with a pinned string.
// --------------------------------------------------------------------------------------------
void testCutoffRefusal() {
  const char* off = cryostudio::ui::pick3dDisabledReason(0);
  check(off != nullptr, "cutoff 0 disables the face picker");
  check(cryostudio::ui::pick3dDisabledReason(4) != nullptr, "a positive cutoff disables it too");
  check(cryostudio::ui::pick3dDisabledReason(-1) == nullptr, "the -1 full-solid sentinel is on");
  const std::string pinned =
      "Face pick is off while the z-cutoff is active \xE2\x80\x94 under a cutoff the pick can "
      "name a voxel the view never painted.";
  check(std::string(off) == pinned, "the disabled reason is byte-pinned");
  // A cutoff left over from a dropped result never gates the pre-solve CAD preview (it draws no
  // cutoff and offers no slider); the voxel views keep it.
  check(cryostudio::ui::placementPickCutoff(true, 3) == -1 &&
            cryostudio::ui::pick3dDisabledReason(cryostudio::ui::placementPickCutoff(true, 3)) ==
                nullptr,
        "the CAD preview ignores a stale z-cutoff");
  check(cryostudio::ui::placementPickCutoff(false, 3) == 3 &&
            cryostudio::ui::placementPickCutoff(false, -1) == -1,
        "post-solve voxel views keep their cutoff");

  cryo::TriangleMesh q;
  q.positions = {0.0f, 0.0f, 0.0f, 0.02f, 0.0f, 0.0f, 0.02f, 0.02f, 0.0f,
                 0.0f, 0.0f, 0.0f, 0.02f, 0.02f, 0.0f, 0.0f, 0.02f, 0.0f};
  CadPlan plan;
  plan.surfaces.push_back(CadSurfaceRef{&q.positions, false});
  plan.sourceBodyFirst = 1;
  const Pick3dReadout r =
      cryostudio::ui::cadPickReadoutFromRay(plan, {}, {0, 0, 0}, {0.01, 0.01, 1.0}, {0, 0, -1}, 3);
  check(!r.valid && r.disabledReason == pinned && r.text == pinned,
        "under a cutoff the readout refuses with the pinned string instead of picking");

  cryo::VoxelGridInfo grid{4, 4, 4, 0.001, {0.0, 0.0, 0.0}};
  const Pick3dReadout v =
      cryostudio::ui::voxelPickReadout(grid, cryostudio::VoxelFacePick{5, 4, 0.0}, {0, 0, 0}, 2);
  check(!v.valid && v.disabledReason == pinned, "the voxel readout refuses under a cutoff too");
}

// --------------------------------------------------------------------------------------------
// (vi) the POST-solve voxel readout reads back (world - grid.origin)*1e3.
// --------------------------------------------------------------------------------------------
void testVoxelReadout() {
  // 60x60x8 cells of 1 mm, origin at the mesh bbox min.
  const cryo::VoxelGridInfo grid{60, 60, 8, 0.001, {0.0, 0.0, 0.0}};
  const int i = 12, j = 30, k = 7;
  const std::int32_t cell = i + 60 * (j + 60 * k);
  // Entered through +z: the authored point is the face plane, not the cell centre.
  const Pick3dReadout r = cryostudio::ui::voxelPickReadout(
      grid, cryostudio::VoxelFacePick{cell, 5, 0.0}, {grid.origin[0], grid.origin[1], grid.origin[2]},
      -1);
  check(r.valid && r.dir == 5, "voxel readout: +z");
  check(std::fabs(r.u - 12.5) <= 1e-9 && std::fabs(r.v - 30.5) <= 1e-9,
        "voxel readout: in-plane u/v are the cell CENTRES in plate-local mm");
  check(r.text == std::string("plate \xC2\xB7 +z \xC2\xB7 x 12.5 mm, y 30.5 mm"),
        "voxel readout: the pinned line");
  // A no-entry-face pick (ray born inside the solid) names no face.
  const Pick3dReadout inside =
      cryostudio::ui::voxelPickReadout(grid, cryostudio::VoxelFacePick{cell, -1, 0.0},
                                       {0, 0, 0}, -1);
  check(!inside.valid && inside.faceText == "no face",
        "voxel readout: the no-entry-face sentinel produces no face");
  // A miss is silent.
  check(!cryostudio::ui::voxelPickReadout(grid, cryostudio::VoxelFacePick{}, {0, 0, 0}, -1).valid,
        "voxel readout: a miss is silent");
}

// --------------------------------------------------------------------------------------------
// The whole pre-solve path the panel runs, headless: makeCadPreviewCamera (the SAME framing
// renderCadPreview3D rasterizes with) -> cursorRay -> pickCadSurfaces -> readout. This is what
// makes the M5 demo verifiable without a window.
// --------------------------------------------------------------------------------------------
void testCameraIntegration() {
  cryo::TriangleMesh shell;  // a 60x60 mm plate top face at z = 8 mm, bbox min at the origin
  shell.positions = {0.0f,  0.0f,  0.008f, 0.06f, 0.0f,  0.008f, 0.06f, 0.06f, 0.008f,
                     0.0f,  0.0f,  0.008f, 0.06f, 0.06f, 0.008f, 0.0f,  0.06f, 0.008f};
  CadPlan plan;
  plan.surfaces.push_back(CadSurfaceRef{&shell.positions, false});
  plan.sourceBodyFirst = 1;
  const Vec3 mn{0.0, 0.0, 0.0};
  const Vec3 mx{0.06, 0.06, 0.008};
  const int w = 640, h = 480;
  // The default orbit the viewport opens on (plate_viewport_model kDefaultAzimuth/Elevation).
  const cryostudio::OrbitCamera cam = cryostudio::makeCadPreviewCamera(mn, mx, w, h, 35.0, 33.0);
  const cryostudio::CursorRay ray = cryostudio::cursorRay(cam, w, h, w / 2.0, h / 2.0);
  const Pick3dReadout r = cryostudio::ui::cadPickReadoutFromRay(plan, {}, mn, ray.origin, ray.dir,
                                                                -1);
  check(r.valid, "camera integration: the centre pixel picks the preview");
  check(r.dir == 5 && r.owner.kind == PickOwnerKind::Plate,
        "camera integration: from above, the centre pixel lands on the plate's +z face");
  // The centre pixel unprojects to the look-at target — the framing BOX centre, at z = 4 mm,
  // which is BELOW the facet — so the readback is the analytic crossing of that ray with the
  // z = 8 mm plane, not the plate mid-point. Hand-compute it and match to 1e-9 mm.
  const double zPlane = static_cast<double>(static_cast<float>(0.008));
  const double tPlane = (zPlane - ray.origin[2]) / ray.dir[2];
  const double expectU = (ray.origin[0] + ray.dir[0] * tPlane - mn[0]) * 1e3;
  const double expectV = (ray.origin[1] + ray.dir[1] * tPlane - mn[1]) * 1e3;
  check(std::fabs(r.u - expectU) <= 1e-9 && std::fabs(r.v - expectV) <= 1e-9,
        "camera integration: u/v are the analytic ray-plane crossing in plate-local mm");
  // Both inside the 60 mm footprint, i.e. the readback is a coordinate a user could type.
  check(r.u > 0.0 && r.u < 60.0 && r.v > 0.0 && r.v < 60.0,
        "camera integration: the readback lands inside the plate footprint");
  // Orbiting BELOW the plate (negative elevation is reachable — render3d BUG 2) hits -z instead.
  const cryostudio::OrbitCamera below =
      cryostudio::makeCadPreviewCamera(mn, mx, w, h, 35.0, -33.0);
  const cryostudio::CursorRay rayBelow = cryostudio::cursorRay(below, w, h, w / 2.0, h / 2.0);
  const Pick3dReadout rb =
      cryostudio::ui::cadPickReadoutFromRay(plan, {}, mn, rayBelow.origin, rayBelow.dir, -1);
  check(rb.valid && rb.dir == 4,
        "camera integration: from below, the same pixel enters the -z side of the same facet");
}

// --------------------------------------------------------------------------------------------
// (vii) per-frame hover budget over the largest committed assembly mesh.
// --------------------------------------------------------------------------------------------
void testHoverBudget() {
  const char* dir = std::getenv("CRYO_VALIDATION_DIR");
  if (dir == nullptr) {
    std::fprintf(stderr, "SKIP: CRYO_VALIDATION_DIR unset — hover budget not measured\n");
    return;
  }
  const std::string path = std::string(dir) + "/meshes/cpu-evap.stl";
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    std::fprintf(stderr, "SKIP: %s unreadable — hover budget not measured\n", path.c_str());
    return;
  }
  const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)),
                                        std::istreambuf_iterator<char>());
  const cryo::TriangleMesh mesh = cryo::plate::parseSTL(bytes);
  // REALIZED on the first run (2026-09-26) and pinned: validation/meshes/cpu-evap.stl is the
  // largest committed assembly mesh and parses to exactly this many triangles.
  constexpr std::size_t kRealizedAssemblyTriangles = 5934;
  const std::size_t tris = mesh.positions.size() / 9;
  check(tris == kRealizedAssemblyTriangles,
        "hover budget: the committed assembly mesh parses to its realized triangle count");
  const cryo::plate::MeshBounds bb = cryo::plate::meshBounds(mesh);
  const std::vector<CadSurfaceRef> surfaces{CadSurfaceRef{&mesh.positions, false}};

  // 64 rays spread over the footprint, straight down — the shape of a hover sweep.
  std::vector<std::array<Vec3, 2>> rays;
  rays.reserve(64);
  for (int a = 0; a < 8; ++a)
    for (int b = 0; b < 8; ++b) {
      const double fx = (a + 0.5) / 8.0, fy = (b + 0.5) / 8.0;
      rays.push_back({Vec3{bb.min[0] + fx * (bb.max[0] - bb.min[0]),
                           bb.min[1] + fy * (bb.max[1] - bb.min[1]), bb.max[2] + 1.0},
                      Vec3{0, 0, -1}});
    }
  int hits = 0;
  const auto t0 = std::chrono::steady_clock::now();
  for (const auto& r : rays) hits += pickCadSurfaces(surfaces, r[0], r[1]).hit ? 1 : 0;
  const auto t1 = std::chrono::steady_clock::now();
  const double perPickMs =
      std::chrono::duration<double, std::milli>(t1 - t0).count() / static_cast<double>(rays.size());
  check(hits > 0, "hover budget: the sweep actually hits the mesh");
  // REALIZED on this DGX Spark (arm64, gcc 13.3, dev-linux-gcc, six lanes sharing the box) over
  // five runs of the 64-ray sweep: 0.0162 / 0.0164 / 0.0165 / 0.0506 / 0.0527 ms per pick at
  // 5,934 triangles — 75x to 240x under budget, so brute force stands and M6 needs no BVH.
  // The GATE is the acceptance budget itself (a quarter of the 60 fps frame), not the realized
  // number: pinning 0.016 ms would only measure how loaded this shared box happens to be.
  constexpr double kRealizedMedianMsPerPick = 0.0165;  // realized 2026-09-26, reported, not gated
  static_cast<void>(kRealizedMedianMsPerPick);
  constexpr double kHoverBudgetMs = 4.0;  // M5 acceptance (vii): a quarter of a 60 fps frame
  std::fprintf(stderr, "hover pick: %zu triangles, %.4f ms/pick over %zu rays\n", tris, perPickMs,
               rays.size());
  check(perPickMs < kHoverBudgetMs,
        "hover budget: a per-frame pick over the largest assembly mesh < 4 ms");
}

}  // namespace

int main() {
  {
    const std::array<std::array<double,3>,2> bounds{{{0,0,0},{.06,.06,.008}}};
    const cryo::IhsBlockSpec ihs{.01,.02,.03,.02,.5};
    auto plan=cryostudio::ui::buildCadPlan(nullptr,{}, {},{},bounds,ihs);
    check(plan.ihsSurface && plan.owned.size()==1 && plan.surfaces.size()==1,
          "authored IHS adds exact CAD geometry without a solver grid");
    if(plan.ihsSurface) {
      const auto owner=cryostudio::ui::cadPickOwner(plan,*plan.ihsSurface,{});
      check(owner.kind==cryostudio::ui::PickOwnerKind::Plate && owner.id=="IHS slab",
            "IHS CAD surface is named separately from bare plate and source body");
      const auto& positions=*plan.surfaces[*plan.ihsSurface].positions;
      double minimum=0;for(std::size_t offset=2;offset<positions.size();offset+=3)minimum=std::min(minimum,static_cast<double>(positions[offset]));
      check(std::abs(minimum+.0005)<1e-10,"IHS CAD thickness stays physical rather than rounding to manual voxel size");
    }
  }
  testRayTriangleBox();
  testTiltedFacet();
  testGhostSkipped();
  testOwnerAndReadout();
  testCutoffRefusal();
  testVoxelReadout();
  testCameraIntegration();
  testHoverBudget();
  if (failures == 0) std::printf("pick3d_model_test: OK\n");
  return failures == 0 ? 0 : 1;
}
