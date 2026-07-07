// ============================================================================================
// ui/ph_diagram.cpp — N5.3 stub; the [O] executor replaces this with the PhDiagram.tsx port
// (ImDrawList painter over cryo::app ph_scale, per the D-E3-6 note in ph_diagram.hpp).
// ============================================================================================
#include "ph_diagram.hpp"

#include <imgui.h>

namespace cryostudio::ui {

void drawPhDiagram(const cryo::LoopResult& loop, const cryo::SaturationDome* dome,
                   const OtherLoopBand* otherBand) {
  (void)dome;
  (void)otherBand;
  ImGui::Text("P-h diagram for %s lands with N5.3.", loop.refrigerant.c_str());
}

}  // namespace cryostudio::ui
