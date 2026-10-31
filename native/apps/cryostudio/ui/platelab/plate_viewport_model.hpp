// ============================================================================================
// plate_viewport_model.hpp — pure state transitions for the native Plate Lab viewport.
//
// This owns presentation policy only: slice selection, 2D/3D mode, camera navigation, the z-cutoff
// sentinel, and the frame render-key identity (makePlateRenderKey — ImGui-free so it is testable;
// P2 viz review MAJOR-1). ImGui input and FieldTexture uploads live in plate_viewport.cpp.
// ============================================================================================
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "cryo/types.hpp"  // TriangleMesh
#include "render3d.hpp"
#include "ui/platelab/ruler_model.hpp"
#include "ui/platelab/viewport_edit_model.hpp"
#include "ui/platelab/region_editor_model.hpp"

namespace cryo {
struct PlateSimResult;
}

namespace cryostudio::ui {

/// Section-slice axis (twin of src/ui/platelab/slice.ts SliceAxis). X = side, Y = front, Z = plan.
enum class SliceAxis { X, Y, Z };

enum class PlateCanvasDrag { None, Orbit, Pan };
struct PlateCanvasNavigation {
  /// ImGui button order: left, right, middle. Ownership is fixed by the initial press.
  std::array<PlateCanvasDrag, 3> buttons{};
  std::array<std::array<double, 2>, 3> pressedAt{};
  std::array<std::array<double, 2>, 3> consumedAt{};
  std::array<bool, 3> passedThreshold{};
};
void beginPlateCanvasDrag(PlateCanvasNavigation& navigation, int button, bool pressedInside,
    bool shift, bool canOrbit, bool leftToolCaptures, std::array<double, 2> screenPosition = {});
/// Includes release-frame motion. A tool's pre-release capture must be passed even when its
/// handler has just cleared that capture, so completing an edit never also orbits the camera.
PlateCanvasDrag consumePlateCanvasDrag(PlateCanvasNavigation& navigation, int button,
    bool held, bool released, bool leftToolCaptured);
struct PlateCanvasDragStep {
  PlateCanvasDrag action{PlateCanvasDrag::None};
  std::array<double, 2> delta{};
};
/// Own screen-coordinate thresholding includes a fast press/release with no held-motion frame;
/// ImGui's held-only maximum drag distance is deliberately not involved.
PlateCanvasDragStep advancePlateCanvasDrag(PlateCanvasNavigation& navigation, int button,
    bool held, bool released, bool leftToolCaptured,
    const std::array<double, 2>& screenPosition, double thresholdPixels);

struct PlateViewportState {
  int sliceK{0};
  /// Which axis the 2D section cuts along (web SliceView axis selector). Defaults to Z so a fresh
  /// result opens on the historical plan-view slice; sliceK is the scrub index along THIS axis.
  SliceAxis sliceAxis{SliceAxis::Z};
  bool view3d{false};
  double camAz{35.0};
  double camEl{33.0};
  int cutoff3d{-1};  // -1 means the full solid
  /// "CAD surface" overlay toggle (web uiPrefsStore.plateShowCad). Default on so the imported/
  /// preset mesh shows immediately pre-solve; reset off when a fresh result arrives so the field
  /// is visible first (web notePlateResult). The pre-solve preview always shows the mesh.
  bool showCad{true};
  /// "Heat flux streamlines" overlay toggle for the 2D section (web SliceView). Session-local,
  /// default off. Drawn each frame via the draw list (not part of the uploaded texture), so it is
  /// deliberately absent from the render key.
  bool showStreamlines{false};
  /// "Smooth shading" toggle for the 2D section (web SliceView; D-V4-4). Session-local, default off
  /// so the nearest-voxel look is preserved. It only selects the LINEAR vs NEAREST texture sampler
  /// at draw time (same pixels, same colormap), so it is deliberately absent from the render key.
  bool showSmooth{false};
  /// Native-only mouse-wheel zoom for the 2D temperature section (no web twin). `panPx2d` is the
  /// screen-px offset of the drawn image from its unzoomed top-left, adjusted on every zoom step
  /// so the point under the cursor stays fixed. Both are pure draw-time transforms of the already-
  /// rendered texture (same pixels), so they are deliberately absent from the render key, like
  /// showStreamlines/showSmooth above. The 3D views use world-space navigation below instead.
  double zoom2d{1.0};
  double panPx2dX{0.0};
  double panPx2dY{0.0};
  /// "Heightfield" toggle for the 2D section (native-only, no web twin). Offered ONLY while the
  /// 3D surface view is OFF: it re-draws the SAME section — same axis, same scrub index, same
  /// blue→red colormap and legend — as a rotatable 3D relief whose height is temperature. Unlike
  /// showStreamlines / showSmooth / zoom2d above, this changes what is RENDERED into the texture
  /// (a different offscreen image, not a draw-time transform of the section pixels), so it IS
  /// keyed — through the render key's `mode`, which becomes 5 (see plate_viewport.cpp).
  bool heightfield{false};
  /// Heightfield orbit camera, deliberately SEPARATE from camAz/camEl: the relief and the
  /// surface-voxel field are different objects at different scales, so toggling between them must
  /// not drag one view's framing onto the other. Same degrees-per-pixel and pole clamps
  /// (orbitPlateHeightfield); resetPlateViewportCamera resets both.
  double hfAz{35.0};
  double hfEl{33.0};
  cryostudio::OrbitNavigation navigation{1.0, {}, false, true};
  cryostudio::OrbitNavigation hfNavigation{1.0, {}, false, true};
  /// Fraction of physical framebuffer pixels rendered. One is native resolution.
  double renderScale{1.0};
  PlateRulerState ruler;
  ViewportEditState directEdit;
  bool selectThroughSurfaces{false};
  std::array<double, 2> placementScreenStart{};
  PlateCanvasNavigation pointerNavigation;
  RegionEditorState editor;
};

/// D-V4-9: which filter the viewport image is sampled with. The FLAT 2D section honours "Smooth
/// shading" (Linear ⇒ bilinear); the 3D surface, the CAD preview, and the section heightfield are
/// ALWAYS point-sampled — they are already-shaded 3D renders, and bilinear-stretching them only
/// blurs the raster. Pure so it is regression-pinnable without a device
/// (plate_viewport_model_test); the draw code binds a NEAREST sampler for Nearest and keeps the
/// ImGui backend's default LINEAR sampler for Linear.
enum class ViewportSampler { Nearest, Linear };
inline ViewportSampler viewportImageSampler(bool view3d, bool showSmooth, bool cadPreview,
                                            bool heightfield) {
  return (!view3d && showSmooth && !cadPreview && !heightfield) ? ViewportSampler::Linear
                                                                : ViewportSampler::Nearest;
}

// --------------------------------------------------------------------------------------------
// Section-slice extraction — pure 1:1 twin of src/ui/platelab/slice.ts (regression-pinned by
// plate_viewport_model_test via the same synthetic-grid trick as slice.test.ts). Values are
// temperatures in K, row-major (r*cols + c); void voxels come back NaN. Row 0 is the axis MIN
// (the renderer paints it at the bottom so +z / +y points up, matching web).
//   axis Z (plan):    cols = x (nx), rows = y (ny).
//   axis Y (front):   cols = x (nx), rows = z (nz).
//   axis X (side):    cols = y (ny), rows = z (nz).
// --------------------------------------------------------------------------------------------
struct PlateSliceData {
  SliceAxis axis{SliceAxis::Z};
  int index{0};
  double worldPos{0.0};  ///< World coord (m) of the slice plane's voxel-center.
  int cols{0};
  int rows{0};
  SliceAxis colAxis{SliceAxis::X};
  SliceAxis rowAxis{SliceAxis::Y};
  double colOrigin{0.0};  ///< World coord (m) of col 0 voxel-center.
  double rowOrigin{0.0};  ///< World coord (m) of row 0 voxel-center.
  std::vector<float> values;
  std::optional<std::array<double, 2>> range;  ///< Finite min/max (K); nullopt when all void.
};

/// Number of slices available along an axis (nx / ny / nz).
int plateSliceCount(const cryo::VoxelGridInfo& grid, SliceAxis axis);
/// Clamp an index into the valid slice range for the axis. (The web twin clampSliceIndex also
/// rounds fractional input; the native int parameter cannot carry a fraction, so no rounding
/// happens or is needed here — review math NOTE-1.)
int clampPlateSliceIndex(const cryo::VoxelGridInfo& grid, SliceAxis axis, int index);
/// Extract the axis section at `index` (clamped) from the solved field.
PlateSliceData extractPlateSlice(const cryo::VoxelGridInfo& grid, const std::vector<uint8_t>& solid,
                                 const std::vector<float>& T, SliceAxis axis, int index);
/// Select a new section axis and recenter the scrub index to the middle of that axis — mirrors the
/// web SliceView setIndex(null) → floor(count/2) behavior on an axis switch.
void setPlateSliceAxis(PlateViewportState& state, SliceAxis axis, const cryo::VoxelGridInfo& grid);

/// Slice-space hover cell for the axis-aware 2D probe. Mirrors web SliceView.onMove: floor the
/// normalized image coords (v = 0 at the TOP) into (col, rowDisplayed), then un-flip the row
/// (row 0 = axis min is painted at the BOTTOM). `inside` is false off the painted voxels.
struct PlateSliceHover {
  int col{0};
  int row{0};
  bool inside{false};
};
PlateSliceHover plateSliceHover(float u, float v, int cols, int rows);

void setPlateViewportCamera(PlateViewportState& state, double azimuthDeg, double elevationDeg);
/// Reset BOTH orbit cameras (the surface-voxel/CAD one and the section heightfield's) to the
/// native default framing — the "Reset camera" view action should not leave one view askew.
void resetPlateViewportCamera(PlateViewportState& state);
void orbitPlateViewport(PlateViewportState& state, double deltaX, double deltaY);
/// Drag-to-rotate for the section heightfield. Identical idiom to orbitPlateViewport (same
/// degrees-per-pixel, same pole clamps) applied to the separate hfAz/hfEl pair.
void orbitPlateHeightfield(PlateViewportState& state, double deltaX, double deltaY);

/// Physical render pixels for a logical ImGui rectangle, including framebuffer DPI scaling.
/// Native pixels are preserved unless the user lowers renderScale.
std::array<int, 2> plateViewportRenderSize(double logicalWidth, double logicalHeight,
                                          double framebufferScaleX, double framebufferScaleY,
                                          double renderScale);

/// Apply the --view3d convention: zero leaves the current mode untouched, negative selects the
/// full solid, and positive values select that many z layers.
void stagePlateViewport3d(PlateViewportState& state, int requestedLayers);

/// Select the middle z slice when a new result arrives.
void plateViewportResultArrived(PlateViewportState& state, int nz);

/// Convert the -1 full-solid sentinel to the live slider value in [1, max(1, nz)].
int effectivePlateViewportLayers(const PlateViewportState& state, int nz);

/// Store a live slider value, canonicalizing the full-solid endpoint back to -1.
void setPlateViewportLayers(PlateViewportState& state, int layers, int nz);

/// Borrowed derived plate geometry the viewport draws pre-solve (translucent CAD preview) and
/// overlays post-solve. Mirrors the web Viewport3D selectors: plate.mesh (merged solve mesh),
/// plate.bodies (ALL split bodies, hidden included), meshImport.hiddenBodies, and meshBounds. All
/// pointers are borrowed from AppState and must outlive the call. `inputRevision` is
/// AppState::plateInputRevision — the monotonic counter every mesh mutation bumps — carried so
/// the render key observes CONTENT edits whose container pointers are reused (P2 viz MAJOR-1:
/// a Load-face / Center-on-origin re-derive copy-assigns into the same bodies buffer, leaving
/// bodies->data() unchanged while every vertex moved).
struct PlateViewportGeometry {
  const cryo::TriangleMesh* mesh{nullptr};
  /// The same mesh's owner, for identities that must survive a re-derive into reused buffers
  /// (the placement-preview key); never locked into a long-lived reference.
  std::weak_ptr<const cryo::TriangleMesh> meshOwner;
  const std::vector<cryo::TriangleMesh>* bodies{nullptr};
  const std::vector<int>* hiddenBodies{nullptr};
  /// E13/P2 (D-E13-18): the authored 3-D source bodies, drawn as tinted boxes hung under the
  /// plate so the dies are visible BEFORE a solve. Borrowed from AppState like the rest; null ⇒
  /// no bodies ⇒ the plan is byte-identical to the pre-E13 one. The shell sets it.
  const std::vector<cryo::SourceBodySpec>* sourceBodies{nullptr};
  std::optional<std::array<std::array<double, 3>, 2>> bounds;
  std::uint64_t inputRevision{0};
  const std::vector<cryo::HeatSourceRect>* sourceRects{nullptr};
  std::weak_ptr<const cryo::TriangleMesh> rawImportOwner;
  const cryo::TriangleMesh* rawImport{nullptr};
  // Orientation and centering still matter when every imported component is hidden.
  std::array<int, 2> importFrame{};
};

struct PlateCadBodyShape {
  std::array<double, 5> box{};
  std::optional<int> component;
  bool operator==(const PlateCadBodyShape&) const = default;
};

/// CAD shell identity excludes loads, power, region labels and camera state. Comparing this
/// small descriptor must never walk triangle coordinates or copy imported meshes.
struct PlateCadGeometryKey {
  const void* mesh{nullptr};
  const void* rawImport{nullptr};
  const void* bodies{nullptr};
  std::size_t bodyCount{0};
  std::array<int, 2> importFrame{};
  std::optional<std::array<std::array<double, 3>, 2>> bounds;
  std::vector<int> hidden;
  std::vector<PlateCadBodyShape> sourceBodies;
  bool operator==(const PlateCadGeometryKey&) const = default;
};
PlateCadGeometryKey makePlateCadGeometryKey(const PlateViewportGeometry& geometry);

struct PlateSurfaceSceneKey {
  const void* result{nullptr};
  std::uint64_t cadRevision{0};
  int mode{0};
  int cutoff{-1};
  int slice{0};
  SliceAxis sliceAxis{SliceAxis::Z};
  bool operator==(const PlateSurfaceSceneKey&) const = default;
};
/// Camera, pixel size and render scale affect projection, never uploaded geometry.
PlateSurfaceSceneKey makePlateSurfaceSceneKey(const cryo::PlateSimResult* result,
    std::uint64_t cadRevision, const PlateViewportState& state, int mode);

/// Compact identity of what a frame would upload; a change re-renders exactly once (the pre-solve
/// preview's initial paint, a mesh/hidden/camera edit, a mode/overlay toggle, a new field).
/// `inputRevision` is the load-bearing mesh-CONTENT identity (P2 viz MAJOR-1): pointer identity
/// alone (result / meshIdentity) misses a re-derive that reuses the same allocation.
struct PlateViewportRenderKey {
  const void* result{nullptr};
  const void* meshIdentity{nullptr};
  std::uint64_t inputRevision{0};
  std::size_t surfaceCount{0};
  int mode{0};
  bool showCad{false};
  int sliceK{0};
  SliceAxis sliceAxis{SliceAxis::Z};
  int cutoff3d{-1};
  double camAz{0.0};
  double camEl{0.0};
  /// The section heightfield's own orbit (mode 5). Keyed like camAz/camEl so a drag re-renders
  /// exactly once; inert in every other mode because nothing else reads hfAz/hfEl.
  double hfAz{0.0};
  double hfEl{0.0};
  cryostudio::OrbitNavigation navigation;
  int renderWidth{0};
  int renderHeight{0};
  std::vector<int> hidden;
  bool operator==(const PlateViewportRenderKey&) const = default;
};

/// Build the frame render key (ImGui-free — regression-pinned by plate_viewport_model_test).
/// `cadSurfaceCount` is CadPlan::surfaces.size() (the plan's shape identity; its contents are a
/// pure function of geometry + hidden, both keyed).
PlateViewportRenderKey makePlateRenderKey(const cryo::PlateSimResult* result,
                                          const PlateViewportGeometry& geometry,
                                          std::size_t cadSurfaceCount,
                                          const PlateViewportState& state, int mode,
                                          int renderWidth = 640, int renderHeight = 480);

}  // namespace cryostudio::ui
