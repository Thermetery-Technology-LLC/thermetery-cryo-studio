// app::edit_history — the document undo history (E17 spec 1B, step 1B.1: history core with the
// graph, ambient and plate slices). Tests open and commit transactions themselves, as the shell
// does once per frame.
//
// Spec acceptance tests covered here: 3 (rewire onto an occupied port is reversible, route part
// included since 1B.3's workshop slice), 4 (coalescing and derived writes add no steps, the
// writeback tick through the real debounced writeback), 5 (settled line after quick successive
// drags, 1B.3) and 8 (bounds and serial, with the demo replace added by 1B.5). Plus the Recording
// promises the acceptance tests do not spell out, restore staleness and the plate wrappers.
// Step 1B.2 (the doc companion) adds 1 (delete, save, undo restores the file bytes, with an
// unknown-key node) and 2 (undo to the save point reads clean), and the companion's own rules.
// Step 1B.4 (restore order and staleness) adds 6 (solves after a layout undo and after a physics
// undo), the plate-first order and the unmarked Plate Lab load mirror.
// Step 1B.5 (shell integration) adds the demo-replace part of 8 and the ruling-32 property the
// shell's undo item and restore lambda rely on.
// Step 1B.7 ([F] ruling 49) adds the plate subtree of the doc companion (U1: a source and a
// generator block with unknown keys, and a mesh import, each undone across a save) and the
// failed save that leaves the backing document as it was (K1), with its control case.
#include <array>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <sstream>
#include <string>
#include <variant>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "cryo/app/demos.hpp"
#include "cryo/app/graph_types.hpp"
#include "cryo/app/loadmap.hpp"
#include "cryo/app/project_file_io.hpp"
#include "cryo/app/tubes/resolveRoute.hpp"
#include "cryo/app/tubes/writeback.hpp"
#include "cryo/app/workshop/camera.hpp"
#include "cryo/app/workshop/interaction.hpp"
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
  settleWorkshopRoutes(s);  // the spec's settled start (S0 = serializeDesign() after the settle)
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
std::string workshopOf(const AppState& s) {
  return graph_io::workshopSectionToOjson(WorkshopFileSection{s.workshop.transforms, s.workshop.routes})
      .dump();
}
const PartEdge* findEdge(const AppState& s, const std::string& id) {
  for (const PartEdge& e : s.edges)
    if (e.id == id) return &e;
  return nullptr;
}

// The line a writeback would write for `route` on edge `edgeId` right now.
std::optional<LineSpec> derivedLineOf(const AppState& s, const std::string& edgeId,
                                      const TubeRoute& route) {
  const PartEdge* edge = findEdge(s, edgeId);
  if (edge == nullptr) return std::nullopt;
  const auto resolved = tubes::resolveRoute(*edge, route, s.nodes, s.workshop.transforms);
  if (!resolved) return std::nullopt;
  return tubes::deriveLineSpec(resolved->geometry, resolved->gauge);
}

// True when every routed edge's line equals deriveLineSpec of its resolved route.
bool allLinesSettled(const AppState& s) {
  for (const PartEdge& e : s.edges) {
    const TubeRoute* r = s.workshop.routes.find(e.id);
    if (r == nullptr) continue;
    const auto want = derivedLineOf(s, e.id, *r);
    if (want && !tubes::lineSpecEquals(e.line, want)) return false;
  }
  return true;
}

// A manual route whose first waypoint moved 2 cm in y: a change the settle keeps, because the
// edge's line can be derived from it (an arbitrary line would be rewritten by the next settle).
constexpr const char* kManualEdge = "demo1-e-comp-cond";
TubeRoute movedManualRoute(const AppState& s) {
  const TubeRoute* base = s.workshop.routes.find(kManualEdge);
  if (base == nullptr || base->waypoints.empty()) fail("fixture has the manual route", kManualEdge);
  TubeRoute moved = base ? *base : TubeRoute{};
  if (!moved.waypoints.empty()) moved.waypoints[0][1] += 0.02;
  return moved;
}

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
  const std::string workshopBefore = workshopOf(s);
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
  // The route part (1B.3): the workshop slice brings back what the absorbed syncToGraph frame
  // pruned, and drops the route that frame seeded for the new edge.
  const TubeRoute* route = s.workshop.routes.find("demo1-e-comp-cond");
  check(route != nullptr && route->waypoints.size() == 3 && route->gaugeId == "1/2" &&
            !route->autoRouted,
        "test 3: route demo1-e-comp-cond is back with 3 waypoints, gauge 1/2, autoRouted false");
  check(s.workshop.routes.find(newEdge) == nullptr && !hasEdge(s, newEdge),
        "test 3: the new edge is absent from the edges and from the routes");
  check(s.workshop.routes.find("demo1-e-plate-comp") != nullptr,
        "test 3: the other replaced edge's route is back too");
  check(workshopOf(s) == workshopBefore, "test 3: the workshop section equals the pre-rewire one");
  check(allLinesSettled(s), "test 3: every routed edge's line is settled after the undo");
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
  // A writeback tick, through the real debounced writeback (E17 1B.3). The line it writes must
  // derive from the edge's stored route, or the settle on redo would overwrite it, so the
  // scheduling frame first moves a waypoint of the manual route (an unmarked setRoute, as a
  // routeSync pass would) and schedules the line derived from that route.
  std::unique_ptr<tubes::RouteWriteback> wb = tubes::createRouteWriteback(
      [&s](const std::string& id, const std::optional<LineSpec>& l) { s.setEdgeLine(id, l); });
  const TubeRoute movedRoute = movedManualRoute(s);
  const std::optional<LineSpec> lineBefore = findEdge(s, kManualEdge)->line;
  const std::optional<LineSpec> lineAfter = derivedLineOf(s, kManualEdge, movedRoute);
  check(lineAfter && !tubes::lineSpecEquals(lineBefore, lineAfter),
        "test 4: the moved waypoint changes the derived line, so the tick has something to write");
  s.beginDocumentEdit();
  setRoute(s.workshop, kManualEdge, movedRoute);
  {
    const auto resolved =
        tubes::resolveRoute(*findEdge(s, kManualEdge), movedRoute, s.nodes, s.workshop.transforms);
    check(resolved.has_value(), "test 4: the moved route resolves");
    if (resolved) wb->schedule(kManualEdge, resolved->geometry, resolved->gauge, 1000);
  }
  check(!s.hasPendingUserEdit() && !s.commitDocumentEdit(),
        "test 4: the scheduling frame (route change, no mark) pushes nothing");
  s.beginDocumentEdit();
  wb->tick(1000 + tubes::kWritebackDebounceMs - 1);
  check(tubes::lineSpecEquals(findEdge(s, kManualEdge)->line, lineBefore),
        "test 4: a tick before the 300 ms deadline writes nothing");
  check(!s.commitDocumentEdit(), "test 4: the early tick frame pushes nothing");
  s.beginDocumentEdit();
  wb->tick(1000 + tubes::kWritebackDebounceMs);
  check(!s.hasPendingUserEdit(), "test 4: a writeback tick never marks");
  check(tubes::lineSpecEquals(findEdge(s, kManualEdge)->line, lineAfter),
        "test 4: the tick at the deadline writes the derived line");
  check(!s.commitDocumentEdit(), "test 4: a writeback tick pushes nothing");
  wb->dispose();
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
  const TubeRoute* redoneRoute = s.workshop.routes.find(kManualEdge);
  check(redoneRoute != nullptr && redoneRoute->waypoints == movedRoute.waypoints,
        "test 4: redo returns the absorbed route change");
  check(tubes::lineSpecEquals(findEdge(s, kManualEdge)->line, lineAfter),
        "test 4: redo returns the absorbed writeback line (it derives from the route, so the "
        "settle keeps it)");
  check(s.documentEditSerial() == serial, "test 4: redo restores the move's serial");
}

// ---------------------------------------------------------------------------------------------
// Acceptance test 5: settled line after quick successive drags (1B.3). Real writeback, the real
// interaction machine, the "top" camera.
// ---------------------------------------------------------------------------------------------
cryo::app::Vec3 ndcOf(const workshop::WorkshopCamera& cam, double aspect, const std::array<double, 3>& w) {
  return cryo::app::applyMatrix4(
      cryo::app::applyMatrix4(cryo::app::Vec3(w[0], w[1], w[2]), workshop::viewMatrix(cam)),
      workshop::projectionMatrix(cam, aspect));
}

struct DragRig {
  AppState& s;
  workshop::WorkshopCamera cam;
  std::unique_ptr<tubes::RouteWriteback> wb;
  workshop::InteractionState is;
  workshop::InteractionContext ctx;

  explicit DragRig(AppState& state)
      : s(state), cam(*workshop::cameraPreset("top")),
        wb(tubes::createRouteWriteback(
            [&state](const std::string& id, const std::optional<LineSpec>& l) {
              state.setEdgeLine(id, l);
            })) {
    s.view = AppView::Workshop;
    ctx.app = &s;
    ctx.workshop = &s.workshop;
    ctx.camera = &cam;
    ctx.writeback = wb.get();
    ctx.aspect = 1.5;
  }
  // Select the tube, press on its waypoint 0 and release 6 cm away. Returns true if the press
  // armed a waypoint drag (so an aim that missed fails loudly in the caller).
  bool dragWaypoint0(const std::string& edgeId, double nowMs) {
    ctx.nowMs = nowMs;
    select(s.workshop, WorkshopSelection{WorkshopSelection::Kind::Tube, edgeId, std::nullopt});
    const TubeRoute* r = s.workshop.routes.find(edgeId);
    if (r == nullptr || r->waypoints.empty()) return false;
    const std::array<double, 3> w = r->waypoints[0];
    const cryo::app::Vec3 down = ndcOf(cam, ctx.aspect, w);
    workshop::PointerEvent ev;
    ev.type = workshop::PointerEvent::Type::Down;
    ev.ndcX = down.x;
    ev.ndcY = down.y;
    handlePointer(is, ctx, ev);
    const bool armed = is.mode == workshop::InteractionState::Mode::DragWaypoint;
    const cryo::app::Vec3 to = ndcOf(cam, ctx.aspect, {w[0] + 0.06, w[1], w[2] + 0.06});
    ev.type = workshop::PointerEvent::Type::Move;
    ev.ndcX = to.x;
    ev.ndcY = to.y;
    handlePointer(is, ctx, ev);
    ev.type = workshop::PointerEvent::Type::Up;
    handlePointer(is, ctx, ev);
    return armed;
  }
  void destroyWriteback() {  // as workshopViewUnmounted does
    wb->flushAll();
    wb->dispose();
    wb.reset();
  }
};

void testSettledLineAfterQuickDrags() {
  const std::string manual = kManualEdge;       // waypoints 3, gauge 1/2
  const std::string autoEdge = "demo1-e-txv-plate";
  AppState s;
  loadFixture(s);
  const std::vector<std::array<double, 3>> manual0 = s.workshop.routes.find(manual)->waypoints;
  const std::vector<std::array<double, 3>> auto0 = s.workshop.routes.find(autoEdge)->waypoints;
  const bool autoWas = s.workshop.routes.find(autoEdge)->autoRouted;
  check(autoWas, "test 5: the second tube starts auto-routed");

  DragRig rig(s);
  // Frame 1 at nowMs 0: drag the manual tube's waypoint 0, flush, commit.
  s.beginDocumentEdit();
  check(rig.dragWaypoint0(manual, 0), "test 5: frame 1 press armed a waypoint drag");
  rig.wb->flushAll();
  check(s.commitDocumentEdit() && s.undoLabel() == "Move tube route",
        "test 5: frame 1 commits one 'Move tube route' step");
  const std::vector<std::array<double, 3>> manual1 = s.workshop.routes.find(manual)->waypoints;
  check(manual1 != manual0, "test 5: frame 1 moved the manual tube's waypoint");
  // Frame 2 at nowMs 100 (inside A's 300 ms window had it not been flushed): the auto tube.
  s.beginDocumentEdit();
  check(rig.dragWaypoint0(autoEdge, 100), "test 5: frame 2 press armed a waypoint drag");
  rig.wb->flushAll();
  check(s.commitDocumentEdit() && s.editHistoryStats().undoDepth == 2,
        "test 5: frame 2 commits a second step");
  const TubeRoute* autoDragged = s.workshop.routes.find(autoEdge);
  check(autoDragged && !autoDragged->autoRouted && autoDragged->waypoints != auto0,
        "test 5: the drag froze and moved the auto tube");
  rig.destroyWriteback();
  check(allLinesSettled(s), "test 5: both drags flushed, so every line is already settled");

  s.undoEdit();
  check(allLinesSettled(s), "test 5: after undo every routed line equals deriveLineSpec of its route");
  const TubeRoute* a = s.workshop.routes.find(manual);
  const TubeRoute* b = s.workshop.routes.find(autoEdge);
  check(a && a->waypoints == manual1 && !a->autoRouted,
        "test 5: the state is frame 1's: the manual tube's waypoint stays moved");
  check(b && b->autoRouted && b->waypoints == auto0,
        "test 5: ... and the auto tube is auto-routed again with its old waypoints");

  // The case only the settle can pass: a drag committed WITHOUT the flush, the writeback
  // disposed without flushing, then undo and redo. The entry's line was never written.
  AppState u;
  loadFixture(u);
  DragRig rigU(u);
  u.beginDocumentEdit();
  check(rigU.dragWaypoint0(manual, 0), "test 5 (unflushed): the press armed a waypoint drag");
  check(u.commitDocumentEdit(), "test 5 (unflushed): the drag commits without a flush");
  rigU.wb->dispose();  // pending write dropped, as an unmount racing the debounce would
  rigU.wb.reset();
  check(!allLinesSettled(u), "test 5 (unflushed): the dragged edge's line is stale before any restore");
  u.undoEdit();
  check(allLinesSettled(u), "test 5 (unflushed): after undo every line is settled");
  u.redoEdit();
  const TubeRoute* ru = u.workshop.routes.find(manual);
  check(ru && ru->waypoints == manual1,
        "test 5 (unflushed): the redo brings the dragged waypoint back");
  check(allLinesSettled(u),
        "test 5 (unflushed): after redo the dragged edge's line equals the line derived from its route");
}

// ---------------------------------------------------------------------------------------------
// Acceptance test 8: bounds, boundaries and serial (the demo replace is the last block).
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

  // The demo replace. The shell's path is openWindowDemo (apps/cryostudio/window_startup.cpp),
  // which this libs/app test cannot link; it makes exactly these three libs/app calls, and so
  // does the lambda below. The demo's setGraph is not an edit: it pushes nothing.
  const DemoDesign* demo = findDemo("r290-chiller-1kw");
  check(demo != nullptr, "test 8: the r290-chiller-1kw demo exists");
  auto openDemo = [&](AppState& a) {
    a.newDesign(PlateCreationPolicy::NativeQualifiedDefaults);
    a.setGraph(demo->nodes, demo->edges);
    a.markDocumentSaved();
  };
  if (demo != nullptr) {
    for (const bool inOpenTransaction : {false, true}) {
      loadFixture(s);
      s.beginDocumentEdit();
      s.moveNode("demo1-comp", Vec2{401.0, 20.0});
      check(s.commitDocumentEdit(), "test 8 demo: the first edit commits");
      s.beginDocumentEdit();
      s.moveNode("demo1-comp", Vec2{402.0, 20.0});
      check(s.commitDocumentEdit(), "test 8 demo: the second edit commits");
      s.undoEdit();
      check(s.canUndo() && s.canRedo() && !s.undoLabel().empty() && !s.redoLabel().empty(),
            "test 8 demo: both directions exist before the demo replace");
      const uint64_t beforeDemo = s.documentEditSerial();
      if (inOpenTransaction) s.beginDocumentEdit();
      openDemo(s);
      check(!s.commitDocumentEdit(),
            "test 8 demo: the commit after the demo replace pushes nothing");
      check(!s.canUndo() && !s.canRedo() && s.undoLabel().empty() && s.redoLabel().empty(),
            "test 8 demo: the demo replace clears the history and both labels");
      check(s.documentEditSerial() != beforeDemo, "test 8 demo: the demo replace starts a new serial");
      check(!s.documentDirty(), "test 8 demo: the opened demo reads clean");
      s.beginDocumentEdit();
      check(!s.commitDocumentEdit() && !s.canUndo(),
            "test 8 demo: a begin and commit frame after the demo pushes nothing");
    }
  }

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
  // The folded change is one the settle keeps: a waypoint move and the line derived from it
  // (the old check folded an arbitrary 3.5 m line, which the settle on redo rewrites).
  const TubeRoute foldMoved = movedManualRoute(s);
  const std::optional<LineSpec> foldLine = derivedLineOf(s, kManualEdge, foldMoved);
  s.beginDocumentEdit();
  setRoute(s.workshop, kManualEdge, foldMoved);
  s.setEdgeLine(kManualEdge, foldLine);
  check(!s.hasPendingUserEdit() && !s.commitDocumentEdit(),
        "rules: an unmarked value change pushes nothing");
  check(s.editHistoryStats().undoDepth == 1 && s.documentEditSerial() == serial1 &&
            s.undoLabel() == "Move compressor",
        "rules: the top entry keeps its label and serial");
  s.undoEdit();
  s.redoEdit();
  const TubeRoute* foldedRoute = s.workshop.routes.find(kManualEdge);
  check(foldedRoute != nullptr && foldedRoute->waypoints == foldMoved.waypoints &&
            tubes::lineSpecEquals(findEdge(s, kManualEdge)->line, foldLine),
        "rules: the unmarked change was folded into the top entry");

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
// Restore never revives results. 1B.4's rule: a physics change (graphKey without positions, plus
// ambient) or a plate change marks the cycle stale and advances both input revisions; a
// layout-only restore bumps nothing.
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

  // A position-only move: layout, not physics (1B.4: the physics key leaves positions out).
  s.beginDocumentEdit();
  s.moveNode("demo1-txv", Vec2{-3, -3});
  check(s.commitDocumentEdit(), "stale: a move commits");
  s.cycleStale = false;
  cycleRev = s.cycleInputRevision;
  plateRev = s.plateInputRevision;
  r = s.undoEdit();
  check(!r.physicsChanged && !r.plateChanged && !s.cycleStale && s.cycleInputRevision == cycleRev &&
            s.plateInputRevision == plateRev,
        "stale: a layout-only undo is no physics change and bumps nothing (1B.4)");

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
  check(s.cycleStale && s.cycleInputRevision == cycleRev + 1 && s.plateInputRevision > plateRev,
        "stale: a restored ambient advances both input revisions once and marks stale (result exists)");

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
  settleWorkshopRoutes(s);  // the spec's settled start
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

// Both fixture loaders run the settle helper right after the load (the spec's "run the settle
// helper, S0 = serializeDesign()"), outside any transaction. A restore runs the same settle, which
// derives lines from the routes its entry holds and never re-routes ([F] ruling 35).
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
// 1B.3 (the spec lists it as not verified): is the loaded fixture already a settle fixpoint?
// ---------------------------------------------------------------------------------------------
void testFixtureSettleFixpoint() {
  for (const bool vendor : {false, true}) {
    AppState s;
    const auto r = s.loadDesign(vendor ? fixtureWithVendorNote() : fixtureText());
    if (!r.ok) fail("fixpoint fixture loads", r.error);
    const std::string g0 = graphOf(s);
    const std::string w0 = workshopOf(s);
    const bool lines0 = allLinesSettled(s);
    settleWorkshopRoutes(s);
    const bool fixpoint = graphOf(s) == g0 && workshopOf(s) == w0;
    // Recorded in the evidence: the answer for this fixture as loaded.
    std::fprintf(stderr, "fixpoint: %s fixture %s a settle fixpoint (lines settled as loaded: %s)\n",
                 vendor ? "vendor" : "plain", fixpoint ? "IS" : "is NOT", lines0 ? "yes" : "no");
    check(allLinesSettled(s), "fixpoint: after one settle every routed line is settled");
    const std::string g1 = graphOf(s);
    const std::string w1 = workshopOf(s);
    settleWorkshopRoutes(s);
    check(graphOf(s) == g1 && workshopOf(s) == w1, "fixpoint: a second settle changes nothing");
  }
  // A design whose Workshop was never opened has no routes: the settle returns at once.
  AppState empty;
  empty.addPart(PartKind::Compressor, Vec2{0, 0});
  const uint64_t cycleRev = empty.cycleInputRevision;
  settleWorkshopRoutes(empty);
  check(empty.cycleInputRevision == cycleRev && empty.workshop.routes.empty(),
        "settle: no routes, nothing touched");
}

// ---------------------------------------------------------------------------------------------
// [F] ruling 35: a restore reproduces the routes its entry holds; the settle never re-routes.
// ---------------------------------------------------------------------------------------------
void testRestoreKeepsAutoRoutes() {
  AppState s;
  loadFixture(s);
  const std::string autoA = "demo1-e-txv-plate";
  const std::string autoB = "demo1-e-plate-comp";
  const TubeRoute* a0 = s.workshop.routes.find(autoA);
  const TubeRoute* b0 = s.workshop.routes.find(autoB);
  check(a0 && b0 && a0->autoRouted && b0->autoRouted, "ruling 35: the two tubes are auto-routed");
  if (!a0 || !b0) return;
  const std::vector<std::array<double, 3>> wa = a0->waypoints;
  const std::vector<std::array<double, 3>> wb = b0->waypoints;

  s.beginDocumentEdit();
  s.deleteNode("demo1-cond");
  check(s.commitDocumentEdit(), "ruling 35: the delete commits");
  const std::string bytes = s.serializeDesign();
  s.undoEdit();
  s.redoEdit();
  const TubeRoute* a1 = s.workshop.routes.find(autoA);
  const TubeRoute* b1 = s.workshop.routes.find(autoB);
  check(a1 && b1 && a1->autoRouted && b1->autoRouted && a1->waypoints == wa && b1->waypoints == wb,
        "ruling 35: the two remaining auto-routed tubes keep the waypoints they had");
  check(s.serializeDesign() == bytes,
        "ruling 35: after undo and redo serializeDesign() equals the bytes taken before the undo");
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

// ---------------------------------------------------------------------------------------------
// Step 1B.7 ([F] ruling 49, U1): the doc companion covers the plate subtree without the value
// of plate.geometry. Each case: S0, the edit, a save, undo; the save after the undo writes S0
// byte for byte (unknown keys included), and redo writes the save taken after the edit.
// ---------------------------------------------------------------------------------------------

// Case 1: a heat source with an unknown key deleted in Plate Lab (applyLoadSources, the store
// rule every source edit takes), the reviewers' probe 1.
void testPlateSourceUnknownKeyAcrossSave() {
  ojson doc = ojson::parse(fixtureText());
  ojson& sources = doc["plate"]["load"]["sources"];
  if (!sources.is_array() || sources.empty()) fail("U1 case 1: fixture has a heat source", kFixture);
  ojson extra = sources[0];
  extra["label"] = "vrm";
  extra["x"] = 0.05;
  extra["vendorTag"] = "keep-me";
  sources.push_back(extra);
  sources[0]["vendorTag0"] = "keep-0";
  AppState s;
  const auto r = s.loadDesign(doc.dump(2));
  if (!r.ok) fail("U1 case 1: design loads", r.error);
  settleWorkshopRoutes(s);
  const std::string s0 = s.serializeDesign();
  check(s0.find("keep-me") != std::string::npos, "U1 case 1: S0 carries the source's unknown key");

  s.beginDocumentEdit();
  std::vector<HeatSourceRect> next = s.plate.load.sources;
  next.pop_back();
  applyLoadSources(s, next);
  check(s.commitDocumentEdit(), "U1 case 1: deleting the source commits a step");
  const std::string s1 = s.serializeDesign();  // the save between the edit and the undo
  check(s1.find("keep-me") == std::string::npos, "U1 case 1: the save after the delete drops it");

  s.beginDocumentEdit();  // the shell's next frame
  const RestoreReport u = s.undoEdit();
  check(u.plateChanged && s.plate.load.sources.size() == 2, "U1 case 1: undo restores the source");
  const std::string afterUndo = s.serializeDesign();
  check(afterUndo == s0, "U1 case 1: the save after the undo equals S0 byte for byte");
  check(afterUndo.find("keep-me") != std::string::npos && afterUndo.find("keep-0") != std::string::npos,
        "U1 case 1: ... with both unknown keys");
  s.redoEdit();
  check(s.serializeDesign() == s1, "U1 case 1: redo equals the save after the delete");
  s.undoEdit();
  check(s.serializeDesign() == s0, "U1 case 1: undo after the redo equals S0 again");
}

// Case 2: a readable plate.generator block with an unknown key, detached (E18 ruling 35(c) keeps
// such keys through an edit), the reviewers' probe 4.
void testGeneratorUnknownKeyAcrossSave() {
  std::string file;
  {
    AppState a;
    a.newDesign(PlateCreationPolicy::NativeQualifiedDefaults);
    a.createColdPlate(cryo::plate::ColdPlatePattern::Parallel);
    ojson d = ojson::parse(a.serializeDesign());
    if (!d["plate"].contains("generator")) fail("U1 case 2: the new cold plate has a generator block", "");
    d["plate"]["generator"]["vendorNote"] = "from a later version";
    file = d.dump(2);
  }
  AppState s;
  const auto r = s.loadDesign(file);
  if (!r.ok) fail("U1 case 2: design loads", r.error);
  const std::string s0 = s.serializeDesign();
  check(s0.find("vendorNote") != std::string::npos, "U1 case 2: S0 keeps the block's unknown key");

  s.beginDocumentEdit();
  s.detachColdPlateGenerator();
  check(s.commitDocumentEdit() && s.undoLabel() == "Detach cold plate", "U1 case 2: Detach is a step");
  const std::string s1 = s.serializeDesign();
  check(s1.find("\"generator\"") == std::string::npos, "U1 case 2: the save after Detach has no block");

  s.beginDocumentEdit();
  s.undoEdit();
  check(s.plate.generator.has_value(), "U1 case 2: undo brings the block back");
  const std::string afterUndo = s.serializeDesign();
  check(afterUndo == s0, "U1 case 2: the save after the undo equals S0 byte for byte");
  check(afterUndo.find("vendorNote") != std::string::npos, "U1 case 2: ... with the unknown key");
  s.redoEdit();
  check(s.serializeDesign() == s1, "U1 case 2: redo equals the save after Detach");
}

TriangleMesh boxMesh(double x1, double y1, double z1) {
  const std::array<std::array<double, 3>, 8> c{{
      {0, 0, 0}, {x1, 0, 0}, {x1, y1, 0}, {0, y1, 0},
      {0, 0, z1}, {x1, 0, z1}, {x1, y1, z1}, {0, y1, z1},
  }};
  const int faces[6][4] = {
      {0, 1, 2, 3}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7},
  };
  TriangleMesh m;
  auto push = [&](int i) {
    for (std::size_t a = 0; a < 3; ++a)
      m.positions.push_back(static_cast<float>(c[static_cast<std::size_t>(i)][a]));
  };
  for (const auto& f : faces) {
    push(f[0]); push(f[1]); push(f[2]);
    push(f[0]); push(f[2]); push(f[3]);
  }
  return m;
}

// Case 3: a mesh import undone across a save. The design is a generated cold plate whose
// generator block, geometry object and heat source each carry a key this build does not model;
// the import replaces the mesh and drops the generator block (clear-on-replace, E18 2A.3).
// After the save the backing document's plate.geometry belongs to the new mesh while the
// restored model holds the old one: the restore keeps that geometry object in its place and the
// next save rewrites its owned members (positions, sourceName, ...) from the restored mesh, so S0
// comes back with all three unknown keys.
void testMeshImportUndoneAcrossSave() {
  std::string file;
  {
    AppState a;
    a.newDesign(PlateCreationPolicy::NativeQualifiedDefaults);
    a.createColdPlate(cryo::plate::ColdPlatePattern::Parallel);
    ojson d = ojson::parse(a.serializeDesign());
    if (!d["plate"].contains("geometry") || !d["plate"]["geometry"].is_object() ||
        !d["plate"].contains("generator"))
      fail("U1 case 3: the design carries plate.geometry and plate.generator", "");
    d["plate"]["generator"]["vendorNote"] = "keep-generator";
    d["plate"]["geometry"]["vendorGeom"] = "keep-geometry";
    d["plate"]["load"]["sources"][0]["vendorTag"] = "keep-source";
    file = d.dump(2);
  }
  AppState s;
  const auto r = s.loadDesign(file);
  if (!r.ok) fail("U1 case 3: design loads", r.error);
  const std::string s0 = s.serializeDesign();
  check(s0.find("keep-geometry") != std::string::npos && s0.find("keep-source") != std::string::npos &&
            s0.find("keep-generator") != std::string::npos,
        "U1 case 3: S0 keeps the three unknown keys");
  const auto oldMesh = s.plate.rawImport ? s.plate.rawImport : s.plate.mesh;

  s.beginDocumentEdit();
  s.importPlateMesh(std::make_shared<const TriangleMesh>(boxMesh(0.05, 0.02, 0.012)), "other.stl");
  check(s.commitDocumentEdit(), "U1 case 3: the import commits a step");
  const std::string s1 = s.serializeDesign();
  check(s1 != s0 && s1.find("other.stl") != std::string::npos && s1.find("keep-generator") == std::string::npos,
        "U1 case 3: the save after the import writes the new geometry and no generator block");

  s.beginDocumentEdit();
  s.undoEdit();
  const auto restored = s.plate.rawImport ? s.plate.rawImport : s.plate.mesh;
  check(restored == oldMesh, "U1 case 3: undo restores the old mesh (shared, not copied)");
  check(s.plate.generator.has_value(), "U1 case 3: undo brings the generator block back");
  const std::string afterUndo = s.serializeDesign();
  check(afterUndo == s0, "U1 case 3: the save after the undo equals S0 byte for byte");
  check(afterUndo.find("keep-generator") != std::string::npos,
        "U1 case 3: ... with the generator block's unknown key");
  s.redoEdit();
  check(s.serializeDesign() == s1, "U1 case 3: redo equals the save after the import");
  s.undoEdit();
  check(s.serializeDesign() == s0, "U1 case 3: undo after the redo equals S0 again");

  // The geometry never enters the companion: one more save of the import state copies the plate
  // subtree only, so the estimate stays far below the positions' own size.
  const ojson saved = ojson::parse(s0);
  const auto slice = captureDocSlice(saved);
  check(slice->plate.has_value() && (*slice->plate)["geometry"].is_null(),
        "U1 case 3: the companion's plate holds a null geometry placeholder");
  check(sameDocSlice(*slice, saved), "U1 case 3: the companion compares equal to its own document");
}

// The plate part's helpers: geometry compared by position only, the present geometry moved into
// the placeholder on write-back, a null kept when the document has none, and the byte estimate
// without the geometry.
void testDocCompanionPlateRules() {
  const ojson a = ojson::parse(
      R"({"nodes":[],"edges":[],"plate":{"hCoolant":1,"geometry":{"positions":[1.0,2.0]},"tail":{"k":1}}})");
  const auto slice = captureDocSlice(a);
  check(slice->plate.has_value() && slice->plate->dump() == R"({"hCoolant":1,"geometry":null,"tail":{"k":1}})",
        "plate: the companion keeps every member in place with a null geometry");
  const ojson otherGeometry = ojson::parse(
      R"({"nodes":[],"edges":[],"plate":{"hCoolant":1,"geometry":{"positions":[9.0]},"tail":{"k":1}}})");
  check(sameDocSlice(*slice, otherGeometry), "plate: a different geometry value compares equal");
  const ojson moved = ojson::parse(
      R"({"nodes":[],"edges":[],"plate":{"geometry":{"positions":[1.0,2.0]},"hCoolant":1,"tail":{"k":1}}})");
  check(!sameDocSlice(*slice, moved), "plate: a geometry at another position differs");
  const ojson token = ojson::parse(
      R"({"nodes":[],"edges":[],"plate":{"hCoolant":1.0,"geometry":{"positions":[1.0,2.0]},"tail":{"k":1}}})");
  check(!sameDocSlice(*slice, token), "plate: the other members compare token for token");

  ojson target = ojson::parse(
      R"({"nodes":[],"edges":[],"plate":{"hCoolant":7,"geometry":{"positions":[5.0],"x":1}},"z":0})");
  writeBackDocSlice(*slice, target);
  check(target.dump() ==
            R"({"nodes":[],"edges":[],"plate":{"hCoolant":1,"geometry":{"positions":[5.0],"x":1},"tail":{"k":1}},"z":0})",
        "plate: write-back restores the members and keeps the document's present geometry in place");
  ojson noGeometry = ojson::parse(R"({"nodes":[],"edges":[],"plate":{"hCoolant":7}})");
  writeBackDocSlice(*slice, noGeometry);
  check(noGeometry.dump() == R"({"nodes":[],"edges":[],"plate":{"hCoolant":1,"geometry":null,"tail":{"k":1}}})",
        "plate: with no geometry in the document the placeholder stays null");
  const auto none = captureDocSlice(ojson::parse(R"({"nodes":[],"edges":[]})"));
  ojson erase = ojson::parse(R"({"nodes":[],"edges":[],"plate":{"hCoolant":7}})");
  writeBackDocSlice(*none, erase);
  check(!erase.contains("plate"), "plate: an absent plate is erased, as the other subtrees are");

  ojson big = a;
  big["plate"]["geometry"]["positions"] = ojson::array();
  for (int i = 0; i < 100000; ++i) big["plate"]["geometry"]["positions"].push_back(0.5 * i);
  check(captureDocSlice(big)->bytes == slice->bytes,
        "plate: the byte estimate does not count the geometry (the mesh has its own budget)");
}

// ---------------------------------------------------------------------------------------------
// Step 1B.7 ([F] ruling 49, K1): a save whose write fails leaves the backing document as it was.
// The design has an unknown key inside plate.transient (the reviewers' probe 2); the edit
// removes the block; the save goes to a path in a directory that does not exist.
// ---------------------------------------------------------------------------------------------
std::string transientVendorFile() {
  AppState t(PlateCreationPolicy::NativeQualifiedDefaults);
  t.plate.transient = PlateTransientConfig{};
  t.plate.transient->durationS = 10;
  t.plate.transient->dtMaxS = 1;
  ojson d = ojson::parse(t.serializeDesign());
  ojson& tj = d["plate"]["transient"];
  ojson tagged = ojson::object();
  tagged["vendorNote"] = "keep me";
  for (auto it = tj.begin(); it != tj.end(); ++it) tagged[it.key()] = it.value();
  tj = tagged;
  return d.dump(2);
}

void removeTransient(AppState& s) {
  s.beginDocumentEdit();
  s.markUserEdit("Remove transient");
  s.plate.transient.reset();
  s.markPlateInputChanged();
  check(s.commitDocumentEdit(), "K1: removing the transient block is a step");
}

void testFailedSaveLeavesDocument() {
  const std::string file = transientVendorFile();
  const std::filesystem::path missing =
      std::filesystem::current_path() / "edit_history_no_such_dir_1b7" / "design.json";
  std::error_code ignored;
  std::filesystem::remove_all(missing.parent_path(), ignored);
  std::string opened;
  {
    AppState fresh(PlateCreationPolicy::NativeQualifiedDefaults);
    if (!fresh.loadDesign(file).ok) fail("K1: design loads", "");
    opened = fresh.serializeDesign();  // an unedited save of the opened file
    check(opened.find("vendorNote") != std::string::npos, "K1: an unedited save keeps the unknown key");
  }

  // Failed save, then undo.
  {
    AppState s(PlateCreationPolicy::NativeQualifiedDefaults);
    if (!s.loadDesign(file).ok) fail("K1: design loads", "");
    removeTransient(s);
    check(s.documentDirty(), "K1: dirty after the edit");
    std::string error;
    check(!saveDesignFileAtomic(s, missing.string(), error) && !error.empty(),
          "K1: the save into a missing directory fails with an error");
    check(s.documentDirty(), "K1: documentDirty() is unchanged by the failed save");
    s.beginDocumentEdit();
    s.commitDocumentEdit();
    s.undoEdit();
    check(!s.documentDirty(), "K1: undo after the failed save reads clean");
    const std::string next = s.serializeDesign();
    check(next == opened, "K1: the next save after the undo writes the opened file's bytes");
    check(next.find("vendorNote") != std::string::npos, "K1: ... with the unknown key");
  }

  // Control: the same steps with no failed save.
  {
    AppState w(PlateCreationPolicy::NativeQualifiedDefaults);
    if (!w.loadDesign(file).ok) fail("K1: design loads", "");
    removeTransient(w);
    w.beginDocumentEdit();
    w.commitDocumentEdit();
    w.undoEdit();
    check(!w.documentDirty() && w.serializeDesign() == opened,
          "K1 control: with no failed save the undo reads clean and saves the opened bytes");
  }

  // Failed save, then the block put back by value, not by undo: no history restore is involved,
  // so only an untouched backing document gives the opened bytes (the unknown key comes back).
  for (const bool fails : {true, false}) {
    AppState s(PlateCreationPolicy::NativeQualifiedDefaults);
    if (!s.loadDesign(file).ok) fail("K1: design loads", "");
    const std::optional<PlateTransientConfig> block = s.plate.transient;
    removeTransient(s);
    if (fails) {
      std::string error;
      check(!saveDesignFileAtomic(s, missing.string(), error), "K1 by value: the save fails");
    }
    s.beginDocumentEdit();
    s.markUserEdit("Add transient");
    s.plate.transient = block;
    s.markPlateInputChanged();
    s.commitDocumentEdit();
    check(!s.documentDirty(), std::string("K1 by value: the block put back reads clean") +
                                  (fails ? " after a failed save" : ""));
    check(s.serializeDesign() == opened,
          std::string("K1 by value: the next save writes the opened bytes") +
              (fails ? " after a failed save" : ""));
  }

  // serializeDesignCopy (1A.4's autosave) never patches the backing document; a successful
  // save through writeDesignWith adopts exactly what serializeDesign would have left.
  {
    AppState s(PlateCreationPolicy::NativeQualifiedDefaults);
    if (!s.loadDesign(file).ok) fail("K1: design loads", "");
    const std::optional<PlateTransientConfig> block = s.plate.transient;
    removeTransient(s);
    const std::string copy = s.serializeDesignCopy();
    const EditHistoryStats before = s.editHistoryStats();
    s.beginDocumentEdit();
    s.plate.transient = block;
    s.markPlateInputChanged();
    s.commitDocumentEdit();
    check(s.serializeDesign() == opened,
          "K1 copy: serializeDesignCopy left the backing document untouched");
    check(copy.find("vendorNote") == std::string::npos && copy.find("\"transient\"") == std::string::npos,
          "K1 copy: its bytes were the edited state's");
    check(s.editHistoryStats().undoDepth == before.undoDepth + 1, "K1 copy: the history went on as usual");

    AppState a(PlateCreationPolicy::NativeQualifiedDefaults);
    AppState b(PlateCreationPolicy::NativeQualifiedDefaults);
    if (!a.loadDesign(file).ok || !b.loadDesign(file).ok) fail("K1: design loads", "");
    removeTransient(a);
    removeTransient(b);
    std::string written;
    check(a.writeDesignWith([&](const std::string& bytes) { written = bytes; return true; }),
          "K1 adopt: a successful write returns true");
    check(written == b.serializeDesign(), "K1 adopt: the bytes are serializeDesign's");
    a.plate.transient = block;
    b.plate.transient = block;
    check(a.serializeDesign() == b.serializeDesign(),
          "K1 adopt: after a successful write the backing document is serializeDesign's");
    bool threw = false;
    try {
      (void)a.writeDesignWith([](const std::string&) -> bool { throw std::runtime_error("disk"); });
    } catch (const std::exception&) {
      threw = true;
    }
    check(threw && a.serializeDesignCopy() == b.serializeDesignCopy(),
          "K1 adopt: a write that throws leaves the backing document as it was");
  }
  std::filesystem::remove_all(missing.parent_path(), ignored);
}

// ---------------------------------------------------------------------------------------------
// Acceptance test 6: solves after a layout undo and after a physics undo (1B.4).
// ---------------------------------------------------------------------------------------------
std::shared_ptr<SystemResult> namedResult(int iterations) {
  auto r = std::make_shared<SystemResult>();
  r->ok = true;
  r->iterations = iterations;  // tells R1, R2 and R3 apart beyond the pointer
  return r;
}

void testSolvesAfterLayoutAndPhysicsUndo() {
  AppState s;
  loadFixture(s);
  s.engineReady({});

  // R1 published.
  const auto run1 = s.beginRunCycle();
  check(run1.has_value(), "test 6: run 1 is admitted on the fixture graph");
  if (!run1) return;
  const auto R1 = namedResult(1);
  s.finishRunCycle(run1->token, R1, {}, true);
  check(s.cycleResult == R1 && !s.cycleStale, "test 6: R1 published and current");
  // A current plate result, to show neither undo touches it.
  auto plateResult = std::make_shared<PlateSimResult>();
  plateResult->ok = true;
  s.plate.result = plateResult;
  s.plate.resultInputRevision = s.plateInputRevision;

  // Run 2 is in flight while a move is made, committed and undone.
  const auto run2 = s.beginRunCycle();
  check(run2.has_value(), "test 6: run 2 is admitted");
  if (!run2) return;
  const uint64_t cycleRev = s.cycleInputRevision;
  const uint64_t plateRev = s.plateInputRevision;
  s.beginDocumentEdit();
  s.moveNode("demo1-txv", Vec2{-40, 75});
  check(s.commitDocumentEdit() && s.undoLabel() == "Move TXV", "test 6: the move is one step");
  const RestoreReport layout = s.undoEdit();
  check(layout.label == "Move TXV" && !layout.physicsChanged && !layout.plateChanged,
        "test 6: the move's undo reports a layout-only restore");
  check(s.cycleInputRevision == cycleRev && s.plateInputRevision == plateRev && !s.cycleStale,
        "test 6: the layout undo bumps no revision and leaves the cycle current");
  check(s.plate.result == plateResult && s.plateResultCurrent(),
        "test 6: the layout undo leaves the plate result in place and current");
  const auto R2 = namedResult(2);
  s.finishRunCycle(run2->token, R2, {}, true);
  check(s.cycleResult == R2 && s.cycleResult->iterations == 2 && !s.cycleStale,
        "test 6: after run 2, cycleResult is R2 (a layout undo leaves a running solve alone)");
  check(s.plate.result == plateResult, "test 6: plate.result untouched after the layout undo");

  // Run 3 is in flight while a data edit is made, committed and undone.
  const auto run3 = s.beginRunCycle();
  check(run3.has_value(), "test 6: run 3 is admitted");
  if (!run3) return;
  s.beginDocumentEdit();
  CondenserData cd = std::get<CondenserData>(findNode(s, "demo1-cond")->data);
  cd.UA += 25;
  s.updateNodeData("demo1-cond", PartData{cd});
  check(s.commitDocumentEdit() && s.undoLabel() == "Edit condenser", "test 6: the data edit is one step");
  const uint64_t cycleRev3 = s.cycleInputRevision;
  const uint64_t plateRev3 = s.plateInputRevision;
  const RestoreReport physics = s.undoEdit();
  check(physics.label == "Edit condenser" && physics.physicsChanged && !physics.plateChanged,
        "test 6: the data edit's undo reports a physics change");
  check(s.cycleStale && s.cycleInputRevision > cycleRev3 && s.plateInputRevision > plateRev3,
        "test 6: the physics undo marks results stale and advances both input revisions");
  const auto R3 = namedResult(3);
  s.finishRunCycle(run3->token, R3, {}, true);
  check(s.cycleResult == R2 && s.cycleStale,
        "test 6: after run 3, cycleResult is R2 and cycleStale is true (R3 discarded)");
  check(s.plate.result == plateResult, "test 6: plate.result untouched after the physics undo");

  // The undo alone dooms a solve: the edit is committed BEFORE run 4 starts, so only the undo
  // can move the revision run 4 captured.
  s.beginDocumentEdit();
  cd = std::get<CondenserData>(findNode(s, "demo1-cond")->data);
  cd.UA += 25;
  s.updateNodeData("demo1-cond", PartData{cd});
  check(s.commitDocumentEdit(), "test 6: a second data edit commits");
  const auto run4 = s.beginRunCycle();
  check(run4.has_value(), "test 6: run 4 is admitted after the edit");
  if (!run4) return;
  check(s.undoEdit().physicsChanged, "test 6: undo during run 4 is a physics change");
  s.finishRunCycle(run4->token, namedResult(4), {}, true);
  check(s.cycleResult == R2 && s.cycleStale,
        "test 6: a result started before a physics undo is discarded on publish");

  // A layout redo leaves a running solve alone too.
  s.beginDocumentEdit();
  s.moveNode("demo1-cond", Vec2{12, 34});
  check(s.commitDocumentEdit(), "test 6: a move commits");
  s.undoEdit();
  const auto run5 = s.beginRunCycle();
  check(run5.has_value(), "test 6: run 5 is admitted");
  if (!run5) return;
  const RestoreReport redone = s.redoEdit();
  check(redone.label == "Move condenser" && !redone.physicsChanged && !redone.plateChanged,
        "test 6: the move's redo is layout-only");
  const auto R5 = namedResult(5);
  s.finishRunCycle(run5->token, R5, {}, true);
  check(s.cycleResult == R5 && !s.cycleStale, "test 6: run 5 publishes across a layout redo");
}

// ---------------------------------------------------------------------------------------------
// [F] ruling 32, carried to 1B.4: the Plate Lab load mirror into a linked cold plate is a
// derived write. A load or body edit keeps its plate label and is still exactly one step. The
// undo also shows the plate-first order: the graph slice restored after the plate wins over the
// Q the mirror derives from the restored loads.
// ---------------------------------------------------------------------------------------------
double coldPlateQ(const AppState& s) { return std::get<ColdPlateData>(findNode(s, "demo1-plate")->data).Q; }

void testPlateLoadMirrorKeepsPlateLabel() {
  AppState s;
  loadFixture(s);
  // Link the fixture's cold plate (Q 1000 W, plate load 400 W), outside any transaction: no
  // step. The link alone does not sync Q, so the pre-edit state has Q != the plate total.
  ColdPlateData cp = std::get<ColdPlateData>(findNode(s, "demo1-plate")->data);
  cp.linkedToPlateLab = true;
  s.updateNodeData("demo1-plate", PartData{cp});
  const double q0 = coldPlateQ(s);
  check(s.plate.load.sources.size() == 1 && totalPlatePower(s.plate.load.sources, s.plate.sourceBodies) != q0,
        "mirror: the linked fixture starts with Q apart from the plate total");
  const std::string graph0 = graphOf(s);
  s.cycleResult = namedResult(7);
  s.cycleStale = false;

  // A load edit through the store half, as the load-map editor commits it.
  s.beginDocumentEdit();
  std::vector<cryo::HeatSourceRect> sources = s.plate.load.sources;
  const double power0 = sources[0].power;
  sources[0].power = power0 + 155;
  const uint64_t cycleRev = s.cycleInputRevision;
  applyLoadSources(s, sources);
  check(!s.hasPendingUserEdit(), "mirror: a load edit on a linked design leaves no mark");
  check(coldPlateQ(s) == totalPlatePower(s.plate.load.sources, s.plate.sourceBodies) && s.cycleStale &&
            s.cycleInputRevision > cycleRev,
        "mirror: Q is mirrored, the cycle is stale and the cycle revision advanced, as before");
  check(s.commitDocumentEdit() && s.editHistoryStats().undoDepth == 1 && s.undoLabel() == "Plate edit",
        "mirror: the load edit is exactly one step with a plate label");
  const double q1 = coldPlateQ(s);
  const std::string graph1 = graphOf(s);

  const RestoreReport r = s.undoEdit();
  check(r.label == "Plate edit" && r.plateChanged && r.physicsChanged,
        "mirror: the undo reports the plate label, a plate change and the Q change");
  check(s.plate.load.sources[0].power == power0 && coldPlateQ(s) == q0 && graphOf(s) == graph0,
        "mirror: plate first, then graph: undo restores the pre-edit Q, not the restored loads' mirror");
  check(s.cycleResult != nullptr && s.cycleStale, "mirror: the kept cycle result is stale");
  const RestoreReport rr = s.redoEdit();
  check(rr.label == "Plate edit" && s.plate.load.sources[0].power == power0 + 155 && coldPlateQ(s) == q1 &&
            graphOf(s) == graph1,
        "mirror: redo returns the load and the mirrored Q");

  // A body edit (storeSourceBodies) takes the same mirror.
  s.beginDocumentEdit();
  cryo::SourceBodySpec body;
  body.id = "die-body";
  body.x = 0.01;
  body.y = 0.01;
  body.w = 0.02;
  body.d = 0.02;
  body.h = 0.002;
  body.power = 45;
  applySourceBodies(s, {body});
  check(!s.hasPendingUserEdit(), "mirror: a body edit on a linked design leaves no mark");
  check(coldPlateQ(s) == totalPlatePower(s.plate.load.sources, s.plate.sourceBodies),
        "mirror: the body power joins the mirrored Q");
  check(s.commitDocumentEdit() && s.editHistoryStats().undoDepth == 2 && s.undoLabel() == "Plate edit",
        "mirror: the body edit is exactly one more step with a plate label");
  s.undoEdit();
  check(s.plate.sourceBodies.empty() && coldPlateQ(s) == q1, "mirror: undo removes the body and its Q");

  // A marked Builder edit to the same cold plate keeps its own label.
  s.beginDocumentEdit();
  cp = std::get<ColdPlateData>(findNode(s, "demo1-plate")->data);
  cp.evapDP = 1500;
  s.updateNodeData("demo1-plate", PartData{cp});
  check(s.commitDocumentEdit() && s.undoLabel() == "Edit cold plate",
        "mirror: a direct cold plate edit is still labelled Edit cold plate");
}

// E17 1B.5, ruling 32: canUndo() is true while the open transaction holds only a revision bump
// with no change in value, and undoLabel() then names the pending "Plate edit". The shell's
// restore lambda and its Edit menu commit and begin first, so this pins the fact they rest on.
void testCanUndoOpenTransactionProperty() {
  AppState s;
  loadFixture(s);
  check(!s.canUndo() && s.undoLabel().empty(), "ruling 32: a loaded design has no step");
  s.beginDocumentEdit();
  s.markPlateInputChanged();  // a revision bump, no value change
  check(s.canUndo() && s.undoLabel() == "Plate edit",
        "ruling 32: with no step yet, the open transaction reads as a pending Plate edit");
  check(!s.commitDocumentEdit(), "ruling 32: the bump alone pushes nothing");
  s.beginDocumentEdit();
  check(!s.canUndo() && s.undoLabel().empty(),
        "ruling 32: after commit and begin, canUndo is false and the label is empty");

  s.beginDocumentEdit();
  s.moveNode("demo1-comp", Vec2{77.0, 21.0});
  check(s.commitDocumentEdit() && s.undoLabel() == "Move compressor",
        "ruling 32: a real step exists");
  const std::string real = s.undoLabel();
  s.beginDocumentEdit();
  s.markPlateInputChanged();
  check(s.canUndo() && s.undoLabel() == "Plate edit",
        "ruling 32: the open bump names the pending Plate edit, not the real step");
  check(!s.commitDocumentEdit(), "ruling 32: the second bump pushes nothing");
  s.beginDocumentEdit();
  check(s.canUndo() && s.undoLabel() == real,
        "ruling 32: after commit and begin the label names the real step again");
}

void run() {
  testHeadlessRecordsNothing();
  testRewireOccupiedPort();
  testCoalescingAndDerivedWrites();
  testSettledLineAfterQuickDrags();
  testBoundsAndSerial();
  testOtherBytesBudget();
  testRecordingRules();
  testRestoreStaleness();
  testDirtyIsValueBased();
  testPlateWrappersAndApply();
  testFixtureSettleFixpoint();
  testDeleteSaveUndoBytes();
  testRestoreKeepsAutoRoutes();
  testUndoToSavePointClean();
  testDocCompanionRules();
  testSolvesAfterLayoutAndPhysicsUndo();
  testPlateLoadMirrorKeepsPlateLabel();
  testCanUndoOpenTransactionProperty();  // E17 1B.5
  testPlateSourceUnknownKeyAcrossSave();  // E17 1B.7 (U1, case 1)
  testGeneratorUnknownKeyAcrossSave();    // E17 1B.7 (U1, case 2)
  testMeshImportUndoneAcrossSave();       // E17 1B.7 (U1, case 3)
  testDocCompanionPlateRules();           // E17 1B.7
  testFailedSaveLeavesDocument();         // E17 1B.7 (K1)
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
