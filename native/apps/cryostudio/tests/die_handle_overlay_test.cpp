#include <algorithm>
#include <cmath>
#include <cstdio>

#include "ui/platelab/die_handle_overlay.hpp"

using namespace cryostudio;
using namespace cryostudio::ui;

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
  const auto before = ImGui::GetWindowDrawList()->VtxBuffer.Size;
  drawDieHandles(layout(load, -90, 1, true), load, DieHandle::Move, {});
  check(ImGui::GetWindowDrawList()->VtxBuffer.Size > before && ImGui::GetMouseCursor() == ImGuiMouseCursor_ResizeAll,
        "real ImGui overlay draws grips and labels and presents the move cursor");
  ImGui::End();
  ImGui::Render();
  ImGui::DestroyContext();
  return failures ? 1 : 0;
}
