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
  app.importPlateMesh(std::make_shared<cryo::TriangleMesh>(std::move(mesh)),
                      std::filesystem::path(stlPath).filename().string());
  error.clear();
  return true;
}

}  // namespace cryostudio
