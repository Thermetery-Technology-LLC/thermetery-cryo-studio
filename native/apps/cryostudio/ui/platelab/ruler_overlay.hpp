#pragma once

#include <vector>
#include <functional>
#include <imgui.h>
#include "render3d.hpp"
#include "ui/platelab/ruler_model.hpp"

namespace cryostudio::ui {

void drawPlateRulerControls(PlateRulerState& state);
/// Returns true while the ruler owns the left pointer. Right orbit and middle pan stay available.
bool drawPlateRuler(PlateRulerState& state, const OrbitCamera& camera,
                    ImVec2 imagePosition, ImVec2 imageSize, int renderWidth, int renderHeight,
                    bool hovered, const std::vector<CadSurfaceRef>& surfaces,
                    const std::function<std::optional<RulerPoint>(const RulerPoint&,
                                                                 const RulerPoint&)>& pickOverride = {});

}  // namespace cryostudio::ui
