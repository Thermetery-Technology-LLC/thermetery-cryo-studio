// ============================================================================================
// ui_font.hpp — the native shell's shared embedded ImGui font contract.
// ============================================================================================
#pragma once

struct ImFont;
struct ImGuiIO;

namespace cryostudio::ui {

/// Add the embedded DejaVu Sans UI font to `io.Fonts`. The windowed shell and headless Builder
/// layout runner must use this exact initializer so their text metrics cannot drift.
ImFont* addEmbeddedUiFont(ImGuiIO& io);

}  // namespace cryostudio::ui
