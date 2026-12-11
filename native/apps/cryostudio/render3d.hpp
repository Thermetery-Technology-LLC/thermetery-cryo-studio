// ============================================================================================
// render3d.hpp — CPU software 3D render of the solved plate's SURFACE VOXELS (and, E7ζ, the
// translucent CAD surface preview/overlay that mirrors the web Plate Lab viewport).
//
// A painter's-algorithm splat from an orbiting camera, each surface voxel shaded by its
// exposed-face normal and colored by temperature (viz::tempColor over the finite range). Pure,
// deterministic, host-side — no Vulkan. This is the offscreen artifact behind `--dump-3d` and the
// interactive viewport texture. Reuses viz::extractSurfaceVoxels + the same color ramp the GPU
// path would sample, so the 3D structure (top surface + channel openings + the base/CPU-contact
// face) is faithful.
//
// The CAD surface (imported/derived TriangleMesh soup) is rasterized through the SAME orbit
// camera so the pre-solve preview, the post-solve translucent overlay, and the voxel field all
// share one projection — no second renderer, no Vulkan context (see the GpuWindow/volk rule in
// CLAUDE.md). This mirrors src/ui/platelab/viewportRuntime.ts (translucent CAD meshes) +
// viewportModel.ts buildCadPlan.
// ============================================================================================
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "cryo/types.hpp"  // PlateSimResult, TriangleMesh

namespace cryostudio {

// One CAD surface to draw: a reference to a TriangleMesh's `positions` soup (9 floats/triangle)
// plus the web ghost flag (a hidden imported body → faint translucent ghost, else the normal
// translucent surface). Positions are borrowed (never copied); the caller owns the meshes.
struct CadSurfaceRef {
  const std::vector<float>* positions;
  bool ghost;
  // E13/P2 (D-E13-18): an OPTIONAL per-surface {r, g, b, a} override, so the 3-D source bodies
  // read as dies rather than as more of the plate shell. ABSENT ⇒ the kCadColor / kCadOpacity /
  // kCadGhostOpacity path, byte-identical — every existing render3d pixel probe is untouched.
  // Declared LAST with a `{}` default (the E5α arity-stability rule) so the existing positional
  // brace-init sites (`{&mesh.positions, false}`) stay valid.
  std::optional<std::array<float, 4>> tint{};
  // E14/M5: WHICH object this surface IS, for the pre-solve hover readout. ABSENT ⇒ unattributed
  // — the merged solve mesh, i.e. "the plate". PRESENT ⇒ an index whose meaning is the surface's
  // ROLE inside the CadPlan it came from: below `CadPlan::sourceBodyFirst` it is the split
  // COMPONENT index (the same index space `MeshImportSettings::hiddenBodies` persists); at or
  // above it, the index into the `sourceBodies` array the plan was built from. Declared LAST with
  // a `{}` default — the E5α arity rule, with the `tint{}` precedent directly above — so every
  // existing positional brace-init site stays valid. The raster NEVER reads it, so every
  // render3d pixel probe is byte-unchanged (M5 acceptance (iv)).
  std::optional<int> bodyIndex{};
};

using OrbitBounds = std::array<std::array<double, 3>, 2>;  // world-space min and max corners
inline constexpr double kMinOrbitZoom = 0.05;
inline constexpr double kMaxOrbitZoom = 100.0;

// Orbit camera shared by the voxel splat and the CAD raster.
struct OrbitNavigation {
  double zoom{1.0};
  std::array<double, 3> targetOffset{};  // world metres relative to the fitted bounds center
  bool orthographic{false};
  bool fitAspect{false};  // interactive fitting; false preserves historical CLI pixels
  bool operator==(const OrbitNavigation&) const = default;
};

struct OrbitCamera {
  std::array<double, 16> view;  // row-major, world -> view (camera looks down -z)
  std::array<double, 16> vp;    // proj * view
  std::array<double, 3> eye;    // world-space camera position
  double focalPx;               // pixel focal length, 0.5*h / tan(fovy/2)
  std::array<double, 3> light;  // world-space light direction (normalized)
  std::array<double, 3> target{};
  double distance{1.0};
  bool orthographic{false};
  double pixelsPerWorld{1.0};  // orthographic scale; perspective uses focalPx / depth
  double nearClip{1e-4};
  double farClip{10.0};
};

// Build the orbit camera for a bounding sphere of the given world-space `center` and `maxExtent`
// (the largest bbox side), an image of w*h, and the (azimuthDeg around +z, elevationDeg above the
// xy-plane) orbit. Interactive views reach both poles and retain the orbit's screen orientation.
OrbitCamera makeOrbitCamera(const std::array<double, 3>& center, double maxExtent, int w, int h,
                            double azimuthDeg, double elevationDeg,
                            const OrbitNavigation& navigation = {});

// Navigation is expressed in render pixels. Dragging moves the scene with the pointer. Zoom
// keeps the supplied world anchor under the cursor; empty space falls back to the target plane.
void panOrbitNavigation(OrbitNavigation& navigation, const OrbitCamera& cam,
                         double deltaX, double deltaY);
void zoomOrbitNavigation(OrbitNavigation& navigation, const OrbitCamera& cam, int w, int h,
                          double px, double py, double factor,
                          std::optional<std::array<double, 3>> anchor = std::nullopt);
// Direction is screen-relative: +X moves the scene right, +Y down.
void nudgeOrbitNavigation(OrbitNavigation& navigation, const OrbitCamera& cam, int w, int h,
                          int directionX, int directionY);
void setOrbitZoom(OrbitNavigation& navigation, double zoom);
void fitOrbitNavigation(OrbitNavigation& navigation);
// Center the orbit pivot on the selection and leave room to orbit around all eight corners.
bool frameOrbitSelection(OrbitNavigation& navigation, const OrbitCamera& cam, int w, int h,
                         const OrbitBounds& bounds);
// Positive world axis expressed as (screen right, screen down, toward the eye).
std::array<double, 3> orbitAxisInView(const OrbitCamera& cam, int axis);

// Float-precision projection of a world point through `cam`: pixel coordinates (top-left origin)
// plus the view-space distance (-view.z, > 0 in front). ok=false when the point is behind the
// camera or the projection is degenerate. This is the ONE projection the CAD raster and the
// section heightfield (ui/platelab/slice_heightfield.cpp) share, so a camera change cannot move
// one lane without the other. The voxel-splat path deliberately inlines the same math verbatim
// for --dump-3d byte stability.
struct ScreenPoint {
  double sx, sy;  // pixel coordinates (top-left origin)
  double dist;    // -view.z, > 0 in front
  bool ok;
};
ScreenPoint projectScreenPoint(const OrbitCamera& cam, const std::array<double, 3>& world, int w,
                               int h);

// Project a world point to an integer screen pixel + view-space distance (-view.z, > 0 in front).
// Returns false when the point is behind the camera or the projection is degenerate. Mirrors the
// splat path's projection math (truncating pixel conversion). Exposed for unit tests.
bool projectToScreen(const OrbitCamera& cam, const std::array<double, 3>& world, int w, int h,
                     int& px, int& py, double& depth);

// --------------------------------------------------------------------------------------------
// Cursor pick (D-V4-5) — the native twin of the web three.js raycast against the surface-voxel
// InstancedMesh. Unproject the mouse to a world ray, DDA the voxel grid to the first solid cell.
// --------------------------------------------------------------------------------------------

// World-space ray through pixel (px, py) of a w*h image (top-left pixel origin, matching the splat
// path's sy = (1 - (ndcy/2 + 0.5))*h). origin = cam.eye; dir is normalized. INVERTS the projection
// exactly: the camera basis is read back from cam.view and the fov from cam.focalPx, so no camera
// constant is duplicated. Pure; unit-tested (render3d_test).
struct CursorRay {
  std::array<double, 3> origin;
  std::array<double, 3> dir;  // normalized
};
CursorRay cursorRay(const OrbitCamera& cam, int w, int h, double px, double py);

// Amanatides–Woo voxel DDA from `origin` along `dir`, returning the linear index
// (i + nx*(j + ny*k)) of the FIRST solid cell the ray enters, or -1 on a miss.
//
// WHEN `maxLayers < 0` the first solid cell a ray reaches from outside is by construction a SURFACE
// voxel (it has a void/exterior neighbour toward the camera), so this is the "first solid surface
// cell" pick without a separate shell test.
//
// THAT ARGUMENT DOES NOT COMPOSE WITH THE CUTOFF, and the header used to claim it did. `maxLayers`
// mirrors renderSurface3D's z-cutoff (< 0 = all layers; otherwise cells with
// k >= clamp(maxLayers, 1, nz) are treated as cut away). But renderSurface3D implements that cutoff
// by TRUNCATING the UNCUT solid's surface-voxel list at cumByLayer[layers] (render3d.cpp:345-349)
// rather than re-extracting the shell of the cut solid, and the surface predicate (viz.cpp:38) is
// blind to the cut plane. So the newly exposed cut FACE is never drawn, while this function gates
// only on `k < layers` with no shell test — meaning under a cutoff the pick CAN return an interior
// cell for which the renderer paints zero pixels. The z-index gap is bounded by nz-2, not one voxel.
// Witness in render3d_test (an interior column, (1.5, 1.5)); the user-visible divergence is
// ACCEPTED BY-DESIGN (docs/PLAN-v0.4-batch.md Lens-2 NOTE-2, magnitude corrected 2026-07-25).
// Default (cutoff3d = -1 / slicePct 100 => layers = nz) is exact.
// Pure; unit-tested (render3d_test).
std::int32_t pickVoxelRay(const std::array<double, 3>& origin, const std::array<double, 3>& dir,
                          const cryo::VoxelGridInfo& grid, const std::vector<std::uint8_t>& solid,
                          int maxLayers);

// --------------------------------------------------------------------------------------------
// E14/M5 (D-E14-5 idiom): pickVoxelFace is a SIBLING of pickVoxelRay, never an edit. It walks the
// identical Amanatides–Woo DDA and additionally names the face the ray ENTERED the hit cell
// through — the information the shipped picker throws away (the loop at render3d.cpp takes the
// winning branch but stores no axis index, and the slab test does `tEntry = max(tEntry, t1)` with
// no axis tracking). `cell` is element-for-element the pickVoxelRay answer; the gate in
// render3d_test asserts that over a probe grid rather than trusting the duplication.
//
// `dir` is the shipped `cryo::conduction::BoundaryFaces::dir` convention — and therefore
// `cryo::LoadFaceDir` — 0:-x 1:+x 2:-y 3:+y 4:-z 5:+z, naming the OUTWARD normal of the entered
// face.
//
// NO-ENTRY-FACE SENTINEL: `dir == -1`. `tEntry` is initialised to 0.0, so a ray whose ORIGIN
// already lies inside the grid AABB never crosses an entry face for its FIRST cell; when the hit
// is that first cell there is no face to name, and -1 is returned rather than a fabricated one.
// A miss (`cell == -1`) carries `dir == -1` too. The cutoff caveat on pickVoxelRay above applies
// here verbatim — which is why the M5 readout refuses to run under a cutoff at all.
// Pure; unit-tested (render3d_test).
struct VoxelFacePick {
  std::int32_t cell{-1};  // linear index (i + nx*(j + ny*k)), -1 on a miss
  std::int32_t dir{-1};   // entered face, BoundaryFaces::dir convention; -1 = no entry face
  double t{0.0};          // ray parameter at which `cell` is entered (0 when the origin is in it)
};
VoxelFacePick pickVoxelFace(const std::array<double, 3>& origin, const std::array<double, 3>& dir,
                            const cryo::VoxelGridInfo& grid, const std::vector<std::uint8_t>& solid,
                            int maxLayers);

// Convenience compose (cursorRay → pickVoxelRay) for the interactive viewport: the surface voxel
// under pixel (px, py), or -1 on a miss. `cam` MUST be the camera renderSurface3D built for the
// frame (same center/extent/size/orbit) so the pick aligns with the drawn field.
std::int32_t pickSurfaceVoxel(const OrbitCamera& cam, const cryo::VoxelGridInfo& grid,
                              const std::vector<std::uint8_t>& solid, int w, int h, double px,
                              double py, int maxLayers);

// Render the surface voxels of `r` into a w*h row-major RGBA8 image from a camera orbiting the
// plate at (azimuthDeg around +z, elevationDeg above the xy-plane). Empty result / no solid ⇒ a
// cleared (dark) image. Deterministic. The interactive viewport drags az/el; --dump-3d uses the
// defaults (a front-above isometric view).
//
// `maxLayers` is the web Viewport3D z-cutoff (voxelMesh.count = cumByLayer[layers]): draw only
// the surface voxels of z-layers BELOW maxLayers, cutting the solid open to expose the interior
// field. < 0 (the default, and the --dump-3d path — byte outputs unchanged) ⇒ all layers;
// otherwise clamped to [1, nz].
//
// `cadOverlay` (default null — --dump-3d byte outputs unchanged) is the web "CAD surface" overlay:
// the translucent CAD surfaces are rasterized over the voxel field, depth-tested against it so the
// far side of the shell stays hidden behind the plate.
std::vector<std::array<uint8_t, 4>> renderSurface3D(const cryo::PlateSimResult& r, int w, int h,
                                                    double azimuthDeg = 35.0,
                                                    double elevationDeg = 33.0, int maxLayers = -1,
                                                    const std::vector<CadSurfaceRef>* cadOverlay =
                                                        nullptr,
                                                    const OrbitCamera* camera = nullptr);

// E14/M5: the camera renderCadPreview3D frames the pre-solve preview with, hoisted out of it so
// the hover PICK and the RASTER share ONE framing by construction (the projection-sharing rule
// projectScreenPoint already applies to the section heightfield). Bounds are the world-space box
// the preview is fit to; the extent floor (1e-4 m) and the center expression are the shipped ones.
OrbitCamera makeCadPreviewCamera(const std::array<double, 3>& boundsMin,
                                 const std::array<double, 3>& boundsMax, int w, int h,
                                 double azimuthDeg, double elevationDeg);

// Pre-solve CAD preview: the translucent `surfaces` over a cleared dark background, framed by the
// world-space bbox [boundsMin, boundsMax], from the (az, el) orbit. The native mirror of the web
// showing the imported/preset mesh immediately on import (viewportRuntime.replaceCad). Empty
// surfaces / degenerate bounds ⇒ a cleared image. Deterministic, host-side, no Vulkan.
std::vector<std::array<uint8_t, 4>> renderCadPreview3D(const std::vector<CadSurfaceRef>& surfaces,
                                                       const std::array<double, 3>& boundsMin,
                                                       const std::array<double, 3>& boundsMax,
                                                       int w, int h, double azimuthDeg = 35.0,
                                                       double elevationDeg = 33.0,
                                                       const OrbitCamera* camera = nullptr);

}  // namespace cryostudio
