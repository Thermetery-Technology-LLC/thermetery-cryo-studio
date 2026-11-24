// ============================================================================================
// Thin ImGui adapter for the display-ready Tube Inspector model.
// ============================================================================================
#include <cstdint>

#include "ui/workshop/tube_inspector.hpp"

#include <imgui.h>

#include <algorithm>
#include <optional>
#include <string>
#include <variant>

#include "cryo/app/app_state.hpp"
#include "cryo/app/tubes/deleteTube.hpp"
#include "cryo/app/tubes/writeback.hpp"
#include "ui/ui_scale.hpp"
#include "ui/workshop/tube_inspector_model.hpp"
#include "ui/workshop/workshop_panel_widgets.hpp"

namespace cryostudio::ui {
namespace {

namespace ca = cryo::app;
using namespace workshop_panel_detail;

const ca::PartEdge* findEdge(const ca::AppState& app, const std::string& edgeId) {
  const auto found = std::find_if(app.edges.begin(), app.edges.end(),
                                  [&](const ca::PartEdge& edge) {
                                    return edge.id == edgeId;
                                  });
  return found != app.edges.end() ? &*found : nullptr;
}

void drawAlert(const char* childId, const std::string& heading,
               const std::vector<std::string>& items,
               const std::optional<std::string>& hint = std::nullopt) {
  ImGui::PushStyleColor(ImGuiCol_ChildBg, kDangerBg12);
  ImGui::PushStyleColor(ImGuiCol_Border, ImGui::ColorConvertFloat4ToU32(kDanger));
  if (ImGui::BeginChild(childId, ImVec2(0.0f, 0.0f),
                        ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY |
                            ImGuiChildFlags_AlwaysUseWindowPadding)) {
    ImGui::PushStyleColor(ImGuiCol_Text, kDanger);
    ImGui::TextUnformatted(heading.c_str());
    ImGui::PopStyleColor();
    for (const std::string& item : items) {
      const std::string line = "\xE2\x80\xA2 " + item;
      ImGui::TextWrapped("%s", line.c_str());
    }
    if (hint.has_value()) mutedTextWrapped(hint->c_str());
  }
  ImGui::EndChild();
  ImGui::PopStyleColor(2);
}

}  // namespace

void drawTubeInspector(ca::AppState& app, ca::tubes::RouteWriteback* writeback,
                       double nowMs, const ca::workshop::LiveBinding& liveBinding) {
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,
                      ImVec2(6.0f * uiScale(), 6.0f * uiScale()));

  const TubeInspectorView view = presentTubeInspector(TubeInspectorPresentationInput{
      app.workshop.selected,
      app.edges,
      app.workshop.routes,
      app.nodes,
      app.workshop.transforms,
      app.workshop.collisions,
      TubeInspectorLiveInput{liveBinding.segments, liveBinding.stale},
  });

  if (const auto* empty = std::get_if<TubeInspectorEmptyView>(&view)) {
    mutedText(empty->heading.c_str());
    mutedTextWrapped(empty->hint.c_str());
    ImGui::PopStyleVar();
    return;
  }
  if (const auto* missing = std::get_if<TubeInspectorMissingView>(&view)) {
    mutedText(missing->heading.c_str());
    mutedTextWrapped(missing->hint.c_str());
    ImGui::PopStyleVar();
    return;
  }

  const auto& ready = std::get<TubeInspectorReadyView>(view);
  mutedText(ready.heading.c_str());
  ImGui::PushStyleColor(ImGuiCol_Text, kText);
  ImGui::TextWrapped("%s", ready.run.c_str());
  ImGui::PopStyleColor();

  std::optional<std::string> gaugeIntent;
  bool deleteIntent = false;

  {
    const float startX = ImGui::GetCursorPosX();
    const float rowWidth = ImGui::GetContentRegionAvail().x;
    mutedText(ready.gauge.label.c_str());
    const float comboWidth = 110.0f * uiScale();
    ImGui::SameLine(std::max(startX, startX + rowWidth - comboWidth));
    ImGui::SetNextItemWidth(comboWidth);
    const TubeInspectorGaugeOption* selectedOption = nullptr;
    for (const TubeInspectorGaugeOption& option : ready.gauge.options) {
      if (option.value == ready.gauge.currentValue) {
        selectedOption = &option;
        break;
      }
    }
    const char* preview = selectedOption != nullptr
                              ? selectedOption->label.c_str()
                              : ready.gauge.currentValue.c_str();
    if (ImGui::BeginCombo("##ws-tube-gauge", preview)) {
      for (const TubeInspectorGaugeOption& option : ready.gauge.options) {
        const bool selected = option.value == ready.gauge.currentValue;
        if (ImGui::Selectable(option.label.c_str(), selected) && !selected) {
          gaugeIntent = option.value;
        }
        if (selected) ImGui::SetItemDefaultFocus();
      }
      ImGui::EndCombo();
    }
  }

  for (const TubeInspectorReadout& readout : ready.readouts) {
    readoutRow(readout.label, readout.value);
  }

  if (ready.live.has_value()) {
    const TubeInspectorLiveView& live = *ready.live;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, kAccentBg6);
    ImGui::PushStyleColor(ImGuiCol_Border, kBorder);
    if (ImGui::BeginChild("ws-tube-live", ImVec2(0.0f, 0.0f),
                          ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY |
                              ImGuiChildFlags_AlwaysUseWindowPadding)) {
      mutedText(live.heading.c_str());
      if (live.staleBadge.has_value()) {
        ImGui::SameLine(0.0f, 8.0f * uiScale());
        staleBadge(StaleBadgeStyle::Filled, live.staleBadge->c_str());
      }
      for (const TubeInspectorReadout& readout : live.readouts) {
        readoutRow(readout.label, readout.value);
      }
      if (live.staleHint.has_value()) mutedTextWrapped(live.staleHint->c_str());
    }
    ImGui::EndChild();
    ImGui::PopStyleColor(2);
  }

  if (const auto* violations =
          std::get_if<TubeInspectorBendViolationsView>(&ready.bends)) {
    drawAlert("ws-tube-violations", violations->heading, violations->items,
              violations->hint);
  } else if (const auto* ok = std::get_if<TubeInspectorBendOkView>(&ready.bends)) {
    mutedTextWrapped(ok->message.c_str());
  } else {
    const auto& unplaced = std::get<TubeInspectorBendUnplacedView>(ready.bends);
    mutedTextWrapped(unplaced.message.c_str());
  }

  if (ready.collisions.has_value()) {
    drawAlert("ws-tube-collisions", ready.collisions->heading,
              ready.collisions->items);
  }

  ImGui::PushStyleColor(ImGuiCol_Button, kPanel2);
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(0x2f, 0x28, 0x34, 0xff));
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(0x2f, 0x28, 0x34, 0xff));
  ImGui::PushStyleColor(ImGuiCol_Text, kDanger);
  deleteIntent = ImGui::Button(ready.deleteAction.label.c_str());
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", ready.deleteAction.title.c_str());
  ImGui::PopStyleColor(4);

  ImGui::PopStyleVar();

  // Apply intents only after the old ImGui subtree has finished. Re-read domain state so a
  // renderer-side mutation earlier in the frame cannot leave us holding invalid record refs.
  const std::string edgeId = ready.edgeId;
  if (gaugeIntent.has_value()) {
    const ca::PartEdge* edge = findEdge(app, edgeId);
    const ca::TubeRoute* route = app.workshop.routes.find(edgeId);
    if (edge != nullptr && route != nullptr) {
      TubeGaugeChangePlan plan = planTubeGaugeChange(TubeGaugeChangeInput{
          edgeId, *edge, *route, *gaugeIntent, app.nodes, app.workshop.transforms});
      TubeGaugeChangeAdapter adapter;
      // E17 1B.3: a user edit; the first label wins, and the write below is the store write
      // it names. Outside a document transaction this is a no-op.
      app.markUserEdit("Change tube gauge");
      adapter.setRoute = [&app](const std::string& changedEdgeId,
                                const ca::TubeRoute& changedRoute) {
        ca::setRoute(app.workshop, changedEdgeId, changedRoute);
      };
      if (writeback != nullptr) {
        adapter.schedule = [writeback, nowMs](
                               const std::string& changedEdgeId,
                               const ca::tubes::RouteGeometry& geometry,
                               const ca::tubes::TubeGauge& gauge) {
          writeback->schedule(changedEdgeId, geometry, gauge, nowMs);
        };
      }
      applyTubeGaugeChangePlan(plan, adapter);
    }
  }
  if (deleteIntent) {
    // E17 1B.3: before deleteTubeEdge, whose AppState::deleteEdge would mark "Delete wire".
    app.markUserEdit("Delete tube");
    ca::tubes::deleteTubeEdge(app, app.workshop, edgeId, writeback);
  }
}

}  // namespace cryostudio::ui
