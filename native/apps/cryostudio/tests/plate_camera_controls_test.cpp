#include <cstdio>
#include <string_view>

#include "imgui_internal.h"
#include "ui/platelab/plate_camera_controls.hpp"
#include "ui/platelab/plate_viewport_model.hpp"

namespace {
using namespace cryostudio;
using namespace cryostudio::ui;

int failures = 0;
void check(bool ok, const char* message) {
  if (!ok) { std::fprintf(stderr, "FAIL: %s\n", message); ++failures; }
}

// Exercise real ImGui hit tests and its active ID across frames. Locate controls by their ID
// in the rendered child, so spacing, DPI and the location of a projected axis are free to change.
struct Canvas {
  PlateViewportState state;
  ImVec2 size{760, 470};
  bool frameAvailable{true}, heightfield{}, canvasHovered{};

  PlateCameraControlActions draw(ImVec2 pointer) {
    ImGui::GetIO().AddMousePosEvent(pointer.x, pointer.y);
    ImGui::NewFrame();
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize({820, 540});
    ImGui::Begin("Plate", nullptr, ImGuiWindowFlags_NoDecoration);
    auto origin = ImGui::GetCursorScreenPos();
    const auto& nav = heightfield ? state.hfNavigation : state.navigation;
    const auto camera = makeOrbitCamera({}, 1, 760, 470, heightfield ? state.hfAz : state.camAz,
                                        heightfield ? state.hfEl : state.camEl, nav);
    const auto action = drawPlateCameraControls(state, camera, 760, 470, origin, size,
                                                frameAvailable, heightfield);
    ImGui::InvisibleButton("canvas", size);
    canvasHovered = ImGui::IsItemHovered();
    ImGui::End();
    ImGui::Render();
    return action;
  }

  ImVec2 locate(const char* windowPart, const char* label) {
    draw({-10, -10});
    for (auto* window : ImGui::GetCurrentContext()->Windows) {
      if (!window->Active || std::string_view(window->Name).find(windowPart) == std::string_view::npos)
        continue;
      const auto id = window->GetID(label);
      const auto bounds = window->Rect();
      for (float y = bounds.Min.y + 2; y < bounds.Max.y; y += 5)
        for (float x = bounds.Min.x + 2; x < bounds.Max.x; x += 5) {
          draw({x, y});
          if (ImGui::GetCurrentContext()->HoveredId == id) return {x, y};
        }
    }
    std::fprintf(stderr, "Could not reach %s in %s\n", label, windowPart);
    ++failures;
    return {-10, -10};
  }

  PlateCameraControlActions click(ImVec2 p) {
    draw(p);
    ImGui::GetIO().AddMouseButtonEvent(0, true);
    draw(p);
    ImGui::GetIO().AddMouseButtonEvent(0, false);
    return draw(p);
  }
  PlateCameraControlActions tool(const char* label) { return click(locate("##camera_tools", label)); }
};
}

int main() {
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  auto& io = ImGui::GetIO();
  io.DisplaySize = {840, 560};
  io.IniFilename = nullptr;
  io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
  Canvas c;
  c.draw({380, 230});
  check(!c.draw({380, 230}).ownsMouse && c.canvasHovered, "the clear canvas receives clicks");
  check(c.tool("Pan").togglePan, "left-drag Pan tool can be toggled with the mouse");
  auto origin = c.state.navigation.targetOffset;
  c.tool("Pan right");
  check(c.state.navigation.targetOffset != origin, "the right arrow pans the real camera");
  const auto frame = c.locate("##camera_tools", "Frame selection");
  c.frameAvailable = false;
  const auto disabled = c.click(frame);
  check(!disabled.frameSelection && disabled.ownsMouse, "a disabled Frame selection absorbs its click");
  c.frameAvailable = true;
  check(c.click(frame).frameSelection, "Frame selection becomes clickable");
  c.tool("Bottom (-Z)");
  check(c.state.camEl == -90, "one click opens the underside");
  const auto bottom = c.locate("##camera_axes", "-Z");
  c.click(bottom);
  check(c.state.camEl == 90, "the visible center of an aligned compass flips to the opposite face");
  c.click(c.locate("##camera_axes", "-X"));
  check(c.state.camAz == -90 && c.state.camEl == 0, "a signed compass end opens the named face");
  c.tool("Isometric");
  check(c.state.camAz == 35 && c.state.camEl == 33, "the Isometric button restores the view");

  auto slider = c.locate("##camera_tools", "##Zoom");
  io.AddMouseButtonEvent(0, true);
  c.draw(slider);
  const auto dragged = c.draw({slider.x + 120, slider.y - 75});
  check(dragged.ownsMouse && c.state.navigation.zoom > 1, "a slider drag retains ownership outside the panel");
  io.AddMouseButtonEvent(0, false);
  c.draw({slider.x + 120, slider.y - 75});
  c.tool("Fit plate");
  check(c.state.navigation.zoom == 1 && c.state.navigation.targetOffset == origin,
        "Fit plate restores whole-plate framing");

  c.heightfield = true;
  c.size = {265, 350};
  c.tool("Bottom (-Z)");
  check(c.state.hfEl == -90 && c.state.camEl == 33, "the wrapped panel controls its own heightfield camera");
  c.tool("Standard views");
  c.click(c.locate("##Popup", "Front (-Y)"));
  check(c.state.hfAz == 0 && c.state.hfEl == 0, "the standard-view menu includes signed faces");
  c.size = {120, 100};
  c.tool("View");
  c.click(c.locate("##Popup", "Isometric"));
  check(c.state.hfAz == 35 && c.state.hfEl == 33, "a short and narrow canvas exposes the folded tools");
  ImGui::DestroyContext();
  return failures == 0 ? 0 : 1;
}
