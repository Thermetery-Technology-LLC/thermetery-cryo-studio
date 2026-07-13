// ============================================================================================
// Thin ImGui adapter for the Workshop Tube Inspector. Presentation and gauge-change policy
// live in tube_inspector_model; graph deletion/writeback remain in their domain owners.
// ============================================================================================
#pragma once

namespace cryo::app {
class AppState;
namespace tubes {
class RouteWriteback;
}
namespace workshop {
struct LiveBinding;
}
}  // namespace cryo::app

namespace cryostudio::ui {

void drawTubeInspector(cryo::app::AppState& app,
                       cryo::app::tubes::RouteWriteback* writeback,
                       double nowMs,
                       const cryo::app::workshop::LiveBinding& liveBinding);

}  // namespace cryostudio::ui
