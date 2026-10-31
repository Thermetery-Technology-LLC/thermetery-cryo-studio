#include "ui/platelab/ruler_overlay.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include "ui/platelab/pick3d_model.hpp"
#include "ui/ui_scale.hpp"

namespace cryostudio::ui {
namespace {
float pointDistance(ImVec2 a, ImVec2 b) { return std::hypot(a.x - b.x, a.y - b.y); }
float segmentDistance(ImVec2 p, ImVec2 a, ImVec2 b) {
  const float dx = b.x - a.x, dy = b.y - a.y;
  const float squared = dx * dx + dy * dy;
  const float t = squared > 0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / squared, 0.0f, 1.0f) : 0;
  return pointDistance(p, ImVec2(a.x + t * dx, a.y + t * dy));
}
struct RulerLabel {
  char text[160]{};
  ImVec2 position{};
  ImVec2 size{};
};
RulerLabel makeLabel(const PlateRulerState& state, ImVec2 a, ImVec2 b,
                     ImVec2 imagePosition, ImVec2 imageSize) {
  RulerLabel label;
  std::snprintf(label.text, sizeof(label.text), "%.6g mm  |  X %.6g  Y %.6g  Z %.6g mm",
                  rulerLength(state) * 1000, (state.second[0] - state.first[0]) * 1000,
                  (state.second[1] - state.first[1]) * 1000,
                  (state.second[2] - state.first[2]) * 1000);
  label.size = ImGui::CalcTextSize(label.text);
  const float padding = 5.0f * uiScale();
  label.position = ImVec2(std::max(imagePosition.x + padding,
      std::min((a.x + b.x - label.size.x) * 0.5f, imagePosition.x + imageSize.x - label.size.x - padding)),
      std::clamp((a.y + b.y) * 0.5f - label.size.y - 12.0f * uiScale(),
                 imagePosition.y + padding,
                 std::max(imagePosition.y + padding, imagePosition.y + imageSize.y - label.size.y - padding)));
  return label;
}
}  // namespace

void drawPlateRulerControls(PlateRulerState& state) {
  if (ImGui::Checkbox("Ruler", &state.enabled) && !state.enabled) endRulerDrag(state, true);
  if (!state.enabled) return;
  ImGui::SameLine();
  if (ImGui::SmallButton("Clear ruler")) clearRuler(state);
  ImGui::TextWrapped("Click two surface points. Drag an endpoint, line or label to move the ruler. "
                     "Esc cancels a drag; Clear ruler starts a new measurement.");
}

bool drawPlateRuler(PlateRulerState& state, const OrbitCamera& camera,
                    ImVec2 imagePosition, ImVec2 imageSize, int renderWidth, int renderHeight,
                    bool hovered, const std::vector<CadSurfaceRef>& surfaces,
                    const std::function<std::optional<RulerPoint>(const RulerPoint&,
                                                                 const RulerPoint&)>& pickOverride) {
  if (!state.enabled || imageSize.x <= 0 || imageSize.y <= 0 || renderWidth <= 0 || renderHeight <= 0)
    return false;
  const auto& io = ImGui::GetIO();
  const ImVec2 mouse = io.MousePos;
  const double px = (mouse.x - imagePosition.x) / imageSize.x * renderWidth;
  const double py = (mouse.y - imagePosition.y) / imageSize.y * renderHeight;
  auto ray = cursorRay(camera, renderWidth, renderHeight, px, py);
  auto screen = [&](const RulerPoint& point) -> std::optional<ImVec2> {
    const auto p = projectScreenPoint(camera, point, renderWidth, renderHeight);
    if (!p.ok) return std::nullopt;
    return ImVec2(imagePosition.x + static_cast<float>(p.sx / renderWidth) * imageSize.x,
                  imagePosition.y + static_cast<float>(p.sy / renderHeight) * imageSize.y);
  };
  auto surfacePoint = [&]() -> std::optional<RulerPoint> {
    if (pickOverride) return pickOverride(ray.origin, ray.dir);
    const auto hit = pickCadSurfaces(surfaces, ray.origin, ray.dir);
    return hit.hit ? std::optional<RulerPoint>{hit.point} : std::nullopt;
  };
  const float grabRadius = 9.0f * uiScale();
  const auto a = state.points > 0 ? screen(state.first) : std::nullopt;
  const auto b = state.points > 1 ? screen(state.second) : std::nullopt;
  RulerHandle handle = RulerHandle::None;
  if (hovered) {
    if (a && pointDistance(mouse, *a) < grabRadius) handle = RulerHandle::First;
    else if (b && pointDistance(mouse, *b) < grabRadius) handle = RulerHandle::Second;
    else if (a && b && segmentDistance(mouse, *a, *b) < 6.0f * uiScale()) handle = RulerHandle::Segment;
    if (handle == RulerHandle::None && a && b) {
      const auto label = makeLabel(state, *a, *b, imagePosition, imageSize);
      const float padding = 5.0f * uiScale();
      if (mouse.x >= label.position.x - padding && mouse.y >= label.position.y - padding &&
          mouse.x <= label.position.x + label.size.x + padding &&
          mouse.y <= label.position.y + label.size.y + padding) handle = RulerHandle::Segment;
    }
  }
  if (hovered && !io.KeyShift && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
    if (handle != RulerHandle::None) {
      const RulerPoint normal{camera.view[8], camera.view[9], camera.view[10]};
      const auto plane = handle == RulerHandle::Second ? state.second : state.first;
      if (const auto anchor = rulerPlaneHit(ray.origin, ray.dir, plane, normal)) {
        beginRulerDrag(state, handle, *anchor, normal);
        state.pointerStart = {px / renderWidth, py / renderHeight};
        state.pointerOffset = {};
        if (handle != RulerHandle::Segment) {
          const auto endpoint = handle == RulerHandle::First ? a : b;
          if (endpoint) {
            state.pointerOffset = {(endpoint->x - mouse.x) / imageSize.x,
                                    (endpoint->y - mouse.y) / imageSize.y};
            state.dragAnchor = plane;
          }
        }
      }
    } else if (state.points < 2) {
      if (const auto hit = surfacePoint()) placeRulerPoint(state, *hit);
    }
  }
  if (state.drag != RulerHandle::None) {
    if (!io.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) endRulerDrag(state, true);
    else {
      if (state.drag != RulerHandle::Segment)
        ray = cursorRay(camera, renderWidth, renderHeight,
                         px + state.pointerOffset[0] * renderWidth,
                         py + state.pointerOffset[1] * renderHeight);
      const bool moved = std::abs(px / renderWidth - state.pointerStart[0]) > 1e-6 ||
                          std::abs(py / renderHeight - state.pointerStart[1]) > 1e-6;
      if (moved && (ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsMouseReleased(ImGuiMouseButton_Left)))
        moveRulerDrag(state, ray.origin, ray.dir, hovered ? surfacePoint() : std::nullopt);
      if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) || !ImGui::IsMouseDown(ImGuiMouseButton_Left))
        endRulerDrag(state);
    }
  }
  if (hovered) ImGui::SetMouseCursor(handle == RulerHandle::Segment ? ImGuiMouseCursor_ResizeAll
                                      : handle != RulerHandle::None ? ImGuiMouseCursor_Hand
                                                                   : ImGuiMouseCursor_Arrow);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->PushClipRect(imagePosition, ImVec2(imagePosition.x + imageSize.x, imagePosition.y + imageSize.y), true);
  const auto drawA = state.points > 0 ? screen(state.first) : std::nullopt;
  const auto drawB = state.points > 1 ? screen(state.second) : std::nullopt;
  const ImU32 colour = IM_COL32(100, 235, 255, 255);
  if (drawA && drawB) {
    dl->AddLine(*drawA, *drawB, IM_COL32(12, 20, 28, 255), 5.0f * uiScale());
    dl->AddLine(*drawA, *drawB, colour, 2.0f * uiScale());
    const float lengthPx = pointDistance(*drawA, *drawB);
    if (lengthPx > 1) {
      const float nx = -(drawB->y - drawA->y) / lengthPx, ny = (drawB->x - drawA->x) / lengthPx;
      // Ten subdivisions keep the ruler legible at any model scale; the label gives exact units.
      for (int tick = 0; tick <= 10; ++tick) {
        const float t = static_cast<float>(tick) / 10.0f;
        const ImVec2 p(drawA->x + (drawB->x - drawA->x) * t, drawA->y + (drawB->y - drawA->y) * t);
        const float half = (tick % 5 == 0 ? 6.0f : 3.0f) * uiScale();
        dl->AddLine(ImVec2(p.x - nx * half, p.y - ny * half), ImVec2(p.x + nx * half, p.y + ny * half), colour);
      }
    }
    const auto label = makeLabel(state, *drawA, *drawB, imagePosition, imageSize);
    const auto textSize = label.size;
    const float padding = 5.0f * uiScale();
    const auto labelPos = label.position;
    dl->AddRectFilled(ImVec2(labelPos.x - padding, labelPos.y - padding),
                       ImVec2(labelPos.x + textSize.x + padding, labelPos.y + textSize.y + padding),
                       IM_COL32(12, 20, 28, 235), 3.0f * uiScale());
    dl->AddText(labelPos, colour, label.text);
  }
  for (const auto& p : {drawA, drawB}) if (p) {
    dl->AddCircleFilled(*p, 5.0f * uiScale(), IM_COL32(12, 20, 28, 255));
    dl->AddCircle(*p, 5.0f * uiScale(), colour, 0, 2.0f * uiScale());
  }
  dl->PopClipRect();
  return state.drag != RulerHandle::None || (state.enabled && !io.KeyShift);
}

}  // namespace cryostudio::ui
