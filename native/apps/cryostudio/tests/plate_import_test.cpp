#include "plate_import.hpp"
#include "cryo/app/app_state.hpp"
#include "golden.hpp"
#include <nlohmann/json.hpp>
#include <string>

namespace {
void run() {
  using cryo::testing::check;
  cryo::app::AppState seed;
  cryo::SourceBodySpec body;
  body.id = "chip"; body.component = 9999; body.power = 10;
  seed.plate.sourceBodies = {body};
  seed.plate.meshName = "plate-e14-component-assembly.stl";
  seed.plate.channels.inlet = cryo::PortBox{{0.002, 0.015, 0.002}, {0.006, 0.025, 0.006}};
  seed.plate.channels.outlet = cryo::PortBox{{0.050, 0.015, 0.002}, {0.054, 0.025, 0.006}};
  const auto design = seed.serializeDesign();
  const auto source = (cryo::testing::nativeFixturesRoot() / "plate-e14-component-assembly.stl").string();
  cryo::app::AppState app;
  check(app.loadDesign(design).ok, "legacy invalid binding fixture opens");
  app.beginPlateEdit();
  const auto before = app.serializeDesign();
  const auto revision = app.plateInputRevision;
  const auto expected = app.plate.expectedMeshName;
  std::string error;
  check(!cryostudio::importStlIntoApp(app, source, error, true) && !error.empty(),
      "explicit migration refuses a missing source component index");
  check(app.serializeDesign() == before && app.plateInputRevision == revision &&
      !app.plate.rawImport && !app.plate.mesh && app.plate.expectedMeshName == expected &&
      app.plate.sourceBodies[0].component == 9999 && !app.commitPlateEdit(),
      "failed migration leaves geometry, authored state, revisions, hints and pending history unchanged");

  auto hiddenInvalid = nlohmann::ordered_json::parse(design);
  hiddenInvalid["plate"].erase("sourceBodies");
  hiddenInvalid["plate"]["meshImport"]["hiddenBodies"] = {9999};
  check(app.loadDesign(hiddenInvalid.dump()).ok, "legacy missing hidden component fixture opens");
  const auto hiddenBefore = app.serializeDesign();
  check(!cryostudio::importStlIntoApp(app, source, error, true) && app.serializeDesign() == hiddenBefore &&
      !app.plate.rawImport, "invalid hidden-component migration also fails before changing current state");

  auto valid = nlohmann::ordered_json::parse(design);
  valid["plate"]["sourceBodies"][0]["component"] = 1;
  const std::string migrationNotice =
      "Legacy component indices explicitly accepted for migration. Save this project to embed its geometry.";
  check(app.loadDesign(valid.dump()).ok && cryostudio::importStlIntoApp(app, source, error, true) &&
      !app.hasUnresolvedGeometryBindings() && app.plate.sourceBodies[0].component == 1,
      "an explicitly accepted, valid legacy migration restores the saved mapping");
  check(app.plate.channels.inlet && app.plate.channels.outlet &&
      app.plate.geometryImportNotice == migrationNotice,
      "migration with the saved load face retains both ports and gives the migration notice alone",
      app.plate.geometryImportNotice);

  // A different STL name takes the fresh import path, which applies the -y load face first.
  // Explicit migration then restores the saved load face and mapping.
  valid["plate"]["meshName"] = "previous-export.stl";
  cryo::app::AppState renamed;
  check(renamed.loadDesign(valid.dump()).ok && renamed.plate.channels.inlet &&
      renamed.plate.channels.outlet, "legacy design with a renamed STL opens with its saved ports");
  check(cryostudio::importStlIntoApp(renamed, source, error, true) &&
      !renamed.hasUnresolvedGeometryBindings() && renamed.plate.sourceBodies[0].component == 1 &&
      renamed.plate.meshImport.loadFace == seed.plate.meshImport.loadFace &&
      !renamed.plate.channels.inlet && !renamed.plate.channels.outlet,
      "migration restores the mapping and saved load face and clears both ports", error);
  check(renamed.plate.geometryImportNotice == migrationNotice +
      " The load face changed, so the inlet and outlet ports were cleared; place them again.",
      "migration keeps the port-clear sentence after the migration notice",
      renamed.plate.geometryImportNotice);
}
}
int main() {
  try { run(); } catch (const std::exception& error) { cryo::testing::fail("plate import test threw", error.what()); }
  return cryo::testing::exitCode();
}
