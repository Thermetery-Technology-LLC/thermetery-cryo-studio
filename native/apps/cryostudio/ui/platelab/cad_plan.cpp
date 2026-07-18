// ============================================================================================
// cad_plan.cpp — see cad_plan.hpp. 1:1 port of viewportModel.ts buildCadPlan.
// ============================================================================================
#include "ui/platelab/cad_plan.hpp"

#include <algorithm>

namespace cryostudio::ui {

CadPlan buildCadPlan(const cryo::TriangleMesh* mesh, const std::vector<cryo::TriangleMesh>& bodies,
                     const std::vector<int>& hiddenBodies) {
  CadPlan plan;
  if (!bodies.empty()) {
    plan.source = CadSource::Bodies;
    for (int bodyIndex = 0; bodyIndex < static_cast<int>(bodies.size()); ++bodyIndex) {
      const cryo::TriangleMesh& body = bodies[static_cast<std::size_t>(bodyIndex)];
      if (body.positions.empty()) continue;
      const bool ghost =
          std::find(hiddenBodies.begin(), hiddenBodies.end(), bodyIndex) != hiddenBodies.end();
      plan.surfaces.push_back(CadSurfaceRef{&body.positions, ghost});
    }
    return plan;
  }
  if (mesh != nullptr && !mesh->positions.empty()) {
    plan.source = CadSource::Merged;
    plan.surfaces.push_back(CadSurfaceRef{&mesh->positions, false});
    return plan;
  }
  plan.source = CadSource::None;
  return plan;
}

}  // namespace cryostudio::ui
