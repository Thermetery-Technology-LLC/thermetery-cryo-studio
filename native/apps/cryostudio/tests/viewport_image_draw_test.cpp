// ============================================================================================
// viewport_image_draw_test.cpp (labels cpu;app) — D-V4-9 MECHANISM guard (0.4.2 review
// MINOR-1). The original no-op shipped because the sampler mechanism below the model layer had
// zero coverage: the per-texture sampler was silently ignored by the ImGui Vulkan backend while
// the model-level texture-id selection looked correct. This probe pins the fix's actual wiring
// on a REAL context-free ImDrawList: a Nearest selection must emit
//   AddCallback(setSamplerNearest, nullptr)  →  image draw  →  AddCallback(ResetRenderState)
// in that order (the callback pair is what makes the backend bind its set-1 NEAREST sampler for
// exactly the image and restore linear afterwards); Linear and callback-unavailable selections
// must emit NO callbacks (the default-linear path). A future break — dropping either callback,
// reordering, or feeding user data — fails here without a device or an ImGui context.
// NOTE: without an ImGui context AddCallback stores the legacy ImDrawCallback_ResetRenderState
// sentinel unmapped; in the app (context present) imgui_draw.cpp maps it to the backend's
// registered platform_io.DrawCallback_ResetRenderState — same mechanism, richer runtime.
// (The review's optional gpu-labeled pin of platform_io.DrawCallback_SetSamplerNearest after
// ImGui_ImplVulkan_Init needs a live device + backend init, which no headless harness has —
// recorded as skipped-not-cheap in the plan disposition.)
// ============================================================================================
#include <imgui.h>
#include <imgui_internal.h>  // ImDrawListSharedData full definition (context-free ImDrawList)

#include <cstdio>
#include <vector>

#include "ui/platelab/viewport_image_draw.hpp"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++failures;
}

// Stands in for the backend's ImGui_ImplVulkan_DrawCallback_SetSamplerNearest (the probe pins
// POINTER IDENTITY of whatever the texture view supplies, not the backend's internals).
void fakeSetSamplerNearest(const ImDrawList*, const ImDrawCmd*) {}

int countCallbacks(const ImDrawList& list) {
  int n = 0;
  for (const ImDrawCmd& cmd : list.CmdBuffer)
    if (cmd.UserCallback != nullptr) n++;
  return n;
}

std::vector<const ImDrawCmd*> callbackCmds(const ImDrawList& list) {
  std::vector<const ImDrawCmd*> out;
  for (const ImDrawCmd& cmd : list.CmdBuffer)
    if (cmd.UserCallback != nullptr) out.push_back(&cmd);
  return out;
}

}  // namespace

int main() {
  using cryostudio::ui::drawImageWithSampler;
  using cryostudio::ui::ViewportSampler;

  // Nearest + available callback: the AddCallback pair brackets the image draw.
  {
    ImDrawListSharedData data;
    ImDrawList dl(&data);
    dl._ResetForNewFrame();
    int callbacksAtImageTime = -1;
    bool imageDrawn = false;
    drawImageWithSampler(&dl, ViewportSampler::Nearest, &fakeSetSamplerNearest, [&] {
      imageDrawn = true;
      callbacksAtImageTime = countCallbacks(dl);
    });
    check(imageDrawn, "nearest: the image draw ran");
    check(callbacksAtImageTime == 1,
          "nearest: the sampler bind is emitted BEFORE the image draw (and the reset after)");
    const std::vector<const ImDrawCmd*> cbs = callbackCmds(dl);
    check(cbs.size() == 2, "nearest: exactly two callback commands on the list");
    check(cbs.size() == 2 && cbs[0]->UserCallback == &fakeSetSamplerNearest &&
              cbs[0]->UserCallbackData == nullptr,
          "nearest: first callback is the supplied SetSamplerNearest with null user data");
    check(cbs.size() == 2 && cbs[1]->UserCallback == ImDrawCallback_ResetRenderState,
          "nearest: trailing callback is ResetRenderState (restores the linear default)");
  }

  // Linear: the image draws through the backend default sampler — NO callbacks.
  {
    ImDrawListSharedData data;
    ImDrawList dl(&data);
    dl._ResetForNewFrame();
    bool imageDrawn = false;
    drawImageWithSampler(&dl, ViewportSampler::Linear, &fakeSetSamplerNearest,
                         [&] { imageDrawn = true; });
    check(imageDrawn, "linear: the image draw ran");
    check(countCallbacks(dl) == 0, "linear: no sampler callbacks are emitted");
  }

  // Nearest with the callback UNAVAILABLE (pre-backend-init null): graceful default-linear
  // degradation — the image still draws, no callbacks (never a null AddCallback).
  {
    ImDrawListSharedData data;
    ImDrawList dl(&data);
    dl._ResetForNewFrame();
    bool imageDrawn = false;
    drawImageWithSampler(&dl, ViewportSampler::Nearest, nullptr, [&] { imageDrawn = true; });
    check(imageDrawn, "nearest-unavailable: the image draw still ran");
    check(countCallbacks(dl) == 0, "nearest-unavailable: no callbacks (default linear kept)");
  }

  return failures == 0 ? 0 : 1;
}
