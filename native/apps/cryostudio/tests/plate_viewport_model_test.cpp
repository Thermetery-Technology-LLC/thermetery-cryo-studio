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

  // Native issue #61: authored footprints use plate-local minimum corners. The pure 3D plan puts
  // the IHS against the plate, then a covered source below it; an off-slab source touches the plate
  // directly. The same plan feeds the render key so geometry-only edits cannot leave a stale frame.
  {
    using cryostudio::ui::makePlateRenderKey;
    using cryostudio::ui::plateViewportLoadStack;
    using cryostudio::ui::PlateLoadStackRole;
    using cryostudio::ui::PlateViewportGeometry;

    std::vector<cryo::HeatSourceRect> sources{
        cryo::HeatSourceRect{0.01, 0.01, 0.01, 0.005, 100.0, std::string("covered")},
        cryo::HeatSourceRect{0.05, 0.035, 0.005, 0.005, 20.0, std::string("off slab")},
    };
    PlateViewportGeometry geometry;
    geometry.bounds = std::array<std::array<double, 3>, 2>{
        std::array<double, 3>{0.1, -0.2, 0.03}, std::array<double, 3>{0.16, -0.15, 0.036}};
    geometry.loadSources = &sources;
    geometry.ihsBlock = cryo::IhsBlockSpec{0.005, 0.005, 0.04, 0.03, 2.0};
    geometry.inputRevision = 11;
    const auto plan = plateViewportLoadStack(geometry);
    check(plan.size() == 3, "load stack: one IHS plus two source footprints are emitted");
    if (plan.size() == 3) {
      const auto& ihs = plan[0];
      check(ihs.role == PlateLoadStackRole::Ihs && !ihs.sourceIndex.has_value() &&
                ihs.colorRgb == std::array<uint8_t, 3>{0x53, 0xd7, 0xf0} &&
                std::abs(ihs.opacity - 0.28) < 1e-12 && ihs.layer == 1,
            "load stack: IHS owns the translucent cyan bottom layer");
      check(std::abs(ihs.bounds[0][0] - 0.105) < 1e-12 &&
                std::abs(ihs.bounds[0][1] - -0.195) < 1e-12 &&
                std::abs(ihs.bounds[1][0] - 0.145) < 1e-12 &&
                std::abs(ihs.bounds[1][1] - -0.165) < 1e-12,
            "load stack: IHS x/y are lower-left min corner plus w/d extents");
      check(std::abs(ihs.bounds[0][2] - 0.028) < 1e-12 &&
                std::abs(ihs.bounds[1][2] - 0.03) < 1e-12,
            "load stack: IHS thickness extends down from the plate minimum z");

      const auto& covered = plan[1];
      check(covered.role == PlateLoadStackRole::Source && covered.sourceIndex == 0 &&
                covered.colorRgb == std::array<uint8_t, 3>{0xff, 0x8a, 0x2a} &&
                std::abs(covered.opacity - 0.72) < 1e-12 && covered.layer == 2,
            "load stack: source footprint is the deterministic orange upper paint layer");
      check(std::abs(covered.bounds[0][0] - 0.11) < 1e-12 &&
                std::abs(covered.bounds[0][1] - -0.19) < 1e-12 &&
                std::abs(covered.bounds[0][2] - 0.027) < 1e-12 &&
                std::abs(covered.bounds[1][2] - 0.028) < 1e-12,
            "load stack: a covered source is a 1 mm footprint below the IHS");

      const auto& offSlab = plan[2];
      check(offSlab.role == PlateLoadStackRole::Source && offSlab.sourceIndex == 1 &&
                std::abs(offSlab.bounds[0][2] - 0.029) < 1e-12 &&
                std::abs(offSlab.bounds[1][2] - 0.03) < 1e-12,
            "load stack: an off-slab source footprint touches the plate directly");
    }

    PlateViewportState keyState;
    const auto before = makePlateRenderKey(nullptr, geometry, 0, keyState, 4);
    geometry.ihsBlock->x += 0.001;  // deliberately keep inputRevision unchanged
    const auto afterIhs = makePlateRenderKey(nullptr, geometry, 0, keyState, 4);
    check(!(before == afterIhs),
          "render key: IHS geometry changes frame identity independently of revision");
    geometry.ihsBlock->x -= 0.001;
    sources[0].x += 0.001;  // same vector allocation and unchanged revision
    const auto afterSource = makePlateRenderKey(nullptr, geometry, 0, keyState, 4);
    check(!(before == afterSource),
          "render key: source geometry changes frame identity independently of revision");
    sources[0].x -= 0.001;

    geometry.ihsBlock->w = 0.0;
    const auto noIhs = plateViewportLoadStack(geometry);
    check(noIhs.size() == 2 && noIhs[0].role == PlateLoadStackRole::Source &&
              std::abs(noIhs[0].bounds[1][2] - 0.03) < 1e-12,
          "load stack: invalid IHS is skipped while valid source footprints remain on the plate");

    PlateViewportGeometry invalidBounds = geometry;
    invalidBounds.bounds = std::array<std::array<double, 3>, 2>{
        std::array<double, 3>{1.0, 0.0, 0.0}, std::array<double, 3>{0.0, 1.0, 1.0}};
    check(plateViewportLoadStack(invalidBounds).empty(),
          "load stack: invalid world bounds fail closed to no annotation geometry");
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

  return failures == 0 ? 0 : 1;
}
