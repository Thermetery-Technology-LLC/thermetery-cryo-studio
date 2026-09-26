// ============================================================================================
// ui/platelab/loop_panel.hpp — E13/P2 (D-E13-17) the "Loop of plates" card + its results
// section. NATIVE-ONLY: there is no LoopCard.tsx and none is planned (D-E13-11), so unlike the
// four mirrored plate-lab cards these two renderers owe no web twin and no byte-parity review.
//
// [F]-OWNED CONTRACT, same shape as plate_panels.hpp: this TU is WIDGET ORDER ONLY. Every
// derived string, threshold, row and tone comes from ui/platelab/loop_panel_model.{hpp,cpp}
// (ImGui-free, ctest `cryostudio::loop_panel_model`); static widget labels/tooltips are
// literals here exactly as results_panel.cpp / controls_panel.cpp spell theirs. Non-ASCII UI
// bytes are explicit UTF-8 escapes. All reads/writes go to cryo::app::AppState (the
// authoritative store): the card mutates st.plate.loop directly and advances
// markPlateInputChanged(); the run is emitted through PlateLabActions::runPlateLoop so no
// solver call lives in this TU (the ChromeActions precedent).
// ============================================================================================
#pragma once

#include "cryo/app/app_state.hpp"
#include "ui/platelab/plate_lab_view_model.hpp"
#include "ui/platelab/plate_panels.hpp"

namespace cryostudio::ui {

/// Left column, after drawPlateSimPanel: the "Loop of plates" card (own PlateDraftDomain::Loop,
/// own "Run loop").
void drawLoopPanel(cryo::app::AppState& st, PlateLabUiState& ui, const PlateLabActions& actions);

/// Right column, after drawPlateResultsPanel: the "Loop of plates" results section + station
/// selector + apply.
void drawLoopResultsPanel(cryo::app::AppState& st, PlateLabUiState& ui);

}  // namespace cryostudio::ui
