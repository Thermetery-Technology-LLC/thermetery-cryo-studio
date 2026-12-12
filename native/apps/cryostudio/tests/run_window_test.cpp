// ============================================================================================
// run_window_test.cpp — the run window's ImGui adapter, headless (E19, P5). ImGui's in-memory
// input queue, no OS window, GPU or solver; the pattern of window_view_transition_test.
// ============================================================================================
#include <cstdio>
#include <string>

#include <imgui.h>
#include <imgui_internal.h>

#include "ui/run_window.hpp"
#include "ui/run_window_model.hpp"
#include "ui/ui_scale.hpp"

namespace {

using cryostudio::ui::drawRunWindow;
using cryostudio::ui::RunWindowFacts;
using cryostudio::ui::RunWindowKind;
using cryostudio::ui::RunWindowView;
using cryostudio::ui::runWindowView;

int failures = 0;

void check(bool condition, const std::string& message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message.c_str());
  ++failures;
}

RunWindowView plateView(bool cancelling = false, bool withBar = true) {
  RunWindowFacts f;
  f.kind = RunWindowKind::Plate;
  f.note = "solving conduction (CG)";
  f.cancelling = cancelling;
  if (withBar) {
    cryostudio::SolveProgress s;
    s.solveIndex = 2;
    s.iteration = 812;
    s.residual = 3.2e-4;
    s.tolerance = 1e-6;
    s.fraction = 0.634;
    s.singleSolve = false;
    f.solve = s;
  }
  return runWindowView(f);
}

// One headless ImGui context with a "Save changes?"-style prompt that the test can ask for, drawn
// after the run window as the shell does.
struct Rig {
  RunWindowView view = plateView();
  bool hidden = false;
  bool prompt = false;  ///< draw the other modal
  int clicks = 0;       ///< times drawRunWindow returned true

  Rig() {
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(1280, 800);
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
  }
  ~Rig() {
    ImGui::DestroyContext();
    cryostudio::ui::setUiScale(1.0f);
  }
  Rig(const Rig&) = delete;
  Rig& operator=(const Rig&) = delete;

  void frame() {
    ImGui::NewFrame();
    if (drawRunWindow(view, hidden)) ++clicks;
    if (prompt) {
      if (!ImGui::IsPopupOpen("Save changes?")) ImGui::OpenPopup("Save changes?");
      if (ImGui::BeginPopupModal("Save changes?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("Save changes to design before closing?");
        ImGui::EndPopup();
      }
    }
    ImGui::Render();
  }
  void frames(int n) {
    for (int i = 0; i < n; ++i) frame();
  }
  ImGuiWindow* window() { return ImGui::FindWindowByName("###RunWindow"); }
  // Open: a popup on the stack whose window is the window of that name (between frames).
  bool popupOpen(const char* name) {
    ImGuiContext& g = *ImGui::GetCurrentContext();
    const ImGuiWindow* w = ImGui::FindWindowByName(name);
    if (w == nullptr) return false;
    for (int i = 0; i < g.OpenPopupStack.Size; ++i)
      if (g.OpenPopupStack[i].Window == w) return true;
    return false;
  }
  /// The Cancel button is the last thing in the window: its bottom-right corner is the window's
  /// content corner. Valid after a frame that drew the window.
  ImVec2 buttonCorner() { return window()->DC.CursorMaxPos; }
  void click(ImVec2 p) {
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(p.x, p.y);
    frame();
    io.AddMouseButtonEvent(0, true);
    frame();
    io.AddMouseButtonEvent(0, false);
    frame();
  }
  void clickButton() {
    const ImVec2 c = buttonCorner();
    click(ImVec2(c.x - 6.0f, c.y - 6.0f));
  }
};

void opensAtLevelZero() {
  Rig rig;
  rig.frames(4);
  ImGuiContext& g = *ImGui::GetCurrentContext();
  check(g.OpenPopupStack.Size == 1, "the run window is the one open popup");
  check(g.OpenPopupStack.Size == 1 && g.OpenPopupStack[0].Window != nullptr &&
            g.OpenPopupStack[0].Window == rig.window(),
        "the open popup at level 0 is the window with the ###RunWindow id");
  ImGuiWindow* w = rig.window();
  check(w != nullptr && w->WasActive, "the run window is drawn");
  check(w != nullptr && (w->Flags & ImGuiWindowFlags_Modal) != 0, "the run window is a modal");
  check(w != nullptr && (w->Flags & ImGuiWindowFlags_NoSavedSettings) != 0, "NoSavedSettings");
  check(rig.clicks == 0, "drawing alone returns false");
  // A new title keeps the identity (###): still one popup, no flicker of a second window.
  rig.view.title = "Solving loop";
  rig.frames(3);
  check(g.OpenPopupStack.Size == 1 && rig.window() != nullptr && rig.window()->WasActive,
        "a changed title keeps the same popup");
}

void clickReturnsTrueOnce() {
  Rig rig;
  rig.frames(4);
  rig.clickButton();
  check(rig.clicks == 1, "a click on Cancel plate returns true exactly once (got " +
                             std::to_string(rig.clicks) + ")");
  rig.frames(5);
  check(rig.clicks == 1, "no further true without a further click");
  // Still open: the shell, not the adapter, closes the window.
  check(rig.popupOpen("###RunWindow"), "the click does not close the window itself");
  rig.clickButton();
  check(rig.clicks == 2, "a second click returns true again");
}

void disabledButton() {
  Rig rig;
  rig.view = plateView(/*cancelling=*/true);
  rig.frames(4);
  rig.clickButton();
  rig.frames(3);
  check(rig.clicks == 0, "a disabled button returns false");
  check(rig.popupOpen("###RunWindow"), "the cancelling window stays open");
}

void hiddenLeavesOtherModal() {
  Rig rig;
  rig.hidden = true;
  rig.prompt = true;
  ImGuiContext& g = *ImGui::GetCurrentContext();
  // Every one of the 10 frames: a window that ignored hidden would take level 0 from the prompt
  // and give it back on alternate frames, so a look at the last frame alone could pass.
  for (int i = 0; i < 10; ++i) {
    rig.frame();
    check(rig.popupOpen("Save changes?"),
          "with hidden = true the other modal is open in frame " + std::to_string(i));
    check(!rig.popupOpen("###RunWindow") && !(rig.window() != nullptr && rig.window()->WasActive),
          "with hidden = true the run window is absent in frame " + std::to_string(i));
    check(g.OpenPopupStack.Size == 1, "only the prompt is open at popup level 0 in frame " +
                                          std::to_string(i));
  }
  check(rig.clicks == 0, "hidden returns false");

  // The prompt answered: the window opens on the next frames.
  rig.prompt = false;
  ImGui::NewFrame();  // close the prompt by hand, as its Save/Cancel would
  ImGui::ClosePopupToLevel(0, true);
  ImGui::Render();
  rig.hidden = false;
  rig.frames(4);
  check(rig.popupOpen("###RunWindow") && rig.window() != nullptr && rig.window()->WasActive,
        "the window opens once nothing hides it");
}

void hiddenClosesAnOpenWindow() {
  Rig rig;
  rig.frames(4);
  check(rig.popupOpen("###RunWindow"), "open before it is hidden");
  rig.hidden = true;
  rig.frames(3);
  check(!rig.popupOpen("###RunWindow"), "hidden = true closes the open window");
  check(ImGui::GetCurrentContext()->OpenPopupStack.Size == 0, "no stale popup stays on the stack");
  rig.hidden = false;
  rig.frames(4);
  check(rig.popupOpen("###RunWindow") && rig.window()->WasActive, "it reopens when hidden turns false");
  // The prompt, drawn after the window, takes over level 0 from an open run window.
  rig.prompt = true;
  rig.hidden = true;
  rig.frames(5);
  check(rig.popupOpen("Save changes?") && !rig.popupOpen("###RunWindow"),
        "a prompt that opens while the window is hidden keeps level 0");
}

void neverOpensWhenHiddenFromStart() {
  Rig rig;
  rig.hidden = true;
  rig.frames(5);
  check(ImGui::GetCurrentContext()->OpenPopupStack.Size == 0, "hidden from the start: nothing opens");
  check(rig.clicks == 0, "hidden from the start returns false");
}

void escapeDoesNotCancel() {
  Rig rig;
  rig.frames(4);
  ImGuiIO& io = ImGui::GetIO();
  io.AddKeyEvent(ImGuiKey_Escape, true);
  rig.frame();
  io.AddKeyEvent(ImGuiKey_Escape, false);
  rig.frames(3);
  check(rig.clicks == 0, "Escape returns false");
  check(rig.popupOpen("###RunWindow"), "Escape leaves the window open");
}

void compactDisplay() {
  Rig rig;
  ImGuiIO& io = ImGui::GetIO();
  io.DisplaySize = ImVec2(380, 720);
  ImGui::GetStyle().FontScaleMain = 1.5f;
  cryostudio::ui::setUiScale(1.5f);  // 420 px would be 630: the window must still fit 380
  rig.frames(5);
  ImGuiWindow* w = rig.window();
  check(w != nullptr && w->WasActive, "the window is drawn on a 380 px display");
  if (w != nullptr) {
    check(w->Pos.x >= 0.0f && w->Pos.x + w->Size.x <= 380.0f + 0.5f,
          "the window lies inside a 380 px display (x " + std::to_string(w->Pos.x) + " + " +
              std::to_string(w->Size.x) + ")");
    const ImVec2 c = rig.buttonCorner();
    check(c.x <= 380.0f && c.x > 0.0f && c.y <= 720.0f,
          "the Cancel button lies inside a 380 px display at font scale 1.5 (corner " +
              std::to_string(c.x) + ", " + std::to_string(c.y) + ")");
  }
  rig.clickButton();
  check(rig.clicks == 1, "the button is clickable on a 380 px display (got " +
                             std::to_string(rig.clicks) + ")");
}

void noBarNoDetail() {
  Rig rig;
  rig.view = plateView(false, /*withBar=*/false);
  rig.frames(4);
  check(rig.window() != nullptr && rig.window()->WasActive, "a window without a bar draws");
  rig.clickButton();
  check(rig.clicks == 1, "the button of a window with no bar is clickable");
}

}  // namespace

int main() {
  opensAtLevelZero();
  clickReturnsTrueOnce();
  disabledButton();
  hiddenLeavesOtherModal();
  hiddenClosesAnOpenWindow();
  neverOpensWhenHiddenFromStart();
  escapeDoesNotCancel();
  compactDisplay();
  noBarNoDetail();
  if (failures != 0) {
    std::fprintf(stderr, "run_window_test: %d failure(s)\n", failures);
    return 1;
  }
  std::printf("run_window_test: ok\n");
  return 0;
}
