// app::edit_history — the document undo history (E17 spec 1B, step 1B.1: history core with the
// graph, ambient and plate slices). Tests open and commit transactions themselves, as the shell
// does once per frame.
//
// Spec acceptance tests covered here: 3 (rewire onto an occupied port is reversible; the route
// check needs 1B.3's workshop slice), 4 (coalescing and derived writes add no steps) and 8
// (bounds and serial, without the demo-replace part, which belongs to 1B.5). Plus the Recording
// promises the acceptance tests do not spell out, restore staleness and the plate wrappers.
// Step 1B.2 (the doc companion) adds 1 (delete, save, undo restores the file bytes, with an
// unknown-key node) and 2 (undo to the save point reads clean), and the companion's own rules.
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <variant>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "cryo/app/graph_types.hpp"
#include "cryo/app/project_file_io.hpp"
#include "cryo/app/workshop_state.hpp"
#include "edit_history.hpp"
#include "golden.hpp"
#include "graph_io.hpp"

using namespace cryo;
using namespace cryo::app;
using cryo::testing::check;
using cryo::testing::exitCode;
using cryo::testing::fail;

namespace {

const char* kFixture = "native-workshop-edited-precision.design.json";

std::string fixtureText() {
  const auto path = cryo::testing::nativeFixturesRoot() / kFixture;
  std::ifstream in(path, std::ios::binary);
  if (!in.good()) fail("fixture readable", path.string());
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

void loadFixture(AppState& s) {
  const auto r = s.loadDesign(fixtureText());
  if (!r.ok) fail("fixture loads", r.error);
  settleWorkshopRoutes(s);  // E17 1B.3 (WIP, see the stop report): the spec's settled start
}

const PartNode* findNode(const AppState& s, const std::string& id) {
  for (const PartNode& n : s.nodes)
    if (n.id == id) return &n;
  return nullptr;
}
bool hasEdge(const AppState& s, const std::string& id) {
  for (const PartEdge& e : s.edges)
    if (e.id == id) return true;
  return false;
}
std::string graphOf(const AppState& s) { return graph_io::graphKey(s.nodes, s.edges, true); }

// ---------------------------------------------------------------------------------------------
// Headless paths open no transaction: nothing records, nothing is captured.
// ---------------------------------------------------------------------------------------------
void testHeadlessRecordsNothing() {
  AppState s;
  loadFixture(s);
  const uint64_t serial = s.documentEditSerial();
  s.markUserEdit("Outside");  // a mark outside a transaction is a no-op
  check(!s.hasPendingUserEdit(), "markUserEdit outside a transaction leaves no mark");
  s.moveNode("demo1-cond", Vec2{1, 2});
  s.deleteEdge("demo1-e-txv-plate");
  s.setAmbient(300.0, 0.5);
  s.addPart(PartKind::Txv, Vec2{0, 0});
  const EditHistoryStats st = s.editHistoryStats();
  check(st.captures == 0 && st.keyBuilds == 0 && st.jsonComparisons == 0,
        "headless mutators capture nothing and build no key");
  check(!s.canUndo() && !s.canRedo() && s.undoLabel().empty() && s.redoLabel().empty(),
        "headless mutators make no step");
  check(s.documentEditSerial() == serial, "headless mutators keep the history serial");

  // Changes made outside a transaction are absorbed at the next begin: never part of a step.
  s.beginDocumentEdit();
  check(!s.commitDocumentEdit() && !s.canUndo(), "an outside change does not join the next step");
}

// ---------------------------------------------------------------------------------------------
// Acceptance test 3: rewire onto an occupied port is reversible (HVJ-04).
// ---------------------------------------------------------------------------------------------
void testRewireOccupiedPort() {
  AppState s;
  loadFixture(s);
  const std::string before = graphOf(s);
  const std::string newEdge = "edemo1-plate:out-demo1-cond:in";

  s.beginDocumentEdit();
  s.onConnect(Connection{"demo1-plate", "demo1-cond", std::string("out"), std::string("in")});
  check(s.hasPendingUserEdit(), "test 3: onConnect marks the open transaction");
  check(!hasEdge(s, "demo1-e-comp-cond") && !hasEdge(s, "demo1-e-plate-comp") && hasEdge(s, newEdge),
        "test 3: the wire replaced both edges on the occupied ports (HVJ-04)");
  const bool first = s.commitDocumentEdit();
  s.beginDocumentEdit();
  syncToGraph(s.workshop, s.nodes, s.edges);  // the mounted Workshop's derived prune
  const bool second = s.commitDocumentEdit();
  check(first, "test 3: the rewire commit pushes a step");
  check(!second, "test 3: the syncToGraph commit pushes nothing");
  check(s.editHistoryStats().undoDepth == 1, "test 3: one entry in total");
  check(s.undoLabel() == "Connect cold plate to condenser", "test 3: the step is labelled");

  const RestoreReport r = s.undoEdit();
  check(hasEdge(s, "demo1-e-comp-cond") && hasEdge(s, "demo1-e-plate-comp"),
        "test 3: undo brings both replaced edges back");
  check(!hasEdge(s, newEdge), "test 3: the new edge id is absent after undo");
  check(graphOf(s) == before, "test 3: nodes and edges (lines included) equal the pre-rewire graph");
  check(r.label == "Connect cold plate to condenser" && r.view == AppView::Builder &&
            r.physicsChanged && !r.plateChanged,
        "test 3: the restore report names the edit, its view and a physics change");
  check(!s.canUndo() && s.canRedo() && s.redoLabel() == "Connect cold plate to condenser",
        "test 3: the rewire is on the redo stack");
  // Deferred to 1B.3: route demo1-e-comp-cond with 3 waypoints, gauge 1/2, autoRouted false
  // after undo needs the workshop slice (syncToGraph pruned the route).
}

// ---------------------------------------------------------------------------------------------
// Acceptance test 4: coalescing, and derived writes add no steps.
// ---------------------------------------------------------------------------------------------
void testCoalescingAndDerivedWrites() {
  AppState s;
  loadFixture(s);
  const Vec2 start = findNode(s, "demo1-cond")->position;
  s.engineReady({});

  s.beginDocumentEdit();
  for (int i = 0; i < 200; ++i) {
    s.beginDocumentEdit();  // repeated frames of one gesture stay one transaction
    s.moveNode("demo1-cond", Vec2{start.x + i, start.y - i});
  }
  check(s.commitDocumentEdit(), "test 4: 200 moves commit as one step");
  check(s.editHistoryStats().undoDepth == 1 && s.undoLabel() == "Move condenser",
        "test 4: exactly one entry, labelled Move condenser");
  const uint64_t serial = s.documentEditSerial();

  const EditHistoryStats idleStart = s.editHistoryStats();
  for (int frame = 0; frame < 250; ++frame) {
    s.beginDocumentEdit();
    check(!s.commitDocumentEdit(), "test 4: an idle frame pushes nothing");
  }
  const EditHistoryStats idleEnd = s.editHistoryStats();
  check(idleEnd.captures == idleStart.captures && idleEnd.keyBuilds == idleStart.keyBuilds &&
            idleEnd.jsonComparisons == idleStart.jsonComparisons,
        "test 4: idle frames capture nothing, build no key and compare no plate JSON");

  // Derived writes: the Workshop prune, a writeback tick and a cycle completion.
  s.beginDocumentEdit();
  syncToGraph(s.workshop, s.nodes, s.edges);
  check(!s.commitDocumentEdit(), "test 4: a syncToGraph frame pushes nothing");
  LineSpec line;
  line.length = 1.25;
  line.innerDiameter = 0.0079;
  line.bendCount = 2;
  s.beginDocumentEdit();
  s.setEdgeLine("demo1-e-txv-plate", line);  // what a writeback tick does
  check(!s.hasPendingUserEdit(), "test 4: setEdgeLine never marks");
  check(!s.commitDocumentEdit(), "test 4: a writeback tick pushes nothing");
  s.beginDocumentEdit();
  const auto run = s.beginRunCycle();
  check(!s.commitDocumentEdit(), "test 4: a cycle admission frame pushes nothing");
  check(run.has_value(), "test 4: the fixture graph compiles and the cycle is admitted");
  if (run) {
    s.beginDocumentEdit();
    s.finishRunCycle(run->token, std::make_shared<SystemResult>(), {}, true);
    check(s.cycleResult != nullptr, "test 4: the cycle result published");
    check(!s.commitDocumentEdit(), "test 4: a finishRunCycle frame pushes nothing");
  }
  check(s.editHistoryStats().undoDepth == 1 && s.undoLabel() == "Move condenser" &&
            s.documentEditSerial() == serial,
        "test 4: still one entry, label Move condenser, serial unchanged");

  // The absorbed derived write belongs to the present state: undo leaves it, redo returns it.
  check(s.undoEdit().label == "Move condenser", "test 4: undo acts on the move");
  const Vec2 back = findNode(s, "demo1-cond")->position;
  check(back.x == start.x && back.y == start.y, "test 4: undo restores the start position");
  s.redoEdit();
  bool lineBack = false;
  for (const PartEdge& e : s.edges)
    if (e.id == "demo1-e-txv-plate" && e.line && e.line->length == 1.25) lineBack = true;
  check(lineBack, "test 4: redo returns the present state with the absorbed writeback line");
  check(s.documentEditSerial() == serial, "test 4: redo restores the move's serial");
}

// ---------------------------------------------------------------------------------------------
// Acceptance test 8: bounds, boundaries and serial (the demo-replace part is 1B.5's).
// ---------------------------------------------------------------------------------------------
void testBoundsAndSerial() {
  AppState s;
  loadFixture(s);
  for (int i = 0; i < 80; ++i) {
    s.beginDocumentEdit();
    s.moveNode("demo1-comp", Vec2{10.0 + i, 20.0});
    check(s.commitDocumentEdit(), "test 8: each of 80 edits commits");
  }
  check(s.editHistoryStats().undoDepth == 64, "test 8: the history keeps 64 undo entries");
  int undos = 0;
  while (s.canUndo()) {
    s.undoEdit();
    ++undos;
  }
  check(undos == 64, "test 8: exactly 64 undos are possible");
  check(findNode(s, "demo1-comp")->position.x == 10.0 + 15,
        "test 8: the oldest reachable state is the 16th edit's predecessor");
  while (s.canRedo()) s.redoEdit();
  check(findNode(s, "demo1-comp")->position.x == 10.0 + 79, "test 8: redo walks back to the last edit");

  const uint64_t k = s.documentEditSerial();
  s.beginDocumentEdit();
  s.updateNodeData("demo1-txv", PartData{TxvData{7.5}});
  check(s.commitDocumentEdit(), "test 8: the edit after K commits");
  const uint64_t successor = s.documentEditSerial();
  check(successor != k, "test 8: a pushing commit creates a new serial");
  s.undoEdit();
  check(s.documentEditSerial() == k && s.documentEditSerial() != successor,
        "test 8: undo restores serial K, not K's successor");
  s.redoEdit();
  check(s.documentEditSerial() == successor, "test 8: redo restores the successor");

  // A new edit after an undo drops the redo branch; ids stay monotonic.
  s.beginDocumentEdit();
  const std::string added = s.addPart(PartKind::Captube, Vec2{0, 0});
  check(s.commitDocumentEdit() && s.undoLabel() == "Add cap tube", "test 8: addPart is a step");
  s.undoEdit();
  check(findNode(s, added) == nullptr, "test 8: undo removes the added part");
  s.beginDocumentEdit();
  const std::string again = s.addPart(PartKind::Captube, Vec2{0, 0});
  check(s.commitDocumentEdit() && again != added, "test 8: a new addPart gets a fresh id");
  check(!s.canRedo(), "test 8: a new step drops the redo branch");

  // Document replace boundaries: loadDesign and newDesign clear the history.
  const uint64_t beforeLoad = s.documentEditSerial();
  s.undoEdit();
  check(s.canUndo() && s.canRedo(), "test 8: history has both directions before the replace");
  check(s.loadDesign(fixtureText()).ok, "test 8: loadDesign succeeds");
  check(!s.canUndo() && !s.canRedo(), "test 8: loadDesign leaves canUndo and canRedo false");
  check(s.documentEditSerial() != beforeLoad && s.documentEditSerial() != k,
        "test 8: a replace starts a new history identity");
  s.beginDocumentEdit();
  s.deleteNode("demo1-txv");
  check(s.commitDocumentEdit(), "test 8: an edit after the load commits");
  s.beginDocumentEdit();  // a replace in the middle of an open transaction
  s.newDesign(PlateCreationPolicy::LegacyUniform);
  check(!s.commitDocumentEdit(), "test 8: the replace closed the open transaction");
  check(!s.canUndo() && !s.canRedo(), "test 8: newDesign leaves canUndo and canRedo false");

  // setGraph alone neither marks nor clears.
  loadFixture(s);
  s.beginDocumentEdit();
  s.deleteEdge("demo1-e-txv-plate");
  check(s.commitDocumentEdit(), "test 8: a delete before setGraph commits");
  AppState other;
  loadFixture(other);
  s.beginDocumentEdit();
  s.setGraph(other.nodes, {});
  check(!s.hasPendingUserEdit(), "test 8: setGraph does not mark");
  check(!s.commitDocumentEdit(), "test 8: an unmarked setGraph pushes nothing");
  check(s.canUndo() && s.editHistoryStats().undoDepth == 1, "test 8: setGraph does not clear history");
}

// The 16 MiB budget for the non-geometry slices, from byte estimates fixed at capture.
void testOtherBytesBudget() {
  AppState s;
  for (int i = 0; i < 12000; ++i) s.addPart(PartKind::Condenser, Vec2{double(i), 0.0});
  int pushed = 0;
  for (int i = 0; i < 8; ++i) {
    s.beginDocumentEdit();
    s.moveNode("condenser-1", Vec2{-1.0 - i, 0.0});
    if (s.commitDocumentEdit()) ++pushed;
  }
  const EditHistoryStats st = s.editHistoryStats();
  check(pushed == 8, "budget: every move commits");
  check(st.undoDepth >= 1 && st.undoDepth < 8, "budget: large graph slices trim the oldest entries");
  check(st.otherBytes <= 16u * 1024u * 1024u || st.undoDepth == 1,
        "budget: non-geometry slices stay within 16 MiB (one entry always kept)");
}

// ---------------------------------------------------------------------------------------------
// Recording promises (spec 1B "Recording: explicit edit marks").
// ---------------------------------------------------------------------------------------------
void testRecordingRules() {
  AppState s;
  loadFixture(s);

  // A mark with no value change pushes nothing.
  const Vec2 p = findNode(s, "demo1-cond")->position;
  const uint64_t serial0 = s.documentEditSerial();
  s.beginDocumentEdit();
  s.moveNode("demo1-cond", p);
  check(s.hasPendingUserEdit(), "rules: moveNode marks the transaction");
  check(!s.commitDocumentEdit() && !s.canUndo() && s.documentEditSerial() == serial0,
        "rules: a mark with no value change pushes nothing");
  s.beginDocumentEdit();
  s.setAmbient(s.ambient.T, s.ambient.relHumidity);  // same values, revision bumped
  check(!s.commitDocumentEdit() && !s.canUndo(), "rules: setAmbient to the same values pushes nothing");

  // A value change with no mark refreshes the present state in place and pushes nothing.
  s.beginDocumentEdit();
  s.moveNode("demo1-comp", Vec2{5, 5});
  check(s.commitDocumentEdit(), "rules: a marked move pushes");
  const uint64_t serial1 = s.documentEditSerial();
  LineSpec line;
  line.length = 3.5;
  line.innerDiameter = 0.006;
  s.beginDocumentEdit();
  s.setEdgeLine("demo1-e-comp-cond", line);
  check(!s.hasPendingUserEdit() && !s.commitDocumentEdit(),
        "rules: an unmarked value change pushes nothing");
  check(s.editHistoryStats().undoDepth == 1 && s.documentEditSerial() == serial1 &&
            s.undoLabel() == "Move compressor",
        "rules: the top entry keeps its label and serial");
  s.undoEdit();
  s.redoEdit();
  bool refreshed = false;
  for (const PartEdge& e : s.edges)
    if (e.id == "demo1-e-comp-cond" && e.line && e.line->length == 3.5) refreshed = true;
  check(refreshed, "rules: the unmarked change was folded into the top entry");

  // The first label wins inside one transaction.
  s.beginDocumentEdit();
  s.deleteEdge("demo1-e-txv-plate");
  s.addPart(PartKind::Txv, Vec2{1, 1});
  s.updateNodeData("demo1-txv", PartData{TxvData{9}});
  check(s.commitDocumentEdit() && s.undoLabel() == "Delete wire", "rules: the first label wins");
  check(s.editHistoryStats().undoDepth == 2, "rules: three mutators in one transaction are one step");

  // The mark keeps the view it was made in.
  s.view = AppView::Workshop;
  s.beginDocumentEdit();
  s.deleteNode("demo1-cond");
  s.view = AppView::Results;
  check(s.commitDocumentEdit(), "rules: delete commits");
  const RestoreReport r = s.undoEdit();
  check(r.label == "Delete condenser" && r.view == AppView::Workshop,
        "rules: the restore report carries the label and the view of the mark");
  check(findNode(s, "demo1-cond") != nullptr, "rules: undo brings the deleted node back");
  check(s.redoEdit().view == AppView::Workshop && findNode(s, "demo1-cond") == nullptr,
        "rules: redo names the same view and deletes again");
}

// ---------------------------------------------------------------------------------------------
// Restore never revives results: staleness and revisions as a direct edit (1B.1 rule).
// ---------------------------------------------------------------------------------------------
void testRestoreStaleness() {
  AppState s;
  loadFixture(s);
  s.cycleResult = std::make_shared<SystemResult>();

  // Graph data: as updateNodeData does.
  s.beginDocumentEdit();
  CondenserData cd = std::get<CondenserData>(findNode(s, "demo1-cond")->data);
  cd.UA += 10;
  s.updateNodeData("demo1-cond", PartData{cd});
  check(s.commitDocumentEdit(), "stale: the condenser edit commits");
  s.cycleStale = false;  // as if a solve had published on the edited graph
  uint64_t cycleRev = s.cycleInputRevision;
  uint64_t plateRev = s.plateInputRevision;
  RestoreReport r = s.undoEdit();
  check(r.physicsChanged && !r.plateChanged && r.label == "Edit condenser",
        "stale: undo of a data edit reports a physics change");
  check(s.cycleStale && s.cycleInputRevision > cycleRev && s.plateInputRevision > plateRev,
        "stale: a restored graph marks the cycle stale and advances both input revisions");
  check(s.cycleResult != nullptr, "stale: the result is kept, never revived or dropped");

  // A position-only move: conservative in 1B.1 (1B.4 makes a layout undo leave results alone).
  s.beginDocumentEdit();
  s.moveNode("demo1-txv", Vec2{-3, -3});
  check(s.commitDocumentEdit(), "stale: a move commits");
  s.cycleStale = false;
  cycleRev = s.cycleInputRevision;
  r = s.undoEdit();
  check(r.physicsChanged && s.cycleStale && s.cycleInputRevision > cycleRev,
        "stale: 1B.1 treats any graph change as physics (conservative until 1B.4)");

  // Ambient: as setAmbient does.
  s.beginDocumentEdit();
  s.setAmbient(310.0, std::nullopt);
  check(s.commitDocumentEdit() && s.undoLabel() == "Edit ambient", "stale: an ambient edit commits");
  const double T0 = 310.0;
  s.cycleStale = false;
  cycleRev = s.cycleInputRevision;
  plateRev = s.plateInputRevision;
  r = s.undoEdit();
  check(s.ambient.T != T0 && r.physicsChanged && !r.plateChanged, "stale: undo restores ambient");
  check(s.cycleStale && s.cycleInputRevision == cycleRev + 1 && s.plateInputRevision == plateRev,
        "stale: a restored ambient advances only the cycle revision and marks stale (result exists)");

  // Plate: as today's Plate Lab undo does.
  s.beginDocumentEdit();
  s.plate.hCoolant = 7777;
  s.markPlateInputChanged();
  check(s.commitDocumentEdit() && s.undoLabel() == "Plate edit",
        "stale: an unmarked plate change is a step (the Plate Lab rule)");
  s.plate.result = std::make_shared<PlateSimResult>();
  plateRev = s.plateInputRevision;
  r = s.undoEdit();
  check(r.plateChanged && !r.physicsChanged && s.plate.hCoolant != 7777,
        "stale: undo of a plate edit reports a plate change");
  check(!s.plate.result && s.plateInputRevision > plateRev,
        "stale: a restored plate resets the plate result and advances the plate revision");
}

// ---------------------------------------------------------------------------------------------
// History never feeds dirty: the value-based documentDirty() reads the restored values.
// ---------------------------------------------------------------------------------------------
void testDirtyIsValueBased() {
  AppState s;
  loadFixture(s);
  check(!s.documentDirty(), "dirty: the loaded fixture reads clean");
  s.beginDocumentEdit();
  s.deleteNode("demo1-cond");
  check(s.commitDocumentEdit() && s.documentDirty(), "dirty: the delete reads dirty");
  s.undoEdit();
  check(!s.documentDirty(), "dirty: undo back to the saved values reads clean");
  s.redoEdit();
  check(s.documentDirty(), "dirty: redo reads dirty again");
}

// ---------------------------------------------------------------------------------------------
// The PlateEdit methods are wrappers over the one document history; the apply methods mark.
// ---------------------------------------------------------------------------------------------
void testPlateWrappersAndApply() {
  AppState s;
  loadFixture(s);
  s.beginPlateEdit();
  s.deleteNode("demo1-txv");
  check(s.commitPlateEdit() && s.canUndoPlateEdit() && s.canUndo(),
        "wrappers: a marked graph edit inside the plate transaction is a document step");
  check(s.undoPlateEdit() && findNode(s, "demo1-txv") != nullptr && s.canRedoPlateEdit(),
        "wrappers: undoPlateEdit restores it through the document history");
  check(s.redoPlateEdit() && findNode(s, "demo1-txv") == nullptr, "wrappers: redoPlateEdit re-applies it");
  check(!s.redoPlateEdit(), "wrappers: nothing left to redo");

  // applyPlateToLoop marks first, so its label wins over updateNodeData's.
  AppState a;
  loadFixture(a);
  auto result = std::make_shared<PlateSimResult>();
  result->ok = true;
  PlateChannelsResult channels;
  channels.duty = 321.0;
  channels.totalDP = 1500.0;
  result->channels = channels;
  a.plate.result = result;
  a.plate.resultInputRevision = a.plateInputRevision;
  a.beginDocumentEdit();
  const auto applied = a.applyPlateToLoop();
  check(applied.ok, "apply: applyPlateToLoop succeeds on the fixture's single cold plate");
  check(a.commitDocumentEdit() && a.undoLabel() == "Apply plate to loop" &&
            a.editHistoryStats().undoDepth == 1,
        "apply: Apply plate to loop is one step under its own label");
  a.undoEdit();
  check(std::get<ColdPlateData>(findNode(a, "demo1-plate")->data).Q != 321.0,
        "apply: undo restores the cold plate's previous duty");

  // A refused apply marks but changes nothing: no step.
  AppState refused;
  loadFixture(refused);
  refused.beginDocumentEdit();
  check(!refused.applyPlateLoopToLoop().ok && !refused.applySecondaryLoopToEvaporator().ok,
        "apply: the loop apply paths refuse without a loop result");
  check(refused.hasPendingUserEdit() && !refused.commitDocumentEdit() && !refused.canUndo(),
        "apply: a refused apply pushes nothing");
}

// ---------------------------------------------------------------------------------------------
// Step 1B.2: the doc companion. Fixture with an unknown key on the 2nd node (spec test 1).
// ---------------------------------------------------------------------------------------------
using ojson = nlohmann::ordered_json;

std::string fixtureWithVendorNote() {
  ojson doc = ojson::parse(fixtureText());
  bool tagged = false;
  for (ojson& n : doc["nodes"]) {
    if (n.value("id", std::string{}) == "demo1-cond") {
      n["vendorNote"] = "keep";
      tagged = true;
    }
  }
  if (!tagged) fail("fixture has demo1-cond", kFixture);
  return doc.dump(2);
}

void loadVendorFixture(AppState& s) {
  const auto r = s.loadDesign(fixtureWithVendorNote());
  if (!r.ok) fail("vendor fixture loads", r.error);
  settleWorkshopRoutes(s);  // E17 1B.3 (WIP, see the stop report): the spec's settled start
}

std::string readFileBytes(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in.good()) fail("saved file readable", path.string());
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

// demo1-cond is node `index` of the serialized design and still carries vendorNote "keep".
bool condAtWithNote(const std::string& bytes, std::size_t index) {
  const ojson doc = ojson::parse(bytes);
  const ojson& ns = doc["nodes"];
  return ns.is_array() && ns.size() > index && ns[index].value("id", std::string{}) == "demo1-cond" &&
         ns[index].value("vendorNote", std::string{}) == "keep";
}

// The settle helper the spec runs before S0 is 1B.3's (with the workshop slice and the settle on
// restore). Without it the fixture is taken as loaded: deleteNode leaves the Workshop state alone,
// so the workshop subtree is the companion's to restore and nothing here regenerates routes.
// ---------------------------------------------------------------------------------------------
// Acceptance test 1: delete, save, undo restores the file bytes.
// ---------------------------------------------------------------------------------------------
void testDeleteSaveUndoBytes() {
  AppState s;
  loadVendorFixture(s);
  const std::string s0 = s.serializeDesign();
  check(condAtWithNote(s0, 1), "test 1: S0 has demo1-cond 2nd with vendorNote");

  s.beginDocumentEdit();
  s.deleteNode("demo1-cond");
  check(s.commitDocumentEdit(), "test 1: the delete commits a step");
  const std::string s1 = s.serializeDesign();  // the save between the edit and the undo
  check(s1 != s0 && s1.find("vendorNote") == std::string::npos,
        "test 1: S1 has no demo1-cond and no vendorNote (patchGraph erased the node)");

  const RestoreReport u = s.undoEdit();
  check(u.label == "Delete condenser", "test 1: undo acts on the delete");
  const std::string afterUndo = s.serializeDesign();
  check(afterUndo == s0, "test 1: after undo serializeDesign() equals S0 byte for byte");
  check(condAtWithNote(afterUndo, 1),
        "test 1: demo1-cond is the 2nd node again and vendorNote is present");

  s.redoEdit();
  check(s.serializeDesign() == s1, "test 1: after redo serializeDesign() equals S1 byte for byte");
  s.undoEdit();
  check(s.serializeDesign() == s0, "test 1: a second undo after the redo equals S0 again");

  // Without a save in between, the backing document never lost the node: still S0.
  AppState plain;
  loadVendorFixture(plain);
  const std::string p0 = plain.serializeDesign();
  plain.beginDocumentEdit();
  plain.deleteNode("demo1-cond");
  check(plain.commitDocumentEdit(), "test 1: delete without a save commits");
  plain.undoEdit();
  check(plain.serializeDesign() == p0, "test 1: undo with no save in between equals S0");

  // Two steps with a save after each: undo both reaches S0 through the first step's companion.
  AppState two;
  loadVendorFixture(two);
  const std::string t0 = two.serializeDesign();
  two.beginDocumentEdit();
  two.deleteNode("demo1-cond");
  check(two.commitDocumentEdit(), "test 1: first step (delete) commits");
  const std::string t1 = two.serializeDesign();
  two.beginDocumentEdit();
  two.moveNode("demo1-txv", Vec2{-40.0, 12.5});
  check(two.commitDocumentEdit(), "test 1: second step (move) commits");
  const std::string t2 = two.serializeDesign();
  two.undoEdit();
  check(two.serializeDesign() == t1, "test 1: undo of the move equals the first save");
  two.undoEdit();
  check(two.serializeDesign() == t0, "test 1: undo of both equals S0");
  two.redoEdit();
  two.redoEdit();
  check(two.serializeDesign() == t2, "test 1: redo of both equals the second save");

  // A save inside the step's own transaction: `before` keeps the companion it began with.
  AppState inner;
  loadVendorFixture(inner);
  const std::string i0 = inner.serializeDesign();
  inner.beginDocumentEdit();
  inner.deleteNode("demo1-cond");
  const std::string i1 = inner.serializeDesign();
  check(inner.commitDocumentEdit(), "test 1: delete and save in one transaction commit");
  inner.undoEdit();
  check(inner.serializeDesign() == i0, "test 1: undo of a delete saved in its own frame equals S0");
  inner.redoEdit();
  check(inner.serializeDesign() == i1, "test 1: redo equals the in-frame save");
}

// ---------------------------------------------------------------------------------------------
// Acceptance test 2: undo to the save point reads clean. The save goes through 1A's save path
// as the shell's saveWindowDesign runs it (saveDesignFileAtomic, then markDocumentSaved);
// afterDocumentSaved is the shell's hook list and 1B registers nothing there.
// ---------------------------------------------------------------------------------------------
bool saveThrough1A(AppState& s, const std::filesystem::path& path) {
  std::string error;
  if (!saveDesignFileAtomic(s, path.string(), error)) {
    fail("test 2: save path writes the design", error);
    return false;
  }
  s.markDocumentSaved();
  return true;
}

void testUndoToSavePointClean() {
  // ctest runs each test in its own build directory, so the file stays inside this worktree.
  const std::filesystem::path path =
      std::filesystem::current_path() / "edit_history_save_point.design.json";
  AppState s;
  loadVendorFixture(s);
  saveThrough1A(s, path);
  const std::string saved = readFileBytes(path);
  check(!s.documentDirty(), "test 2: the design reads clean after the save");

  s.beginDocumentEdit();
  s.deleteNode("demo1-cond");
  check(s.commitDocumentEdit(), "test 2: the delete commits");
  check(s.documentDirty(), "test 2: dirty after the delete");
  s.undoEdit();
  check(!s.documentDirty(), "test 2: clean after undo to the save point");
  check(s.serializeDesign() == saved, "test 2: serializeDesign() equals the saved bytes after undo");
  s.redoEdit();
  check(s.documentDirty(), "test 2: dirty again after redo");

  // Save the deleted state, undo, save (the manual script's step 8): the history follows the
  // saved bytes both ways and never moves the save point itself.
  saveThrough1A(s, path);
  const std::string savedDeleted = readFileBytes(path);
  check(!s.documentDirty(), "test 2: clean after saving the deleted state");
  s.undoEdit();
  check(s.documentDirty(), "test 2: undo past the new save point reads dirty");
  check(s.serializeDesign() == saved, "test 2: ... and serializes to the first save's bytes");
  s.redoEdit();
  check(!s.documentDirty() && s.serializeDesign() == savedDeleted,
        "test 2: redo back to the second save point reads clean with its bytes");

  std::error_code ignored;
  std::filesystem::remove(path, ignored);
}

// ---------------------------------------------------------------------------------------------
// The doc companion's own rules: copied only when the backing document moved, token-exact, and
// counted in the non-geometry budget.
// ---------------------------------------------------------------------------------------------
void testDocCompanionRules() {
  AppState s;
  loadVendorFixture(s);
  s.beginDocumentEdit();
  check(!s.commitDocumentEdit(), "doc: the first frame pushes nothing");

  // A save that changed nothing in the subtrees is compared, not copied; idle frames after it
  // read nothing.
  const EditHistoryStats c0 = s.editHistoryStats();
  (void)s.serializeDesign();
  (void)s.serializeDesign();
  for (int frame = 0; frame < 50; ++frame) {
    s.beginDocumentEdit();
    check(!s.commitDocumentEdit(), "doc: a frame after a save pushes nothing");
  }
  const EditHistoryStats c1 = s.editHistoryStats();
  check(c1.captures == c0.captures && c1.keyBuilds == c0.keyBuilds,
        "doc: a save that changed no subtree copies nothing (the companion keeps its pointer)");

  // A save never makes a step, and the companion never feeds dirty.
  check(!s.canUndo() && !s.documentDirty(), "doc: saves alone make no step and read clean");

  // The companion's bytes count in the 16 MiB budget for the non-geometry slices.
  s.beginDocumentEdit();
  s.deleteNode("demo1-cond");
  check(s.commitDocumentEdit(), "doc: delete commits");
  const ojson loaded = ojson::parse(fixtureWithVendorNote());
  const std::size_t compact =
      loaded["nodes"].dump().size() + loaded["edges"].dump().size() + loaded["workshop"].dump().size();
  check(s.editHistoryStats().otherBytes > compact,
        "doc: the undo state's companion estimate counts in otherBytes");

  // Helpers: token-exact compare, write-back keeps a key's place, absent keys are erased.
  const ojson a = ojson::parse(R"({"version":5,"nodes":[{"id":"n","x":1}],"edges":[],"tail":true})");
  const ojson b = ojson::parse(R"({"version":5,"nodes":[{"id":"n","x":1.0}],"edges":[],"tail":true})");
  const auto slice = captureDocSlice(a);
  check(sameDocSlice(*slice, a) && !sameDocSlice(*slice, b),
        "doc: the compare is token-exact (1 differs from 1.0, unlike nlohmann's ==)");
  check(!slice->workshop.has_value(), "doc: an absent workshop key is recorded as absent");
  ojson target = ojson::parse(
      R"({"version":5,"nodes":[],"edges":[{"id":"e"}],"tail":true,"workshop":{"routes":{}}})");
  writeBackDocSlice(*slice, target);
  check(target.dump() == R"({"version":5,"nodes":[{"id":"n","x":1}],"edges":[],"tail":true})",
        "doc: write-back restores the subtrees in place and erases the absent workshop key");
  const ojson neg0 = ojson::parse(R"({"nodes":[-0.0],"edges":[]})");
  const ojson pos0 = ojson::parse(R"({"nodes":[0.0],"edges":[]})");
  check(!sameDocSlice(*captureDocSlice(neg0), pos0), "doc: -0.0 and 0.0 differ, as their dumps do");
}

void run() {
  testHeadlessRecordsNothing();
  testRewireOccupiedPort();
  testCoalescingAndDerivedWrites();
  testBoundsAndSerial();
  testOtherBytesBudget();
  testRecordingRules();
  testRestoreStaleness();
  testDirtyIsValueBased();
  testPlateWrappersAndApply();
  testDeleteSaveUndoBytes();
  testUndoToSavePointClean();
  testDocCompanionRules();
}

}  // namespace

int main() {
  try {
    run();
  } catch (const std::exception& e) {
    fail("edit history test threw", e.what());
  }
  return exitCode();
}
