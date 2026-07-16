// ============================================================================================
// plate_viewport_model_test.cpp — pure camera, slice, and cutoff transition contract.
// ============================================================================================
#include <cstdio>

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

  PlateViewportState state;
  check(state.sliceK == 0 && !state.view3d && state.camAz == 35.0 && state.camEl == 33.0 &&
            state.cutoff3d == -1 && state.showCad,
        "defaults preserve the native viewport framing, full-solid sentinel, and CAD-on default");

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

  const cryostudio::ui::PlateProbeIndex interior =
      cryostudio::ui::plateViewportProbeIndex(0.25, 0.75, 20, 12, 4);
  check(interior.i == 5 && interior.j == 9 && interior.k == 4,
        "probe mapping truncates normalized coordinates into the selected slice");
  const cryostudio::ui::PlateProbeIndex edge =
      cryostudio::ui::plateViewportProbeIndex(1.0, 1.0, 20, 12, 4);
  check(edge.i == 20 && edge.j == 12,
        "probe mapping preserves the historical unclamped right/bottom edge");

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

  return failures == 0 ? 0 : 1;
}
