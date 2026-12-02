// ============================================================================================
// plate_viewport_model_test.cpp — pure camera, slice, and cutoff transition contract.
// ============================================================================================
#include <cmath>
#include <cstdio>
#include <vector>

#include "cryo/types.hpp"
#include "ui/platelab/plate_viewport_model.hpp"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++failures;
}

}  // namespace

int main() {
  using cryostudio::ui::PlateViewportState;

  using cryostudio::ui::SliceAxis;

  PlateViewportState state;
  check(state.sliceK == 0 && !state.view3d && state.camAz == 35.0 && state.camEl == 33.0 &&
            state.cutoff3d == -1 && state.showCad && state.sliceAxis == SliceAxis::Z,
        "defaults preserve the native viewport framing, full-solid sentinel, CAD-on, plan axis");
  // The section heightfield is opt-in and starts on the same default framing as the other 3D
  // views, in its OWN camera pair.
  check(!state.heightfield && state.hfAz == 35.0 && state.hfEl == 33.0,
        "heightfield defaults off, on the native default orbit");
  {
    using namespace cryostudio::ui;
    PlateViewportState snapped;
    snapped.navigation.targetOffset = {0.02, -0.01, 0.01};
    const auto before = snapped.navigation;
    struct Face { PlateCameraView view; double az, el; };
    for (const Face face : {Face{PlateCameraView::Top, 0, 90}, {PlateCameraView::Bottom, 0, -90},
                            {PlateCameraView::Left, -90, 0}, {PlateCameraView::Right, 90, 0},
                            {PlateCameraView::Front, 0, 0}, {PlateCameraView::Back, 180, 0},
                            {PlateCameraView::Isometric, 35, 33}}) {
      snapPlateCamera(snapped, face.view);
      check(snapped.camAz == face.az && snapped.camEl == face.el && snapped.navigation == before &&
            snapped.hfAz == 35 && snapped.hfEl == 33,
            "face snap points at the named side about the current pivot");
    }
    snapPlateCamera(snapped, PlateCameraView::Bottom, true);
    check(snapped.hfAz == 0 && snapped.hfEl == -90 && snapped.camAz == 35 && snapped.camEl == 33,
          "heightfield face snap leaves the CAD camera intact");
  }

  cryostudio::ui::setPlateViewportCamera(state, -12.5, 61.25);
  check(state.camAz == -12.5 && state.camEl == 61.25,
        "explicit review camera is copied without normalization");
  cryostudio::ui::resetPlateViewportCamera(state);
  check(state.camAz == 35.0 && state.camEl == 33.0, "camera reset restores the native defaults");

  cryostudio::ui::orbitPlateViewport(state, 10.0, -200.0);
  check(state.camAz == 39.0 && state.camEl == 88.0, "orbit applies 0.4 degrees and clamps high");
  cryostudio::ui::orbitPlateViewport(state, 0.0, 1000.0);
  check(state.camEl == -88.0, "orbit clamps elevation low (below the plate, mirrors web full orbit)");

  // BUG 2: the drag-orbit must reach a below-plate elevation so the base/CPU-contact face is
  // inspectable (previously clamped to +5° and never negative).
  cryostudio::ui::resetPlateViewportCamera(state);
  cryostudio::ui::orbitPlateViewport(state, 0.0, 200.0);
  check(state.camAz == 35.0 && state.camEl == -47.0,
        "orbit reaches a below-plate elevation to inspect the base face");

  // The heightfield orbits on its OWN camera with the same idiom, and the two never cross-talk:
  // dragging the relief must not re-frame the surface-voxel view (or the CAD preview), and vice
  // versa. Reset restores both.
  cryostudio::ui::resetPlateViewportCamera(state);
  cryostudio::ui::orbitPlateHeightfield(state, 10.0, -25.0);
  check(state.hfAz == 39.0 && state.hfEl == 43.0,
        "heightfield orbit applies the same 0.4 degrees per pixel");
  check(state.camAz == 35.0 && state.camEl == 33.0,
        "heightfield orbit leaves the surface-voxel camera untouched");
  cryostudio::ui::orbitPlateViewport(state, 10.0, 0.0);
  check(state.hfAz == 39.0 && state.hfEl == 43.0,
        "surface-voxel orbit leaves the heightfield camera untouched");
  cryostudio::ui::orbitPlateHeightfield(state, 0.0, -1000.0);
  check(state.hfEl == 88.0, "heightfield orbit clamps elevation high");
  cryostudio::ui::orbitPlateHeightfield(state, 0.0, 1000.0);
  check(state.hfEl == -88.0, "heightfield orbit clamps elevation low (relief seen from below)");
  cryostudio::ui::resetPlateViewportCamera(state);
  check(state.camAz == 35.0 && state.camEl == 33.0 && state.hfAz == 35.0 && state.hfEl == 33.0,
        "camera reset restores BOTH orbit cameras");

  cryostudio::ui::stagePlateViewport3d(state, 0);
  check(!state.view3d && state.cutoff3d == -1, "zero --view3d leaves mode untouched");
  cryostudio::ui::stagePlateViewport3d(state, 7);
  check(state.view3d && state.cutoff3d == 7, "positive --view3d stages a layer cutoff");
  cryostudio::ui::stagePlateViewport3d(state, -1);
  check(state.view3d && state.cutoff3d == -1, "negative --view3d stages the full solid");

  const double arrivedAz = state.camAz;
  const double arrivedEl = state.camEl;
  cryostudio::ui::plateViewportResultArrived(state, 9);
  check(state.sliceK == 4, "new result selects the integer middle slice");
  check(state.view3d && state.camAz == arrivedAz && state.camEl == arrivedEl &&
            state.cutoff3d == -1,
        "new result preserves mode, camera, and cutoff");
  check(!state.showCad, "new result hides the CAD overlay to reveal the temperature field");

  check(cryostudio::ui::effectivePlateViewportLayers(state, 9) == 9,
        "full-solid sentinel maps to every result layer");
  state.cutoff3d = 3;
  check(cryostudio::ui::effectivePlateViewportLayers(state, 9) == 3,
        "stored interior cutoff is preserved");
  state.cutoff3d = 99;
  check(cryostudio::ui::effectivePlateViewportLayers(state, 9) == 9,
        "stale oversized cutoff clamps to the live result");
  state.cutoff3d = 0;
  check(cryostudio::ui::effectivePlateViewportLayers(state, 0) == 1,
        "invalid grid/cutoff still yields the slider's one-layer minimum");

  cryostudio::ui::setPlateViewportLayers(state, 4, 9);
  check(state.cutoff3d == 4, "interior slider value remains explicit");
  cryostudio::ui::setPlateViewportLayers(state, 9, 9);
  check(state.cutoff3d == -1, "full slider endpoint canonicalizes to the sentinel");

  // ---- section-slice extraction: 1:1 twin of slice.test.ts on the same synthetic grid ----------
  // 3 × 2 × 2 grid; T(i,j,k) = 100k + 10j + i so every cell is unique and orientation bugs show.
  {
    using cryostudio::ui::clampPlateSliceIndex;
    using cryostudio::ui::extractPlateSlice;
    using cryostudio::ui::PlateSliceData;
    using cryostudio::ui::plateSliceCount;

    cryo::VoxelGridInfo grid;
    grid.nx = 3;
    grid.ny = 2;
    grid.nz = 2;
    grid.dx = 0.001;
    grid.origin = {0.01, 0.02, 0.03};
    const int n = grid.nx * grid.ny * grid.nz;
    std::vector<float> T(static_cast<std::size_t>(n));
    std::vector<uint8_t> solid(static_cast<std::size_t>(n), 1);
    for (int k = 0; k < grid.nz; ++k)
      for (int j = 0; j < grid.ny; ++j)
        for (int i = 0; i < grid.nx; ++i)
          T[static_cast<std::size_t>(i + grid.nx * (j + grid.ny * k))] =
              static_cast<float>(100 * k + 10 * j + i);
    solid[static_cast<std::size_t>(1 + grid.nx * (0 + grid.ny * 1))] = 0;  // void at (1,0,1)

    check(plateSliceCount(grid, SliceAxis::X) == 3 && plateSliceCount(grid, SliceAxis::Y) == 2 &&
              plateSliceCount(grid, SliceAxis::Z) == 2,
          "slice counts follow the axis dims");
    check(clampPlateSliceIndex(grid, SliceAxis::X, -5) == 0 &&
              clampPlateSliceIndex(grid, SliceAxis::X, 99) == 2,
          "slice index clamps out-of-range");

    const PlateSliceData z = extractPlateSlice(grid, solid, T, SliceAxis::Z, 0);
    check(z.cols == 3 && z.rows == 2 && z.colAxis == SliceAxis::X && z.rowAxis == SliceAxis::Y,
          "z-slice is a plan view: cols=x, rows=y");
    check(z.values[0 * 3 + 2] == 2.0f && z.values[1 * 3 + 0] == 10.0f && z.range.has_value() &&
              (*z.range)[0] == 0.0 && (*z.range)[1] == 12.0,
          "z-slice values + range match the encoded field");

    const PlateSliceData y = extractPlateSlice(grid, solid, T, SliceAxis::Y, 1);
    check(y.cols == 3 && y.rows == 2 && y.colAxis == SliceAxis::X && y.rowAxis == SliceAxis::Z,
          "y-slice is a front section: cols=x, rows=z");
    check(y.values[0 * 3 + 0] == 10.0f && y.values[1 * 3 + 2] == 112.0f,
          "y-slice row 0 is z min");

    const PlateSliceData x = extractPlateSlice(grid, solid, T, SliceAxis::X, 2);
    check(x.cols == 2 && x.rows == 2 && x.colAxis == SliceAxis::Y && x.rowAxis == SliceAxis::Z,
          "x-slice is a side section: cols=y, rows=z");
    check(x.values[0 * 2 + 1] == 12.0f && x.values[1 * 2 + 0] == 102.0f, "x-slice cols=y, rows=z");

    const PlateSliceData voidSlice = extractPlateSlice(grid, solid, T, SliceAxis::Y, 0);
    check(std::isnan(voidSlice.values[1 * 3 + 1]) && voidSlice.range.has_value() &&
              (*voidSlice.range)[0] == 0.0 && (*voidSlice.range)[1] == 102.0,
          "void voxels come back NaN and are excluded from the range");

    check(std::abs(y.worldPos - (0.02 + 1.5 * 0.001)) < 1e-12 &&
              std::abs(y.colOrigin - (0.01 + 0.5 * 0.001)) < 1e-12 &&
              std::abs(y.rowOrigin - (0.03 + 0.5 * 0.001)) < 1e-12,
          "worldPos / col / row origins are voxel centers off the grid origin");

    std::vector<uint8_t> allVoid(static_cast<std::size_t>(n), 0);
    const PlateSliceData empty = extractPlateSlice(grid, allVoid, T, SliceAxis::Z, 0);
    check(!empty.range.has_value() && std::isnan(empty.values[0]),
          "all-void slice reports no range");

    // Axis switch recenters the scrub to the middle of the new axis (floor(count/2)).
    PlateViewportState axisState;
    axisState.sliceK = 99;
    cryostudio::ui::setPlateSliceAxis(axisState, SliceAxis::X, grid);
    check(axisState.sliceAxis == SliceAxis::X && axisState.sliceK == 1,
          "axis switch recenters the scrub index to the axis middle");

    // Hover mapping: floor into the cell, un-flip the row; exact right/bottom edge is off-voxels.
    const cryostudio::ui::PlateSliceHover mid = cryostudio::ui::plateSliceHover(0.25f, 0.25f, 4, 4);
    check(mid.inside && mid.col == 1 && mid.row == 2,
          "hover floors into the cell and un-flips the row (row 0 at bottom)");
    const cryostudio::ui::PlateSliceHover off = cryostudio::ui::plateSliceHover(1.0f, 1.0f, 4, 4);
    check(!off.inside, "hover at the exact right/bottom edge falls off the painted voxels");
  }

  // ---- makePlateRenderKey regression pin (P2 viz review MAJOR-1) --------------------------------
  // The re-render gate compares consecutive keys; every observable frame identity must move the
  // key, and the stale-preview defect class (a re-derive that reuses the bodies allocation) is
  // pinned via inputRevision.
  {
    using cryostudio::ui::PlateViewportGeometry;
    using cryostudio::ui::makePlateRenderKey;

    std::vector<cryo::TriangleMesh> bodies(1);
    bodies[0].positions = {0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f};
    const std::vector<int> noHidden;
    PlateViewportGeometry geo;
    geo.bodies = &bodies;
    geo.hiddenBodies = &noHidden;
    geo.inputRevision = 7;

    PlateViewportState keyState;  // defaults: showCad on, camAz 35, camEl 33, sliceK 0, cutoff -1
    const auto base = makePlateRenderKey(nullptr, geo, 1, keyState, 4);

    // Identity: identical inputs produce an EQUAL key (the cache actually skips re-renders).
    check(makePlateRenderKey(nullptr, geo, 1, keyState, 4) == base,
          "render key: identical frame inputs compare equal");

    // MAJOR-1: the re-derive path — SAME bodies object (same .data()), same surface count, same
    // mode/camera/hidden, pre-solve (null result) — must change the key when the revision bumps
    // (a Load-face / Center-on-origin edit copy-assigns new vertices into the reused buffer).
    bodies[0].positions[0] = 9.f;  // content changed, allocation identical
    geo.inputRevision = 8;         // markPlateInputChanged
    const auto rederived = makePlateRenderKey(nullptr, geo, 1, keyState, 4);
    check(!(rederived == base),
          "render key: a re-derive with a reused bodies buffer changes the key (inputRevision)");
    geo.inputRevision = 7;

    // Orbit moves the key (both axes).
    PlateViewportState orbit = keyState;
    cryostudio::ui::orbitPlateViewport(orbit, 10.0, 0.0);
    check(!(makePlateRenderKey(nullptr, geo, 1, orbit, 4) == base),
          "render key: an azimuth orbit changes the key");
    orbit = keyState;
    cryostudio::ui::orbitPlateViewport(orbit, 0.0, 10.0);
    check(!(makePlateRenderKey(nullptr, geo, 1, orbit, 4) == base),
          "render key: an elevation orbit changes the key");

    // Mode flip (e.g. pre-solve preview 4 -> post-solve 3D) changes the key.
    check(!(makePlateRenderKey(nullptr, geo, 1, keyState, 3) == base),
          "render key: a viewport mode change changes the key");

    // Overlay toggle (showCad) changes the key.
    PlateViewportState overlay = keyState;
    overlay.showCad = false;
    check(!(makePlateRenderKey(nullptr, geo, 1, overlay, 4) == base),
          "render key: the CAD-overlay toggle changes the key");

    // Result arrival (a new field) changes the key.
    const auto resultSentinel = reinterpret_cast<const cryo::PlateSimResult*>(&bodies);
    check(!(makePlateRenderKey(resultSentinel, geo, 1, keyState, 4) == base),
          "render key: result arrival changes the key");

    // Slice / cutoff edits change the key.
    PlateViewportState slice = keyState;
    slice.sliceK = 2;
    check(!(makePlateRenderKey(nullptr, geo, 1, slice, 4) == base),
          "render key: a slice change changes the key");
    PlateViewportState axis = keyState;
    axis.sliceAxis = SliceAxis::X;
    check(!(makePlateRenderKey(nullptr, geo, 1, axis, 4) == base),
          "render key: a section-axis change changes the key");
    PlateViewportState cutoff = keyState;
    cutoff.cutoff3d = 5;
    check(!(makePlateRenderKey(nullptr, geo, 1, cutoff, 4) == base),
          "render key: a cutoff change changes the key");

    // Hidden-body set changes the key.
    const std::vector<int> oneHidden{0};
    PlateViewportGeometry hiddenGeo = geo;
    hiddenGeo.hiddenBodies = &oneHidden;
    check(!(makePlateRenderKey(nullptr, hiddenGeo, 1, keyState, 4) == base),
          "render key: the hidden-body set changes the key");

    // CAD plan shape (surface count) changes the key.
    check(!(makePlateRenderKey(nullptr, geo, 2, keyState, 4) == base),
          "render key: the CAD surface count changes the key");

    // Bodies-empty fallback keys on the merged mesh pointer.
    const std::vector<cryo::TriangleMesh> emptyBodies;
    cryo::TriangleMesh merged;
    PlateViewportGeometry mergedGeo;
    mergedGeo.bodies = &emptyBodies;
    mergedGeo.mesh = &merged;
    mergedGeo.hiddenBodies = &noHidden;
    mergedGeo.inputRevision = 7;
    const auto mergedKey = makePlateRenderKey(nullptr, mergedGeo, 1, keyState, 4);
    check(mergedKey.meshIdentity == static_cast<const void*>(&merged),
          "render key: empty bodies fall back to the merged-mesh identity");
  }

  // D-V4-9: the smooth-shading toggle drives the viewport image sampler. Linear ONLY for the 2D
  // section (not 3D, not CAD preview) with Smooth shading ON; everything else is point-sampled.
  {
    using cryostudio::ui::viewportImageSampler;
    using cryostudio::ui::ViewportSampler;
    // 2D section: the toggle flips the sampler (this is the D-V4-9 regression — the OFF case must
    // NOT stay linear).
    check(viewportImageSampler(/*view3d=*/false, /*showSmooth=*/true, /*cadPreview=*/false,
                               /*heightfield=*/false) == ViewportSampler::Linear,
          "2D section + smooth ON ⇒ linear");
    check(viewportImageSampler(false, false, false, false) == ViewportSampler::Nearest,
          "2D section + smooth OFF ⇒ nearest (the blocky voxel look — the D-V4-9 fix)");
    // 3D surface, CAD preview, and the section heightfield are always point-sampled, regardless
    // of the toggle — all three are already-shaded 3D renders, not section texels.
    check(viewportImageSampler(/*view3d=*/true, true, false, false) == ViewportSampler::Nearest,
          "3D surface ⇒ nearest even with smooth ON");
    check(viewportImageSampler(false, true, /*cadPreview=*/true, false) == ViewportSampler::Nearest,
          "CAD preview ⇒ nearest even with smooth ON");
    check(viewportImageSampler(false, true, false, /*heightfield=*/true) == ViewportSampler::Nearest,
          "section heightfield ⇒ nearest even with smooth ON");
  }

  // The heightfield's orbit is part of the frame render identity, so a drag re-renders the relief
  // exactly once — the same contract camAz/camEl already carry for the surface-voxel view.
  {
    using cryostudio::ui::makePlateRenderKey;
    using cryostudio::ui::PlateViewportGeometry;
    PlateViewportState hfState;
    const PlateViewportGeometry geo;
    const auto base = makePlateRenderKey(nullptr, geo, 0, hfState, 5);
    hfState.hfAz += 4.0;
    const auto turned = makePlateRenderKey(nullptr, geo, 0, hfState, 5);
    check(!(base == turned), "render key: a heightfield orbit changes the frame identity");
    hfState.hfAz -= 4.0;
    hfState.hfEl += 4.0;
    check(!(base == makePlateRenderKey(nullptr, geo, 0, hfState, 5)),
          "render key: a heightfield elevation change changes the frame identity");
    // Toggling the heightfield reaches the key through `mode` (1 ⇒ 5), not a separate flag.
    PlateViewportState flatState;
    check(!(makePlateRenderKey(nullptr, geo, 0, flatState, 1) ==
            makePlateRenderKey(nullptr, geo, 0, flatState, 5)),
          "render key: the flat section and the relief are distinct render identities");
  }

  {
    using namespace cryostudio::ui;
    check(plateViewportRenderSize(1280, 720, 1, 1, 1) == std::array<int, 2>{1280, 720},
          "render resolution defaults to native physical pixels");
    check(plateViewportRenderSize(1280, 720, 2, 2, 1) == std::array<int, 2>{2560, 1440},
          "render resolution includes framebuffer DPI");
    check(plateViewportRenderSize(1280, 720, 2, 2, 0.5) == std::array<int, 2>{1280, 720},
          "render scale can lower physical resolution");
    check(plateViewportRenderSize(-1, 0, 0, 0, 1) == std::array<int, 2>{1, 1},
          "minimized viewport dimensions remain valid");
    check(plateViewportRenderSize(10000, 5000, 1, 1, 1) == std::array<int, 2>{10000, 5000},
          "native resolution is not silently reduced by a pixel budget");
    PlateViewportState state;
    PlateViewportGeometry geometry;
    const auto key = makePlateRenderKey(nullptr, geometry, 0, state, 4, 1920, 1080);
    check(key.renderWidth == 1920 && key.renderHeight == 1080,
          "render key records actual raster dimensions");
    check(!(key == makePlateRenderKey(nullptr, geometry, 0, state, 4, 960, 540)),
          "physical resolution changes invalidate the raster");
    state.navigation.zoom = 2;
    check(!(key == makePlateRenderKey(nullptr, geometry, 0, state, 4, 1920, 1080)),
          "zoom invalidates the raster");
    state.navigation.zoom = 1;
    state.navigation.targetOffset[0] = 0.001;
    check(!(key == makePlateRenderKey(nullptr, geometry, 0, state, 4, 1920, 1080)),
          "pan invalidates the raster");
    state.navigation.targetOffset = {};
    state.navigation.orthographic = true;
    check(!(key == makePlateRenderKey(nullptr, geometry, 0, state, 4, 1920, 1080)),
          "projection mode invalidates the raster");
    state.navigation = {1.0, {}, false, true};
    state.renderScale = 0.5;
    check(key == makePlateRenderKey(nullptr, geometry, 0, state, 4, 1920, 1080),
          "render scale only invalidates when rounded physical dimensions change");
    const auto flat = makePlateRenderKey(nullptr, geometry, 0, state, 1, 1920, 1080);
    state.navigation.zoom = 3;
    check(flat == makePlateRenderKey(nullptr, geometry, 0, state, 1, 960, 540),
          "3D navigation and canvas resizing do not rerender an unchanged 2D slice");
    resetPlateViewportCamera(state);
    check(state.navigation.zoom == 1 && state.navigation.targetOffset == std::array<double, 3>{} &&
          !state.navigation.orthographic && state.navigation.fitAspect,
          "reset camera restores fit and perspective");
  }

  {
    using namespace cryostudio::ui;
    std::vector<cryo::SourceBodySpec> bodies(1);
    bodies[0].x = 0.001; bodies[0].w = 0.01; bodies[0].h = 0.002;
    PlateViewportGeometry geometry;
    geometry.sourceBodies = &bodies;
    const auto cad = makePlateCadGeometryKey(geometry);
    geometry.inputRevision++;
    bodies[0].power = 40;
    bodies[0].id = "renamed";
    check(cad == makePlateCadGeometryKey(geometry),
          "power, labels and load revisions do not rebuild CAD geometry");
    bodies[0].x += 0.001;
    check(cad != makePlateCadGeometryKey(geometry), "body movement invalidates GPU geometry");
    bodies[0].x -= 0.001;
    geometry.importFrame[0] = 2;
    check(cad != makePlateCadGeometryKey(geometry), "hidden-only import orientation invalidates CAD geometry");
    PlateViewportState state;
    const auto scene = makePlateSurfaceSceneKey(nullptr, 9, state, 4);
    state.camAz = 88; state.camEl = -30;
    state.navigation.zoom = 3; state.navigation.targetOffset[1] = 0.008;
    state.navigation.orthographic = true; state.renderScale = 0.5;
    check(scene == makePlateSurfaceSceneKey(nullptr, 9, state, 4),
          "camera, projection and render scale reuse persistent GPU geometry");
    check(scene != makePlateSurfaceSceneKey(nullptr, 10, state, 4), "new CAD revision rebuilds GPU scene");
    const auto field = makePlateSurfaceSceneKey(nullptr, 9, state, 2);
    check(field == makePlateSurfaceSceneKey(nullptr, 10, state, 2),
          "CAD changes do not rebuild a standalone solved voxel surface");
    state.cutoff3d = 3;
    check(field != makePlateSurfaceSceneKey(nullptr, 9, state, 2), "cutoff rebuilds exposed GPU faces");
    const auto relief = makePlateSurfaceSceneKey(nullptr, 9, state, 5);
    ++state.sliceK;
    check(relief != makePlateSurfaceSceneKey(nullptr, 9, state, 5), "relief geometry follows slice selection");
  }
  {
    using namespace cryostudio::ui;
    PlateCanvasNavigation capture;
    beginPlateCanvasDrag(capture, 0, true, false, true, false);
    check(consumePlateCanvasDrag(capture, 0, false, true, false) == PlateCanvasDrag::Orbit,
          "a fast canvas press/release still owns its final orbit motion");
    check(consumePlateCanvasDrag(capture, 0, false, true, false) == PlateCanvasDrag::None,
          "release motion is consumed once");
    beginPlateCanvasDrag(capture, 1, false, false, true, false);
    check(consumePlateCanvasDrag(capture, 1, true, false, false) == PlateCanvasDrag::None &&
          consumePlateCanvasDrag(capture, 1, false, true, false) == PlateCanvasDrag::None,
          "a right drag started outside the canvas never gains camera ownership on entry");
    beginPlateCanvasDrag(capture, 0, true, false, true, false);
    check(consumePlateCanvasDrag(capture, 0, false, true, true) == PlateCanvasDrag::None,
          "pre-release tool capture prevents a finishing edit from also orbiting");
    beginPlateCanvasDrag(capture, 0, true, false, true, false);
    check(consumePlateCanvasDrag(capture, 0, true, false, true) == PlateCanvasDrag::None &&
          consumePlateCanvasDrag(capture, 0, false, true, false) == PlateCanvasDrag::None,
          "a claimed authoring gesture cannot resume camera navigation after tool release");
    beginPlateCanvasDrag(capture, 2, true, false, false, true);
    check(consumePlateCanvasDrag(capture, 2, false, true, true) == PlateCanvasDrag::Pan,
          "fast middle pan keeps its final release delta even while a tool is armed");
    beginPlateCanvasDrag(capture, 0, true, true, true, true);
    check(consumePlateCanvasDrag(capture, 0, false, true, true) == PlateCanvasDrag::Pan,
          "Shift pan owns the full canvas gesture while ruler or placement is armed");
    beginPlateCanvasDrag(capture, 0, false, true, true, false);
    check(consumePlateCanvasDrag(capture, 0, false, true, false) == PlateCanvasDrag::None,
          "Shift drag started outside the canvas cannot pan on release");
    beginPlateCanvasDrag(capture, 0, true, false, false, false);
    check(consumePlateCanvasDrag(capture, 0, false, true, false) == PlateCanvasDrag::None,
          "an ordinary flat-section left drag does not rotate");
    beginPlateCanvasDrag(capture, 0, true, false, true, true, {25, 20}, true);
    const auto pan = advancePlateCanvasDrag(capture, 0, false, true, true, {45, 32}, 6);
    check(pan.action == PlateCanvasDrag::Pan && pan.delta == std::array<double, 2>{20, 12},
          "Pan tool reserves left drag even when a CAD edit tool can capture");
    beginPlateCanvasDrag(capture, 0, false, false, true, false, {25, 20}, true);
    check(consumePlateCanvasDrag(capture, 0, false, true, false) == PlateCanvasDrag::None,
          "a Pan tool press on an overlay cannot acquire a canvas gesture");
    beginPlateCanvasDrag(capture, 1, true, false, true, true, {25, 20}, true);
    check(consumePlateCanvasDrag(capture, 1, false, true, true) == PlateCanvasDrag::Orbit,
          "right drag can still orbit with the Pan tool active");
  }

  {
    using namespace cryostudio::ui;
    PlateCanvasNavigation capture;
    beginPlateCanvasDrag(capture, 0, true, false, true, false, {100, 100});
    const auto press = advancePlateCanvasDrag(capture, 0, true, false, false, {100, 100}, 6);
    const auto release = advancePlateCanvasDrag(capture, 0, false, true, false, {140, 120}, 6);
    check(press.delta == std::array<double, 2>{0, 0} &&
          release.action == PlateCanvasDrag::Orbit && release.delta == std::array<double, 2>{40, 20},
          "release-only motion crosses its own pixel threshold and produces the full final delta");
    PlateViewportState camera;
    orbitPlateViewport(camera, release.delta[0], release.delta[1]);
    check(camera.camAz == 51 && camera.camEl == 25,
          "quick press/up screen motion actually changes both camera angles");
    check(advancePlateCanvasDrag(capture, 0, false, true, false, {140, 120}, 6).delta ==
          std::array<double, 2>{0, 0}, "final screen delta cannot be consumed twice");
    beginPlateCanvasDrag(capture, 0, true, false, true, false, {100, 100});
    check(advancePlateCanvasDrag(capture, 0, true, false, false, {102, 101}, 6).delta ==
          std::array<double, 2>{0, 0}, "below-threshold motion does not rotate");
    check(advancePlateCanvasDrag(capture, 0, true, false, false, {110, 104}, 6).delta ==
          std::array<double, 2>{10, 4}, "first threshold crossing includes motion since initial press");
    check(advancePlateCanvasDrag(capture, 0, true, false, false, {112, 105}, 6).delta ==
          std::array<double, 2>{2, 1}, "later held frames apply only unconsumed screen motion");
    check(advancePlateCanvasDrag(capture, 0, false, true, false, {115, 108}, 6).delta ==
          std::array<double, 2>{3, 3}, "mouse-up applies only the unconsumed final motion");
    for (const int button : {0, 2}) {
      beginPlateCanvasDrag(capture, button, true, button == 0, true, true, {100, 100});
      const auto pan = advancePlateCanvasDrag(capture, button, false, true, true, {120, 115}, 6);
      check(pan.action == PlateCanvasDrag::Pan && pan.delta == std::array<double, 2>{20, 15},
            "quick middle and Shift pans produce final screen delta with no held-motion update");
    }
    beginPlateCanvasDrag(capture, 0, true, false, true, false, {100, 100});
    const auto tool = advancePlateCanvasDrag(capture, 0, false, true, true, {140, 120}, 6);
    check(tool.action == PlateCanvasDrag::None && tool.delta == std::array<double, 2>{0, 0},
          "finishing a tool gesture consumes no camera displacement");
    beginPlateCanvasDrag(capture, 1, false, false, true, false, {100, 100});
    check(!plateCanvasClick(capture, 1, {100, 100}, 6), "outside press cannot open a context menu");
    const auto outside = advancePlateCanvasDrag(capture, 1, false, true, false, {140, 120}, 6);
    check(outside.action == PlateCanvasDrag::None && outside.delta == std::array<double, 2>{0, 0},
          "release-only movement from a press outside the canvas cannot rotate");
    beginPlateCanvasDrag(capture, 1, true, false, true, false, {100, 100});
    check(plateCanvasClick(capture, 1, {103, 102}, 6), "right click tolerates pointer jitter");
    check(!plateCanvasClick(capture, 1, {110, 100}, 6), "release-only orbit cannot open the context menu");
    advancePlateCanvasDrag(capture, 1, true, false, false, {110, 100}, 6);
    check(!plateCanvasClick(capture, 1, {100, 100}, 6), "orbit returning to its start cannot open the menu");

    beginPlateCanvasDrag(capture, 0, true, false, true, false, {100, 100});
    check(plateCanvasClick(capture, 0, {103, 102}, 6), "a genuine blank click can deselect");
    check(!plateCanvasClick(capture, 0, {106, 100}, 6),
          "motion arriving only on release is an orbit and preserves selection");
    advancePlateCanvasDrag(capture, 0, true, false, false, {125, 100}, 6);
    check(!plateCanvasClick(capture, 0, {100, 100}, 6), "orbit back to the press point preserves selection");
    beginPlateCanvasDrag(capture, 0, true, false, true, false, {100, 100});
    advancePlateCanvasDrag(capture, 0, true, false, true, {100, 100}, 6);
    check(!plateCanvasClick(capture, 0, {101, 100}, 6),
          "a direct footprint manipulation cannot be committed again as a selection click");
  }

  {
    cryo::AdaptivePlateField field;field.domainMin={0,0,0};field.domainMax={.064,.064,.064};
    field.cells={{{0,0,0},{.060,.060,.008},280,{},false,"plate"}};
    const auto bounds=cryostudio::ui::plateAdaptiveDisplayBounds(field);
    cryostudio::ui::PlateViewportState state;
    check(bounds[1][2]==.008 && cryostudio::ui::platePhysicalSlicePosition(state,bounds)==.004,
          "Adaptive initial plane uses occupied physical leaves instead of padded empty cube");
    state.physicalSlicePosition[2]=.003;
    check(cryostudio::ui::platePhysicalSlicePosition(state,bounds)==.003,
          "authored physical section is retained within current solved extent");
  }
  {
    using namespace cryostudio::ui;
    using namespace cryo::app;
    auto uniform=std::make_shared<cryo::PlateSimResult>();uniform->ok=true;
    uniform->grid={2,1,1,1,{0,0,0}};uniform->solid={1,1};uniform->T={280,300};
    PlateFieldIdentity uniformId{PlateFieldMethod::Uniform,"10","grid-u","temperature","run-u",{}, {}};
    PlateRunComparison comparison;
    check(observePlateComparisonRun(comparison,uniform,uniformId,10) && keepPlateComparisonReference(comparison),
          "a completed Uniform run can be retained as an immutable physical comparison reference");
    comparison.probe={.25,.5,.5};comparison.plane=.4;comparison.colorDomainK={270,310};
    const auto worldBounds=comparison.bounds;const auto colors=comparison.colorDomainK;
    auto adaptive=std::make_shared<cryo::PlateSimResult>();adaptive->ok=true;
    auto field=std::make_shared<cryo::AdaptivePlateField>();field->domainMin={0,0,0};field->domainMax={2,1,1};
    field->meshFingerprint="adaptive-comparison";
    field->cells={{{0,0,0},{1,1,1},282,{},false,"plate"},{{1,0,0},{2,1,1},302,{},false,"plate"}};
    adaptive->adaptive=field;
    PlateFieldIdentity adaptiveId{PlateFieldMethod::Adaptive,"11",field->meshFingerprint,"temperature","run-a",{}, {}};
    check(observePlateComparisonRun(comparison,adaptive,adaptiveId,11),"Adaptive and Uniform share the comparison field-access contract");
    const auto sampled=samplePlateRunComparison(comparison,2,1);
    check(sampled.referenceProbe.temperature==280 && sampled.currentProbe.temperature==282 &&
          sampled.referenceSection && sampled.currentSection &&
          sampled.referenceSection->raster.section.origin==sampled.currentSection->raster.section.origin &&
          sampled.referenceSection->raster.section.spanU==sampled.currentSection->raster.section.spanU &&
          sampled.referenceSection->slice.worldPos==.4 && sampled.currentSection->slice.worldPos==.4,
          "both methods sample exactly the same world probe and physical section plane");
    check(comparison.reference->result==uniform && comparison.reference->inputRevision==10 &&
          comparison.bounds==worldBounds && comparison.colorDomainK==colors && comparison.probe[0]==.25,
          "new method or mesh never replaces the kept run, coordinates, extent or shared color scale");
    auto fine=std::make_shared<cryo::PlateSimResult>();fine->ok=true;fine->grid={4,2,2,.5,{0,0,0}};
    fine->solid.assign(16,1);fine->T.assign(16,290);
    auto fineId=uniformId;fineId.run="run-fine";fineId.physicalRevision="12";
    check(observePlateComparisonRun(comparison,fine,fineId,12) && comparison.plane==.4 &&
          comparison.bounds==worldBounds && comparison.colorDomainK==colors &&
          samplePlateRunComparison(comparison,2,1).currentProbe.temperature==290,
          "a different Uniform grid keeps physical comparison controls stable");
    auto failed=std::make_shared<cryo::PlateSimResult>();
    check(!observePlateComparisonRun(comparison,failed,fineId,13) &&
          !observePlateComparisonRun(comparison,{},fineId,14) && comparison.reference->result==uniform,
          "failed or cancelled attempts cannot overwrite a kept comparison field");
    PlateViewportState viewport;viewport.comparison=comparison;plateViewportResultArrived(viewport,*fine,12);
    check(viewport.comparison.reference->result==uniform && viewport.comparison.colorDomainK==colors &&
          viewport.comparison.plane==.4,"result arrival leaves reference, physical plane and shared scale unchanged");
    auto station=std::make_shared<cryo::PlateSimResult>(*uniform);station->grid.origin={10,0,0};station->T={320,330};
    auto stationId=uniformId;stationId.run="run-other-station";stationId.station="branch-b/station-2";stationId.frame=7;
    check(observePlateComparisonRun(comparison,station,stationId,15) &&
          comparison.current->identity.station==stationId.station && comparison.current->identity.frame==7 &&
          samplePlateRunComparison(comparison,2,1).currentProbe.validity==PlateFieldValidity::Outside,
          "distinct station geometry and frame identity are sampled from the actual retained station field");
    cryo::TriangleMesh baseMesh;std::vector<cryo::HeatSourceRect> loads(1);
    std::vector<cryo::SourceBodySpec> bodies(1);PlateViewportGeometry authored;
    authored.mesh=&baseMesh;authored.sourceRects=&loads;authored.sourceBodies=&bodies;
    authored.bounds=worldBounds;authored.station=stationId.station;
    const auto thermal=plateViewportThermalGeometry(authored);
    check(!thermal.mesh && !thermal.sourceRects && !thermal.sourceBodies && !thermal.bounds &&
          thermal.station==authored.station && authored.mesh==&baseMesh && authored.sourceRects==&loads,
          "station thermal inspection strips global authoring overlays without mutating current/base CAD");
    authored.station.reset();check(plateViewportThermalGeometry(authored).mesh==&baseMesh,
          "normal current/base plate retains existing Uniform CAD and overlay behavior");
  }
  {
    using namespace cryostudio::ui;
    cryo::AdaptivePlateField geometryField;geometryField.domainMin={0,0,0};geometryField.domainMax={2,1,1};
    geometryField.cells={{{0,0,0},{1,1,1},std::nan(""),{},false,"plate"},
                         {{1,0,0},{2,1,1},std::nan(""),{},false,"die"}};
    const auto rectangles=preparedMeshSection(geometryField,SliceAxis::Z,.5);
    check(rectangles==std::vector<std::array<double,4>>({{0,0,1,1},{1,0,2,1}}) &&
        preparedMeshSection(geometryField,SliceAxis::X,1).size()==1 &&
        preparedMeshSection(geometryField,SliceAxis::Z,2).empty(),
        "prepared preview uses actual physical leaf rectangles and side rules without reading temperatures");
    std::vector<cryo::HeatSourceRect> loads(2);loads[1].face=cryo::LoadFaceDir::PosX;
    cryo::SourceBodySpec body;body.id="die";body.regions={{"hot",0,0,0,.1,.1,.1,1}};
    std::vector<cryo::SourceBodySpec> bodies{body};PlateViewportGeometry authored;
    authored.inputRevision=17;authored.sourceRects=&loads;authored.sourceBodies=&bodies;
    authored.bounds=std::array<std::array<double,3>,2>{{{0,0,0},{2,1,1}}};
    PlateViewportState focused;cryo::app::PlatePreparationDiagnostic diagnostic;
    diagnostic.physicalRevision="17";diagnostic.entityId="source:1";diagnostic.worldLocation=std::array<double,3>{1,.2,.3};
    check(focusPlatePreparationDiagnostic(focused,diagnostic,authored) && focused.directEdit.selected &&
        focused.directEdit.selected->index==1 && focused.directEdit.selected->dir==1 && !focused.directEdit.drag &&
        focused.showPreparedMesh && focused.physicalSlicePosition[2]==.3 && focused.navigation.targetOffset[1]==-.3,
        "diagnostics select the exact source and frame its world location without creating a result");
    diagnostic.entityId="hot";check(focusPlatePreparationDiagnostic(focused,diagnostic,authored) &&
        focused.directEdit.selected && focused.directEdit.selected->region && focused.directEdit.bodyIdentity=="die",
        "region diagnostics select their owning body/region");
    diagnostic.entityId="die";check(focusPlatePreparationDiagnostic(focused,diagnostic,authored) &&
        focused.selectedBodyId=="die","body diagnostics highlight the exact authored owner");
    cryo::PlateSimResult retainedUniform;retainedUniform.ok=true;
    auto completedUniform=std::make_shared<const cryo::PlateSimResult>(retainedUniform);
    auto failedAttempt=std::make_shared<cryo::PlateSimResult>();
    check(retainedPlateViewportResult({},completedUniform)==completedUniform &&
        retainedPlateViewportResult(failedAttempt,completedUniform)==completedUniform &&
        retainedPlateViewportResult(completedUniform,failedAttempt)==completedUniform &&
        !retainedPlateViewportResult({},failedAttempt),
        "cleared/failed attempts retain completed Uniform viewport exactly like Adaptive without replacing its owner");
    PlateViewportState legacyDefault;
    check(!plateViewportUsesCadAuthoring(legacyDefault,&retainedUniform) &&
        plateViewportUsesCadAuthoring(focused,&retainedUniform) && !retainedUniform.adaptive,
        "diagnostic authoring works with a retained Uniform result while its default display stays unchanged");
    diagnostic.physicalRevision="16";diagnostic.entityId="source:0";
    check(!focusPlatePreparationDiagnostic(focused,diagnostic,authored) && focused.selectedBodyId=="die",
        "stale diagnostic cannot focus or retarget a newer assignment");
  }
  return failures == 0 ? 0 : 1;
}
