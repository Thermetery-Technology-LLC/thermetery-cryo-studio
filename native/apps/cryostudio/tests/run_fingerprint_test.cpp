// ============================================================================================
// run_fingerprint_test.cpp — spec 2E acceptance test 4, "Fingerprint equals submission" (E18 2E.2).
//
// Loads plate-e0-sample-200w, plate-e1-sample-r134a and plate-flooded and compares
// currentPlateFingerprint(app) with the ledger fingerprint the controller stored for the
// beginPlateRun token (and demo1's currentCycleFingerprint with the beginCycleRun token's). On E1
// a published cycle result with another Te changes the plate hash. On demo1 moveNode leaves the
// cycle hash unchanged and updateNodeData changes it. On E0 a load edit, undo and redo: undo
// restores the original hash, and after undo and after redo 1C's inputs_current
// (fingerprintInputsCurrent over publishedFingerprint and the current hash) equals the row's
// "current" status. A record whose stamp holds a version string this build does not define reads
// "stale: engine updated". Also the revision-pair cache and the engine-updated check.
//
// E18 2E.8: the fingerprints of the three plate fixtures, of demo1's cycle and of a one-station
// loop, none with solve-for, are pinned to their values from before 2E.8. Enabling solve-for,
// changing its source and changing its limit each change currentPlateFingerprint, turning it off
// returns the first value, and a recorded forward run reads 'stale: inputs changed' while
// solve-for is on. cancelPlateEdit advances the plate revision, so the cache returns the
// restored state's hash; and the transient's cycle spec is cycleRunInputs' spec.
// ============================================================================================
#include <cstdio>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "cryo/adaptive_field.hpp"
#include "cryo/app/demos.hpp"
#include "cryo/app/loadmap.hpp"
#include "cryo/app/run_record.hpp"
#include "cryo/plate/channels/singlePhase/couple.hpp"  // E7_SP_ENGINE_VERSION_NATIVE
#include "cryo/plate/design_lower.hpp"  // kSampleMeshName
#include "cryo/plate/sample.hpp"
#include "cryo/types.hpp"
#include "export_stamp.hpp"
#include "golden.hpp"  // cryo::testing::validationRoot
#include "run_fingerprint.hpp"
#include "submission_fingerprint.hpp"
#include "window_async_controller.hpp"

namespace {

using cryo::app::AppState;
using cryo::app::RunStatus;
using cryostudio::WindowAsyncController;
using cryostudio::WindowAsyncEvents;
using cryostudio::WindowCycleCompletion;
using cryostudio::WindowPlateCompletion;

int failures = 0;
int checks = 0;

void check(bool condition, const std::string& message) {
  ++checks;
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message.c_str());
  ++failures;
}

std::string readFile(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream s;
  s << in.rdbuf();
  return s.str();
}

/// A fixture from validation/designs, loaded the way --open does (the procedural sample mesh is
/// restored when the design names it), with the engine ready.
std::unique_ptr<AppState> loadFixture(const std::string& name) {
  auto app = std::make_unique<AppState>();
  const std::string path = (cryo::testing::validationRoot() / "designs" / name).string();
  const AppState::LoadResult loaded = app->loadDesign(readFile(path));
  check(loaded.ok, "fixture loads: " + name + " " + loaded.error);
  if (app->plate.expectedMeshName.has_value() &&
      *app->plate.expectedMeshName == cryo::plate::kSampleMeshName) {
    app->setPlateMesh(std::make_shared<cryo::TriangleMesh>(cryo::plate::generateSamplePlate()),
                      std::string(cryo::plate::kSampleMeshName));
  }
  app->engineReady({});
  return app;
}

std::string fp(const std::optional<std::string>& value) {
  return value.value_or(std::string("<none>"));
}

std::shared_ptr<cryo::PlateSimResult> okPlate(double tmax) {
  auto r = std::make_shared<cryo::PlateSimResult>();
  r->ok = true;
  r->Tmax = tmax;
  return r;
}

/// The plate result an export would stamp: plate.result, else the retained lastCompletedResult.
std::shared_ptr<const void> plateOwner(const AppState& app) {
  if (app.plate.result) return app.plate.result;
  return app.plate.lastCompletedResult;
}

// ---- the current hash equals the ledger's on three fixtures ---------------------------------

void plateFixturesMatchTheLedger() {
  for (const char* name : {"plate-e0-sample-200w.design.json", "plate-e1-sample-r134a.design.json",
                           "plate-flooded.design.json"}) {
    auto app = loadFixture(name);
    const std::optional<std::string> before = cryostudio::currentPlateFingerprint(*app);
    check(before.has_value(), std::string(name) + ": a current plate fingerprint exists");
    const uint64_t cycleRev = app->cycleInputRevision;
    const uint64_t plateRev = app->plateInputRevision;
    WindowAsyncController controller;
    const std::optional<cryostudio::WindowPlateSubmission> submission =
        controller.beginPlateRun(*app);
    check(submission.has_value(), std::string(name) + ": beginPlateRun admits the run");
    if (!submission.has_value()) continue;
    const std::optional<cryostudio::RunLedgerEntry> entry =
        controller.runLedgerEntry(submission->token);
    check(entry.has_value(), std::string(name) + ": the ledger holds the run's entry");
    if (!entry.has_value()) continue;
    std::printf("%s: ledger %s, current %s\n", name, entry->fingerprint.c_str(), fp(before).c_str());
    check(before == std::optional<std::string>(entry->fingerprint),
          std::string(name) + ": currentPlateFingerprint before the run equals the ledger's");
    check(cryostudio::currentPlateFingerprint(*app) ==
              std::optional<std::string>(entry->fingerprint),
          std::string(name) + ": ... and while the run is admitted");
    check(app->cycleInputRevision == cycleRev && app->plateInputRevision == plateRev,
          std::string(name) + ": admission moved no revision");
  }
}

void cycleFixtureMatchesTheLedger() {
  auto app = loadFixture("demo1-r290-chiller.json");
  const std::optional<std::string> before = cryostudio::currentCycleFingerprint(*app);
  check(before.has_value(), "demo1: a current cycle fingerprint exists");
  WindowAsyncController controller;
  const auto submission = controller.beginCycleRun(*app, /*stay=*/true, []() {});
  check(submission.has_value(), "demo1: beginCycleRun admits the run");
  if (!submission.has_value()) return;
  const auto entry = controller.runLedgerEntry(submission->token);
  check(entry.has_value() && before == std::optional<std::string>(entry->fingerprint),
        "demo1: currentCycleFingerprint equals the ledger fingerprint of the cycle run");
}

// ---- E1: a published cycle result with another Te changes the plate hash --------------------

/// Publish a cycle result whose loops[0].Te is `te` through the real admission and acceptance.
void publishCycleWithTe(AppState& app, WindowAsyncController& controller, double te) {
  const auto submission = controller.beginCycleRun(app, /*stay=*/true, []() {});
  check(submission.has_value(), "E1: the cycle run is admitted");
  if (!submission.has_value()) return;
  auto result = std::make_shared<cryo::SystemResult>();
  result->ok = true;
  cryo::LoopResult loop;
  loop.loopId = "demo1-comp";
  loop.refrigerant = "R134a";
  loop.Te = te;
  loop.massFlow = 0.01;
  result->loops.push_back(loop);
  WindowAsyncEvents events;
  events.cycle = WindowCycleCompletion{result, {}, submission->token};
  controller.advance(app, std::move(events));
  check(app.cycleResult == result, "E1: the cycle result publishes");
}

void cycleTeMovesThePlateHash() {
  auto app = loadFixture("plate-e1-sample-r134a.design.json");
  const cryo::app::DemoDesign* demo = cryo::app::findDemo("r290-chiller-1kw");
  check(demo != nullptr, "E1: the r290-chiller-1kw demo exists");
  if (demo == nullptr) return;
  app->setGraph(demo->nodes, demo->edges);
  app->plate.tcoolantMode = cryo::app::TcoolantMode::FromCycle;
  app->markPlateInputChanged();
  WindowAsyncController controller;
  publishCycleWithTe(*app, controller, 261.5);
  const std::optional<std::string> first = cryostudio::currentPlateFingerprint(*app);
  publishCycleWithTe(*app, controller, 255.0);
  const std::optional<std::string> second = cryostudio::currentPlateFingerprint(*app);
  check(app->effectiveTcoolant() == 255.0, "E1: Tcoolant follows the published Te");
  check(first.has_value() && second.has_value() && first != second,
        "E1: a published cycle result with another Te changes the plate hash");
  publishCycleWithTe(*app, controller, 261.5);
  check(cryostudio::currentPlateFingerprint(*app) == first,
        "E1: publishing the first Te again gives the first hash");
}

// ---- demo1: moveNode leaves the cycle hash, updateNodeData changes it -----------------------

void demo1NodeEdits() {
  auto app = loadFixture("demo1-r290-chiller.json");
  const std::optional<std::string> h0 = cryostudio::currentCycleFingerprint(*app);
  check(h0.has_value(), "demo1: the graph compiles");
  check(!app->nodes.empty(), "demo1: the graph has nodes");
  if (app->nodes.empty()) return;
  const cryo::app::PartNode first = app->nodes.front();
  app->moveNode(first.id, cryo::app::Vec2{first.position.x + 123.0, first.position.y - 45.0});
  check(cryostudio::currentCycleFingerprint(*app) == h0, "demo1: moveNode leaves the cycle hash");

  bool edited = false;
  for (const cryo::app::PartNode& node : app->nodes) {
    if (const auto* cond = std::get_if<cryo::app::CondenserData>(&node.data)) {
      cryo::app::CondenserData next = *cond;
      next.mediumInletT += 5.0;
      app->updateNodeData(node.id, next);
      edited = true;
      break;
    }
  }
  check(edited, "demo1: a condenser exists to edit");
  const std::optional<std::string> h1 = cryostudio::currentCycleFingerprint(*app);
  check(h1.has_value() && h1 != h0, "demo1: updateNodeData changes the cycle hash");
}

// ---- E0: edit the load, undo, redo; inputs_current agrees with the row's status -------------

void undoRedoAgreesWithInputsCurrent() {
  auto app = loadFixture("plate-e0-sample-200w.design.json");
  WindowAsyncController controller;
  const auto submission = controller.beginPlateRun(*app);
  check(submission.has_value(), "E0: the plate run is admitted");
  if (!submission.has_value()) return;
  const auto entry = controller.runLedgerEntry(submission->token);
  check(entry.has_value(), "E0: the ledger holds the run");
  if (!entry.has_value()) return;
  auto solved = okPlate(330.0);
  WindowAsyncEvents done;
  done.plate = WindowPlateCompletion{solved, submission->token};
  check(controller.advance(*app, std::move(done)).plateResultAccepted, "E0: the run publishes");

  cryo::app::RunRecordMeta meta;
  meta.id = "r1";
  meta.inputFp = entry->fingerprint;
  meta.engineStamp = cryostudio::engineStamp(*solved);
  const cryo::app::RunRecord row = cryo::app::recordFromPlate(*solved, meta);

  const auto inputsCurrent = [&]() {
    return cryostudio::fingerprintInputsCurrent(controller.publishedFingerprint(plateOwner(*app)),
                                                cryostudio::currentPlateFingerprint(*app));
  };
  const std::optional<std::string> original = cryostudio::currentPlateFingerprint(*app);
  check(original == std::optional<std::string>(entry->fingerprint),
        "E0: the hash after the run is the run's");
  check(cryostudio::currentRunStatus(row, *app) == RunStatus::Current && inputsCurrent(),
        "E0: after the run the row is current and inputs_current is true");

  // Edit the load (one undo step).
  app->beginDocumentEdit();
  std::vector<cryo::HeatSourceRect> rects = app->plate.load.sources;
  check(!rects.empty(), "E0: the fixture has a heat source");
  for (cryo::HeatSourceRect& r : rects) r.power *= 1.25;
  cryo::app::applyLoadSources(*app, rects);
  check(app->commitDocumentEdit(), "E0: the load edit is one undo step");
  const std::optional<std::string> edited = cryostudio::currentPlateFingerprint(*app);
  check(edited.has_value() && edited != original, "E0: the load edit changes the hash");
  check(cryostudio::currentRunStatus(row, *app) == RunStatus::InputsChanged && !inputsCurrent(),
        "E0: after the edit the row reads 'stale: inputs changed' and inputs_current is false");

  app->undoEdit();
  check(cryostudio::currentPlateFingerprint(*app) == original, "E0: undo restores the original hash");
  const bool rowCurrentAfterUndo = cryostudio::currentRunStatus(row, *app) == RunStatus::Current;
  check(rowCurrentAfterUndo, "E0: after undo the row reads 'current'");
  check(inputsCurrent() == rowCurrentAfterUndo,
        "E0: after undo inputs_current equals the row's 'current' status");
  check(plateOwner(*app) != nullptr, "E0: an exportable result (or the retained one) exists");

  app->redoEdit();
  check(cryostudio::currentPlateFingerprint(*app) == edited, "E0: redo gives the edited hash");
  const bool rowCurrentAfterRedo = cryostudio::currentRunStatus(row, *app) == RunStatus::Current;
  check(!rowCurrentAfterRedo, "E0: after redo the row is stale");
  check(inputsCurrent() == rowCurrentAfterRedo,
        "E0: after redo inputs_current equals the row's 'current' status");

  // A record whose stamp names a version this build does not define.
  cryo::app::RunRecord unknown = row;
  unknown.engineStamp = std::string(cryo::NATIVE_ENGINE_VERSION) + ";tec=e7-tec-99.0.0-not-built";
  app->undoEdit();  // inputs current again, so only the engine check can make it stale
  check(cryostudio::currentRunStatus(row, *app) == RunStatus::Current,
        "E0: the original row is current again");
  const RunStatus unknownStatus = cryostudio::currentRunStatus(unknown, *app);
  check(unknownStatus == RunStatus::EngineUpdated &&
            std::string(cryo::app::runStatusText(unknownStatus)) == "stale: engine updated",
        "E0: a record with an unknown version string reads 'stale: engine updated'");
}

// ---- the engine-updated check ---------------------------------------------------------------

void engineUpdatedCheck() {
  for (const std::string& known : cryostudio::knownEngineVersions()) {
    check(!cryostudio::engineUpdated(known), "engine check: a known version is not updated: " + known);
  }
  const std::string adaptive = cryo::AdaptivePlateField{}.algorithmVersion;
  check(!cryostudio::engineUpdated(adaptive + ";channels=" +
                                   std::string(cryo::plate::E7_SP_ENGINE_VERSION_NATIVE) +
                                   ";adaptive=" + adaptive),
        "engine check: a stamp with 2D's ;channels= member is known");
  check(!cryostudio::engineUpdated(cryostudio::engineStamp(cryo::PlateSimResult{})),
        "engine check: the E0 stamp is known");
  check(!cryostudio::engineUpdated(cryostudio::engineStamp(cryo::SystemResult{})),
        "engine check: the cycle stamp is known");
  check(cryostudio::engineUpdated("e1-0.0.1-retired"), "engine check: an unknown version is updated");
  check(cryostudio::engineUpdated(std::string(cryo::NATIVE_ENGINE_VERSION) + ";ihs=e8-ihs-9.9.9"),
        "engine check: one unknown member is enough");
  check(cryostudio::engineUpdated(""), "engine check: an empty stamp is updated");
}

// ---- the revision-pair cache ----------------------------------------------------------------

void cacheFollowsTheRevisionPair() {
  auto app = loadFixture("plate-e0-sample-200w.design.json");
  cryostudio::RunFingerprintCache cache;
  const std::optional<std::string> a = cache.plate(*app);
  const std::optional<std::string> b = cache.plate(*app);
  check(a == cryostudio::currentPlateFingerprint(*app) && a == b,
        "cache: the cached plate hash equals the computed one");
  check(cache.plateComputations() == 1, "cache: a second call with the same revisions is cached");
  app->plate.hCoolant *= 2.0;
  app->markPlateInputChanged();
  const std::optional<std::string> c = cache.plate(*app);
  check(cache.plateComputations() == 2 && c != a && c == cryostudio::currentPlateFingerprint(*app),
        "cache: a revision change recomputes the plate hash");

  auto demo = loadFixture("demo1-r290-chiller.json");
  const std::optional<std::string> d = cache.cycle(*demo);
  check(d == cryostudio::currentCycleFingerprint(*demo) && cache.cycle(*demo) == d &&
            cache.cycleComputations() == 1,
        "cache: the cycle hash is cached by the revision pair");
  demo->setAmbient(demo->ambient.T + 3.0, std::nullopt);
  check(cache.cycle(*demo) != d && cache.cycleComputations() == 2,
        "cache: an ambient change recomputes the cycle hash");
  check(cache.plate(*demo) == cryostudio::currentPlateFingerprint(*demo),
        "cache: another AppState is a different key");

  cryo::app::RunRecord cycleRow;
  cycleRow.kind = cryo::app::RunKind::Cycle;
  cycleRow.inputFp = cryostudio::currentCycleFingerprint(*demo).value_or(std::string());
  cycleRow.engineStamp = cryostudio::engineStamp(cryo::SystemResult{});
  check(cryostudio::currentRunStatus(cycleRow, *demo, cache) == RunStatus::Current &&
            cryostudio::currentRunStatus(cycleRow, *demo) == RunStatus::Current,
        "cache: a cycle row's status reads the same through the cache");
}

// ---- E18 2E.8: every run input is in the fingerprint ---------------------------------------

// The fingerprints of states without solve-for, taken on this tree BEFORE 2E.8 changed the
// envelope (recorded .cryoruns histories hold these values, so they must not move). The plate
// fixtures are the ones plateFixturesMatchTheLedger admits; the cycle is demo1.
constexpr const char* kPinnedE0 = "fnv1a64:dd6c7aaf95a8d61b";
constexpr const char* kPinnedE1 = "fnv1a64:c5a347c6a8e349ab";
constexpr const char* kPinnedFlooded = "fnv1a64:cb88fc52347d5595";
constexpr const char* kPinnedDemo1Cycle = "fnv1a64:a612d24e0a612af5";
constexpr const char* kPinnedE0Loop = "fnv1a64:5158a79f0bd0559c";

/// A one-branch, one-station loop request over `input` (the field values are arbitrary; only
/// the hash is read).
cryo::app::PlateLoopRunRequest oneStationLoop(const cryo::PlateSimInput& input) {
  cryo::app::PlateLoopRunRequest request;
  request.spec.inlet.fluid = "R134a";
  request.spec.inlet.mdotTotal = 0.01;
  request.spec.inlet.pressure = 3.0e5;
  request.spec.inlet.enthalpy = 2.4e5;
  cryo::PlateLoopBranchSpec branch;
  branch.id = "b1";
  branch.stations.push_back(cryo::PlateLoopStationSpec{"b1s1", input});
  request.spec.branches.push_back(std::move(branch));
  return request;
}

void pinnedFingerprintsWithoutSolveFor() {
  const std::pair<const char*, const char*> plates[] = {
      {"plate-e0-sample-200w.design.json", kPinnedE0},
      {"plate-e1-sample-r134a.design.json", kPinnedE1},
      {"plate-flooded.design.json", kPinnedFlooded}};
  for (const auto& [name, pinned] : plates) {
    auto app = loadFixture(name);
    const std::optional<std::string> now = cryostudio::currentPlateFingerprint(*app);
    std::printf("pin %s: %s\n", name, fp(now).c_str());
    check(!app->plateRunInputs()->input.solveFor.has_value() &&
              now == std::optional<std::string>(pinned),
          std::string(name) + ": the fingerprint without solve-for is the pre-2E.8 value");
  }
  auto demo = loadFixture("demo1-r290-chiller.json");
  const std::optional<std::string> cycle = cryostudio::currentCycleFingerprint(*demo);
  std::printf("pin demo1 cycle: %s\n", fp(cycle).c_str());
  check(cycle == std::optional<std::string>(kPinnedDemo1Cycle),
        "demo1: the cycle fingerprint is the pre-2E.8 value (one ambient attach, no change)");

  auto e0 = loadFixture("plate-e0-sample-200w.design.json");
  const std::string loop = cryostudio::submissionFingerprint(oneStationLoop(*e0->plateInput()));
  std::printf("pin E0 loop: %s\n", loop.c_str());
  check(loop == kPinnedE0Loop, "E0 loop: a loop without solve-for keeps its pre-2E.8 fingerprint");
}

void setSolveFor(AppState& app, bool enabled, const std::string& label, double maxJunctionTemp) {
  app.plate.solveFor = cryo::app::SolveForUiState{enabled, label, maxJunctionTemp};
  app.markPlateInputChanged();  // what the controls panel does after each solve-for edit
}

void solveForEntersThePlateHash() {
  auto app = loadFixture("plate-e0-sample-200w.design.json");
  // Two labelled sources, so the designated source can move from one to the other.
  std::vector<cryo::HeatSourceRect> rects = app->plate.load.sources;
  check(rects.size() == 1, "solve-for: the E0 fixture has one heat source");
  if (rects.empty()) return;
  cryo::HeatSourceRect second = rects.front();
  second.x += second.w * 1.5;
  second.label = "die2";
  rects.push_back(second);
  cryo::app::applyLoadSources(*app, rects);
  const std::string first = rects.front().label.value_or(std::string());
  check(!first.empty(), "solve-for: the first source has a label");

  cryostudio::RunFingerprintCache cache;
  const std::optional<std::string> forward = cryostudio::currentPlateFingerprint(*app);
  check(forward.has_value() && cache.plate(*app) == forward, "solve-for: a forward hash exists");

  // A recorded forward run of this state, as the history holds it.
  WindowAsyncController controller;
  const auto submission = controller.beginPlateRun(*app);
  check(submission.has_value(), "solve-for: the forward run is admitted");
  if (!submission.has_value()) return;
  const auto entry = controller.runLedgerEntry(submission->token);
  check(entry.has_value() && std::optional<std::string>(entry->fingerprint) == forward,
        "solve-for: the forward run's ledger fingerprint is the forward hash");
  if (!entry.has_value()) return;
  auto solved = okPlate(330.0);
  WindowAsyncEvents done;
  done.plate = WindowPlateCompletion{solved, submission->token};
  check(controller.advance(*app, std::move(done)).plateResultAccepted, "solve-for: the run publishes");
  cryo::app::RunRecordMeta meta;
  meta.id = "forward";
  meta.inputFp = entry->fingerprint;
  meta.engineStamp = cryostudio::engineStamp(*solved);
  const cryo::app::RunRecord row = cryo::app::recordFromPlate(*solved, meta);
  check(cryostudio::currentRunStatus(row, *app, cache) == RunStatus::Current,
        "solve-for: the forward row reads current with solve-for off");

  setSolveFor(*app, true, first, 358.15);
  const std::optional<std::string> on85 = cryostudio::currentPlateFingerprint(*app);
  check(on85.has_value() && on85 != forward, "solve-for: enabling solve-for changes the hash");
  check(cache.plate(*app) == on85, "solve-for: the cache follows the solve-for edit");
  check(cryostudio::currentRunStatus(row, *app) == RunStatus::InputsChanged &&
            cryostudio::currentRunStatus(row, *app, cache) == RunStatus::InputsChanged,
        "solve-for: a recorded forward run reads 'stale: inputs changed' while solve-for is on");

  setSolveFor(*app, true, "die2", 358.15);
  const std::optional<std::string> otherSource = cryostudio::currentPlateFingerprint(*app);
  check(otherSource.has_value() && otherSource != on85 && otherSource != forward,
        "solve-for: changing the designated source changes the hash");

  setSolveFor(*app, true, first, 368.15);
  const std::optional<std::string> on95 = cryostudio::currentPlateFingerprint(*app);
  check(on95.has_value() && on95 != on85 && on95 != forward && on95 != otherSource,
        "solve-for: changing the junction-temperature limit changes the hash");

  setSolveFor(*app, true, first, 358.15);
  check(cryostudio::currentPlateFingerprint(*app) == on85,
        "solve-for: the limit back at 85 C gives the 85 C hash again");

  // A solve-for run is admitted with the hash of the state that asks for it.
  WindowAsyncController sfController;
  const auto sfSubmission = sfController.beginPlateRun(*app);
  check(sfSubmission.has_value() && sfSubmission->input.solveFor.has_value(),
        "solve-for: the solve-for run is admitted with solveFor in its input");
  if (sfSubmission.has_value()) {
    const auto sfEntry = sfController.runLedgerEntry(sfSubmission->token);
    check(sfEntry.has_value() && std::optional<std::string>(sfEntry->fingerprint) == on85,
          "solve-for: the solve-for run's ledger fingerprint equals the current hash");
  }

  // Enabled with no designated source: Run does a forward solve, and the hash is the forward one.
  setSolveFor(*app, true, std::string(), 358.15);
  check(cryostudio::currentPlateFingerprint(*app) == forward,
        "solve-for: enabled with no source hashes as the forward state");

  setSolveFor(*app, false, first, 358.15);
  check(cryostudio::currentPlateFingerprint(*app) == forward && cache.plate(*app) == forward,
        "solve-for: turning solve-for off again returns the first value");
  check(cryostudio::currentRunStatus(row, *app, cache) == RunStatus::Current,
        "solve-for: with solve-for off the forward row reads current again");

  // The loop hash sees a station's solve-for too (the loop refuses such a station).
  cryo::PlateSimInput stationInput = *app->plateInput();
  const std::string loopForward = cryostudio::submissionFingerprint(oneStationLoop(stationInput));
  stationInput.solveFor = cryo::SolveForSpec{first, 358.15};
  const std::string loop85 = cryostudio::submissionFingerprint(oneStationLoop(stationInput));
  stationInput.solveFor->maxJunctionTemp = 368.15;
  const std::string loop95 = cryostudio::submissionFingerprint(oneStationLoop(stationInput));
  check(loop85 != loopForward && loop95 != loop85 && loop95 != loopForward,
        "solve-for: a station's solve-for and its limit change the loop hash");
}

// ---- E18 2E.8 (review note N1): cancelPlateEdit advances the plate revision ------------------

void cancelPlateEditRefreshesTheCache() {
  auto app = loadFixture("plate-e0-sample-200w.design.json");
  cryostudio::RunFingerprintCache cache;
  const std::optional<std::string> original = cache.plate(*app);
  check(original.has_value(), "cancel: a plate hash exists");
  const uint64_t before = app->plateInputRevision;
  app->beginPlateEdit();
  app->plate.hCoolant *= 2.0;
  app->markPlateInputChanged();
  const std::optional<std::string> edited = cache.plate(*app);
  check(edited.has_value() && edited != original,
        "cancel: the cache holds the edited state's hash");
  const uint64_t editedRevision = app->plateInputRevision;
  app->cancelPlateEdit();
  check(app->plateInputRevision > editedRevision && app->plateInputRevision > before,
        "cancel: cancelPlateEdit advances plateInputRevision");
  check(cache.plate(*app) == original && cryostudio::currentPlateFingerprint(*app) == original,
        "cancel: the cache returns the fingerprint of the restored inputs");
}

// ---- E18 2E.8 (review note N2): one ambient attach -----------------------------------------

void oneAmbientAttach() {
  auto app = loadFixture("plate-flooded.design.json");
  const cryo::app::DemoDesign* demo = cryo::app::findDemo("r290-chiller-1kw");
  check(demo != nullptr, "ambient: the r290-chiller-1kw demo exists");
  if (demo == nullptr) return;
  app->setGraph(demo->nodes, demo->edges);
  app->setAmbient(app->ambient.T + 4.0, 0.3);
  const cryo::app::CompileOutput run = app->cycleRunInputs();
  const std::optional<cryo::SystemSpec> transient = app->transientCycleSpec();
  check(run.spec.has_value() && run.spec->ambient.has_value() &&
            run.spec->ambient->T == app->ambient.T &&
            run.spec->ambient->relHumidity == std::optional<double>(0.3),
        "ambient: cycleRunInputs attaches the ambient");
  if (!run.spec.has_value() || !transient.has_value()) {
    check(false, "ambient: the flooded fixture has a transient cycle spec");
    return;
  }
  const auto hashOf = [](const cryo::SystemSpec& spec) {
    return cryostudio::submissionFingerprint(
        cryo::app::CycleRunRequest{spec, cryo::app::EngineJobToken{}});
  };
  check(hashOf(*transient) == hashOf(*run.spec),
        "ambient: the transient's cycle spec is cycleRunInputs' spec");
}

}  // namespace

// E18 2A.7 ([F] amendment A6 (6)): a hide and a show of a component beside the plate leave the
// plate fingerprint the run history compares exactly as it was. Every plate-local item is carried
// by the change of the plate's bbox minimum, and each coordinate is computed from an anchor
// ([F] amendment 2, rule A2'), so the show returns every coordinate to its first bits (a plain fl(fl(x - s) + s) would not:
// 0.007 comes back as 0.0069999999999999993 on this rig, and the fingerprint would change).
void hideShowKeepsThePlateFingerprint() {
  for (const double v : {0.007, 0.0015}) {
    const std::string tag = "hide/show fingerprint (x = " + std::to_string(v) + "): ";
    AppState app;
    // The reviewer's rig: a 40 x 20 x 10 mm plate and a fitting beside it at x -15..-1 mm.
    cryo::TriangleMesh mesh = cryo::plate::makeBoxMesh({0, 0, 0}, {.04, .02, .01});
    const cryo::TriangleMesh fittingBox = cryo::plate::makeBoxMesh({-.015, .005, .002}, {-.001, .015, .008});
    mesh.positions.insert(mesh.positions.end(), fittingBox.positions.begin(), fittingBox.positions.end());
    app.importPlateMesh(std::make_shared<const cryo::TriangleMesh>(mesh), "plate-fitting.stl");
    int fitting = -1;
    for (std::size_t i = 0; i < app.plate.bodies.size(); ++i)
      if (app.plate.bodies[i].positions[0] < -0.01f) fitting = static_cast<int>(i);
    check(app.plate.bodies.size() == 2 && fitting >= 0, tag + "two components, the fitting found");
    if (fitting < 0) return;
    // Every carried item kind, off the plate at x = v once the fitting is hidden.
    auto& ch = app.plate.channels;
    ch.enabled = true;
    ch.source = cryo::app::ChannelsSource::Manual;
    ch.inlet = cryo::PortRegion{cryo::PortBox{{v, v, 0.003}, {v + 0.003, v + 0.004, 0.007}}};
    ch.outlet = cryo::PortRegion{cryo::PortSphere{{v, v, 0.005}, 0.0015}};
    ch.bathSeal = cryo::PortRegion{cryo::PortBox{{v, v, 0.0}, {0.04, 0.018, 0.01}}};
    const auto rect = [](double x, double y, double w, double d, cryo::LoadFaceDir face,
                         const std::string& label) {
      cryo::HeatSourceRect r{x, y, w, d, 10, label};
      r.face = face;
      return r;
    };
    // The same items as placeCarryItems in app_state_test.cpp ([F] amendment 2): a top, a bottom
    // and two side loads (+y runs along world x, +x along world y).
    app.plate.load.sources = {rect(v, v, 0.010, 0.010, cryo::LoadFaceDir::PosZ, "top"),
                              rect(v, v, 0.005, 0.005, cryo::LoadFaceDir::NegZ, "bottom"),
                              rect(v, 0.002, 0.004, 0.003, cryo::LoadFaceDir::PosY, "side +y"),
                              rect(v, 0.002, 0.004, 0.003, cryo::LoadFaceDir::PosX, "side +x")};
    app.plate.ihsBlock = cryo::IhsBlockSpec{v, v, 0.010, 0.010, 1};
    cryo::SourceBodySpec chip;
    chip.id = "chip";
    chip.x = v; chip.y = v; chip.w = 0.006; chip.d = 0.006; chip.h = 0.002; chip.power = 20;
    app.plate.sourceBodies = {chip};
    app.plate.jet = cryo::app::PlateJetUI{};
    app.plate.jet->target = cryo::FloodedJetTarget{v, v, 0.010, 0.010};
    app.markPlateInputChanged();
    const std::optional<std::string> before = cryostudio::currentPlateFingerprint(app);
    check(before.has_value(), tag + "the plate has a fingerprint");
    cryo::app::MeshImportSettings next = app.plate.meshImport;
    next.hiddenBodies = {fitting};
    app.setMeshImport(next);
    const std::optional<std::string> hidden = cryostudio::currentPlateFingerprint(app);
    check(hidden.has_value() && hidden != before, tag + "the hide changes the plate (the fitting is gone)");
    next.hiddenBodies.clear();
    app.setMeshImport(next);
    const std::optional<std::string> after = cryostudio::currentPlateFingerprint(app);
    check(after.has_value() && after == before,
          tag + "after the show the fingerprint equals the one before the hide");
    // [F] amendment 2, test (5b): hide, show, undo the show, show, each through the real undo
    // path. At d8d81c7 (rule A2) the second show anchored again at the carried values and the
    // fingerprint differed from the one before the hide.
    const auto step = [&app](std::vector<int> hiddenBodies) {
      cryo::app::MeshImportSettings settings = app.plate.meshImport;
      settings.hiddenBodies = std::move(hiddenBodies);
      app.beginPlateEdit();
      app.setMeshImport(settings);
      return app.commitPlateEdit();
    };
    check(step({fitting}) && step({}) && cryostudio::currentPlateFingerprint(app) == before,
          tag + "(5b) a hide and a show as undo steps keep the fingerprint");
    check(app.undoPlateEdit() && cryostudio::currentPlateFingerprint(app) == hidden,
          tag + "(5b) undo of the show returns the hidden plate");
    check(step({}) && cryostudio::currentPlateFingerprint(app) == before,
          tag + "(5b) the show after the undo gives the fingerprint before the hide");
  }
}

int main() {
  hideShowKeepsThePlateFingerprint();  // E18 2A.7, [F] amendment A6 (6)
  pinnedFingerprintsWithoutSolveFor();
  solveForEntersThePlateHash();
  cancelPlateEditRefreshesTheCache();
  oneAmbientAttach();
  plateFixturesMatchTheLedger();
  cycleFixtureMatchesTheLedger();
  cycleTeMovesThePlateHash();
  demo1NodeEdits();
  undoRedoAgreesWithInputsCurrent();
  engineUpdatedCheck();
  cacheFollowsTheRevisionPair();
  std::printf("run_fingerprint: %d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
