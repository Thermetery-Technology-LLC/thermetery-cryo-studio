#include "ui/platelab/die_handle_overlay.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "ui/ui_scale.hpp"

namespace cryostudio::ui {
namespace {

constexpr std::array<DieHandle, 9> handles{
    DieHandle::Move, DieHandle::MinUMinV, DieHandle::MaxUMinV, DieHandle::MaxUMaxV, DieHandle::MinUMaxV,
    DieHandle::MinU, DieHandle::MaxU, DieHandle::MinV, DieHandle::MaxV};

float hitRadius() { return 9.0f * uiScale(); }
float distance(ImVec2 a, ImVec2 b) { return std::hypot(a.x - b.x, a.y - b.y); }
bool onCanvas(const DieHandleOverlay& overlay, ImVec2 p) {
  const auto top = overlay.imagePosition;
  return p.x >= top.x && p.y >= top.y && p.x < top.x + overlay.imageSize.x &&
         p.y < top.y + overlay.imageSize.y;
}

ImGuiMouseCursor handleCursor(const DieHandleAnchor& anchor, ImVec2 center) {
  if (anchor.hit.handle == DieHandle::Move) return ImGuiMouseCursor_ResizeAll;
  // The two resize directions rotate and reverse with the actual plate view.
  const float dx = anchor.screen.x - center.x, dy = anchor.screen.y - center.y;
  constexpr float tan22 = 0.41421356f;
  if (std::abs(dy) <= std::abs(dx) * tan22) return ImGuiMouseCursor_ResizeEW;
  if (std::abs(dx) <= std::abs(dy) * tan22) return ImGuiMouseCursor_ResizeNS;
  return dx * dy < 0 ? ImGuiMouseCursor_ResizeNESW : ImGuiMouseCursor_ResizeNWSE;
}

void drawDimensions(ImDrawList& draw, const DieHandleOverlay& overlay, const cryo::HeatSourceRect& load) {
  constexpr char axis[] = "XYZ";
  char lines[4][100]{};
  int rows = 2;
  std::snprintf(lines[0], sizeof(lines[0]), "Size   %.5g × %.5g mm", load.w * 1000, load.d * 1000);
  std::snprintf(lines[1], sizeof(lines[1]), "Offset   %c %.5g   %c %.5g mm",
      axis[overlay.axes[0]], load.x * 1000, axis[overlay.axes[1]], load.y * 1000);
  const float scale = uiScale(), pad = 7 * scale, gap = 2 * scale;
  const float row = ImGui::GetTextLineHeight();
  const auto contentWidth = [&] {
    float widest = 0;
    for (int i = 0; i < rows; ++i) widest = std::max(widest, ImGui::CalcTextSize(lines[i]).x);
    return widest + 2 * pad;
  };
  float width = contentWidth();
  if (width + 2 * pad > overlay.imageSize.x) {
    rows = 4;
    std::snprintf(lines[0], sizeof(lines[0]), "W   %.5g mm", load.w * 1000);
    std::snprintf(lines[1], sizeof(lines[1]), "H   %.5g mm", load.d * 1000);
    std::snprintf(lines[2], sizeof(lines[2]), "%c   %.5g mm", axis[overlay.axes[0]], load.x * 1000);
    std::snprintf(lines[3], sizeof(lines[3]), "%c   %.5g mm", axis[overlay.axes[1]], load.y * 1000);
    width = contentWidth();
  }
  const float height = rows * row + (rows - 1) * gap + 2 * pad;
  if (width + 2 * pad > overlay.imageSize.x || height + 2 * pad > overlay.imageSize.y) return;
  ImVec2 p{overlay.imagePosition.x + pad, overlay.imagePosition.y + pad};
  // On a narrow canvas the compass occupies the top-right corner. Its diameter scales
  // with the font. Keep the readout below it if both would fill the same row.
  const float compass = 8.5f * ImGui::GetFontSize();
  if (width + compass + 4 * pad > overlay.imageSize.x && compass + height + 4 * pad < overlay.imageSize.y)
    p.y += compass + 2 * pad;
  draw.AddRectFilled(p, {p.x + width, p.y + height}, IM_COL32(16, 27, 37, 236), 4 * scale);
  draw.AddRect(p, {p.x + width, p.y + height}, IM_COL32(87, 124, 142, 220), 4 * scale);
  for (int i = 0; i < rows; ++i) {
    const auto colour = i < rows / 2 ? IM_COL32(234, 244, 249, 255) : IM_COL32(184, 206, 219, 255);
    draw.AddText({p.x + pad, p.y + pad + i * (row + gap)}, colour, lines[i]);
  }
}

}  // namespace

DieHandleOverlay layoutDieHandles(const OrbitCamera& camera, int renderWidth, int renderHeight,
    ImVec2 imagePosition, ImVec2 imageSize, const DieHandlePlane& plane, const cryo::HeatSourceRect& load) {
  DieHandleOverlay overlay;
  overlay.imagePosition = imagePosition;
  overlay.imageSize = imageSize;
  overlay.axes = plane.axes;
  if (renderWidth < 1 || renderHeight < 1 || imageSize.x <= 0 || imageSize.y <= 0) return overlay;
  const float spacing = 2 * hitRadius();
  for (size_t i = 0; i < handles.size(); ++i) {
    auto& anchor = overlay.anchors[i];
    anchor.hit = {handles[i], dieHandlePoint(plane, load, handles[i])};
    const auto p = projectScreenPoint(camera, anchor.hit.world, renderWidth, renderHeight);
    if (!p.ok) continue;
    anchor.screen = {imagePosition.x + static_cast<float>(p.sx / renderWidth) * imageSize.x,
                     imagePosition.y + static_cast<float>(p.sy / renderHeight) * imageSize.y};
    anchor.projected = true;
    // Ray/plane drag becomes ill-conditioned edge-on. Evaluate the incidence at each
    // grip because perspective rays differ across the footprint.
    const auto ray = cursorRay(camera, renderWidth, renderHeight, p.sx, p.sy);
    const double normal = ray.dir[plane.dir / 2];
    if (i == 0) overlay.backFacing = (plane.dir % 2 ? normal : -normal) > 0;
    if (!onCanvas(overlay, anchor.screen) || std::abs(normal) < 0.05) continue;
    // A tiny selection retains Move. As it grows, make corners available before edges.
    anchor.visible = std::none_of(overlay.anchors.begin(), overlay.anchors.begin() + i,
        [&](const auto& other) { return other.visible && distance(other.screen, anchor.screen) < spacing; });
  }
  return overlay;
}

std::optional<DieHandleHit> hitDieHandle(const DieHandleOverlay& overlay, ImVec2 mouse) {
  if (!onCanvas(overlay, mouse)) return std::nullopt;
  for (const auto& anchor : overlay.anchors) {
    if (anchor.visible && distance(anchor.screen, mouse) <= hitRadius()) return anchor.hit;
  }
  return std::nullopt;
}

void drawDieHandles(const DieHandleOverlay& overlay, const cryo::HeatSourceRect& load,
    std::optional<DieHandle> hovered, std::optional<DieHandle> active) {
  auto* draw = ImGui::GetWindowDrawList();
  const float scale = uiScale();
  const ImU32 outline = overlay.backFacing ? IM_COL32(106, 197, 214, 255) : IM_COL32(105, 232, 255, 255);
  const ImU32 dark = IM_COL32(13, 36, 46, 255);
  draw->PushClipRect(overlay.imagePosition,
      {overlay.imagePosition.x + overlay.imageSize.x, overlay.imagePosition.y + overlay.imageSize.y}, true);
  for (int i = 0; i < 4; ++i) {
    const auto& a = overlay.anchors[1 + i];
    const auto& b = overlay.anchors[1 + (i + 1) % 4];
    if (a.projected && b.projected) draw->AddLine(a.screen, b.screen, outline, 1.5f * scale);
  }
  drawDimensions(*draw, overlay, load);
  const auto activeAnchor = std::find_if(overlay.anchors.begin(), overlay.anchors.end(),
      [&](const auto& anchor) { return anchor.hit.handle == active; });
  for (size_t i = 0; i < overlay.anchors.size(); ++i) {
    const auto& a = overlay.anchors[i];
    const bool dragging = a.hit.handle == active;
    if (!a.projected || !onCanvas(overlay, a.screen) || (!a.visible && !dragging)) continue;
    if (!dragging && activeAnchor != overlay.anchors.end() &&
        distance(activeAnchor->screen, a.screen) < 2 * hitRadius()) continue;
    const bool highlighted = dragging || a.hit.handle == hovered;
    const ImU32 border = highlighted ? IM_COL32_WHITE : outline;
    const ImU32 fill = highlighted ? IM_COL32(26, 128, 153, 255) : dark;
    if (highlighted) ImGui::SetMouseCursor(handleCursor(a, overlay.anchors[0].screen));
    const auto p = a.screen;
    if (i == 0) {
      const float r = 7 * scale;
      draw->AddCircleFilled(p, r, fill);
      draw->AddCircle(p, r, border, 0, 1.5f * scale);
      draw->AddLine({p.x - 4 * scale, p.y}, {p.x + 4 * scale, p.y}, border, 1.5f * scale);
      draw->AddLine({p.x, p.y - 4 * scale}, {p.x, p.y + 4 * scale}, border, 1.5f * scale);
    } else if (i < 5) {
      const float r = 4.5f * scale;
      draw->AddRectFilled({p.x - r, p.y - r}, {p.x + r, p.y + r}, fill, scale);
      draw->AddRect({p.x - r, p.y - r}, {p.x + r, p.y + r}, border, scale, 1.5f * scale);
    } else {
      draw->AddCircleFilled(p, 3.5f * scale, fill);
      draw->AddCircle(p, 3.5f * scale, border, 0, 1.5f * scale);
    }
  }
  draw->PopClipRect();
}

}  // namespace cryostudio::ui
