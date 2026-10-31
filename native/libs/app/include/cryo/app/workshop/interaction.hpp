// ============================================================================================
// cryo/app/workshop/interaction.hpp — the workshop gesture state machine (N8.0 [F] contract;
// lane U1a implements src/workshop/interaction.cpp; U1b feeds it ImGui input).
//
// Backbone = the web's TRANSIENT-VS-COMMIT split (PartGizmo.tsx / TubesLayer.tsx):
// a drag mutates a TRANSIENT pose (matrix / waypoint working copy) that only the renderer
// sees; the store is written ONCE on drag end. Native mirrors with an explicit machine so
// gesture ctests drive it headlessly.
//
// States: Idle, Select (left press on empty space/tube/port), DragPart and DragWaypoint.
// The first left press selects and arms movement; the initial grab offset is preserved.
// PendingConnect is an independent click latch. Right orbit and middle/Shift pan live in the view.
//
// Pinned event rules (web sources):
//   - click part body: select in BOTH stores (selectedNodeId + workshop selected {Part, id});
//     click tube: setSelectedNode(null) + select {Tube, id}; click waypoint sphere:
//     setSelectedNode(null) + select {Waypoint, id, index} (TubesLayer:418-431).
//   - click-miss (no pick hit): clear BOTH selections (WorkshopView onPointerMissed).
//   - double-click tube: insert waypoint at insertionIndexForHit(hit, startTip, endTip,
//     waypoints) — nearest polyline segment of [startLeadTip, ...waypoints, endLeadTip], new
//     interior index = segment index; select the new waypoint; freeze autoRouted = false;
//     schedule writeback (TubesLayer:57-83, 446-457).
//   - part drag end: transformFromMatrix(transient, benchY captured at drag start,
//     prevRotationY) → setTransform (ONE store write per drag).
//   - waypoint drag: working copy seeded from route at drag start; per-move rebuildRoute
//     transient; drag end → commitWaypoints (waypoints replaced, autoRouted = false,
//     writeback scheduled) (TubesLayer:235-254, 433-444).
//   - connect gesture (`tubeInteraction.ts` + thin `TubesLayer` adapter): first click must be an OUTPUT port (input-first
//     ignored); second click on the SAME node cancels; out→in or in→out completes via
//     AppState::onConnect {source, sourceHandle, target, targetHandle}; anything else clears.
//   - Escape: clear both selections and cancel PendingConnect (mirrors WorkshopView plus the
//     workshopStore-owned transient latch).
//   - Delete/Backspace, NEVER while a text field is active (ImGui WantTextInput mirror of
//     isEditingTarget): tube selected → deleteTubeEdge; waypoint selected → remove that
//     waypoint, freeze autoRouted = false, RESELECT THE TUBE, schedule writeback; else if a
//     part is selected (appStore selectedNodeId) → deleteNode + select(null)
//     (WorkshopView:116-133 + TubesLayer:462-483 — note the tube handler runs first on the
//     web by listener registration; native dispatches in that same precedence: tube/waypoint
//     selection wins over part deletion).
//   - drag updates NEVER write the store mid-gesture; syncRoutesToEngine runs on committed
//     transform/route changes (the view's effect mirror), not per frame.
// ============================================================================================
#pragma once

#include <functional>
#include <optional>
#include <string>

#include "cryo/app/vec_math.hpp"
#include "cryo/app/workshop/pick.hpp"
#include "cryo/app/workshop_state.hpp"

namespace cryo::app {
class AppState;
}
namespace cryo::app::tubes {
class RouteWriteback;
}

namespace cryo::app::workshop {

struct PendingPort {
  std::string nodeId;
  std::string handle;
  bool isOutput{false};
};

/// Interaction machine state (headless-testable; the ImGui view is a thin input adapter).
struct InteractionState {
  enum class Mode : uint8_t { Idle, Select, DragPart, DragWaypoint } mode{Mode::Idle};
  std::optional<PendingPort> pending;   ///< connect-gesture latch
  Mat4 transientMatrix;                 ///< DragPart working pose
  std::vector<std::array<double, 3>> transientWaypoints;  ///< DragWaypoint working copy
  double dragBenchY{0};                 ///< benchY captured at part-drag start
  double dragPrevRotationY{0};
  bool dragMoved{false};
  Vec3 dragGrabOffset;  ///< entity origin minus the initial pointer-plane hit
  /// Press-position NDC captured on every pointer down — the R3F click-delta
  /// mirror (release within kClickNdcThreshold ⇒ click, else camera drag). Added at the
  /// Wave-2 gate to retire U1a's documented dragBenchY/dragPrevRotationY member reuse.
  double pressNdcX{0};
  double pressNdcY{0};
};

/// Events (U1b translates ImGui IO → these; gesture ctests emit them directly).
struct PointerEvent {
  enum class Type : uint8_t { Down, Move, Up, DoubleClick, Wheel } type{Type::Down};
  double ndcX{0};
  double ndcY{0};
  double wheel{0};
  bool textFieldActive{false};  ///< ImGui WantTextInput (isEditingTarget mirror)
};

struct KeyEvent {
  enum class Key : uint8_t { Escape, Delete } key{Key::Escape};
  bool textFieldActive{false};
};

/// Full context the machine mutates. Writeback clock comes from the caller (injected).
struct InteractionContext {
  AppState* app{nullptr};
  WorkshopState* workshop{nullptr};
  WorkshopCamera* camera{nullptr};
  tubes::RouteWriteback* writeback{nullptr};
  double aspect{1};
  double nowMs{0};
};

void handlePointer(InteractionState& s, const InteractionContext& ctx, const PointerEvent& ev);
void handleKey(InteractionState& s, const InteractionContext& ctx, const KeyEvent& ev);

}  // namespace cryo::app::workshop
