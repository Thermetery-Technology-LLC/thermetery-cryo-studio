// ============================================================================================
// window_app.hpp — ownership boundary for the GLFW/Vulkan/ImGui application lifetime.
// ============================================================================================
#pragma once

namespace cryostudio {

struct Options;

int runWindowedApp(const Options& opts);

}  // namespace cryostudio
