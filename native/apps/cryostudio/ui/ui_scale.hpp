// ui_scale.hpp — the session UI scale (Windows display-scale mirror).
//
// The shell owns the value: 1.0 (100%) unless View ▸ "Scale UI with Windows display" is on
// (the default), in which case it is the GLFW window content scale — the Windows resolution
// scaler, e.g. 1.5 at 150%. Fonts and ImGuiStyle metrics are scaled by the shell itself
// (style.FontScaleDpi + ScaleAllSizes, applyUiScale in window_app.cpp); THIS accessor exists only
// for widgets sized in ABSOLUTE pixels (fixed field widths, the plate-viewport legend, combo
// reserves) that ImGui cannot scale for us. `px * uiScale()` is the native analogue of CSS px
// under the browser's devicePixelRatio — which the web mirror gets for free — so multiplying
// here PRESERVES panel parity rather than deviating from it.
//
// Headless paths (dump-layout, --ws-image, the ctest surface) never set this, so it stays 1.0
// and every byte-gated layout/golden dump is untouched.
#pragma once

namespace cryostudio::ui {

inline float& uiScaleRef() {
  static float s = 1.0f;
  return s;
}
/// Current UI scale (≥ 0.5, ≤ 4.0; 1.0 = 100%). UI-thread only.
inline float uiScale() { return uiScaleRef(); }
/// Shell-only setter; out-of-range values (a broken monitor query) clamp to 1.0.
inline void setUiScale(float s) { uiScaleRef() = (s >= 0.5f && s <= 4.0f) ? s : 1.0f; }

}  // namespace cryostudio::ui
