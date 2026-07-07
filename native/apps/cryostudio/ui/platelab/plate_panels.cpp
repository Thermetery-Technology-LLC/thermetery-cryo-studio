// plate_panels.cpp — Geometry / Plate sim / Refrigerant channels / Results cards.
// See plate_panels.hpp for the binding contract.
//
// N7.0 STUB — Lane C [S] replaces these bodies with the 1:1 panel ports (MeshPanel.tsx,
// ControlsPanel.tsx, ChannelsCard.tsx, ResultsPanel.tsx).
#include "plate_panels.hpp"

#include "imgui.h"

namespace cryostudio::ui {

void drawGeometryPanel(cryo::app::AppState& st, PlateLabUiState& ui,
                       const PlateLabActions& actions, bool& persistCamera) {
  (void)st;
  (void)ui;
  (void)actions;
  (void)persistCamera;
  ImGui::TextUnformatted("Geometry panel lands in N7.");  // STUB
}

void drawPlateSimPanel(cryo::app::AppState& st, PlateLabUiState& ui,
                       const PlateLabActions& actions) {
  (void)st;
  (void)ui;
  (void)actions;
  ImGui::TextUnformatted("Plate sim panel lands in N7.");  // STUB
}

void drawPlateResultsPanel(cryo::app::AppState& st, PlateLabUiState& ui) {
  (void)st;
  (void)ui;
  ImGui::TextUnformatted("Plate results panel lands in N7.");  // STUB
}

}  // namespace cryostudio::ui
