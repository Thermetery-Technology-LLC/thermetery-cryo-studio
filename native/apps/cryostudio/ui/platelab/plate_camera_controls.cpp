#include "ui/platelab/plate_camera_controls.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include "ui/platelab/plate_viewport_model.hpp"

namespace cryostudio::ui {
namespace {

using View = PlateCameraView;

struct AxisEnd {
  const char* label;
  const char* name;
  View view;
  int axis;
  int sign;
};

constexpr std::array<AxisEnd, 6> axisEnds{{
    {"+X", "Right (+X)", View::Right, 0, 1}, {"-X", "Left (-X)", View::Left, 0, -1},
    {"+Y", "Back (+Y)", View::Back, 1, 1}, {"-Y", "Front (-Y)", View::Front, 1, -1},
    {"+Z", "Top (+Z)", View::Top, 2, 1}, {"-Z", "Bottom (-Z)", View::Bottom, 2, -1},
}};

void compass(PlateViewportState& state, const OrbitCamera& camera, bool heightfield,
             ImVec2 origin, float side) {
  struct Tip { int end; ImVec2 pos; float depth; };
  const float radius = ImGui::GetFontSize() * 0.80f;
  const float arm = side * 0.5f - radius - 3.0f;
  const ImVec2 center{origin.x + side * 0.5f, origin.y + side * 0.5f};
  const std::array<ImU32, 3> hues{IM_COL32(245, 130, 132, 255), IM_COL32(120, 221, 157, 255),
                                  IM_COL32(121, 185, 255, 255)};
  std::array<Tip, 6> tips{};
  for (int i = 0; i < static_cast<int>(tips.size()); ++i) {
    const auto& end = axisEnds[i];
    const auto basis = orbitAxisInView(camera, end.axis);
    tips[i] = {i, {center.x + arm * end.sign * static_cast<float>(basis[0]),
                   center.y + arm * end.sign * static_cast<float>(basis[1])},
               static_cast<float>(end.sign * basis[2])};
  }
  // Give the nearest end both paint and click priority when an axis points into the screen.
  std::sort(tips.begin(), tips.end(), [](const Tip& a, const Tip& b) {
    return a.depth == b.depth ? a.end < b.end : a.depth > b.depth;
  });
  auto* draw = ImGui::GetWindowDrawList();
  for (auto it = tips.rbegin(); it != tips.rend(); ++it)
    draw->AddLine(center, it->pos, hues[axisEnds[it->end].axis], it->depth > 0 ? 2.25f : 1.0f);
  std::array<bool, 6> visible{};
  for (size_t i = 0; i < tips.size(); ++i) {
    const auto& tip = tips[i];
    bool covered = false;
    for (size_t j = 0; j < i; ++j) {
      // Square hit targets must never overlap, including at exactly axial orientations.
      if (visible[j] && std::abs(tip.pos.x - tips[j].pos.x) < 2 * radius &&
          std::abs(tip.pos.y - tips[j].pos.y) < 2 * radius) covered = true;
    }
    if (covered) continue;
    visible[i] = true;
    const auto& end = axisEnds[tip.end];
    const bool onAxis = tip.depth > 0.99999f;
    const auto& next = axisEnds[onAxis ? tip.end ^ 1 : tip.end];
    ImGui::SetCursorScreenPos({tip.pos.x - radius, tip.pos.y - radius});
    if (ImGui::InvisibleButton(end.label, {2 * radius, 2 * radius}, ImGuiButtonFlags_EnableNav))
      snapPlateCamera(state, next.view, heightfield);
    const bool highlighted = ImGui::IsItemHovered() || ImGui::IsItemFocused();
    const auto hue = hues[end.axis];
    draw->AddCircleFilled(tip.pos, radius, IM_COL32(27, 40, 52, 255));
    draw->AddCircle(tip.pos, radius, highlighted ? IM_COL32_WHITE : hue, 0,
                    highlighted || onAxis ? 2.5f : 1.25f);
    const auto label = ImGui::CalcTextSize(end.label);
    draw->AddText({std::round(tip.pos.x - label.x / 2), std::round(tip.pos.y - label.y / 2)},
                  hue, end.label);
    if (ImGui::BeginItemTooltip()) {
      if (onAxis) ImGui::Text("Showing %s. Click for %s.", end.name, next.name);
      else ImGui::Text("View from %s", next.name);
      if (heightfield)
        ImGui::TextDisabled("Relief axes follow section columns, rows and temperature height.");
      ImGui::EndTooltip();
    }
  }
}

struct PanelMetrics {
  float gap{ImGui::GetStyle().ItemSpacing.x};
  float row{ImGui::GetFrameHeight()};
  float font{ImGui::GetFontSize()};
  float button(const char* label) const {
    return std::ceil(ImGui::CalcTextSize(label).x + 2 * ImGui::GetStyle().FramePadding.x);
  }
  float views() const { return button("Isometric") + gap + row + gap + button("Bottom (-Z)"); }
  float frames() const { return button("Fit plate") + gap + button("Frame selection"); }
  float pan() const { return button("Pan") + 4 * (gap + row); }
  float zoom() const { return 2 * (row + gap) + 7 * font; }
  float wideWidth() const { return std::max(views() + gap + frames(), pan() + gap + zoom()); }
  float narrowWidth() const { return std::max({views(), frames(), pan(), zoom()}); }
};

void standardViews(PlateViewportState& state, bool heightfield) {
  for (const auto& end : axisEnds)
    if (ImGui::MenuItem(end.name)) snapPlateCamera(state, end.view, heightfield);
}

void toolRows(PlateCameraControlActions& result, PlateViewportState& state, const OrbitCamera& camera,
              int w, int h, bool frameAvailable, bool heightfield, bool wide, bool folded,
              const PanelMetrics& m) {
  auto& nav = heightfield ? state.hfNavigation : state.navigation;
  if (ImGui::Button("Isometric")) snapPlateCamera(state, View::Isometric, heightfield);
  if (!folded) {
    ImGui::SameLine();
    if (ImGui::ArrowButton("Standard views", ImGuiDir_Down)) ImGui::OpenPopup("Standard views menu");
    ImGui::SetItemTooltip("Standard views");
    if (ImGui::BeginPopup("Standard views menu")) {
      result.ownsMouse = true;
      standardViews(state, heightfield);
      ImGui::EndPopup();
    }
  }
  ImGui::SameLine();
  if (ImGui::Button("Bottom (-Z)")) snapPlateCamera(state, View::Bottom, heightfield);
  if (wide) ImGui::SameLine();
  if (ImGui::Button("Fit plate")) fitOrbitNavigation(nav);
  ImGui::SetItemTooltip("Center the whole %s at 100%% zoom", heightfield ? "section relief" : "plate");
  ImGui::SameLine();
  ImGui::BeginDisabled(!frameAvailable);
  result.frameSelection = ImGui::Button("Frame selection");
  ImGui::EndDisabled();
  ImGui::SetItemTooltip("%s", frameAvailable ? "Center and zoom to the selected geometry"
                                             : "Select geometry in the CAD view to frame it");

  if (state.panTool)
    ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
  result.togglePan = ImGui::Button("Pan");
  if (state.panTool) ImGui::PopStyleColor();
  ImGui::SetItemTooltip("%s", state.panTool ? "Pan is on. Click to return to orbit"
                                            : "Pan with a left-button drag");
  struct Step { const char* name; ImGuiDir arrow; int x, y; };
  constexpr std::array<Step, 4> steps{{
      {"Pan left", ImGuiDir_Left, -1, 0}, {"Pan right", ImGuiDir_Right, 1, 0},
      {"Pan up", ImGuiDir_Up, 0, -1}, {"Pan down", ImGuiDir_Down, 0, 1}}};
  for (const auto& step : steps) {
    ImGui::SameLine();
    if (ImGui::ArrowButton(step.name, step.arrow)) nudgeOrbitNavigation(nav, camera, w, h, step.x, step.y);
    ImGui::SetItemTooltip("%s", step.name);
  }

  if (wide) ImGui::SameLine();
  if (ImGui::Button("-", {m.row, m.row})) setOrbitZoom(nav, nav.zoom / 1.25);
  ImGui::SetItemTooltip("Zoom out");
  ImGui::SameLine();
  ImGui::SetNextItemWidth(7 * m.font);
  float percent = static_cast<float>(100.0 * nav.zoom);
  if (ImGui::SliderFloat("##Zoom", &percent, static_cast<float>(100.0 * kMinOrbitZoom),
                         static_cast<float>(100.0 * kMaxOrbitZoom), "Zoom %.0f%%",
                         ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp |
                         ImGuiSliderFlags_NoRoundToFormat))
    setOrbitZoom(nav, percent / 100.0);
  result.ownsMouse |= ImGui::IsItemActive();
  ImGui::SetItemTooltip("Drag to zoom around the view center");
  ImGui::SameLine();
  if (ImGui::Button("+", {m.row, m.row})) setOrbitZoom(nav, nav.zoom * 1.25);
  ImGui::SetItemTooltip("Zoom in");
  if (folded) {
    ImGui::Separator();
    // The shortcut button above has the same visible label as the signed bottom menu item.
    ImGui::PushID("Standard views");
    standardViews(state, heightfield);
    ImGui::PopID();
  }
}

}  // namespace

PlateCameraControlActions drawPlateCameraControls(PlateViewportState& state, const OrbitCamera& camera,
    int renderWidth, int renderHeight, ImVec2 imagePosition, ImVec2 imageSize,
    bool canFrameSelection, bool heightfield) {
  PlateCameraControlActions result;
  const ImVec2 original = ImGui::GetCursorScreenPos();
  const float font = ImGui::GetFontSize();
  const float pad = std::ceil(0.32f * font);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {pad, pad});
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {pad, pad});
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, pad);
  ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::GetStyleColorVec4(ImGuiCol_PopupBg));
  const PanelMetrics m;
  const float inset = 2 * pad;
  const float width = imageSize.x - 2 * inset;
  const float height = imageSize.y - 2 * inset;
  const auto baseFlags = ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                         ImGuiWindowFlags_NoScrollWithMouse;
  const bool wide = width >= m.wideWidth() + 2 * pad;
  const int rows = wide ? 2 : 4;
  const float rowHeight = rows * m.row + (rows - 1) * pad + 2 * pad;
  const bool folded = width < m.narrowWidth() + 2 * pad || height < rowHeight + 2 * m.row;
  const float panelW = (folded ? m.button("View") : wide ? m.wideWidth() : m.narrowWidth()) + 2 * pad;
  const float panelH = folded ? m.row + 2 * pad : rowHeight;
  const float compassSide = std::ceil(8.5f * font);
  // The temperature legend lives at lower right, so leave its row clear on narrow viewports.
  const float legendH = (width < panelW + 21 * font && height >= panelH + 2 * m.row) ? 2 * m.row : 0;
  const ImVec2 panel{imagePosition.x + inset, imagePosition.y + inset + height - legendH - panelH};
  const ImVec2 triad{imagePosition.x + inset + width - compassSide, imagePosition.y + inset};
  if (width >= compassSide && height >= compassSide &&
      (panel.x + panelW + pad <= triad.x || triad.y + compassSide + pad <= panel.y)) {
    ImGui::SetCursorScreenPos(triad);
    if (ImGui::BeginChild("##camera_axes", {compassSide, compassSide}, ImGuiChildFlags_None, baseFlags)) {
      result.ownsMouse |= ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
      compass(state, camera, heightfield, triad, compassSide);
    }
    ImGui::EndChild();
  }
  if (width >= panelW && height >= panelH) {
    ImGui::SetCursorScreenPos(panel);
    if (ImGui::BeginChild("##camera_tools", {panelW, panelH}, ImGuiChildFlags_AlwaysUseWindowPadding,
                          baseFlags)) {
      result.ownsMouse |= ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
      if (folded) {
        if (ImGui::Button("View")) ImGui::OpenPopup("Camera controls");
        if (ImGui::BeginPopup("Camera controls")) {
          result.ownsMouse = true;
          toolRows(result, state, camera, renderWidth, renderHeight, canFrameSelection, heightfield, false, true, m);
          ImGui::EndPopup();
        }
      } else {
        toolRows(result, state, camera, renderWidth, renderHeight, canFrameSelection, heightfield, wide, false, m);
      }
    }
    ImGui::EndChild();
  }
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(3);
  ImGui::SetCursorScreenPos(original);
  return result;
}
}  // namespace cryostudio::ui
