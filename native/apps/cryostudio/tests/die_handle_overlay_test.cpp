#include <algorithm>
#include <cmath>
#include <cstdio>

#include "ui/platelab/die_handle_overlay.hpp"

using namespace cryostudio;
using namespace cryostudio::ui;

namespace {
struct SnapPanel {
  bool enabled{};
  double spacing{.001};
  float width{470};
  ImVec2 toggle{}, input{}, outside{};

  void frame() {
    ImGui::NewFrame();
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize({width, 230});
    ImGui::Begin("Snap controls", nullptr, ImGuiWindowFlags_NoDecoration);
    const auto start = ImGui::GetCursorScreenPos();
    toggle = {start.x + 5, start.y + ImGui::GetFrameHeight() / 2};
    drawDieSnapControls(enabled, spacing);
    const auto field = ImGui::GetItemRectMin();
    input = {field.x + 5, field.y + ImGui::GetFrameHeight() / 2};
    const auto next = ImGui::GetCursorScreenPos();
    outside = {next.x + 10, next.y + 10};
    ImGui::InvisibleButton("Canvas", {100, 50});
    ImGui::End();
    ImGui::Render();
  }
  void click(ImVec2 point) {
    auto& io = ImGui::GetIO();
    io.AddMousePosEvent(point.x, point.y);
    frame();
    io.AddMouseButtonEvent(0, true);
    frame();
    io.AddMouseButtonEvent(0, false);
    frame();
  }
  void type(const char* text) {
    click(input);
    ImGui::GetIO().AddInputCharactersUTF8(text);
    frame();
  }
  void key(ImGuiKey key) {
    ImGui::GetIO().AddKeyEvent(key, true);
    frame();
    ImGui::GetIO().AddKeyEvent(key, false);
    frame();
  }
};
}

int main() {
  int failures = 0;
  const auto check = [&](bool ok, const char* message) {
    if (!ok) { std::fprintf(stderr, "%s\n", message); ++failures; }
  };
  const OrbitBounds bounds{{{0, 0, 0}, {.060, .060, .008}}};
  cryo::HeatSourceRect load;
  load.x = .015; load.y = .020; load.w = .030; load.d = .020;
  const auto plane = dieHandlePlane(load, bounds);
  if (!plane) return 1;
  const ImVec2 pos{24, 18}, size{680, 480};
  const auto layout = [&](const cryo::HeatSourceRect& draft, double elevation, int factor, bool ortho) {
    const int w = static_cast<int>(size.x) * factor, h = static_cast<int>(size.y) * factor;
    const auto camera = makeOrbitCamera({.030, .030, 0}, .060, w, h, 0, elevation, {1, {}, ortho, true});
    return layoutDieHandles(camera, w, h, pos, size, *plane, draft);
  };
  const auto visibleCount = [](const DieHandleOverlay& overlay) {
    return std::count_if(overlay.anchors.begin(), overlay.anchors.end(),
                         [](const auto& anchor) { return anchor.visible; });
  };
  for (bool ortho : {false, true}) {
    const auto normal = layout(load, -90, 1, ortho);
    const auto scaled = layout(load, -90, 2, ortho);
    check(visibleCount(normal) == 9 && !normal.backFacing, "face-on wide die shows all nine grips");
    for (size_t i = 0; i < normal.anchors.size(); ++i) {
      const auto& a = normal.anchors[i];
      const auto& b = scaled.anchors[i];
      const auto hit = hitDieHandle(scaled, a.screen);
      check(hit && hit->handle == a.hit.handle && hit->world == a.hit.world &&
            std::hypot(a.screen.x - b.screen.x, a.screen.y - b.screen.y) < .01f,
            "grips hit the correct face-local handle at either render scale");
    }
    check(visibleCount(layout(load, 0, 1, ortho)) == 0, "an edge-on die cannot begin a grip drag");
    const auto back = layout(load, 90, 1, ortho);
    check(visibleCount(back) == 9 && back.backFacing, "tree-selected underside has explicit back-facing grips");
    check(!hitDieHandle(normal, {pos.x - 1, pos.y}), "outside canvas cannot hit a grip");
    auto tiny = load;
    tiny.w = tiny.d = .0002;
    const auto small = layout(tiny, -90, 1, ortho);
    const auto onlyGrip = hitDieHandle(small, small.anchors[0].screen);
    check(visibleCount(small) == 1 && onlyGrip && onlyGrip->handle == DieHandle::Move,
          "overlapping grips collapse to a single unambiguous move target");
  }
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  auto& io = ImGui::GetIO();
  io.DisplaySize = {740, 560};
  io.IniFilename = nullptr;
  io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
  ImGui::NewFrame();
  ImGui::SetNextWindowPos({0, 0});
  ImGui::SetNextWindowSize(io.DisplaySize);
  ImGui::Begin("CAD");
  const auto gridVertices = [&](double spacing, const DieHandlePlane& grid) {
    const auto beforeGrid = ImGui::GetWindowDrawList()->VtxBuffer.Size;
    const auto cam = makeOrbitCamera({.030, .030, 0}, .060, 680, 480, 0, -90, {1, {}, true, true});
    drawDieSnapGrid(cam, 680, 480, pos, size, grid, spacing);
    return ImGui::GetWindowDrawList()->VtxBuffer.Size - beforeGrid;
  };
  auto limited = *plane;
  limited.minOffset = {.011, .011};
  limited.maxOffset = {.019, .019};
  check(gridVertices(.010, limited) == 0, "IHS grid keeps the plate datum when no line intersects");
  check(gridVertices(.010, *plane) > 0, "snapping draws a grid across the plate face");
  const int fineGrid = gridVertices(1e-14, *plane);
  check(fineGrid > 0 && fineGrid < 4096, "fine spacing shows a bounded number of visible grid lines");
  const auto before = ImGui::GetWindowDrawList()->VtxBuffer.Size;
  drawDieHandles(layout(load, -90, 1, true), load, DieHandle::Move, {});
  check(ImGui::GetWindowDrawList()->VtxBuffer.Size > before && ImGui::GetMouseCursor() == ImGuiMouseCursor_ResizeAll,
        "real ImGui overlay draws grips and labels and presents the move cursor");
  ImGui::End();
  ImGui::Render();
  SnapPanel panel;
  panel.frame();
  panel.type("0.25");
  check(panel.spacing == .001, "entering a spacing keeps partial text out of the snap preference");
  panel.key(ImGuiKey_Enter);
  check(panel.spacing == .00025 && !panel.enabled, "decimal millimeters commit in free mode");
  panel.click(panel.toggle);
  check(panel.enabled && panel.spacing == .00025, "enabling snap keeps the chosen spacing");
  panel.type("2.5");
  io.AddMousePosEvent(panel.outside.x, panel.outside.y);
  panel.frame();
  io.AddMouseButtonEvent(0, true);
  panel.frame();
  check(panel.spacing == .0025, "canvas mouse-down sees the spacing committed on blur");
  io.AddMouseButtonEvent(0, false);
  panel.frame();
  for (const char* invalid : {"0", "-1", "NaN", "1e999", "2abc"}) {
    panel.type(invalid);
    panel.key(ImGuiKey_Enter);
    check(panel.spacing == .0025, "invalid spacing preserves the last committed value");
  }
  panel.type("7.5");
  panel.key(ImGuiKey_Escape);
  check(panel.spacing == .0025, "Escape cancels a spacing edit");
  panel.width = 140;
  panel.frame();
  check(panel.input.y > panel.toggle.y, "narrow pane wraps grid controls onto separate rows");
  panel.type("0.125");
  panel.key(ImGuiKey_Enter);
  panel.click(panel.toggle);
  check(!panel.enabled && panel.spacing == .000125, "wrapped controls accept a spacing and restore free drag");
  ImGui::DestroyContext();
  return failures ? 1 : 0;
}
