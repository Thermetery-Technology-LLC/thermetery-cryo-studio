// ============================================================================================
// workshop_view_state.hpp — pure instance-owned state for the native Workshop UI adapter.
// ============================================================================================
#pragma once

namespace cryostudio::ui {

enum class WorkshopPointerAction { Select, Orbit, Pan };
/// Mouse buttons follow ImGui: left=0, right=1, middle=2. Shift always pans.
constexpr WorkshopPointerAction workshopPointerAction(int button, bool shift) {
  return shift || button == 2 ? WorkshopPointerAction::Pan
       : button == 1 ? WorkshopPointerAction::Orbit : WorkshopPointerAction::Select;
}

struct WorkshopAdapterState {
  int renderWidth{-1};
  int renderHeight{-1};
  bool resizeFailed{false};
  bool leftCaptured{false};
  bool doubleClickPending{false};
  bool panCaptured{false};
  bool orbitCaptured{false};
  int navigationButton{2};
  bool hudCollapsed{false};

  /// Mounted-component gesture state dies on a tab unmount. Renderer cache and the session HUD
  /// preference deliberately survive.
  void resetGestureCapture() noexcept {
    leftCaptured = false;
    doubleClickPending = false;
    panCaptured = false;
    orbitCaptured = false;
  }

  /// A newly attached renderer must receive its first resize even when its requested dimensions
  /// equal those of the renderer it replaced.
  void invalidateRenderTarget() noexcept {
    renderWidth = -1;
    renderHeight = -1;
    resizeFailed = false;
  }
};

}  // namespace cryostudio::ui
