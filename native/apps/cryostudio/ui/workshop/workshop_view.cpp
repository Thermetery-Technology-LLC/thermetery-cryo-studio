// ============================================================================================
// ui/workshop/workshop_view.cpp — N8.0 SKELETON STUB. Lane U1b replaces this body per the
// workshop_view.hpp contract (composite viewport + HUD + dock column). The stub keeps the
// pre-N8 placeholder note so the shell builds and --frames review passes unchanged.
// ============================================================================================
#include "ui/workshop/workshop_view.hpp"

#include "imgui.h"

namespace cryostudio::ui {

void drawWorkshopView(cryo::app::AppState& app, WorkshopViewState& state,
                      const WorkshopViewDeps& deps) {
  (void)app;
  (void)state;
  (void)deps;
  ImGui::TextUnformatted("Workshop view lands in N8.");
}

void workshopViewUnmounted(cryo::app::AppState& app, WorkshopViewState& state) {
  (void)app;
  // Contract: flush (never drop) pending debounced writes, then dispose (U1b).
  if (state.writeback) {
    state.writeback->flushAll();
    state.writeback->dispose();
    state.writeback.reset();
  }
}

}  // namespace cryostudio::ui
