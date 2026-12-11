#include "plate_import.hpp"
#include "cryo/app/app_state.hpp"
#include "golden.hpp"
#include <nlohmann/json.hpp>
#include <array>
#include <bit>
#include <cstdint>
#include <filesystem>
#include <fstream>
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

// 1D test 5. A binary STL written byte by byte (little endian from the bit pattern, so the bytes do
// not depend on the host), in binary mode, whose 80-byte header starts with "solid" the way some
// CAD exporters write it. Coordinates are authored in millimetres.
struct Box { std::array<float, 3> lo, hi; };

void putU32(std::string& out, std::uint32_t v) {
  for (int i = 0; i < 4; ++i) out.push_back(static_cast<char>(static_cast<unsigned char>((v >> (8 * i)) & 0xFFu)));
}
void putF32(std::string& out, float f) { putU32(out, std::bit_cast<std::uint32_t>(f)); }

void putBox(std::string& out, const Box& b) {
  auto corner = [&](int i) { return std::array<float, 3>{(i & 1) ? b.hi[0] : b.lo[0], (i & 2) ? b.hi[1] : b.lo[1], (i & 4) ? b.hi[2] : b.lo[2]}; };
  // Six faces as corner-index quads (z-min, z-max, y-min, y-max, x-min, x-max), wound
  // counter-clockwise seen from outside so every face normal points out of the box, as real
  // exporters write it; two triangles each (12 per box). The stored normal is zero.
  static const int quads[6][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
  for (const auto& q : quads)
    for (const auto& tri : {std::array<int, 3>{q[0], q[1], q[2]}, std::array<int, 3>{q[0], q[2], q[3]}}) {
      for (int i = 0; i < 3; ++i) putF32(out, 0.0f);
      for (int v : tri) for (float c : corner(v)) putF32(out, c);
      out.push_back('\0'); out.push_back('\0');
    }
}

std::string solidHeaderStl(const std::vector<Box>& boxes) {
  std::string out("solid", 5);
  out.append(75, ' ');
  putU32(out, static_cast<std::uint32_t>(12 * boxes.size()));
  for (const auto& b : boxes) putBox(out, b);
  return out;
}

// Writes the file under the test's own working directory (one per worktree under ctest), removes it
// afterwards whether or not the case passed.
struct TempStl {
  std::filesystem::path path;
  explicit TempStl(const std::string& bytes, const char* name) : path(std::filesystem::current_path() / name) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  }
  ~TempStl() { std::error_code ec; std::filesystem::remove(path, ec); }
};

void solidHeaderAndBodies() {
  using cryo::testing::check;
  const Box big{{0, 0, 0}, {60, 20, 8}};
  {
    const Box small{{24, 5, 9}, {36, 15, 10}};  // clear of the big box: 1 mm gap above its top face
    const auto bytes = solidHeaderStl({big, small});
    check(bytes.size() == 84 + 50 * 24 && bytes.size() == 1284, "1D test 5: the file has the 84 + 50 n byte layout");
    TempStl file(bytes, "plate_import_test_1d5_disjoint.stl");
    cryo::app::AppState app;
    std::string error;
    const bool ok = cryostudio::importStlIntoApp(app, file.path.string(), error);
    check(ok, "1D test 5 case 1: a binary STL whose header starts with \"solid\" imports", error);
    if (ok) {
      check(app.plate.bodies.size() == 2 && app.plate.geometryComponentNames.size() == 2 &&
                app.plate.geometryComponentNames[0] == "Body 1" && app.plate.geometryComponentNames[1] == "Body 2",
            "1D test 5 case 1: two disjoint boxes become \"Body 1\" and \"Body 2\"",
            "bodies=" + std::to_string(app.plate.bodies.size()));
      check(app.plate.meshImport.loadFace == cryo::app::LoadFace::NegY, "1D test 5 case 1: a new import lands with load face -y");
      // NegY: (x, y, z) -> (x, -z, y); the union is 60 x 20 x 10 mm authored, so 60 x 10 x 20 mm after.
      check(app.plate.meshBounds.has_value(), "1D test 5 case 1: the import records its bounds");
      if (app.plate.meshBounds) {
        const auto& b = *app.plate.meshBounds;
        const double want[3] = {0.060, 0.010, 0.020};
        for (int a = 0; a < 3; ++a)
          check(cryo::testing::approxEqual(b[1][a] - b[0][a], want[a], 1e-6),
                "1D test 5 case 1: merged extent on axis " + std::to_string(a) + " matches the authored union after the -y turn",
                std::to_string(b[1][a] - b[0][a]) + " vs " + std::to_string(want[a]));
      }
    }
  }
  {
    const Box small{{60, 20, 8}, {72, 30, 9}};  // shares exactly one corner with the big box
    TempStl file(solidHeaderStl({big, small}), "plate_import_test_1d5_corner.stl");
    cryo::app::AppState app;
    std::string error;
    const bool ok = cryostudio::importStlIntoApp(app, file.path.string(), error);
    check(ok, "1D test 5 case 2: the corner-touching STL imports", error);
    check(ok && app.plate.bodies.size() == 1,
          "1D test 5 case 2: parts that touch at one exact corner merge into one body",
          "bodies=" + std::to_string(app.plate.bodies.size()));
    check(ok && app.plate.geometryComponentNames.size() == 1 && app.plate.geometryComponentNames[0] == "Body 1",
          "1D test 5 case 2: the merged body is named \"Body 1\"");
  }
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
  solidHeaderAndBodies();
}
}
int main() {
  try { run(); } catch (const std::exception& error) { cryo::testing::fail("plate import test threw", error.what()); }
  return cryo::testing::exitCode();
}
