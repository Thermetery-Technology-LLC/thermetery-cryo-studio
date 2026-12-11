#include "plate_model_tree.hpp"

#include <array>
#include <cstdio>
#include <imgui.h>

namespace cryostudio::ui {
namespace {
using Page = PlateWorkspacePage;

bool modelRow(const char* id, const std::string& title, bool children, bool selected,
              bool& activated, bool initiallyOpen = false) {
  ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_OpenOnArrow |
                             ImGuiTreeNodeFlags_OpenOnDoubleClick | ImGuiTreeNodeFlags_NoTreePushOnOpen;
  if (!children) flags |= ImGuiTreeNodeFlags_Leaf;
  if (selected) flags |= ImGuiTreeNodeFlags_Selected;
  if (initiallyOpen) flags |= ImGuiTreeNodeFlags_DefaultOpen;
  const bool open = ImGui::TreeNodeEx(id, flags, "%s", title.c_str());
  activated = (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) ||
              (ImGui::IsItemFocused() && ImGui::IsKeyPressed(ImGuiKey_Enter, false));
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", title.c_str());
  return open && children;
}
}

std::optional<PlateModelTarget> drawPlateModelTree(const cryo::app::PlateLabState& plate,
    PlateLabUiState& ui, const PlateViewportState& viewport) {
  const auto page = ui.workspace.page;
  const bool reveal = ui.workspace.revealSelectionInTree;
  ui.workspace.revealSelectionInTree = false;
  std::optional<PlateModelTarget> target;
  bool activate = false;
  const auto section = [&](const char* label, Page destination, bool children = false,
                           bool initiallyOpen = false) {
    const bool open = modelRow(label, label, children, page == destination, activate, initiallyOpen);
    if (activate) target.emplace(destination);
    return open;
  };
  ImGui::SeparatorText("Model");
  if (reveal && page == Page::Component) ImGui::SetNextItemOpen(true);
  if (section("Geometry", Page::Geometry, !plate.bodies.empty())) {
    ImGui::Indent();
    for (std::size_t i = 0; i < plate.bodies.size(); ++i) {
      const std::string label = i < plate.geometryComponentNames.size() &&
          !plate.geometryComponentNames[i].empty() ? plate.geometryComponentNames[i] : geometryBodyLabel(i);
      ImGui::PushID(static_cast<int>(i));
      const bool selected = page == Page::Component && ui.workspace.component == i &&
          plate.rawImport && ui.workspace.componentSource.lock() == plate.rawImport;
      modelRow("component", label, false, selected, activate);
      if (activate) target.emplace(Page::Component).component = i;
      ImGui::PopID();
    }
    ImGui::Unindent();
  }
  const auto& sources = plate.load.sources;
  const auto& bodies = plate.sourceBodies;
  if (reveal && page == Page::Selection) ImGui::SetNextItemOpen(true);
  if (section("Loads", Page::Loads, !sources.empty() || !bodies.empty(), true)) {
    ImGui::Indent();
    for (std::size_t i = 0; i < sources.size(); ++i) {
      ImGui::PushID(static_cast<int>(i));
      const auto& source = sources[i];
      const std::string label = source.label && !source.label->empty() ? *source.label :
          "Surface load " + std::to_string(i + 1);
      const int face = static_cast<int>(source.face.value_or(cryo::LoadFaceDir::NegZ));
      const ViewportEditSelection sel{false, i, 0, face};
      modelRow("load", label, false, page == Page::Selection && viewport.directEdit.selected == sel, activate);
      if (activate) target.emplace(Page::Selection).object = sel;
      ImGui::PopID();
    }
    for (std::size_t i = 0; i < bodies.size(); ++i) {
      ImGui::PushID(static_cast<int>(i));
      const auto& body = bodies[i];
      if (reveal && viewport.directEdit.selected && viewport.directEdit.selected->region &&
          viewport.directEdit.selected->bodyIndex == i) ImGui::SetNextItemOpen(true);
      const bool expanded = modelRow("source-body", body.id, !body.regions.empty(),
          page == Page::Selection && viewport.selectedBodyId == body.id, activate, true);
      if (activate) target.emplace(Page::Selection).body = body.id;
      if (expanded) {
        ImGui::Indent();
        for (std::size_t r = 0; r < body.regions.size(); ++r) {
          ImGui::PushID(static_cast<int>(r));
          const auto& sel = viewport.directEdit.selected;
          modelRow("region", body.regions[r].id, false, page == Page::Selection && sel &&
              sel->region && sel->bodyIndex == i && sel->index == r, activate);
          if (activate) {
            target.emplace(Page::Selection).object =
                ViewportEditSelection{true, r, i, nearestRegionFace(body.regions[r], body)};
          }
          ImGui::PopID();
        }
        ImGui::Unindent();
      }
      ImGui::PopID();
    }
    ImGui::Unindent();
  }
  const bool portTools = portToolsOffered(plate.channels.enabled, plate.wettedMode);
  if (reveal && page == Page::Port) ImGui::SetNextItemOpen(true);
  if (section("Channels", Page::Channels, portTools)) {
    ImGui::Indent();
    for (auto end : {PortEnd::Inlet, PortEnd::Outlet}) {
      const char* label = end == PortEnd::Inlet ? "Inlet" : "Outlet";
      modelRow(label, label, false, page == Page::Port && viewport.selectedPort == end, activate);
      if (activate) target.emplace(Page::Port).port = end;
    }
    ImGui::Unindent();
  }
  section("Loop", Page::Loop);
  ImGui::Spacing();
  ImGui::SeparatorText("Analysis");
  section("Simulation setup", Page::Simulation);
  section("Preparation", Page::Preparation);
  section("Plate results", Page::Results);
  section("Run history", Page::History);
  return target;
}

void drawPlateComponentInspector(cryo::app::AppState& app, PlateLabUiState& ui) {
  const auto index = ui.workspace.component;
  auto& plate = app.plate;
  if (!plate.rawImport || ui.workspace.componentSource.lock() != plate.rawImport ||
      index >= plate.bodies.size()) {
    ImGui::TextWrapped("The imported assembly changed. Select a component in Model.");
    return;
  }
  const auto& rows = presentPlateBodyRowsCached(ui.bodyPresentation, plate.rawImport,
                                               plate.bodies, plate.meshImport);
  if (index >= rows.size()) return;
  const auto& row = rows[index];
  ImGui::SeparatorText("Imported component");
  if (index < plate.geometryComponentNames.size()) {
    std::array<char, 257> name{};
    std::snprintf(name.data(), name.size(), "%s", plate.geometryComponentNames[index].c_str());
    ImGui::TextUnformatted("Name");
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::InputText("##component-name", name.data(), name.size()))
      plate.geometryComponentNames[index] = name.data();
  } else ImGui::TextUnformatted(row.label.c_str());
  ImGui::TextWrapped("%s", row.detail.c_str());
  bool included = row.visible;
  if (ImGui::Checkbox("Include in plate geometry", &included)) {
    const auto next = reduceMeshImportIntent(plate.meshImport,
        MeshImportIntent{std::nullopt, std::nullopt, BodyVisibilityIntent{index, included}});
    if (next.changed) app.setMeshImport(next.next);
  }
  ImGui::TextWrapped("This setting changes the geometry used for the solve.");
}

}  // namespace cryostudio::ui
