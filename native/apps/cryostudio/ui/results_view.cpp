// ============================================================================================
// ui/results_view.cpp — N5.3 stub; the [S] executor replaces this with the ResultsView.tsx +
// StatePointTable/EnergyBalanceCard/WarningsPanel port (see results_view.hpp for the contract).
// ============================================================================================
#include "results_view.hpp"

#include <imgui.h>

namespace cryostudio::ui {

void drawResultsView(cryo::app::AppState& app) {
  (void)app;
  ImGui::TextUnformatted("Results view lands with N5.3. Hit Run to solve the cycle.");
}

}  // namespace cryostudio::ui
