// ============================================================================================
// plate_import.cpp — one transform-aware CAD import path for the native app shell.
// ============================================================================================
#include "plate_import.hpp"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "cryo/plate/stl.hpp"

namespace cryostudio {

bool importStlIntoApp(cryo::app::AppState& app, const std::string& stlPath, std::string& error) {
  std::ifstream file(stlPath, std::ios::binary);
  if (!file) {
    error = "cannot open stl: " + stlPath;
    return false;
  }
  const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)),
                                   std::istreambuf_iterator<char>());
  cryo::TriangleMesh mesh = cryo::plate::parseSTL(bytes);
  if (mesh.positions.size() < 9) {
    error = "stl has no triangles: " + stlPath;
    return false;
  }
  mesh = cryo::plate::scaleMesh(mesh, 1e-3);
  const std::string fileName = std::filesystem::path(stlPath).filename().string();
  // E14/Q1 (D-E14-19), the FOURTH import door. The owner's answer to kickoff question 1 was
  // "anything that loads a STL/STEP loads by -y by default"; the plan's enumeration named only
  // the native GUI panel, the web store and the legacy CLI, so this one — backing --import-stl
  // for plate_e2e_cli / transient_cli / window_staging — still landed the struct identity -z.
  // Mirror geometry_panel.cpp:59-73 EXACTLY: compute the keepSettings test AppState runs
  // internally (app_state.cpp:1630) BEFORE the call, so we know whether this landing is fresh.
  const bool keepSettings =
      (app.plate.expectedMeshName.has_value() && *app.plate.expectedMeshName == fileName) ||
      (app.plate.meshName.has_value() && *app.plate.meshName == fileName);
  app.importPlateMesh(std::make_shared<cryo::TriangleMesh>(std::move(mesh)), fileName);
  // Only when importPlateMesh itself reset to identity settings above; a design carrying a
  // saved meshImport for this mesh name (e.g. validation/designs/cpu-evap-import.design.json,
  // which stores loadFace -y + hidden frame) keeps its stored loadFace untouched. The STRUCT
  // default MeshImportSettings::loadFace stays NegZ — this is a call-site override, not a
  // change to the absent/identity value.
  if (!keepSettings) {
    cryo::app::MeshImportSettings next = app.plate.meshImport;
    next.loadFace = cryo::app::LoadFace::NegY;
    app.setMeshImport(next);
  }
  error.clear();
  return true;
}

}  // namespace cryostudio
