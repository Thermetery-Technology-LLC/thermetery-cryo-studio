// viewport_image_draw.cpp — see viewport_image_draw.hpp (D-V4-9 nearest-sampler wiring).
#include "ui/platelab/viewport_image_draw.hpp"

namespace cryostudio::ui {

void drawImageWithSampler(ImDrawList* drawList, ViewportSampler sampler,
                          ImDrawCallback setSamplerNearest,
                          const std::function<void()>& drawImage) {
  const bool bindNearest =
      sampler == ViewportSampler::Nearest && setSamplerNearest != nullptr;
  if (bindNearest) drawList->AddCallback(setSamplerNearest, nullptr);
  drawImage();
  // Restore the backend default (linear) so later draws on this list — legend, streamline
  // overlay, text — are unaffected. AddCallback maps the legacy ResetRenderState sentinel to the
  // registered platform_io callback when a context is current (imgui_draw.cpp).
  if (bindNearest) drawList->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
}

}  // namespace cryostudio::ui
