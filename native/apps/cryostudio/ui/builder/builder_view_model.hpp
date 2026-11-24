// ============================================================================================
// builder_view_model.hpp — pure, instance-owned state for the native Builder view.
//
// The web destroys BuilderView (including ReactFlow and every Inspector NumRow draft) whenever
// another tab is selected. Native rendering is immediate-mode, so that component lifetime must
// be represented explicitly instead of leaking through process-static UI caches.
// ============================================================================================
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

#include "cryo/app/builder_interaction.hpp"
#include "cryo/plate_loop.hpp"  // E15/M3: PlateLoopResult (the Evaporator readback rows)

namespace cryostudio::ui {

/// E15/M3 (D-E15-10): the Evaporator Inspector's READBACK rows when a secondary loop has run —
/// every string the panel shows, built here (pure, pinned by cryostudio::builder_view_model) so
/// inspector.cpp only draws. Present IFF `loopResult` carries a `secondary` block.
struct EvaporatorLoopReadbackRow {
  std::string label;
  std::string value;
};
struct EvaporatorLoopReadback {
  std::vector<EvaporatorLoopReadbackRow> rows;
  std::string note;  ///< the provenance line under the rows ("from secondary loop …")
};
/// `sinkKind` is the AUTHORED sink of the loop that produced the result (the result shape alone
/// cannot tell a failed fromCycle pass from a UA one); absent ⇒ named from the result shape.
std::optional<EvaporatorLoopReadback> evaporatorLoopReadback(const cryo::PlateLoopResult* loopResult,
                                                             const std::string& fluidName,
                                                             std::optional<cryo::SinkKind> sinkKind = {});

// Structural Inspector controls are rendered before some NumRows. ImGui reports the old
// NumRow's blur later in that same frame, so applying one of these controls immediately would
// let the stale numeric commit overwrite it. Keep the user's intent as data and apply it after
// every row has been submitted, against the then-current node payload.
struct SetCompressorRefrigerant {
  std::string refrigerant;
};
struct SetCondenserFixedTemperature {
  bool enabled{false};
};
struct SetCondenserMedium {
  cryo::app::CondenserMedium medium{cryo::app::CondenserMedium::Air};
};
struct SetColdPlateLinked {
  bool linked{false};
};
struct SetColdPlateFlooded {
  bool flooded{false};
};

using InspectorDeferredAction =
    std::variant<SetCompressorRefrigerant, SetCondenserFixedTemperature, SetCondenserMedium,
                 SetColdPlateLinked, SetColdPlateFlooded>;

/// Apply a deferred structural action to the latest node payload. Returns nullopt when the
/// action does not match the payload kind; callers must not stale the store in that case.
std::optional<cryo::app::PartData> applyInspectorDeferredAction(
    const cryo::app::PartData& current, const InspectorDeferredAction& action,
    double plateLoadTotal);

struct InspectorFieldDraft {
  std::array<char, 64> buf{};
  bool editing{false};
  std::string snapshot;
};

/// Draft state for one mounted Inspector component. Builder and Workshop own separate instances,
/// matching the separate React component instances in their respective views.
struct InspectorUiState {
  std::unordered_map<std::uint32_t, InspectorFieldDraft> fields;
  std::optional<std::string> scope;
};

InspectorFieldDraft& inspectorFieldDraft(InspectorUiState& state, std::uint32_t fieldId);

/// Selection changes replace the web editor component. Retain drafts for the same scope, but drop
/// them before drawing a different node (or the environment card).
void setInspectorDraftScope(InspectorUiState& state, std::optional<std::string> scope);

/// Drop every local draft without committing it. Store state is deliberately not an argument.
void inspectorUnmounted(InspectorUiState& state);

/// Canvas state that outlives the frame, owned by the shell (ShellState). canvasSizeScreen is
/// written by drawBuilderCanvas each frame and read by the palette's add-at-center math.
struct BuilderUiState {
  cryo::app::CanvasState canvas;
  cryo::app::Vec2 canvasSizeScreen{0, 0};
  InspectorUiState inspector;
};

/// Mirror BuilderView unmount: discard ReactFlow-local selection/gestures/viewport state and
/// Inspector drafts. The graph and selected node live in AppState and therefore survive.
void builderViewUnmounted(BuilderUiState& state);

/// E17 1B.5: the Builder after an undo or redo restored the document. Unlike
/// builderViewUnmounted this is not a remount: the pan and zoom (canvas.view), needFitView and
/// canvasSizeScreen are kept, so a restore never moves the user's viewport. It clears the
/// canvas gesture (drag kind, drag node and grab offset, wire, pointer, dragMoved), drops the
/// Inspector drafts, and clears selectedEdgeId only when no edge in app.edges has that id. It
/// reads the AppState and never writes it: a dangling node selection is cleared by
/// restoreFromHistory.
void builderEditRestored(BuilderUiState& state, const cryo::app::AppState& app);

}  // namespace cryostudio::ui
