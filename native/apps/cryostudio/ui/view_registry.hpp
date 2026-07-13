// ============================================================================================
// ui/view_registry.hpp — exhaustive native mirror of the web application view tabs.
//
// Stable keys feed ImGui dock IDs, labels feed the TopBar, and window titles feed persisted
// docking. Keep the fields separate even while label/title text happens to match.
// ============================================================================================
#pragma once

#include <array>

#include "cryo/app/app_state.hpp"

namespace cryostudio::ui {

struct ViewDescriptor {
  cryo::app::AppView view;
  const char* stableKey;
  const char* tabLabel;
  const char* windowTitle;
};

const std::array<ViewDescriptor, 4>& viewRegistry();
const ViewDescriptor& viewDescriptor(cryo::app::AppView view);

}  // namespace cryostudio::ui
