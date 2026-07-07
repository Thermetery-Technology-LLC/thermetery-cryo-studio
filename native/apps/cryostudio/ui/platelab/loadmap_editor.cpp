// loadmap_editor.cpp — "Heat load map" card painter + pointer plumbing.
// See loadmap_editor.hpp for the binding contract.
//
// N7.0 STUB — Lane B [O] replaces this body with the painter over cryo/app/loadmap.hpp.
#include "loadmap_editor.hpp"

#include "imgui.h"

namespace cryostudio::ui {

void drawLoadMapEditor(cryo::app::AppState& st, PlateLabUiState& ui) {
  (void)st;
  (void)ui;
  ImGui::TextUnformatted("Heat load map lands in N7.");  // STUB
}

}  // namespace cryostudio::ui
