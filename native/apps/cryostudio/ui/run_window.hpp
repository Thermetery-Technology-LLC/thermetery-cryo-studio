// ============================================================================================
// ui/run_window.hpp — the run window's ImGui adapter (E19). It draws what runWindowView
// (run_window_model.hpp) returns, in the house pattern of the shell's prompts (a modal popup,
// centred, AlwaysAutoResize | NoSavedSettings).
// ============================================================================================
#pragma once

#include "ui/run_window_model.hpp"

namespace cryostudio::ui {

/// Draws the modal for `view` and returns true on the frame its Cancel button was clicked (an
/// enabled button only; one click gives one true). The window has no title-bar close and no
/// Escape binding.
///
/// hidden: the window is not shown this frame. It is never opened, and one that is open is
/// dropped (ImGui closes a popup that is not submitted), so a document prompt (Save changes?,
/// Recover unsaved work?) owns popup level 0. A caller that has no window to show passes
/// hidden = true too. The window reopens on the first frame with hidden = false.
bool drawRunWindow(const RunWindowView& view, bool hidden);

/// The app's one ImGui::ProgressBar call (cryostudio::progress_bar_guard): draws
/// measuredBarValue(fraction), so a bar never gets a negative value (ImGui's cycling bar).
/// width as ImGui::ProgressBar's size.x (-1 fills the line); overlay may be null.
void drawMeasuredBar(double fraction, float width, const char* overlay);

}  // namespace cryostudio::ui
