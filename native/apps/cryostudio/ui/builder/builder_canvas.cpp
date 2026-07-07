// builder_canvas.cpp — N6.0 [F] stub; the N6.2 [S] lane replaces this body (contract in the
// hpp). Keeps the pane non-empty so the N6.0 shell mount is visually checkable.
#include "ui/builder/builder_canvas.hpp"

#include <imgui.h>

namespace cryostudio::ui {

void drawBuilderCanvas(cryo::app::AppState& app, BuilderUiState& ui) {
  const ImVec2 avail = ImGui::GetContentRegionAvail();
  ui.canvasSizeScreen = {static_cast<double>(avail.x), static_cast<double>(avail.y)};
  ImGui::TextDisabled("Canvas lands in N6.2 (%d nodes, %d edges).",
                      static_cast<int>(app.nodes.size()), static_cast<int>(app.edges.size()));
}

}  // namespace cryostudio::ui
