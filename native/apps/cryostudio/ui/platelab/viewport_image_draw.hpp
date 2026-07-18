// ============================================================================================
// viewport_image_draw.hpp — D-V4-9: the ONE place the viewport's nearest-sampler mechanism is
// wired. The ImGui Vulkan backend ignores per-texture samplers and draws every image through a
// global LINEAR set-1 sampler; a point-sampled image must therefore emit the backend's
// SetSamplerNearest draw callback BEFORE the image and ImDrawCallback_ResetRenderState AFTER it
// (restoring linear for the legend/streamlines/fonts drawn later on the same list). Extracted
// from the drawPlateViewport body so the wiring — not just the ViewportSampler enum selection —
// is regression-guarded by a context-free ImDrawList probe (0.4.2 review MINOR-1:
// viewport_image_draw_test pins the AddCallback pair, its ordering around the image, and the
// no-callback Linear/unavailable paths).
// ============================================================================================
#pragma once

#include <imgui.h>

#include <functional>

#include "ui/platelab/plate_viewport_model.hpp"  // ViewportSampler

namespace cryostudio::ui {

/// Emit `drawImage` with the requested sampling. Nearest + a non-null `setSamplerNearest`
/// (the backend's ImGui::GetPlatformIO().DrawCallback_SetSamplerNearest) brackets the image with
/// AddCallback(setSamplerNearest) … AddCallback(ImDrawCallback_ResetRenderState); Linear — or an
/// unavailable callback — draws through the backend's default (linear) sampler with NO callbacks
/// (the pre-D-V4-9-fix behaviour, harmless).
void drawImageWithSampler(ImDrawList* drawList, ViewportSampler sampler,
                          ImDrawCallback setSamplerNearest,
                          const std::function<void()>& drawImage);

}  // namespace cryostudio::ui
