// Native Loads inspector. CAD owns spatial selection, placement and direct dragging;
// this panel keeps every plate/IHS face load and body/volume region accessible with
// explicit physical ownership. The optional diagram shows one selected plate face
// only and never projects opposite faces, body volumes or IHS attachments together.
// Authored edits use the shared app load/region/body commands and history. Legacy
// v5 storage and engine coordinates remain unchanged.
#pragma once

#include "cryo/app/app_state.hpp"
#include "plate_lab_view_model.hpp"

namespace cryostudio::ui {

/// Full Loads inspector and optional selected-face dimensional context.
struct PlateViewportState;
void drawLoadMapEditor(cryo::app::AppState& st, PlateLabUiState& ui, PlateViewportState* viewport = nullptr);

}  // namespace cryostudio::ui
