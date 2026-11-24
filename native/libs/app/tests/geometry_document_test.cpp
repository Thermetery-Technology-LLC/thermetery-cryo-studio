#include <algorithm>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>
#include "cryo/app/app_state.hpp"
#include "cryo/plate/cold_plate_generator.hpp"
#include "cryo/plate/design_lower.hpp"
#include "cryo/plate/sample.hpp"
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
// ---- E18 2A.2 (spec 2A acceptance test 6): the plate.generator block ----------------------------

using ojson = nlohmann::ordered_json;

bool sameBytes(const std::vector<float>& a, const std::vector<float>& b) {
  return a.size() == b.size() && (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0);
}

long keyIndex(const ojson& object, const char* key) {
  long index = 0;
  for (auto it = object.begin(); it != object.end(); ++it, ++index)
    if (it.key() == key) return index;
  return -1;
}

std::vector<float> lowered(const std::string& text, std::string* error = nullptr) {
  DesignFile file;
  if (!file.open(text).ok) return {};
  const auto lower = cryo::plate::lowerDesign(file);
  if (error) *error = lower.error;
  return lower.ok ? lower.input.mesh.positions : std::vector<float>{};
}

// A generated plate as spec 2A's createColdPlate (step 2A.3) leaves it: the generated mesh
// through setPlateMesh, then the block and the derived port bands.
void seedGenerated(AppState& s, const cryo::plate::ColdPlateSpec& spec) {
  const auto generated = cryo::plate::generateColdPlate(spec);
  check(generated.ok(), "generator: the seeded spec generates");
  s.setPlateMesh(std::shared_ptr<const TriangleMesh>(new TriangleMesh(generated.mesh)), "Cold plate");
  s.plate.generator = ColdPlateGeneratorBlock{spec, {}};
  s.plate.channels.inlet = PortRegion{generated.inlet};
  s.plate.channels.outlet = PortRegion{generated.outlet};
}

void generatorCases(cryo::plate::ColdPlatePattern pattern, const std::string& name) {
  const auto spec = cryo::plate::defaultColdPlateSpec(pattern);
  AppState source;
  seedGenerated(source, spec);
  const std::vector<float> savedPositions = source.plate.mesh->positions;
  const std::string saved = source.serializeDesign();
  const ojson savedDocument = ojson::parse(saved);
  const ojson& plateSection = savedDocument["plate"];
  const long meshName = keyIndex(plateSection, "meshName"), meshImport = keyIndex(plateSection, "meshImport"),
             generator = keyIndex(plateSection, "generator"), geometry = keyIndex(plateSection, "geometry"),
             channels = keyIndex(plateSection, "channels");
  check(meshName >= 0 && meshName < meshImport && meshImport < generator && generator < geometry && geometry < channels,
        name + ": plate keys in the order meshName, meshImport, generator, geometry, channels");
  check(plateSection["generator"] == ojson(cryo::plate::writeColdPlateSpec(spec)),
        name + ": the saved block is writeColdPlateSpec(spec)");

  // Save and reopen: the parameters come back, the embedded plate is used and matches them.
  AppState reopened;
  check(reopened.loadDesign(saved).ok && reopened.plate.generator && reopened.plate.generator->spec == spec &&
        reopened.plate.generator->verbatim.empty() && !reopened.plate.generatorNotice,
        name + ": reopening restores the parameters with no notice");
  check(reopened.plate.mesh && sameBytes(reopened.plate.mesh->positions, savedPositions),
        name + ": the reopened mesh is byte-equal to the saved one");
  check(reopened.serializeDesign() == saved && !reopened.documentDirty(), name + ": save, reopen, save is byte stable");
  check(sameBytes(lowered(saved), savedPositions), name + ": lowering the saved design gives the saved mesh");

  // Erase plate.geometry (a web save drops it): the app and lowering both regenerate it.
  ojson bare = savedDocument;
  bare["plate"].erase("geometry");
  const std::string bareText = bare.dump();
  AppState regenerated;
  regenerated.setPlateMesh(std::shared_ptr<const TriangleMesh>(new TriangleMesh(tetra(0))), "session.stl");
  check(regenerated.loadDesign(bareText).ok, name + ": a block without geometry opens");
  check(regenerated.plate.mesh && !regenerated.plate.rawImport && sameBytes(regenerated.plate.mesh->positions, savedPositions),
        name + ": the app regenerates the saved mesh byte for byte, replacing the session's own mesh");
  check(regenerated.plate.meshName == std::optional<std::string>("Cold plate") && !regenerated.plate.expectedMeshName &&
        !regenerated.plate.generatorNotice && regenerated.plate.meshTriangles == source.plate.meshTriangles &&
        regenerated.plate.meshBounds == source.plate.meshBounds,
        name + ": the regenerated plate keeps its name and raises no notice");
  std::string error;
  check(sameBytes(lowered(bareText, &error), savedPositions), name + ": lowerDesign regenerates the saved mesh byte for byte " + error);
  const ojson resaved = ojson::parse(regenerated.serializeDesign());
  check(resaved["plate"].contains("geometry") && resaved["plate"]["generator"] == plateSection["generator"],
        name + ": saving the regenerated design embeds the plate again beside its block");

  // A block another build wrote (version 99, with a key this build does not know) is kept
  // verbatim and never rewritten; the embedded plate is used.
  ojson future = savedDocument;
  future["plate"]["generator"]["version"] = 99;
  future["plate"]["generator"]["futureKey"] = {{"nested", ojson::array({1, 2.5, "x"})}};
  const std::string futureBlock = future["plate"]["generator"].dump();
  AppState newer;
  check(newer.loadDesign(future.dump()).ok && newer.plate.generator && !newer.plate.generator->spec &&
        newer.plate.generator->verbatim == futureBlock && newer.plate.generatorNotice.has_value(),
        name + ": version 99 opens with no spec, its text verbatim and a notice");
  check(newer.plate.mesh && sameBytes(newer.plate.mesh->positions, savedPositions), name + ": version 99 keeps the embedded mesh");
  const std::string newerSaved = newer.serializeDesign();
  check(ojson::parse(newerSaved)["plate"]["generator"].dump() == futureBlock, name + ": the version-99 subtree is byte-equal after save");
  newer.plate.hCoolant = 4321;
  check(ojson::parse(newer.serializeDesign())["plate"]["generator"].dump() == futureBlock,
        name + ": the version-99 subtree is byte-equal after a save with another edit");
  AppState newerReopened;
  check(newerReopened.loadDesign(newerSaved).ok && newerReopened.serializeDesign() == newerSaved,
        name + ": a version-99 design is byte stable through save and reopen");
  ojson futureBare = future;
  futureBare["plate"].erase("geometry");
  AppState newerBare;
  newerBare.setPlateMesh(std::shared_ptr<const TriangleMesh>(new TriangleMesh(tetra(0))), "session.stl");
  check(newerBare.loadDesign(futureBare.dump()).ok && !newerBare.plate.mesh && newerBare.plate.generatorNotice &&
        newerBare.plate.generator && newerBare.plate.generator->verbatim == futureBlock,
        name + ": version 99 without geometry opens with no plate (never the session's mesh) and a notice");
  check(ojson::parse(newerBare.serializeDesign())["plate"]["generator"].dump() == futureBlock,
        name + ": version 99 without geometry is still written back verbatim");
  check(lowered(futureBare.dump(), &error).empty() && error.find("version 99") != std::string::npos,
        name + ": lowering refuses version 99 without geometry, naming the version");

  // A version-1 block keeps a key it does not model through an edit to a modeled field.
  ojson extended = savedDocument;
  extended["plate"]["generator"]["futureKey"] = "kept";
  AppState extendedState;
  check(extendedState.loadDesign(extended.dump()).ok && extendedState.plate.generator->spec == spec,
        name + ": a version-1 block with an unknown key reads");
  extendedState.plate.generator->spec->portDiameter = 6e-3;
  const ojson extendedSaved = ojson::parse(extendedState.serializeDesign());
  check(extendedSaved["plate"]["generator"]["futureKey"] == "kept" && extendedSaved["plate"]["generator"]["portDiameter"] == 6e-3 &&
        keyIndex(extendedSaved["plate"]["generator"], "futureKey") == keyIndex(extended["plate"]["generator"], "futureKey"),
        name + ": the unknown key survives an edit in place");

  // Embedded geometry wins over parameters that no longer match it, with a Regenerate notice.
  ojson mismatch = savedDocument;
  mismatch["plate"]["generator"]["coverThickness"] = 4e-3;
  AppState mismatched;
  check(mismatched.loadDesign(mismatch.dump()).ok && sameBytes(mismatched.plate.mesh->positions, savedPositions) &&
        mismatched.plate.generator->spec->coverThickness == 4e-3 && mismatched.plate.generatorNotice &&
        mismatched.plate.generatorNotice->find("Regenerate") != std::string::npos,
        name + ": a mismatched embedded plate is used and the notice offers Regenerate");

  // Parameters that cannot be generated, with no geometry: no plate, a notice, a lowering refusal.
  ojson invalid = bare;
  invalid["plate"]["generator"]["finThickness"] = 0;
  AppState invalidState;
  invalidState.setPlateMesh(std::shared_ptr<const TriangleMesh>(new TriangleMesh(tetra(0))), "session.stl");
  check(invalidState.loadDesign(invalid.dump()).ok && !invalidState.plate.mesh && invalidState.plate.generator->spec &&
        invalidState.plate.generatorNotice, name + ": invalid parameters without geometry open with no plate and a notice");
  check(lowered(invalid.dump(), &error).empty() && error.find("cannot be generated") != std::string::npos,
        name + ": lowering refuses invalid parameters without geometry");

  // A design without the block clears the session's generator (load-authoritative).
  ojson legacy = savedDocument;
  legacy["plate"].erase("generator");
  check(reopened.loadDesign(legacy.dump()).ok && !reopened.plate.generator && !reopened.plate.generatorNotice &&
        reopened.serializeDesign().find("\"generator\"") == std::string::npos,
        name + ": a design without the block clears it and saves without it");
}

void generatorParallelFirstPass() {
  // A Parallel block that carries firstPass (hand-authored) keeps it: the writer never emits it
  // for Parallel and the parser ignores it there, so an unedited save must not drop it.
  AppState source;
  seedGenerated(source, cryo::plate::defaultColdPlateSpec(cryo::plate::ColdPlatePattern::Parallel));
  ojson document = ojson::parse(source.serializeDesign());
  document["plate"]["generator"]["firstPass"] = "yMax";
  AppState state;
  check(state.loadDesign(document.dump()).ok && !state.plate.generatorNotice, "parallel firstPass: opens with no notice");
  const std::string once = state.serializeDesign();
  check(ojson::parse(once)["plate"]["generator"]["firstPass"] == "yMax", "parallel firstPass: an unedited save keeps it");
  AppState again;
  check(again.loadDesign(once).ok && again.serializeDesign() == once, "parallel firstPass: byte stable through reopen");
}

void generatorReplacedBlock() {
  // Unknown keys survive an edit to the same block, never into a block that replaced it: a
  // document block that cannot be read as version 1, or a serpentine one, replaced by a fresh
  // Parallel block saves exactly writeColdPlateSpec(par).
  const auto par = cryo::plate::defaultColdPlateSpec(cryo::plate::ColdPlatePattern::Parallel);
  const ojson parBlock = ojson(cryo::plate::writeColdPlateSpec(par));
  const auto replaced = [&](const std::string& text) {
    AppState state;
    check(state.loadDesign(text).ok && state.plate.generator, "replaced block: the design opens with its block");
    seedGenerated(state, par);
    return ojson::parse(state.serializeDesign())["plate"]["generator"];
  };
  AppState serp;
  seedGenerated(serp, cryo::plate::defaultColdPlateSpec(cryo::plate::ColdPlatePattern::Serpentine));
  ojson serpDocument = ojson::parse(serp.serializeDesign());
  serpDocument["plate"]["generator"]["firstPass"] = "yMax";
  check(replaced(serpDocument.dump()).dump() == parBlock.dump(),
        "replaced block: a serpentine replaced by Parallel drops its firstPass");
  ojson future = serpDocument;
  future["plate"]["generator"]["version"] = 99;
  future["plate"]["generator"]["futureKey"] = "v99-only";
  check(replaced(future.dump()).dump() == parBlock.dump(),
        "replaced block: a version-99 block replaced by Parallel carries none of its keys");
  ojson notObject = serpDocument;
  notObject["plate"]["generator"] = nullptr;
  check(replaced(notObject.dump()).dump() == parBlock.dump(),
        "replaced block: a null block replaced by Parallel is written whole");

  // A Parallel-to-Parallel edit still keeps a hand-authored firstPass and an unknown key.
  AppState parState;
  seedGenerated(parState, par);
  ojson parDocument = ojson::parse(parState.serializeDesign());
  parDocument["plate"]["generator"]["firstPass"] = "yMax";
  parDocument["plate"]["generator"]["futureKey"] = "kept";
  AppState edited;
  check(edited.loadDesign(parDocument.dump()).ok, "replaced block: the Parallel design opens");
  edited.plate.generator->spec->channelWidth = par.channelWidth * 0.9;
  const ojson editedBlock = ojson::parse(edited.serializeDesign())["plate"]["generator"];
  check(editedBlock["firstPass"] == "yMax" && editedBlock["futureKey"] == "kept" &&
        editedBlock["channelWidth"] == par.channelWidth * 0.9,
        "replaced block: a Parallel edit keeps its firstPass and unknown key");
}

void generatorSampleSentinel() {
  // A hand-edited design naming the sample sentinel with a block and no geometry: lowering takes
  // the sample branch first (spec 2A), and the app follows the same precedence. E18 [F] ruling 35
  // (2A.4): one rule for every path. The sample is the plate, a mesh left from the session is never
  // kept, the block is kept and written back on save, and the notice says the sample is used.
  AppState source;
  seedGenerated(source, cryo::plate::defaultColdPlateSpec(cryo::plate::ColdPlatePattern::Parallel));
  ojson document = ojson::parse(source.serializeDesign());
  document["plate"].erase("geometry");
  document["plate"]["meshName"] = cryo::plate::kSampleMeshName;
  const std::vector<float> sample = cryo::plate::generateSamplePlate().positions;
  const auto sentinelCase = [&](AppState& state, const std::string& what) {
    check(state.loadDesign(document.dump()).ok && state.plate.generator && state.plate.generator->spec,
          "sample sentinel (" + what + "): the design loads and the block is adopted");
    check(state.plate.mesh && sameBytes(state.plate.mesh->positions, sample) && !state.plate.rawImport &&
              state.plate.meshName == std::optional<std::string>(cryo::plate::kSampleMeshName) &&
              !state.plate.expectedMeshName,
          "sample sentinel (" + what + "): the sample is the plate, with no re-import hint");
    check(state.plate.generatorNotice &&
              state.plate.generatorNotice->find("the sample plate is used") != std::string::npos,
          "sample sentinel (" + what + "): the notice says the sample is used");
    check(!state.documentDirty(), "sample sentinel (" + what + "): the loaded design reads clean");
    const ojson saved = ojson::parse(state.serializeDesign());
    check(saved["plate"]["generator"] == document["plate"]["generator"] &&
              saved["plate"]["meshName"] == cryo::plate::kSampleMeshName,
          "sample sentinel (" + what + "): the block is written back on save");
    // The shell's sample staging (--plate-demo, --plate-use-sample) leaves that plate alone.
    const auto meshBefore = state.plate.mesh;
    const auto revisionBefore = state.plateInputRevision;
    state.stageSamplePlate();
    check(state.plate.generator && state.plate.mesh == meshBefore &&
              state.plateInputRevision == revisionBefore &&
              ojson::parse(state.serializeDesign())["plate"]["generator"] == document["plate"]["generator"],
          "sample sentinel (" + what + "): sample staging keeps the plate and the block");
  };
  AppState fresh;
  sentinelCase(fresh, "fresh state");
  // A session mesh loaded first is never kept for this design.
  AppState session;
  seedGenerated(session, cryo::plate::defaultColdPlateSpec(cryo::plate::ColdPlatePattern::Serpentine));
  const auto sessionMesh = session.plate.mesh;
  sentinelCase(session, "session mesh loaded first");
  check(session.plate.mesh != sessionMesh, "sample sentinel: the session's mesh is replaced by the sample");
  std::string error;
  check(sameBytes(lowered(document.dump(), &error), sample),
        "sample sentinel: lowering solves the sample plate " + error);
  // Staging the sample over any other plate still replaces it and drops its block (clear-on-replace).
  AppState generated;
  seedGenerated(generated, cryo::plate::defaultColdPlateSpec(cryo::plate::ColdPlatePattern::Parallel));
  generated.stageSamplePlate();
  check(!generated.plate.generator && generated.plate.mesh &&
            sameBytes(generated.plate.mesh->positions, sample),
        "sample staging over a generated plate replaces it and drops the block");
  // E18 ruling 39 (ii): the notice promises Regenerate only where Regenerate can act.
  AppState readable;
  check(readable.loadDesign(document.dump()).ok && readable.plate.generatorNotice &&
            readable.plate.generatorNotice->find("Regenerate") != std::string::npos,
        "sample sentinel: a readable block's notice offers Regenerate");
  ojson unreadableDoc = document;
  unreadableDoc["plate"]["generator"]["version"] = 2;
  AppState unreadable;
  check(unreadable.loadDesign(unreadableDoc.dump()).ok && unreadable.plate.generator &&
            !unreadable.plate.generator->spec && unreadable.plate.mesh &&
            sameBytes(unreadable.plate.mesh->positions, sample) &&
            unreadable.plate.generatorNotice &&
            unreadable.plate.generatorNotice->find("the sample plate is used") != std::string::npos &&
            unreadable.plate.generatorNotice->find("Regenerate") == std::string::npos,
        "sample sentinel: an unreadable block's notice says the sample is used and does not promise "
        "Regenerate");
  ojson invalidDoc = document;
  invalidDoc["plate"]["generator"]["finThickness"] = 0.0;
  AppState invalid;
  check(invalid.loadDesign(invalidDoc.dump()).ok && invalid.plate.generator &&
            invalid.plate.generator->spec && invalid.plate.generatorNotice &&
            invalid.plate.generatorNotice->find("the sample plate is used") != std::string::npos &&
            invalid.plate.generatorNotice->find("Regenerate") == std::string::npos,
        "sample sentinel: parameters that cannot generate a plate do not promise Regenerate");
}

void run() {
  generatorCases(cryo::plate::ColdPlatePattern::Parallel, "generator parallel");
  generatorCases(cryo::plate::ColdPlatePattern::Serpentine, "generator serpentine");
  generatorParallelFirstPass();
  generatorReplacedBlock();
  generatorSampleSentinel();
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
