#pragma once

#include "imgui.h"

namespace cryostudio {
struct OrbitCamera;
}

namespace cryostudio::ui {
struct PlateViewportState;

struct PlateCameraControlActions {
  bool ownsMouse{};
  bool togglePan{};
  bool frameSelection{};
};

// Call immediately before the canvas input item, with its top-left and logical display size.
// Render dimensions are in framebuffer pixels, matching the supplied projection.
PlateCameraControlActions drawPlateCameraControls(PlateViewportState& state, const OrbitCamera& camera,
    int renderWidth, int renderHeight, ImVec2 imagePosition, ImVec2 imageSize,
    bool canFrameSelection, bool heightfield = false);
}
