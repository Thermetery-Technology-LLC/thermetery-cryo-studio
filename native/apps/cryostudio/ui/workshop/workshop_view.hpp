// ============================================================================================
// ui/workshop/workshop_view.hpp — the dockable Workshop 3D view ([F] contract).
// window_app.cpp owns its mount/unmount and renderer-resource lifecycle boundary.
//
// Composite layout (WorkshopView.tsx parity): a full-bleed 3D viewport (WorkshopRenderer
// offscreen target via ImGui::Image, FieldTexture precedent) with the HUD overlay painted on
// top (ImDrawList, builder-canvas two-pass idiom), and a right dock column (264 px, builder
// inspector precedent) switching between the part Inspector (existing ui/builder/inspector)
// and the TubeInspector by selection kind (tube/waypoint ⇒ TubeInspector; display policy is
// mirrored and directly gated in tubeInspectorModel.ts / tube_inspector_model.cpp).
//
// Pinned view behaviors (WorkshopView.tsx / TubesLayer.tsx):
//   - MOUNT RULE: while this view is the active tab, syncToGraph(app.workshop, nodes, edges)
//     runs once per frame (behaviorally identical to the web's mount-sync + graph
//     subscription: the function is a fixpoint no-op); it NEVER runs unmounted.
//   - routeSync (syncRoutesToEngine) runs after transform/route/graph commits — the effect
//     mirror; per-frame writeback->tick(nowMs) drives the 300 ms debounce.
//   - UNMOUNT RULE (tab switch away): writeback FLUSH (never drop) then dispose — a route
//     commit inside the debounce window must still reach edge.line (web flush-on-unmount,
//     WorkshopView.tsx:73-85).
//   - Esc / Delete / Backspace / click-miss / connect gesture: the interaction contract
//     (cryo/app/workshop/interaction.hpp); text-field guard = ImGui WantTextInput.
//   - HUD (HudPanel/LiveReadouts/PhHud parity): Run button (shell action with stay=true), capacity/COP
//     readouts with the stale '*' badge, lineDropChips, chargeTotalLabel, and the mini P-h
//     inset reusing the NATIVE P-h painter (ui/ph_diagram.hpp drawPhDiagram — D-E3-6).
//   - Camera reframe-on-mount unless ShellState::persistCamera (plate-lab precedent; the
//     shared toggle's tooltip already names the workshop).
// ============================================================================================
#pragma once

#include <functional>
#include <memory>

#include "cryo/app/app_state.hpp"
#include "cryo/app/workshop/camera.hpp"
#include "cryo/app/workshop/interaction.hpp"
#include "cryo/app/tubes/writeback.hpp"
#include "ui/builder/builder_view_model.hpp"
#include "ui/workshop/workshop_view_state.hpp"

namespace cryostudio {
class WorkshopRenderer;  // workshop_renderer.hpp (V1)
}

namespace cryostudio::ui {

/// UI-thread-owned view state (ShellState member — the plate/builder UiState precedent).
struct WorkshopViewState {
  cryo::app::workshop::WorkshopCamera camera;
  cryo::app::workshop::InteractionState interaction;
  /// Created lazily on first mount, bound to app.setEdgeLine; flushed+disposed on unmount.
  std::unique_ptr<cryo::app::tubes::RouteWriteback> writeback;
  /// Offscreen renderer; created in runWindowedApp beside fieldTex (same lifecycle). The view
  /// draws a loud nonfatal placeholder if creation failed and this remains null.
  std::unique_ptr<cryostudio::WorkshopRenderer> renderer;
  WorkshopAdapterState adapter;
  /// Workshop mounts its own Inspector component; its drafts never alias Builder's instance.
  InspectorUiState inspector;
};

struct WorkshopViewDeps {
  std::function<void()> onRun;  ///< Workshop HUD Run action; retains stay=true through completion.
  double nowMs{0};              ///< monotonic ms (writeback debounce clock)
  bool solverBusy{false};
  bool documentKeysBlocked{false};  ///< E19: a run is tracked; Delete/Backspace change nothing.
};

/// Draw the Workshop window content (inside the dock window "Workshop").
void drawWorkshopView(cryo::app::AppState& app, WorkshopViewState& state,
                      const WorkshopViewDeps& deps);

/// Unmount hook used both for tab switches and process shutdown: flush, then dispose.
void workshopViewUnmounted(WorkshopViewState& state);

}  // namespace cryostudio::ui
