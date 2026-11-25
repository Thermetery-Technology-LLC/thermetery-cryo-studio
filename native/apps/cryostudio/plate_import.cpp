// ============================================================================================
// plate_import.cpp — one transform-aware CAD import path for the native app shell.
// ============================================================================================
#include "plate_import.hpp"
#include "export_write.hpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "cryo/plate/stl.hpp"

namespace cryostudio {

bool importStlIntoApp(cryo::app::AppState& app, const std::string& stlPath, std::string& error,
                      bool acceptLegacyBindings) {
  const bool legacy = !app.plate.rawImport && !app.plate.mesh;
  const auto savedBodies = app.plate.sourceBodies;
  const auto savedImport = app.plate.meshImport;
  std::ifstream file(stlPath, std::ios::binary);
  if (!file) {
    error = "cannot open stl: " + stlPath;
    return false;
  }
  // E17 1A.7: the ifstream above reads the narrow argument (the ANSI code page on Windows, as the
  // token is). std::filesystem::path(narrow) does not agree with it under mingw (C locale, byte
  // by byte), so the size and the mesh name take the path decoded once to UTF-8, which is also
  // the encoding the design stores the mesh name in.
  const std::optional<std::string> utf8Path = nativeArgToUtf8(stlPath);
  if (!utf8Path.has_value()) {
    error = "cannot open stl: " + stlPath;
    return false;
  }
  const std::filesystem::path stlFsPath{std::u8string(utf8Path->begin(), utf8Path->end())};
  std::error_code sizeError;
  const auto bytesOnDisk = std::filesystem::file_size(stlFsPath, sizeError);
  if (sizeError || bytesOnDisk > cryo::app::kMaxGeometryFileBytes) {
    error = "STL cannot be read or exceeds the 512 MiB safety limit.";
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
  const std::u8string fileName8 = stlFsPath.filename().u8string();
  const std::string fileName(fileName8.begin(), fileName8.end());
  // E14/Q1 (D-E14-19), the FOURTH import door. The owner's answer to kickoff question 1 was
  // "anything that loads a STL/STEP loads by -y by default"; the plan's enumeration named only
  // the native GUI panel, the web store and the legacy CLI, so this one — backing --import-stl
  // for plate_e2e_cli / transient_cli / window_staging — still landed the struct identity -z.
  // Mirror geometry_panel.cpp:59-73 EXACTLY: compute the keepSettings test AppState runs
  // internally (app_state.cpp:1630) BEFORE the call, so we know whether this landing is fresh.
  const bool keepSettings = app.plate.rawImport != nullptr ||
      (app.plate.expectedMeshName.has_value() && *app.plate.expectedMeshName == fileName) ||
      (app.plate.meshName.has_value() && *app.plate.meshName == fileName);
  if (!cryo::app::validProjectMesh(mesh, error)) return false;
  const bool hasSavedBindings = !savedImport.hiddenBodies.empty() ||
      std::any_of(savedBodies.begin(), savedBodies.end(), [](const auto& body) { return body.component.has_value(); });
  const bool migrateLegacyBindings = acceptLegacyBindings && legacy && hasSavedBindings;
  if (migrateLegacyBindings) {
    // Validate the prospective component slots before changing AppState, its history,
    // revision counters, or pending review. Invalid migration is an atomic failure.
    const auto componentCount = cryo::plate::splitComponents(mesh).size();
    auto validIndex = [&](int index) { return index >= 0 && static_cast<std::size_t>(index) < componentCount; };
    for (int index : savedImport.hiddenBodies) if (!validIndex(index)) {
      error = "Cannot accept legacy bindings: a saved hidden component index is missing.";
      return false;
    }
    for (const auto& body : savedBodies) if (body.component && !validIndex(*body.component)) {
      error = "Cannot accept legacy bindings: source body \"" + body.id + "\" names a missing component.";
      return false;
    }
  }
  app.importPlateMesh(std::make_shared<cryo::TriangleMesh>(std::move(mesh)), fileName);
  // Only when importPlateMesh itself reset to identity settings above; a design carrying a
  // saved meshImport for this mesh name (e.g. validation/designs/cpu-evap-import.design.json,
  // which stores loadFace -y + hidden frame) keeps its stored loadFace untouched. The STRUCT
  // default MeshImportSettings::loadFace stays NegZ — this is a call-site override, not a
  // change to the absent/identity value.
  // E18 2B.2b ([F] ruling 20, E18-FU2): skipped on the legacy migration, which restores the saved
  // settings below in its place. Through setMeshImport this default would clear the saved ports (a
  // load-face change on a live import) only for the saved face to come straight back.
  if (!keepSettings && !migrateLegacyBindings) {
    cryo::app::MeshImportSettings next = app.plate.meshImport;
    next.loadFace = cryo::app::LoadFace::NegY;
    app.setMeshImport(next);
  }
  if (migrateLegacyBindings) {
    // Explicit migration consent, never inferred from a filename.
    app.plate.sourceBodies = savedBodies;
    // E18 2B.2b ([F] ruling 20): restore the saved import settings as loadDesign adopts them
    // (assign, then re-derive below), not through setMeshImport, which treats them as a user edit.
    // The saved ports and side-face loads were authored against exactly these settings, so they keep
    // their saved values: no datum carry for the hidden list importPlateMesh emptied, and no port
    // clear for a load face that only returns to its saved value. savedImport was sanitised by
    // loadDesign (every caller loads the design first) and its hidden indices were checked against
    // the component count above; the revision bump is the one setMeshImport would make.
    app.plate.meshImport = savedImport;
    app.markPlateInputChanged();
    for (const auto& body : savedBodies) app.resolveGeometryBinding(body.id);
    app.resolveGeometryBinding("");
    app.refreshSourceBodyGeometry();
    // Nothing above carries or clears, so this replaces importPlateMesh's legacy notice whole.
    app.plate.geometryImportNotice =
        "Legacy component indices explicitly accepted for migration. Save this project to embed its geometry.";
  }
  error.clear();
  return true;
}

}  // namespace cryostudio
