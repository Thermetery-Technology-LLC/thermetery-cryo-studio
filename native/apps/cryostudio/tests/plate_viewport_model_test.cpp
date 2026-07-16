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

  return failures == 0 ? 0 : 1;
}
