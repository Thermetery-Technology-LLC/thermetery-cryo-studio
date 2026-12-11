// ============================================================================================
// builder_view_model.cpp — pure Builder/Inspector component-lifetime transitions.
// ============================================================================================
#include "ui/builder/builder_view_model.hpp"

#include <utility>

#include "cryo/app/condenser_thermal.hpp"
#include "cryo/app/units.hpp"  // fmtT / fmtMdot / fmtUA / fmtQ / fmtCOP (presentation boundary)

namespace cryostudio::ui {

std::optional<EvaporatorLoopReadback> evaporatorLoopReadback(const cryo::PlateLoopResult* loopResult,
                                                             const std::string& fluidName,
                                                             std::optional<cryo::SinkKind> sinkKind) {
  if (loopResult == nullptr || !loopResult->secondary.has_value()) return std::nullopt;
  const cryo::SecondaryLoopResult& s = *loopResult->secondary;
  EvaporatorLoopReadback out;
  out.rows.push_back({"Supply T", cryo::app::fmtT(s.supply.temperature, 2)});
  out.rows.push_back({"Return T", cryo::app::fmtT(s.ret.temperature, 2)});
  out.rows.push_back({"Coolant ṁ", cryo::app::fmtMdot(s.mdot, 1)});
  out.rows.push_back({"Fluid", fluidName});
  if (s.sinkCapacityRate.has_value()) {
    out.rows.push_back({"Medium ṁ·cp", cryo::app::fmtUA(*s.sinkCapacityRate, 1)});
  }
  if (s.cycle.has_value()) {
    out.rows.push_back({"Coupled Te", cryo::app::fmtT(s.cycle->Te, 2)});
    out.rows.push_back({"Coupled Qevap", cryo::app::fmtQ(s.cycle->Qevap, 1)});
    out.rows.push_back({"Coupled COP", cryo::app::fmtCOP(s.cycle->COP)});
  }
  const cryo::SinkKind k = sinkKind.has_value()        ? *sinkKind
                           : s.cycle.has_value()           ? cryo::SinkKind::FromCycle
                           : s.sinkCapacityRate.has_value() ? cryo::SinkKind::EvaporatorUA
                                                            : cryo::SinkKind::Setpoint;
  const std::string kind = k == cryo::SinkKind::FromCycle     ? "from-cycle sink"
                           : k == cryo::SinkKind::EvaporatorUA ? "evaporator-UA sink"
                                                               : "setpoint sink";
  const bool bound = k != cryo::SinkKind::Setpoint;
  out.note = "From secondary loop (" + kind + "): " + std::to_string(s.closureIterations) +
             (s.closureIterations == 1 ? " closure evaluation, " : " closure evaluations, ") +
             (s.closureConverged ? "converged" : "NOT converged") +
             (loopResult->ok ? "" : " — the loop run refused") +
             (bound ? ". The Loop card's 'Apply return T and ṁ·cp to Evaporator part' button "
                      "writes Return T and Medium ṁ·cp into this part (the "
                      "--apply-loop-to-evaporator flag does the same without the window)."
                    : ".");
  return out;
}

std::optional<cryo::app::PartData> applyInspectorDeferredAction(
    const cryo::app::PartData& current, const InspectorDeferredAction& action,
    double plateLoadTotal) {
  if (const auto* set = std::get_if<SetCompressorRefrigerant>(&action)) {
    const auto* data = std::get_if<cryo::app::CompressorData>(&current);
    if (data == nullptr) return std::nullopt;
    cryo::app::CompressorData next = *data;
    next.refrigerant = set->refrigerant;
    return cryo::app::PartData{std::move(next)};
  }
  if (const auto* set = std::get_if<SetCondenserFixedTemperature>(&action)) {
    const auto* data = std::get_if<cryo::app::CondenserData>(&current);
    if (data == nullptr) return std::nullopt;
    return cryo::app::PartData{cryo::app::withFixedTemperature(*data, set->enabled)};
  }
  if (const auto* set = std::get_if<SetCondenserMedium>(&action)) {
    const auto* data = std::get_if<cryo::app::CondenserData>(&current);
    if (data == nullptr) return std::nullopt;
    return cryo::app::PartData{cryo::app::withMedium(*data, set->medium)};
  }
  if (const auto* set = std::get_if<SetColdPlateLinked>(&action)) {
    const auto* data = std::get_if<cryo::app::ColdPlateData>(&current);
    if (data == nullptr) return std::nullopt;
    cryo::app::ColdPlateData next = *data;
    next.linkedToPlateLab = set->linked;
    if (set->linked) next.Q = plateLoadTotal;
    return cryo::app::PartData{next};
  }
  if (const auto* set = std::get_if<SetColdPlateFlooded>(&action)) {
    const auto* data = std::get_if<cryo::app::ColdPlateData>(&current);
    if (data == nullptr) return std::nullopt;
    cryo::app::ColdPlateData next = *data;
    next.flooded = set->flooded;
    return cryo::app::PartData{next};
  }
  return std::nullopt;
}

InspectorFieldDraft& inspectorFieldDraft(InspectorUiState& state, std::uint32_t fieldId) {
  return state.fields[fieldId];
}

void setInspectorDraftScope(InspectorUiState& state, std::optional<std::string> scope) {
  if (state.scope == scope) return;
  state.fields.clear();
  state.scope = std::move(scope);
}

void inspectorUnmounted(InspectorUiState& state) {
  state.fields.clear();
  state.scope.reset();
}

void builderViewUnmounted(BuilderUiState& state) {
  state.canvas = cryo::app::CanvasState{};
  state.canvasSizeScreen = cryo::app::Vec2{};
  inspectorUnmounted(state.inspector);
}

void builderEditRestored(BuilderUiState& state, const cryo::app::AppState& app) {
  cryo::app::CanvasState& canvas = state.canvas;
  canvas.drag = cryo::app::DragKind::None;
  canvas.dragNodeId.clear();
  canvas.dragGrabOffset = cryo::app::Vec2{};
  canvas.wire.reset();
  canvas.lastPointerScreen = cryo::app::Vec2{};
  canvas.dragMoved = false;
  if (canvas.selectedEdgeId) {
    bool exists = false;
    for (const cryo::app::PartEdge& edge : app.edges) {
      if (edge.id == *canvas.selectedEdgeId) {
        exists = true;
        break;
      }
    }
    if (!exists) canvas.selectedEdgeId.reset();
  }
  inspectorUnmounted(state.inspector);
}

}  // namespace cryostudio::ui
