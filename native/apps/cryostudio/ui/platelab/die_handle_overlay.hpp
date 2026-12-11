#pragma once

#include <array>
#include <optional>

#include <imgui.h>

#include "ui/platelab/die_handle_model.hpp"

namespace cryostudio::ui {

struct DieHandleHit {
  DieHandle handle{};
  std::array<double, 3> world{};
};

struct DieHandleAnchor {
  DieHandleHit hit;
  ImVec2 screen{};
  bool projected{};
  bool visible{};
};

struct DieHandleOverlay {
  // Move first, then corners in perimeter order, then the four edge midpoints.
  std::array<DieHandleAnchor, 9> anchors{};
  ImVec2 imagePosition{}, imageSize{};
  std::array<int, 2> axes{};
  bool backFacing{};
};

DieHandleOverlay layoutDieHandles(const OrbitCamera& camera, int renderWidth, int renderHeight,
    ImVec2 imagePosition, ImVec2 imageSize, const DieHandlePlane& plane, const cryo::HeatSourceRect& load);
std::optional<DieHandleHit> hitDieHandle(const DieHandleOverlay& overlay, ImVec2 mouse);
void drawDieSnapGrid(const OrbitCamera& camera, int renderWidth, int renderHeight,
    ImVec2 imagePosition, ImVec2 imageSize, const DieHandlePlane& plane, double spacing);
/// Editor controls use millimeters on screen and store grid spacing in metres.
void drawDieSnapControls(bool& enabled, double& spacingMetres);
void drawDieHandles(const DieHandleOverlay& overlay, const cryo::HeatSourceRect& load,
    std::optional<DieHandle> hovered, std::optional<DieHandle> active);

}  // namespace cryostudio::ui
