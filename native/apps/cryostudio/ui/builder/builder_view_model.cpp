// ============================================================================================
// builder_view_model.cpp — pure Builder/Inspector component-lifetime transitions.
// ============================================================================================
#include "ui/builder/builder_view_model.hpp"

#include <utility>

#include "cryo/app/condenser_thermal.hpp"

namespace cryostudio::ui {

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

}  // namespace cryostudio::ui
