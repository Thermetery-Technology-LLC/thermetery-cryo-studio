#pragma once

#include "ui/platelab/plate_lab_view_model.hpp"
#include "ui/platelab/plate_viewport_model.hpp"

namespace cryostudio::ui {

// The tree queues its selection until the current inspector has submitted any field blur.
struct PlateModelTarget {
  explicit PlateModelTarget(PlateWorkspacePage destination) : page(destination) {}
  PlateWorkspacePage page;
  std::optional<ViewportEditSelection> object;
  std::optional<std::string> body;
  std::optional<PortEnd> port;
  std::size_t component{0};
};

std::optional<PlateModelTarget> drawPlateModelTree(const cryo::app::PlateLabState& plate,
    PlateLabUiState& ui, const PlateViewportState& viewport);
void drawPlateComponentInspector(cryo::app::AppState& app, PlateLabUiState& ui);

}  // namespace cryostudio::ui
