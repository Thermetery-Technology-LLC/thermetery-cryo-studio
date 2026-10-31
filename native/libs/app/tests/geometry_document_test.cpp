#include <algorithm>
#include <limits>
#include <memory>
#include <nlohmann/json.hpp>
#include "cryo/app/app_state.hpp"
#include "cryo/plate/design_lower.hpp"
#include "design_file.hpp"
#include "golden.hpp"

using namespace cryo;
using namespace cryo::app;
using cryo::testing::check;

namespace {
TriangleMesh tetra(float x) {
  TriangleMesh mesh;
  const std::array<std::array<float, 3>, 4> vertices{{{x,0,0},{x+1,0,0},{x,1,0},{x,0,1}}};
  const int faces[4][3]{{0,2,1},{0,1,3},{0,3,2},{1,2,3}};
  for (auto& face : faces) for (int vertex : face)
    mesh.positions.insert(mesh.positions.end(), vertices[vertex].begin(), vertices[vertex].end());
  return mesh;
}
TriangleMesh join(const TriangleMesh& a, const TriangleMesh& b) {
  TriangleMesh mesh = a;
  mesh.positions.insert(mesh.positions.end(), b.positions.begin(), b.positions.end());
  return mesh;
}
TriangleMesh reorder(TriangleMesh mesh) {
  std::rotate(mesh.positions.begin(), mesh.positions.begin() + 9, mesh.positions.end());
  return mesh;
}
void run() {
  const auto a = tetra(0), b = tetra(3), c = tetra(6);
  const auto assembly = join(join(a,b),c);
  AppState state;
  state.importPlateMesh(std::shared_ptr<const TriangleMesh>(new TriangleMesh(assembly)), "original.stl");
  state.plate.geometryComponentNames = {"Plate", "Chip", "Fixture"};
  auto settings = state.plate.meshImport;
  settings.center = true;
  settings.hiddenBodies = {2};
  state.setMeshImport(settings);
  SourceBodySpec body;
  body.id = "chip"; body.component = 1; body.power = 12;
  body.material = PlateMaterial{"silicon", 150};
  state.plate.sourceBodies = {body};
  state.refreshSourceBodyGeometry();
  const auto saved = state.serializeDesign();
  AppState restored;
  check(restored.loadDesign(saved).ok && restored.plate.rawImport && restored.plate.mesh,
      "project geometry reopens without an external STL");
  check(restored.plate.rawImport->positions == assembly.positions && restored.plate.mesh->positions == state.plate.mesh->positions &&
      restored.plate.sourceBodies[0].component == 1 && restored.plate.meshImport.hiddenBodies == std::vector<int>{2},
      "restored geometry, transform, component body and visibility agree with the saved project");
  check(restored.serializeDesign() == saved, "embedded project save/reopen/save is byte stable");
  DesignFile standalone;
  check(standalone.open(saved).ok, "embedded design opens in the standalone reader");
  const auto lower = cryo::plate::lowerDesign(standalone);
  check(lower.ok && lower.input.mesh.positions == restored.plate.mesh->positions &&
      lower.input.sourceBodies[0].component == 1 && lower.input.sourceBodyComponents[1].has_value(),
      "headless lowering restores embedded transforms, visibility and source components without an STL");
  check(!cryo::plate::lowerDesign(standalone, assembly).ok,
      "an unchecked raw mesh override cannot replace an embedded project's indexed geometry");
  auto sentinelDocument = nlohmann::ordered_json::parse(saved);
  sentinelDocument["plate"]["meshName"] = cryo::plate::kSampleMeshName;
  sentinelDocument["plate"]["geometry"]["sourceName"] = cryo::plate::kSampleMeshName;
  DesignFile namedLikeSample;
  check(namedLikeSample.open(sentinelDocument.dump()).ok, "embedded geometry may carry a sample-like source name");
  const auto namedLower = cryo::plate::lowerDesign(namedLikeSample);
  check(namedLower.ok && namedLower.input.mesh.positions == restored.plate.mesh->positions &&
      namedLower.input.sourceBodyComponents[1].has_value(),
      "an embedded project's source name cannot substitute sample geometry or skip component resolution");
  const auto reordered = join(join(reorder(c),reorder(a)),reorder(b));
  restored.importPlateMesh(std::shared_ptr<const TriangleMesh>(new TriangleMesh(reordered)), "renamed-revision.stl");
  check(restored.plate.sourceBodies[0].component == 2 && restored.plate.meshImport.hiddenBodies == std::vector<int>{0} &&
      restored.plate.geometryComponentNames == std::vector<std::string>{"Fixture", "Plate", "Chip"} &&
      restored.plate.sourceBodies[0].material->k == 150 && !restored.hasUnresolvedGeometryBindings(),
      "filename, body order and triangle order changes retain exact geometry associations");
  check(restored.plate.meshImport.center && restored.plateInput().has_value(),
      "a confidently matched revision retains transforms and remains runnable");

  restored.importPlateMesh(std::shared_ptr<const TriangleMesh>(new TriangleMesh(join(a,tetra(3.25f)))), "renamed-revision.stl");
  check(!restored.plate.sourceBodies[0].component && restored.hasUnresolvedGeometryBindings() && !restored.plateInput(),
      "changed source geometry and missing hidden geometry require explicit review, even with the same filename");
  AppState review;
  check(review.loadDesign(restored.serializeDesign()).ok && review.hasUnresolvedGeometryBindings() && !review.plateInput(),
      "unresolved revision state persists through save/reopen");
  DesignFile unsafe;
  check(unsafe.open(restored.serializeDesign()).ok && !cryo::plate::lowerDesign(unsafe).ok,
      "headless lowering refuses unresolved revisions instead of silently using analytic bodies");
  AppState renamedReview;
  check(renamedReview.loadDesign(restored.serializeDesign()).ok, "pending review fixture opens for identity edits");
  renamedReview.resolveGeometryBinding("");
  renamedReview.plate.sourceBodies[0].id = "renamed-chip";
  renamedReview.carryGeometryBindingReview("chip", "renamed-chip");
  check(renamedReview.hasUnresolvedGeometryBindings() && !renamedReview.plateInput() &&
      renamedReview.plate.geometryUnresolvedBindings[0].bodyId == "renamed-chip",
      "renaming an unresolved source body cannot release its geometry review");
  auto copy = renamedReview.plate.sourceBodies[0];
  copy.id = "chip copy";
  renamedReview.plate.sourceBodies.push_back(copy);
  renamedReview.carryGeometryBindingReview("renamed-chip", "chip copy");
  renamedReview.resolveGeometryBinding("renamed-chip");
  check(renamedReview.hasUnresolvedGeometryBindings() && !renamedReview.plateInput(),
      "a copied unresolved source body needs its own explicit mapping decision");
  renamedReview.plate.sourceBodies.pop_back();
  check(!renamedReview.hasUnresolvedGeometryBindings(), "removing an unresolved body releases only its own blocking review");
  review.plate.sourceBodies[0].component = 1;
  review.resolveGeometryBinding("chip");
  check(review.hasUnresolvedGeometryBindings(), "body remap does not implicitly accept uncertain visibility");
  review.resolveGeometryBinding("");
  review.refreshSourceBodyGeometry();
  check(!review.hasUnresolvedGeometryBindings() && review.plateInput().has_value(),
      "explicit source mapping and visibility acceptance release the solve guard");

  auto document = nlohmann::ordered_json::parse(saved);
  document["futureRoot"] = {{"keep", true}};
  document["plate"]["futurePlate"] = "preserved";
  document["plate"]["geometry"]["futureGeometry"] = {{"keep", 42}};
  AppState extensions;
  check(extensions.loadDesign(document.dump()).ok, "project extensions load");
  extensions.plate.hCoolant = 1234;
  auto roundtrip = nlohmann::ordered_json::parse(extensions.serializeDesign());
  check(roundtrip["futureRoot"]["keep"] == true && roundtrip["plate"]["futurePlate"] == "preserved" &&
      roundtrip["plate"]["geometry"]["futureGeometry"]["keep"] == 42,
      "root, plate and embedded geometry unknown fields survive known edits");
  document["plate"].erase("geometry");
  AppState legacy;
  check(legacy.loadDesign(document.dump()).ok && !legacy.plate.mesh && legacy.plate.expectedMeshName == "original.stl",
      "legacy v5 designs still load and request their source mesh");
  AppState legacyResaved;
  check(legacyResaved.loadDesign(legacy.serializeDesign()).ok && !legacyResaved.plate.mesh &&
      legacyResaved.plate.expectedMeshName == "original.stl",
      "saving a legacy project before importing its missing geometry preserves the source filename hint");
  legacy.importPlateMesh(std::shared_ptr<const TriangleMesh>(new TriangleMesh(assembly)), "original.stl");
  check(legacy.hasUnresolvedGeometryBindings() && !legacy.plateInput(),
      "a filename alone cannot certify legacy body indices");
  auto legacySaved = nlohmann::ordered_json::parse(legacy.serializeDesign());
  check(legacySaved["futureRoot"]["keep"] == true && legacySaved["plate"]["futurePlate"] == "preserved",
      "legacy unknown fields survive import and save");

  for (const auto& positions : {nlohmann::ordered_json::array({0,0}),
      nlohmann::ordered_json::array({0,0,0,1,0,0,0,"bad",0}),
      nlohmann::ordered_json::array({0,0,0,1,0,0,0,1,1e100})}) {
    auto malformed = nlohmann::ordered_json::parse(saved);
    malformed["plate"]["geometry"]["positions"] = positions;
    const auto before = extensions.plate.mesh;
    check(!extensions.loadDesign(malformed.dump()).ok && extensions.plate.mesh == before,
        "malformed embedded coordinates reject atomically without replacing current geometry");
  }
  std::string error;
  TriangleMesh invalid = a;
  invalid.positions[0] = std::numeric_limits<float>::infinity();
  check(!validProjectMesh(invalid,error), "non-finite imported meshes are rejected");
  invalid.positions.assign((kMaxGeometryTriangles + 1) * 9, 0);
  check(!validProjectMesh(invalid,error), "oversized geometry is rejected before deriving components");
  check(geometryFingerprint(a) == geometryFingerprint(reorder(a)), "fingerprint is independent of triangle ordering");

  AppState history;
  history.importPlateMesh(std::shared_ptr<const TriangleMesh>(new TriangleMesh(assembly)), "history.stl");
  const auto originalMesh = history.plate.rawImport;
  const double originalPower = history.plate.load.sources[0].power;
  history.plate.sourceBodies = {body};
  history.refreshSourceBodyGeometry();
  history.beginPlateEdit();
  history.plate.load.sources[0].power = 99;
  history.markPlateInputChanged();
  history.beginPlateEdit();  // repeated active-widget frames stay one transaction
  history.plate.sourceBodies[0].power = 33;
  history.plate.interfaces = {InterfaceSpec{"chip", "plate", 20}};
  history.plate.ihsBlock = IhsBlockSpec{0,0,.01,.01,1};
  history.markPlateInputChanged();
  check(history.commitPlateEdit() && history.canUndoPlateEdit(), "a grouped authored gesture creates one undo step");
  history.plate.result = std::shared_ptr<const PlateSimResult>(new PlateSimResult());
  const auto beforeUndoRevision = history.plateInputRevision;
  check(history.undoPlateEdit() && history.plate.load.sources[0].power == originalPower &&
      history.plate.sourceBodies[0].power == 12 && history.plate.interfaces.empty() && !history.plate.ihsBlock &&
      history.plate.rawImport == originalMesh && !history.plate.result && history.plateInputRevision > beforeUndoRevision,
      "undo restores loads, bodies, interfaces and IHS without reviving a stale solver result");
  check(!history.canUndoPlateEdit() && history.canRedoPlateEdit() && history.redoPlateEdit() &&
      history.plate.sourceBodies[0].power == 33 && history.plate.interfaces.size() == 1 && history.plate.ihsBlock,
      "one redo restores the entire grouped gesture");
  history.beginPlateEdit();
  check(!history.commitPlateEdit(), "an unchanged frame creates no history entry");
  history.beginPlateEdit();
  history.importPlateMesh(std::shared_ptr<const TriangleMesh>(new TriangleMesh(join(a,tetra(3.25f)))), "history-revision.stl");
  check(history.commitPlateEdit() && history.hasUnresolvedGeometryBindings(), "geometry revision is an undoable edit");
  check(history.undoPlateEdit() && history.plate.rawImport == originalMesh &&
      history.plate.sourceBodies[0].component == 1 && !history.hasUnresolvedGeometryBindings(),
      "undo restores geometry identity and resolved associations together");
  history.beginPlateEdit();
  history.plate.geometryComponentNames[0] = "Renamed plate";
  history.cancelPlateEdit();
  check(history.plate.geometryComponentNames[0] != "Renamed plate", "cancel restores an uncommitted edit");
  history.beginPlateEdit();
  history.plate.load.sources[0].power = 88;
  history.markPlateInputChanged();
  check(history.commitPlateEdit() && !history.canRedoPlateEdit(), "a new edit discards the obsolete redo branch");
  check(history.loadDesign(saved).ok && !history.canUndoPlateEdit() && !history.canRedoPlateEdit(),
      "opening a document clears undo and redo from the previous project");

  AppState direct;
  const auto sample = std::shared_ptr<const TriangleMesh>(new TriangleMesh(a));
  direct.setPlateMesh(sample, "direct sample");
  direct.beginPlateEdit();
  direct.importPlateMesh(std::shared_ptr<const TriangleMesh>(new TriangleMesh(assembly)), "imported.stl");
  check(direct.commitPlateEdit() && direct.undoPlateEdit() && !direct.plate.rawImport &&
      direct.plate.mesh == sample && direct.plate.bodies.empty(),
      "undoing an import restores direct sample geometry without inventing an import pipeline");
  check(direct.redoPlateEdit() && direct.plate.rawImport && direct.plate.bodies.size() == 3,
      "redoing a sample-to-import transition rebuilds the component pipeline");

  AppState idle;
  idle.setPlateMesh(sample, "sample history fast path");
  idle.beginPlateEdit();
  check(!idle.commitPlateEdit(), "initial idle transaction is unchanged");
  const auto idleStart = idle.plateEditHistoryStats();
  for (int frame = 0; frame < 250; ++frame) {
    idle.beginPlateEdit();
    check(!idle.commitPlateEdit() && !idle.canUndoPlateEdit(), "idle frames never create undo steps");
  }
  idle.beginPlateEdit();
  for (int cameraFrame = 0; cameraFrame < 100; ++cameraFrame) idle.beginPlateEdit();
  check(!idle.commitPlateEdit(), "camera-only gestures leave authored state unchanged");
  const auto idleEnd = idle.plateEditHistoryStats();
  check(idleEnd.captures == idleStart.captures && idleEnd.jsonComparisons == idleStart.jsonComparisons,
      "idle frames and camera-only gestures reuse a snapshot without copying authoring data or constructing JSON");
  idle.beginPlateEdit();
  idle.plate.load.sources[0].power += 1;
  idle.markPlateInputChanged();
  check(idle.commitPlateEdit() && idle.undoPlateEdit() && idle.plate.load.sources[0].power == originalPower,
      "the reused snapshot still captures the state before the first real edit");
  idle.plate.hCoolant = 1234;
  idle.markPlateInputChanged();  // a committed external transition before the next gesture
  idle.beginPlateEdit();
  idle.plate.hCoolant = 4321;
  idle.markPlateInputChanged();
  check(idle.commitPlateEdit() && idle.undoPlateEdit() && idle.plate.hCoolant == 1234,
      "begin refreshes a stale cached snapshot before capturing a new gesture");
  const auto metadataRevision = history.plateInputRevision;
  history.beginPlateEdit();
  history.plate.geometryComponentNames[0] = "Metadata-only rename";
  check(history.commitPlateEdit() && history.plateInputRevision == metadataRevision && history.undoPlateEdit() &&
      history.plate.geometryComponentNames[0] != "Metadata-only rename",
      "metadata-only names remain undoable without advancing solver input revisions");
}
}  // namespace
int main() {
  try { run(); } catch (const std::exception& e) { cryo::testing::fail("geometry document test threw", e.what()); }
  return cryo::testing::exitCode();
}
