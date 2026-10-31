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
  check(app.loadDesign(valid.dump()).ok && cryostudio::importStlIntoApp(app, source, error, true) &&
      !app.hasUnresolvedGeometryBindings() && app.plate.sourceBodies[0].component == 1,
      "an explicitly accepted, valid legacy migration restores the saved mapping");
}
}
int main() {
  try { run(); } catch (const std::exception& error) { cryo::testing::fail("plate import test threw", error.what()); }
  return cryo::testing::exitCode();
}
