// ============================================================================================
// workshop_view_state.hpp — pure instance-owned state for the native Workshop UI adapter.
// ============================================================================================
#pragma once

namespace cryostudio::ui {

struct WorkshopAdapterState {
  int renderWidth{-1};
  int renderHeight{-1};
  bool resizeFailed{false};
  bool leftCaptured{false};
  bool doubleClickPending{false};
  bool panCaptured{false};
  bool hudCollapsed{false};

  /// Mounted-component gesture state dies on a tab unmount. Renderer cache and the session HUD
  /// preference deliberately survive.
  void resetGestureCapture() noexcept {
    leftCaptured = false;
    doubleClickPending = false;
    panCaptured = false;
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
