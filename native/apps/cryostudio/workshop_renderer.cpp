// ============================================================================================
// workshop_renderer.cpp — N8.0 SKELETON STUB. Lane V1 replaces this TU with the real
// offscreen instanced-Lambert Vulkan pipeline per the workshop_renderer.hpp contract.
// ============================================================================================
#include "workshop_renderer.hpp"

namespace cryostudio {

std::unique_ptr<WorkshopRenderer> WorkshopRenderer::create(GpuWindow& gpu, std::string& err) {
  (void)gpu;
  err = "workshop renderer not implemented yet (N8 lane V1)";
  return nullptr;
}

std::unique_ptr<WorkshopRenderer> WorkshopRenderer::createSurfaceless(std::string& err) {
  err = "workshop renderer not implemented yet (N8 lane V1)";
  return nullptr;
}

}  // namespace cryostudio
