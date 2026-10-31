// ============================================================================================
// interaction_test.cpp — gesture ctests for the workshop interaction machine (U1a), driven
// against a REAL AppState + WorkshopState (the machine's own contract: headless-testable).
//
// Geometry: two parts placed by syncToGraph's bench grid — compressor c1 at (-1.2, 0, 0),
// condenser d1 at (-0.6, 0, 0) — joined by one auto-routed tube. Pointer events aim by
// PROJECTING known world points through the same view/projection kernel the picker inverts
// (ndcOf below), so every click lands exactly where the scene says the entity is. The
// connect-gesture clicks re-aim the camera at each port nub (ports sit on part faces; a
// fixed camera would see some nubs shadowed by the part body — exactly like the web, where
// the user orbits to reach a nub).
//
// The RouteWriteback is a recording fake: writeback.cpp (createRouteWriteback) is lane R2's
// concurrent deliverable and must not be linked; the machine only speaks through the
// abstract interface.
// ============================================================================================
#include <cmath>
#include <string>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "cryo/app/tubes/gauges.hpp"
#include "cryo/app/tubes/writeback.hpp"
#include "cryo/app/workshop/camera.hpp"
#include "cryo/app/workshop/interaction.hpp"
#include "cryo/app/workshop_state.hpp"
#include "golden.hpp"

using namespace cryo::app;
using namespace cryo::app::workshop;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

struct FakeWriteback final : tubes::RouteWriteback {
  struct Call {
    std::string op;
    std::string edgeId;
    double nowMs{0};
  };
  std::vector<Call> calls;

  void schedule(const std::string& edgeId, const tubes::RouteGeometry& /*geometry*/,
                const tubes::TubeGauge& /*gauge*/, double nowMs) override {
    calls.push_back({"schedule", edgeId, nowMs});
  }
  void tick(double /*nowMs*/) override {}
  void flush(const std::string& /*edgeId*/) override {}
  void flushAll() override {}
  void cancel(const std::string& edgeId) override { calls.push_back({"cancel", edgeId, 0}); }
  void dispose() override {}
};

/// Project a world point to NDC through the camera kernel (three project() order: view then
/// projection, both with the perspective divide).
Vec3 ndcOf(const WorkshopCamera& cam, double aspect, const Vec3& world) {
  return applyMatrix4(applyMatrix4(world, viewMatrix(cam)), projectionMatrix(cam, aspect));
}

PointerEvent pev(PointerEvent::Type type, double x, double y) {
  PointerEvent e;
  e.type = type;
  e.ndcX = x;
  e.ndcY = y;
  return e;
}

void clickAt(InteractionState& s, const InteractionContext& ctx, double x, double y) {
  handlePointer(s, ctx, pev(PointerEvent::Type::Down, x, y));
  handlePointer(s, ctx, pev(PointerEvent::Type::Up, x, y));
}

bool near(double a, double b, double tol = 1e-9) { return std::abs(a - b) <= tol; }

}  // namespace

int main() {
  // ---- fixture --------------------------------------------------------------------------------
  AppState app;
  const std::string c1 = app.addPart(PartKind::Compressor, {0, 0});
  const std::string d1 = app.addPart(PartKind::Condenser, {200, 0});
  Connection wire;
  wire.source = c1;
  wire.target = d1;
  wire.sourceHandle = "out";
  wire.targetHandle = "in";
  app.onConnect(wire);
  app.setSelectedNode(std::nullopt);
  syncToGraph(app.workshop, app.nodes, app.edges);
  check(app.edges.size() == 1, "fixture: one edge");
  const std::string e1 = app.edges[0].id;
  check(app.workshop.transforms.find(c1) != nullptr &&
            app.workshop.transforms.find(c1)->position[0] == -1.2 &&
            app.workshop.transforms.find(d1)->position[0] == -0.6,
        "fixture: bench grid seeded c1 at -1.2, d1 at -0.6");

  WorkshopCamera cam = *cameraPreset("top");
  FakeWriteback writeback;
  InteractionContext ctx;
  ctx.app = &app;
  ctx.workshop = &app.workshop;
  ctx.camera = &cam;
  ctx.writeback = &writeback;
  ctx.aspect = 1.5;
  ctx.nowMs = 123;

  InteractionState s;

  const double od = tubes::gaugeById("3/8")->od;                       // 0.009525
  const double leadOut = std::max(2 * (3.5 * od), 0.03);               // 0.066675
  const double startTipX = (-1.2 + 0.09) + leadOut;                    // -1.043325

  // ---- A: click on a part body selects it in BOTH stores (pointer down) -----------------------
  {
    const Vec3 ndc = ndcOf(cam, ctx.aspect, Vec3(-1.2, 0.1, 0));
    handlePointer(s, ctx, pev(PointerEvent::Type::Down, ndc.x, ndc.y));
    check(app.selectedNodeId == std::optional<std::string>(c1),
          "part press selects appStore.selectedNodeId");
    check(app.workshop.selected ==
              std::optional<WorkshopSelection>(
                  WorkshopSelection{WorkshopSelection::Kind::Part, c1, std::nullopt}),
          "part press selects workshop {Part, id}");
    check(s.mode == InteractionState::Mode::DragPart, "first part press selects and arms movement");
    handlePointer(s, ctx, pev(PointerEvent::Type::Up, ndc.x, ndc.y));
    check(s.mode == InteractionState::Mode::Idle, "release returns to Idle");
    check(app.selectedNodeId == std::optional<std::string>(c1), "click keeps the selection");
  }

  // ---- B: an orbit drag from empty space does NOT deselect (click threshold) ------------------
  {
    const Vec3 a = ndcOf(cam, ctx.aspect, Vec3(1.5, 0, 1.5));
    const Vec3 b = ndcOf(cam, ctx.aspect, Vec3(1.0, 0, 1.0));
    handlePointer(s, ctx, pev(PointerEvent::Type::Down, a.x, a.y));
    handlePointer(s, ctx, pev(PointerEvent::Type::Up, b.x, b.y));  // far from the press
    check(app.selectedNodeId == std::optional<std::string>(c1),
          "drag past the click threshold keeps the selection");
  }

  // ---- C: click-miss clears BOTH selections ----------------------------------------------------
  {
    const Vec3 ndc = ndcOf(cam, ctx.aspect, Vec3(1.5, 0, 1.5));
    clickAt(s, ctx, ndc.x, ndc.y);
    check(!app.selectedNodeId.has_value(), "click-miss clears appStore selection");
    check(!app.workshop.selected.has_value(), "click-miss clears workshop selection");
  }

  // ---- D: click on a tube selects it (and clears the node selection) --------------------------
  {
    app.setSelectedNode(c1);  // pre-set to observe the clear
    const Vec3 ndc = ndcOf(cam, ctx.aspect, Vec3(-1.08, 0.15, 0));  // on the lead-out straight
    clickAt(s, ctx, ndc.x, ndc.y);
    check(!app.selectedNodeId.has_value(), "tube click clears setSelectedNode");
    check(app.workshop.selected ==
              std::optional<WorkshopSelection>(
                  WorkshopSelection{WorkshopSelection::Kind::Tube, e1, std::nullopt}),
          "tube click selects {Tube, id}");
  }

  // ---- E: double-click on the tube inserts a waypoint at the nearest segment ------------------
  {
    const Vec3 ndc = ndcOf(cam, ctx.aspect, Vec3(-1.08, 0.15, 0));
    handlePointer(s, ctx, pev(PointerEvent::Type::DoubleClick, ndc.x, ndc.y));
    const TubeRoute* route = app.workshop.routes.find(e1);
    check(route != nullptr && route->waypoints.size() == 1, "double-click inserts a waypoint");
    if (route != nullptr && route->waypoints.size() == 1) {
      // The hit sits before the start lead tip along the single polyline segment, so the
      // projection clamps to the segment start: the new waypoint is the start lead tip.
      check(near(route->waypoints[0][0], startTipX) && near(route->waypoints[0][1], 0.15) &&
                near(route->waypoints[0][2], 0.0),
            "waypoint lands on the nearest polyline segment (clamped to the lead tip)");
      check(!route->autoRouted, "insert freezes autoRouted = false");
    }
    check(app.workshop.selected ==
              std::optional<WorkshopSelection>(
                  WorkshopSelection{WorkshopSelection::Kind::Waypoint, e1, 0}),
          "the new waypoint is selected");
    check(writeback.calls.size() == 1 && writeback.calls[0].op == "schedule" &&
              writeback.calls[0].edgeId == e1 && writeback.calls[0].nowMs == 123,
          "insert schedules the writeback with the caller's clock");
  }

  // ---- F: waypoint drag — transient working copy, ONE commit on release -----------------------
  {
    const Vec3 wpNdc = ndcOf(cam, ctx.aspect, Vec3(startTipX + 0.003, 0.15, 0.002));
    handlePointer(s, ctx, pev(PointerEvent::Type::Down, wpNdc.x, wpNdc.y));
    check(s.mode == InteractionState::Mode::DragWaypoint,
          "press on the active waypoint handle arms DragWaypoint");
    check(s.transientWaypoints.size() == 1, "working copy seeded from the route");
    const Vec3 grab = s.dragGrabOffset;
    check(std::abs(grab.x) > 0.001, "off-center waypoint press captures its grab offset");
    const auto original = s.transientWaypoints;
    handlePointer(s, ctx, pev(PointerEvent::Type::Move, wpNdc.x, wpNdc.y));
    check(s.transientWaypoints == original, "stationary waypoint press never jumps to cursor");

    const Vec3 target = Vec3(-0.9, 0.15, 0.2);
    const Vec3 moveNdc = ndcOf(cam, ctx.aspect, target);
    handlePointer(s, ctx, pev(PointerEvent::Type::Move, moveNdc.x, moveNdc.y));
    const TubeRoute* mid = app.workshop.routes.find(e1);
    check(mid != nullptr && near(mid->waypoints[0][0], startTipX),
          "drag move never writes the store");
    check(!s.transientWaypoints.empty() && near(s.transientWaypoints[0][0], -0.9 + grab.x) &&
              near(s.transientWaypoints[0][1], 0.15) && near(s.transientWaypoints[0][2], 0.2 + grab.z),
          "drag move updates the transient working copy");

    handlePointer(s, ctx, pev(PointerEvent::Type::Up, moveNdc.x, moveNdc.y));
    const TubeRoute* done = app.workshop.routes.find(e1);
    check(done != nullptr && done->waypoints.size() == 1 &&
              near(done->waypoints[0][0], -0.9 + grab.x) && near(done->waypoints[0][1], 0.15) &&
              near(done->waypoints[0][2], 0.2 + grab.z),
          "release commits the working copy");
    check(done != nullptr && !done->autoRouted, "commit keeps autoRouted = false");
    check(writeback.calls.size() == 2 && writeback.calls[1].op == "schedule" &&
              writeback.calls[1].edgeId == e1,
          "commit schedules the writeback");
    check(s.mode == InteractionState::Mode::Idle && s.transientWaypoints.empty(),
          "drag state cleared on release");
  }

  // ---- G: Delete with a waypoint selected removes it and reselects the tube -------------------
  {
    KeyEvent del;
    del.key = KeyEvent::Key::Delete;
    handleKey(s, ctx, del);
    const TubeRoute* route = app.workshop.routes.find(e1);
    check(route != nullptr && route->waypoints.empty(), "waypoint removed");
    check(route != nullptr && !route->autoRouted, "waypoint delete freezes autoRouted");
    check(app.workshop.selected ==
              std::optional<WorkshopSelection>(
                  WorkshopSelection{WorkshopSelection::Kind::Tube, e1, std::nullopt}),
          "the tube is reselected");
    check(writeback.calls.size() == 3 && writeback.calls[2].op == "schedule",
          "waypoint delete schedules the writeback");
  }

  // ---- H: connect gesture (output-first, same-node cancel, out→in completes) ------------------
  {
    // h1: input-first click is ignored (c1's in nub, camera aimed straight at it).
    cam = WorkshopCamera{Vec3(-3, 1, 0.001), Vec3(-1.29, 0.06, 0)};
    clickAt(s, ctx, 0, 0);
    check(!s.pending.has_value(), "input-first click is ignored");

    // h2: an output click latches PendingConnect (d1's out nub).
    cam = WorkshopCamera{Vec3(2, 1, 0.001), Vec3(-0.46, -0.07, 0)};
    clickAt(s, ctx, 0, 0);
    check(s.pending.has_value() && s.pending->nodeId == d1 && s.pending->handle == "out" &&
              s.pending->isOutput,
          "output click latches the pending port");

    // h3: a second click on the SAME node cancels (d1's in nub).
    cam = WorkshopCamera{Vec3(-3, 2, 0.001), Vec3(-0.74, 0.07, 0)};
    clickAt(s, ctx, 0, 0);
    check(!s.pending.has_value(), "same-node second click cancels the latch");
    check(app.edges.size() == 1, "no edge added by the cancelled gesture");

    // h4 + h5: out → in completes through AppState::onConnect.
    cam = WorkshopCamera{Vec3(2, 1, 0.001), Vec3(-0.46, -0.07, 0)};
    clickAt(s, ctx, 0, 0);
    cam = WorkshopCamera{Vec3(-3, 1, 0.001), Vec3(-1.29, 0.06, 0)};
    clickAt(s, ctx, 0, 0);
    check(!s.pending.has_value(), "completed gesture clears the latch");
    check(app.edges.size() == 2, "connect gesture created the edge");
    if (app.edges.size() == 2) {
      const PartEdge& made = app.edges[1];
      check(made.source == d1 && made.target == c1 &&
                made.sourceHandle == std::optional<std::string>("out") &&
                made.targetHandle == std::optional<std::string>("in"),
            "onConnect {source, sourceHandle, target, targetHandle} as clicked");
    }
    cam = *cameraPreset("top");
  }

  // ---- I: Escape clears both selections and the pending latch ---------------------------------
  {
    app.setSelectedNode(c1);
    select(app.workshop, WorkshopSelection{WorkshopSelection::Kind::Part, c1, std::nullopt});
    s.pending = PendingPort{d1, "out", true};
    KeyEvent esc;
    esc.key = KeyEvent::Key::Escape;
    handleKey(s, ctx, esc);
    check(!app.selectedNodeId.has_value() && !app.workshop.selected.has_value(),
          "Escape clears both selections");
    check(!s.pending.has_value(), "Escape cancels the pending latch");
  }

  // ---- J: Delete with a tube selected delegates to the shared deleteTubeEdge workflow ---------
  {
    select(app.workshop, WorkshopSelection{WorkshopSelection::Kind::Tube, e1, std::nullopt});
    KeyEvent del;
    del.key = KeyEvent::Key::Delete;
    handleKey(s, ctx, del);
    check(app.edges.size() == 1 && app.edges[0].id != e1, "tube delete removes the edge");
    check(!writeback.calls.empty() && writeback.calls.back().op == "cancel" &&
              writeback.calls.back().edgeId == e1,
          "pending writeback cancelled before the edge is removed");
    check(!app.workshop.selected.has_value(), "tube delete clears the selection");
  }

  // ---- K: part drag — transient matrix, ONE setTransform on release ---------------------------
  {
    const Vec3 partNdc = ndcOf(cam, ctx.aspect, Vec3(-1.17, 0.1, 0.02));
    clickAt(s, ctx, partNdc.x, partNdc.y);  // select first (down-select, idle release)
    check(app.selectedNodeId == std::optional<std::string>(c1), "part selected for the drag");

    app.setSelectedNode(std::nullopt);
    handlePointer(s, ctx, pev(PointerEvent::Type::Down, partNdc.x, partNdc.y));
    const Vec3 grab = s.dragGrabOffset;
    const auto original = s.transientMatrix.elements;
    handlePointer(s, ctx, pev(PointerEvent::Type::Move, partNdc.x, partNdc.y));
    check(s.transientMatrix.elements == original, "stationary off-center part press never jumps");
    check(s.mode == InteractionState::Mode::DragPart,
          "press on the SELECTED part's body arms DragPart");
    check(s.dragBenchY == 0 && s.dragPrevRotationY == 0, "benchY captured at drag start");

    const Vec3 target = Vec3(-0.3, 0, 0.3);
    const Vec3 moveNdc = ndcOf(cam, ctx.aspect, target);
    handlePointer(s, ctx, pev(PointerEvent::Type::Move, moveNdc.x, moveNdc.y));
    const PartTransform* mid = app.workshop.transforms.find(c1);
    check(mid != nullptr && mid->position[0] == -1.2, "drag move never writes the store");

    handlePointer(s, ctx, pev(PointerEvent::Type::Up, moveNdc.x, moveNdc.y));
    const PartTransform* done = app.workshop.transforms.find(c1);
    check(done != nullptr && near(done->position[0], -0.3 + grab.x) && done->position[1] == 0 &&
              near(done->position[2], 0.3 + grab.z),
          "release commits ONE transform write (x/z from the drag, y pinned to benchY)");
    check(done != nullptr && done->rotationY == 0, "rotationY preserved through the drag");
    check(s.mode == InteractionState::Mode::Idle, "drag ends in Idle");
  }

  // ---- L: Delete with a part selected removes the node ----------------------------------------
  {
    KeyEvent del;
    del.key = KeyEvent::Key::Delete;
    handleKey(s, ctx, del);
    check(app.nodes.size() == 1 && app.nodes[0].id == d1, "part delete removes the node");
    check(app.edges.empty(), "the node's edges go with it");
    check(!app.selectedNodeId.has_value() && !app.workshop.selected.has_value(),
          "part delete clears both selections");
  }

  // ---- M: textFieldActive guards ALL keyboard rules --------------------------------------------
  {
    app.setSelectedNode(d1);
    select(app.workshop, WorkshopSelection{WorkshopSelection::Kind::Part, d1, std::nullopt});
    KeyEvent del;
    del.key = KeyEvent::Key::Delete;
    del.textFieldActive = true;
    handleKey(s, ctx, del);
    check(app.nodes.size() == 1, "Delete is inert while a text field is active");
    KeyEvent esc;
    esc.key = KeyEvent::Key::Escape;
    esc.textFieldActive = true;
    handleKey(s, ctx, esc);
    check(app.selectedNodeId == std::optional<std::string>(d1),
          "Escape is inert while a text field is active");
  }

  // ---- N: wheel dollies the camera (0.95 per notch, clamped elsewhere) ------------------------
  {
    cam = *cameraPreset("top");
    const double dist0 = cam.position.clone().sub(cam.target).length();
    PointerEvent wheel;
    wheel.type = PointerEvent::Type::Wheel;
    wheel.wheel = 1;
    handlePointer(s, ctx, wheel);
    const double dist1 = cam.position.clone().sub(cam.target).length();
    check(near(dist1, dist0 * 0.95), "wheel notch dollies by 0.95");
  }

  {
    cam = *cameraPreset("default");
    PointerEvent wheel; wheel.type = PointerEvent::Type::Wheel;
    wheel.ndcX = 0.73; wheel.ndcY = 0.61; wheel.wheel = 3;
    const auto ray = rayFromCamera(cam, ctx.aspect, wheel.ndcX, wheel.ndcY);
    const auto hit = pickScene(PickInputs{&app.nodes,&app.edges,&app.workshop},ray);
    const Vec3 forward = cam.target.clone().sub(cam.position).normalize();
    const double t = cam.target.clone().sub(ray.origin).dot(forward) / ray.direction.dot(forward);
    const Vec3 anchor = hit ? hit->point : ray.origin.clone().addScaledVector(ray.direction,t);
    const auto selection = app.selectedNodeId;
    handlePointer(s,ctx,wheel);
    const Vec3 after = ndcOf(cam,ctx.aspect,anchor);
    check(near(after.x,wheel.ndcX) && near(after.y,wheel.ndcY),
          "wheel keeps the cursor's surface or target-plane anchor at the same screen pixel");
    check(app.selectedNodeId == selection,"wheel navigation preserves entity selection");
  }
  return exitCode();
}
