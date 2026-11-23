#include "plate_import.hpp"
#include "cryo/app/app_state.hpp"
#include "golden.hpp"
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace {
const std::string kMigrationNotice =
    "Legacy component indices explicitly accepted for migration. Save this project to embed its geometry.";
const std::string kPortSentence =
    "The load face changed, so the inlet and outlet ports were cleared; place them again.";

bool samePort(const std::optional<cryo::PortRegion>& a, const std::optional<cryo::PortRegion>& b) {
  if (a.has_value() != b.has_value()) return false;
  if (!a.has_value()) return true;
  if (a->index() != b->index()) return false;
  if (const auto* box = std::get_if<cryo::PortBox>(&*a)) {
    const auto& other = std::get<cryo::PortBox>(*b);
    return box->min == other.min && box->max == other.max;
  }
  const auto& sphere = std::get<cryo::PortSphere>(*a);
  const auto& other = std::get<cryo::PortSphere>(*b);
  return sphere.center == other.center && sphere.radius == other.radius;
}

bool sameLoads(const std::vector<cryo::HeatSourceRect>& a, const std::vector<cryo::HeatSourceRect>& b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i)
    if (a[i].x != b[i].x || a[i].y != b[i].y || a[i].w != b[i].w || a[i].d != b[i].d ||
        a[i].power != b[i].power || a[i].face != b[i].face) return false;
  return true;
}

// The keys on which two plate sections differ, for a failure message.
std::string plateSectionDiff(const nlohmann::json& a, const nlohmann::json& b) {
  std::string keys;
  for (auto it = a.begin(); it != a.end(); ++it)
    if (!b.contains(it.key()) || b[it.key()] != it.value()) keys += " " + it.key();
  for (auto it = b.begin(); it != b.end(); ++it)
    if (!a.contains(it.key())) keys += " " + it.key() + "(absent)";
  return keys.empty() ? std::string(" none") : keys;
}

// E18 2B.2b ([F] ruling 20 as amended 2026-11-23, follow-up E18-FU2). The legacy-bindings
// migration restores the design's saved import settings (load face, centre, hidden list), the
// settings its ports and side-face loads were authored against, the way loadDesign adopts them. So
// the ports and loads come back bit for bit: not carried by the hidden-list change (the fixture's
// die hangs 2 mm below the plate, so hiding it moves the plate's bbox minimum) and not cleared by a
// load-face change on the way (a renamed STL would otherwise land with the -y fresh-import default
// before the saved face returns). Nothing is cleared, so the notice is the migration notice alone.
// The standing test: the plate section after the migration equals the plate section loadDesign
// gives for the same design with its geometry embedded.
struct MigrationCase {
  const char* label;
  const char* meshName;
  cryo::app::LoadFace face;
  bool center;
  std::vector<int> hidden;
  bool dieBound;  // source body "chip" bound to component 1, the die
};

void migrationRestoresSavedSettings(const MigrationCase& c, const std::string& source,
                                    const nlohmann::json& embeddedGeometry) {
  using cryo::testing::check;
  const std::string label = std::string("migration (") + c.label + "): ";
  cryo::app::AppState seed;
  seed.plate.meshName = c.meshName;
  seed.plate.meshImport.loadFace = c.face;
  seed.plate.meshImport.center = c.center;
  seed.plate.meshImport.hiddenBodies = c.hidden;
  if (c.dieBound) {
    cryo::SourceBodySpec body;
    body.id = "chip"; body.component = 1; body.power = 10;
    seed.plate.sourceBodies = {body};
  }
  seed.plate.channels.inlet = cryo::PortRegion{cryo::PortBox{{0.002, 0.002, 0.001}, {0.006, 0.006, 0.004}}};
  seed.plate.channels.outlet = cryo::PortRegion{cryo::PortSphere{{0.05, 0.05, 0.003}, 0.002}};
  cryo::HeatSourceRect side;
  side.x = 0.01; side.y = 0.002; side.w = 0.01; side.d = 0.004; side.power = 5;
  side.face = cryo::LoadFaceDir::PosX;
  seed.plate.load.sources = {side};
  const std::string legacy = seed.serializeDesign();

  cryo::app::AppState app;
  check(app.loadDesign(legacy).ok && !app.plate.rawImport && !app.plate.mesh &&
        app.plate.channels.inlet.has_value() && app.plate.channels.outlet.has_value(),
        label + "the legacy design opens with its ports and no geometry");
  const auto inlet = app.plate.channels.inlet;
  const auto outlet = app.plate.channels.outlet;
  const auto sources = app.plate.load.sources;
  const auto revision = app.plateInputRevision;
  std::string error;
  check(cryostudio::importStlIntoApp(app, source, error, true) && app.plate.rawImport && app.plate.mesh,
        label + "the explicit migration imports the STL", error);
  check(app.plate.meshImport.loadFace == c.face && app.plate.meshImport.center == c.center &&
        app.plate.meshImport.hiddenBodies == c.hidden && !app.hasUnresolvedGeometryBindings() &&
        (!c.dieBound || app.plate.sourceBodies.at(0).component == 1),
        label + "the saved import settings and component mapping are restored");
  check(samePort(app.plate.channels.inlet, inlet) && samePort(app.plate.channels.outlet, outlet),
        label + "both saved ports are kept bit for bit, neither carried nor cleared");
  check(sameLoads(app.plate.load.sources, sources),
        label + "the saved side-face load is kept bit for bit, not carried");
  check(app.plate.geometryImportNotice == kMigrationNotice,
        label + "the notice is the migration notice alone, with no port-clear sentence",
        app.plate.geometryImportNotice);
  check(app.plateInputRevision > revision, label + "plateInputRevision advanced");

  // Reference: the same design with its geometry embedded (the block a fresh import of the same STL
  // writes; it holds the raw import, so it does not depend on the import settings), opened by
  // loadDesign. Its meshName is the embedded source name, the STL's file name, as the migration's.
  auto embedded = nlohmann::ordered_json::parse(legacy);
  embedded["plate"]["geometry"] = nlohmann::ordered_json::parse(embeddedGeometry.dump());
  cryo::app::AppState reference;
  check(reference.loadDesign(embedded.dump()).ok && reference.plate.rawImport &&
        !reference.hasUnresolvedGeometryBindings(),
        label + "the embedded-geometry reference opens");
  const auto migrated = nlohmann::json::parse(app.serializeDesign())["plate"];
  const auto expected = nlohmann::json::parse(reference.serializeDesign())["plate"];
  check(migrated == expected,
        label + "the plate section equals loadDesign of the same design with its geometry embedded",
        "differing keys:" + plateSectionDiff(migrated, expected));
  check(app.plate.meshBounds == reference.plate.meshBounds && app.plate.bodies.size() == reference.plate.bodies.size() &&
        app.plate.meshTriangles == reference.plate.meshTriangles,
        label + "the derived plate mesh matches the reference");
}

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
  check(app.loadDesign(valid.dump()).ok && cryostudio::importStlIntoApp(app, source, error, true) &&
      !app.hasUnresolvedGeometryBindings() && app.plate.sourceBodies[0].component == 1,
      "an explicitly accepted, valid legacy migration restores the saved mapping");

  // Ruling 19 is unchanged after a migration: an interactive load-face change on the live import
  // still clears both ports, with the port sentence after the migration notice.
  check(app.plate.channels.inlet && app.plate.channels.outlet, "the migrated design keeps both ports");
  cryo::app::MeshImportSettings turned = app.plate.meshImport;
  turned.loadFace = cryo::app::LoadFace::PosX;
  app.setMeshImport(turned);
  check(!app.plate.channels.inlet && !app.plate.channels.outlet &&
      app.plate.geometryImportNotice == kMigrationNotice + " " + kPortSentence,
      "an interactive load-face change after a migration still clears both ports with its notice",
      app.plate.geometryImportNotice);

  // A fresh import (no saved bindings to migrate) still gets the -y call-site default.
  cryo::app::AppState fresh;
  check(cryostudio::importStlIntoApp(fresh, source, error) &&
      fresh.plate.meshImport.loadFace == cryo::app::LoadFace::NegY,
      "a fresh import still lands with the -y load face", error);
  const auto embeddedGeometry = nlohmann::json::parse(fresh.serializeDesign())["plate"]["geometry"];

  // Without migration consent a renamed STL takes the fresh-import path as before: the -y default
  // is a load-face change on a live import, so the saved ports are cleared with the port sentence.
  auto renamed = nlohmann::ordered_json::parse(valid.dump());
  renamed["plate"]["meshName"] = "previous-export.stl";
  cryo::app::AppState declined;
  check(declined.loadDesign(renamed.dump()).ok && cryostudio::importStlIntoApp(declined, source, error, false) &&
      declined.plate.meshImport.loadFace == cryo::app::LoadFace::NegY &&
      !declined.plate.channels.inlet && !declined.plate.channels.outlet &&
      declined.plate.geometryImportNotice.find(kPortSentence) != std::string::npos &&
      declined.hasUnresolvedGeometryBindings(),
      "without consent a renamed STL is a fresh import: -y default, ports cleared, binding left for review",
      declined.plate.geometryImportNotice);

  using F = cryo::app::LoadFace;
  const char* same = "plate-e14-component-assembly.stl";
  const char* other = "previous-export.stl";
  const MigrationCase cases[] = {
      {"same STL name, die hidden, saved -z", same, F::NegZ, false, {1}, false},
      {"renamed STL, cpu-evap-import shape: saved -y, centred, die hidden", other, F::NegY, true, {1}, false},
      {"same STL name, die bound as a source body", same, F::NegZ, false, {}, true},
      {"renamed STL, die bound as a source body, saved +z", other, F::PosZ, false, {}, true},
      {"renamed STL, die hidden and bound, saved -y", other, F::NegY, false, {1}, true},
  };
  for (const auto& c : cases) migrationRestoresSavedSettings(c, source, embeddedGeometry);
}
}
int main() {
  try { run(); } catch (const std::exception& error) { cryo::testing::fail("plate import test threw", error.what()); }
  return cryo::testing::exitCode();
}
