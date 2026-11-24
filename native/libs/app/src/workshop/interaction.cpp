// ============================================================================================
// workshop/interaction.cpp — the workshop gesture state machine (U1a). Backbone = the web's
// TRANSIENT-VS-COMMIT split (PartGizmo.tsx / TubesLayer.tsx / WorkshopView.tsx): a drag
// mutates a transient pose that only the renderer sees; the store is written ONCE on drag
// end. Every pinned event rule carries its web source reference below.
//
// NATIVE MACHINE PINS (recorded — the web splits these across R3F/DOM events the headless
// machine has to reify):
//   - CLICK vs DRAG: R3F suppresses click handlers (and onPointerMissed) when the pointer
//     travelled more than ~2px between down and up. The machine mirrors that with
//     kClickNdcThreshold = 0.004 (≈2px on a 1000px viewport) over NDC distance; the press
//     NDC lives in the dedicated pressNdcX/pressNdcY fields (added at the Wave-2 gate,
//     retiring this lane's original documented member reuse).
//   - Part selection happens on pointer DOWN (PartGizmo selectOnDown); tube / waypoint /
//     port-nub selection resolve on the UP click (web onClick), re-picking at the release
//     position.
//   - DRAG MOTION MAPPING: the web drags via PivotControls handle geometry; the native
//     machine maps a DragPart move to the pointer ray ∩ the bench plane y = dragBenchY (the
//     initial pointer-to-origin offset is preserved) and a DragWaypoint move to the plane through the
//     waypoint's drag-start height. Feel-only (U1b may refine); commit semantics identical.
//   - A press-release without movement past the threshold commits NOTHING (web: no
//     PivotControls drag ⇒ no onDragEnd): DragPart/DragWaypoint compare the transient
//     against the seed before writing.
//   - Right drag orbits and middle/Shift drag pans in the view. Left presses select and
//     move entities. Wheel zoom preserves the world point under the cursor.
//   - TUBE DELETE delegates to tubes::deleteTubeEdge, the shared owner of exists-check →
//     writeback cancel → graph deletion → selection cleanup ordering.
// ============================================================================================
// <cstdint> must precede the [F] contract headers: curves.hpp names uint8_t without
// including it (R1 stuckReports precedent — every consumer TU needs this pre-include).
#include <cstdint>

#include "cryo/app/workshop/interaction.hpp"

#include <cmath>
#include <cstddef>
#include <limits>
#include <string>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "cryo/app/tubes/deleteTube.hpp"
#include "cryo/app/tubes/gauges.hpp"
#include "cryo/app/tubes/portPose.hpp"
#include "cryo/app/tubes/resolveRoute.hpp"
#include "cryo/app/tubes/tubeParams.hpp"
#include "cryo/app/tubes/writeback.hpp"
#include "cryo/app/workshop/camera.hpp"
#include "cryo/app/workshop/gizmo_transform.hpp"
#include "edit_history.hpp"  // nodeNoun: the Builder's part labels (E17 1B.3)

namespace cryo::app::workshop {

namespace {

/// R3F click-delta mirror (see file header): NDC distance between press and release at or
/// under this is a CLICK; anything farther was an orbit/camera drag.
constexpr double kClickNdcThreshold = 0.004;

/// three OrbitControls zoom scale per wheel notch (feel-only pin).
constexpr double kWheelDollyBase = 0.95;

const PartEdge* findEdge(const AppState& app, const std::string& edgeId) {
  for (const PartEdge& e : app.edges) {
    if (e.id == edgeId) return &e;
  }
  return nullptr;
}

const PartNode* findNode(const AppState& app, const std::string& nodeId) {
  for (const PartNode& n : app.nodes) {
    if (n.id == nodeId) return &n;
  }
  return nullptr;
}

// ---- selection mirrors (PartsLayer onSelect / TubesLayer selectTube/selectWaypoint) ----------

void selectPart(const InteractionContext& ctx, const std::string& nodeId) {
  ctx.app->setSelectedNode(nodeId);
  select(*ctx.workshop, WorkshopSelection{WorkshopSelection::Kind::Part, nodeId, std::nullopt});
}

void selectTube(const InteractionContext& ctx, const std::string& edgeId) {
  // TubesLayer.tsx:418-424 — clears the part selection so the dock switches to the
  // TubeInspector and the part-delete keyboard handler stays inert.
  ctx.app->setSelectedNode(std::nullopt);
  select(*ctx.workshop, WorkshopSelection{WorkshopSelection::Kind::Tube, edgeId, std::nullopt});
}

void selectWaypoint(const InteractionContext& ctx, const std::string& edgeId, int index) {
  // TubesLayer.tsx:425-431.
  ctx.app->setSelectedNode(std::nullopt);
  select(*ctx.workshop, WorkshopSelection{WorkshopSelection::Kind::Waypoint, edgeId, index});
}

void clearSelections(const InteractionContext& ctx) {
  // WorkshopView.tsx:137-140 (onPointerMissed deselect) / :119-121 (Escape).
  ctx.app->setSelectedNode(std::nullopt);
  select(*ctx.workshop, std::nullopt);
}

// ---- writeback (TubesLayer.tsx:355-364 scheduleWriteback) ------------------------------------

/// Schedule the debounced engine writeback for an edge's CURRENT stored route, recomputing
/// the geometry from live store state (so every commit path pushes consistent numbers).
void scheduleWriteback(const InteractionContext& ctx, const std::string& edgeId) {
  if (ctx.writeback == nullptr) return;
  const PartEdge* edge = findEdge(*ctx.app, edgeId);
  const TubeRoute* route = ctx.workshop->routes.find(edgeId);
  if (edge == nullptr || route == nullptr) return;
  const auto resolved = tubes::resolveRoute(*edge, *route, ctx.app->nodes,
                                            ctx.workshop->transforms);
  if (resolved.has_value()) {
    ctx.writeback->schedule(edgeId, resolved->geometry, resolved->gauge, ctx.nowMs);
  }
}

// ---- waypoint insertion (TubesLayer.tsx:57-83 + 166-178 + 446-457) ---------------------------

/// Closest point on segment [a, b] to p, and the squared distance to it (TubesLayer:57-63).
struct SegClosest {
  Vec3 point;
  double d2{0};
};

SegClosest closestOnSegment(const Vec3& p, const Vec3& a, const Vec3& b) {
  const Vec3 ab = b.clone().sub(a);
  const double len2 = ab.lengthSq();
  const double t =
      len2 > 0 ? std::fmax(0.0, std::fmin(1.0, p.clone().sub(a).dot(ab) / len2)) : 0.0;
  const Vec3 point = a.clone().addScaledVector(ab, t);
  return {point, point.distanceToSquared(p)};
}

/// Index at which to insert a new waypoint so it lands on the polyline segment nearest `hit`;
/// polyline = [startLeadTip, ...waypoints, endLeadTip] (TubesLayer:70-83).
struct Insertion {
  int index{0};
  Vec3 point;
};

Insertion insertionIndexForHit(const Vec3& hit, const Vec3& startTip, const Vec3& endTip,
                               const std::vector<Vec3>& waypoints) {
  std::vector<Vec3> poly;
  poly.reserve(waypoints.size() + 2);
  poly.push_back(startTip);
  for (const Vec3& w : waypoints) poly.push_back(w);
  poly.push_back(endTip);
  Insertion best{0, hit.clone()};
  double bestD2 = std::numeric_limits<double>::infinity();
  for (std::size_t k = 0; k + 1 < poly.size(); k++) {
    const SegClosest r = closestOnSegment(hit, poly[k], poly[k + 1]);
    if (r.d2 < bestD2) {
      best = {static_cast<int>(k), r.point};
      bestD2 = r.d2;
    }
  }
  return best;
}

/// Double-click on a tube: insert a waypoint at the nearest polyline segment, select it,
/// freeze autoRouted = false, schedule writeback (TubeEdge.handleDoubleClick + insertWaypoint).
void insertWaypointAt(const InteractionContext& ctx, const std::string& edgeId,
                      const Vec3& hitPoint) {
  const PartEdge* edge = findEdge(*ctx.app, edgeId);
  const TubeRoute* route = ctx.workshop->routes.find(edgeId);
  if (edge == nullptr || route == nullptr) return;
  const auto ports = tubes::edgePorts(*edge, ctx.app->nodes, ctx.workshop->transforms);
  if (!ports.has_value()) return;
  const tubes::TubeGauge* gauge = tubes::gaugeById(route->gaugeId);
  if (gauge == nullptr) gauge = tubes::gaugeById("3/8");
  const double leadOut = tubes::leadOutFor(gauge->minBendRadius);
  const Vec3 startTip = ports->start.position.clone().addScaledVector(
      ports->start.direction.clone().normalize(), leadOut);
  const Vec3 endTip = ports->end.position.clone().addScaledVector(
      ports->end.direction.clone().normalize(), leadOut);
  std::vector<Vec3> wps;
  wps.reserve(route->waypoints.size());
  for (const auto& w : route->waypoints) wps.emplace_back(w[0], w[1], w[2]);
  const Insertion ins = insertionIndexForHit(hitPoint.clone(), startTip, endTip, wps);
  // insertWaypoint (TubesLayer:446-457): splice, freeze, select the new waypoint, writeback.
  ctx.app->markUserEdit("Insert waypoint");  // E17 1B.3: before the store write
  TubeRoute next = *route;
  next.waypoints.insert(next.waypoints.begin() + ins.index,
                        {ins.point.x, ins.point.y, ins.point.z});
  next.autoRouted = false;
  setRoute(*ctx.workshop, edgeId, next);
  select(*ctx.workshop,
         WorkshopSelection{WorkshopSelection::Kind::Waypoint, edgeId, ins.index});
  scheduleWriteback(ctx, edgeId);
}

// ---- waypoint drag commit (TubesLayer.tsx:433-444 commitWaypoints) ---------------------------

void commitWaypoints(const InteractionContext& ctx, const std::string& edgeId,
                     const std::vector<std::array<double, 3>>& waypoints) {
  const TubeRoute* route = ctx.workshop->routes.find(edgeId);
  if (route == nullptr) return;
  // A manual edit freezes the route (autoRouted false) so a part move no longer regenerates
  // it, then pushes the new geometry to the engine.
  ctx.app->markUserEdit("Move tube route");  // E17 1B.3: before the store write
  TubeRoute next = *route;
  next.waypoints = waypoints;
  next.autoRouted = false;
  setRoute(*ctx.workshop, edgeId, next);
  scheduleWriteback(ctx, edgeId);
}

// ---- connect gesture (TubesLayer.tsx:383-413 onPortClick) ------------------------------------

void portClick(InteractionState& s, const InteractionContext& ctx, const std::string& nodeId,
               const std::string& handle) {
  const PartNode* node = findNode(*ctx.app, nodeId);
  if (node == nullptr) return;
  bool isOutput = false;
  for (const std::string& id : partPorts(kindOf(node->data)).outputs) {
    if (id == handle) {
      isOutput = true;
      break;
    }
  }
  const PendingPort p{nodeId, handle, isOutput};
  if (!s.pending.has_value()) {
    // First click must be an output (source); ignore an input-first click.
    if (p.isOutput) s.pending = p;
    return;
  }
  // Second click: complete out→in. Ignore two-of-a-kind / same node.
  if (p.nodeId == s.pending->nodeId) {
    s.pending = std::nullopt;
    return;
  }
  if (s.pending->isOutput && !p.isOutput) {
    ctx.app->onConnect(Connection{.source = s.pending->nodeId,
                                  .target = p.nodeId,
                                  .sourceHandle = s.pending->handle,
                                  .targetHandle = p.handle});
  } else if (!s.pending->isOutput && p.isOutput) {
    ctx.app->onConnect(Connection{.source = p.nodeId,
                                  .target = s.pending->nodeId,
                                  .sourceHandle = p.handle,
                                  .targetHandle = s.pending->handle});
  }
  s.pending = std::nullopt;
}

// ---- helpers ---------------------------------------------------------------------------------

std::optional<PickResult> pickAt(const InteractionContext& ctx, double ndcX, double ndcY) {
  PickInputs in;
  in.nodes = &ctx.app->nodes;
  in.edges = &ctx.app->edges;
  in.workshop = ctx.workshop;
  return pickScene(in, rayFromCamera(*ctx.camera, ctx.aspect, ndcX, ndcY));
}

/// Pointer ray ∩ horizontal plane y = planeY; nullopt when parallel or behind the origin.
std::optional<Vec3> benchPlaneHit(const InteractionContext& ctx, double ndcX, double ndcY,
                                  double planeY) {
  const Ray ray = rayFromCamera(*ctx.camera, ctx.aspect, ndcX, ndcY);
  if (ray.direction.y == 0) return std::nullopt;
  const double t = (planeY - ray.origin.y) / ray.direction.y;
  if (t < 0) return std::nullopt;
  return ray.origin.clone().addScaledVector(ray.direction, t);
}

// World point under the cursor, using visible geometry first and the target view plane on a miss.
Vec3 zoomAnchor(const InteractionContext& ctx, double ndcX, double ndcY) {
  if (const auto hit = pickAt(ctx, ndcX, ndcY)) return hit->point;
  const Ray ray = rayFromCamera(*ctx.camera, ctx.aspect, ndcX, ndcY);
  const Vec3 normal = ctx.camera->target.clone().sub(ctx.camera->position).normalize();
  const double denom = ray.direction.dot(normal);
  if (std::abs(denom) < 1e-12) return ctx.camera->target;
  const double t = ctx.camera->target.clone().sub(ray.origin).dot(normal) / denom;
  return std::isfinite(t) && t > 0 ? ray.origin.clone().addScaledVector(ray.direction, t)
                                  : ctx.camera->target;
}

}  // namespace

void handlePointer(InteractionState& s, const InteractionContext& ctx, const PointerEvent& ev) {
  if (ctx.app == nullptr || ctx.workshop == nullptr || ctx.camera == nullptr) return;

  switch (ev.type) {
    case PointerEvent::Type::Down: {
      s.pressNdcX = ev.ndcX;
      s.pressNdcY = ev.ndcY;
      s.dragMoved = false;
      const auto hit = pickAt(ctx, ev.ndcX, ev.ndcY);

      // The same left press selects and arms movement, independent of prior selection.
      if (hit && hit->kind == PickResult::Kind::Part) {
        selectPart(ctx, hit->id);
        if (const PartTransform* t = ctx.workshop->transforms.find(hit->id)) {
          if (const auto plane = benchPlaneHit(ctx, ev.ndcX, ev.ndcY, t->position[1])) {
            s.mode = InteractionState::Mode::DragPart;
            s.transientMatrix = matrixFromTransform(*t);
            s.dragBenchY = t->position[1];
            s.dragPrevRotationY = t->rotationY;
            s.dragGrabOffset = Vec3(t->position[0], t->position[1], t->position[2]).sub(*plane);
            return;
          }
        }
      }
      if (hit && hit->kind == PickResult::Kind::Waypoint) {
        selectWaypoint(ctx, hit->id, hit->waypointIndex);
        if (const TubeRoute* route = ctx.workshop->routes.find(hit->id);
            route && hit->waypointIndex >= 0 &&
            static_cast<std::size_t>(hit->waypointIndex) < route->waypoints.size()) {
          const auto& point = route->waypoints[static_cast<std::size_t>(hit->waypointIndex)];
          if (const auto plane = benchPlaneHit(ctx, ev.ndcX, ev.ndcY, point[1])) {
            s.mode = InteractionState::Mode::DragWaypoint;
            s.transientWaypoints = route->waypoints;
            s.dragGrabOffset = Vec3(point[0], point[1], point[2]).sub(*plane);
            return;
          }
        }
      }

      // Empty space, tubes and port nubs resolve selection/connect clicks on release.
      // A left drag on empty space never rotates the camera.
      s.mode = InteractionState::Mode::Select;
      s.pressNdcX = ev.ndcX;
      s.pressNdcY = ev.ndcY;
      return;
    }

    case PointerEvent::Type::Move: {
      if ((s.mode == InteractionState::Mode::DragPart ||
           s.mode == InteractionState::Mode::DragWaypoint) && !s.dragMoved) {
        if (std::hypot(ev.ndcX - s.pressNdcX, ev.ndcY - s.pressNdcY) <= kClickNdcThreshold)
          return;
        s.dragMoved = true;
      }
      if (s.mode == InteractionState::Mode::DragPart) {
        // Transient only — NO store write mid-gesture (PartGizmo onDrag). The pose follows
        // the pointer's bench-plane hit at the captured height; rotation part untouched.
        if (const auto hit = benchPlaneHit(ctx, ev.ndcX, ev.ndcY, s.dragBenchY);
            hit.has_value()) {
          s.transientMatrix.setPosition(hit->x + s.dragGrabOffset.x, s.dragBenchY,
                                        hit->z + s.dragGrabOffset.z);
        }
      } else if (s.mode == InteractionState::Mode::DragWaypoint) {
        const auto& sel = ctx.workshop->selected;
        if (sel.has_value() && sel->kind == WorkshopSelection::Kind::Waypoint &&
            sel->waypointIndex.has_value() && *sel->waypointIndex >= 0 &&
            static_cast<std::size_t>(*sel->waypointIndex) < s.transientWaypoints.size()) {
          const std::size_t idx = static_cast<std::size_t>(*sel->waypointIndex);
          const double planeY = s.transientWaypoints[idx][1];
          if (const auto hit = benchPlaneHit(ctx, ev.ndcX, ev.ndcY, planeY); hit.has_value()) {
            s.transientWaypoints[idx] = {hit->x + s.dragGrabOffset.x, planeY,
                                        hit->z + s.dragGrabOffset.z};
          }
        }
      }
      // Selection gestures do not move the camera.
      return;
    }

    case PointerEvent::Type::Up: {
      // Fast drags may deliver only a release at the final position; include that last motion.
      if (s.mode == InteractionState::Mode::DragPart || s.mode == InteractionState::Mode::DragWaypoint) {
        PointerEvent finalMove = ev;
        finalMove.type = PointerEvent::Type::Move;
        handlePointer(s, ctx, finalMove);
      }
      if (s.mode == InteractionState::Mode::DragPart) {
        // ONE store write per drag (PartGizmo onDragEnd); a press-release that never moved
        // the transient commits nothing (no PivotControls drag ⇒ no onDragEnd).
        if (ctx.app->selectedNodeId.has_value()) {
          const std::string& id = *ctx.app->selectedNodeId;
          if (const PartTransform* t = ctx.workshop->transforms.find(id); t != nullptr) {
            if (s.transientMatrix.elements != matrixFromTransform(*t).elements) {
              // E17 1B.3: a real move only; a press with no movement writes nothing.
              ctx.app->markUserEdit("Move " + nodeNoun(ctx.app->nodes, id));
              setTransform(*ctx.workshop, id,
                           transformFromMatrix(s.transientMatrix, s.dragBenchY,
                                               s.dragPrevRotationY));
            }
          }
        }
        s.mode = InteractionState::Mode::Idle;
        return;
      }

      if (s.mode == InteractionState::Mode::DragWaypoint) {
        // Commit once on release (TubesLayer onDragEnd → commitWaypoints); unchanged working
        // copy ⇒ it was a click on the handle, not a drag.
        const auto& sel = ctx.workshop->selected;
        if (sel.has_value() && sel->kind == WorkshopSelection::Kind::Waypoint) {
          if (const TubeRoute* route = ctx.workshop->routes.find(sel->id);
              route != nullptr && route->waypoints != s.transientWaypoints) {
            commitWaypoints(ctx, sel->id, s.transientWaypoints);
          }
        }
        s.transientWaypoints.clear();  // dragWaypoints.current = null
        s.mode = InteractionState::Mode::Idle;
        return;
      }

      if (s.mode == InteractionState::Mode::Select) {
        // Click vs drag: R3F suppresses clicks past the movement threshold (file header).
        const double dx = ev.ndcX - s.pressNdcX;
        const double dy = ev.ndcY - s.pressNdcY;
        if (std::sqrt(dx * dx + dy * dy) <= kClickNdcThreshold) {
          const auto hit = pickAt(ctx, ev.ndcX, ev.ndcY);
          if (!hit.has_value()) {
            clearSelections(ctx);  // click-miss clears BOTH (WorkshopView onPointerMissed)
          } else {
            switch (hit->kind) {
              case PickResult::Kind::Tube:
                selectTube(ctx, hit->id);
                break;
              case PickResult::Kind::Waypoint:
                selectWaypoint(ctx, hit->id, hit->waypointIndex);
                break;
              case PickResult::Kind::PortNub:
                portClick(s, ctx, hit->id, hit->portId);
                break;
              case PickResult::Kind::Part:
                break;  // selected on Down (PartGizmo selectOnDown); click adds nothing
            }
          }
        }
        s.mode = InteractionState::Mode::Idle;
        return;
      }

      s.mode = InteractionState::Mode::Idle;
      return;
    }

    case PointerEvent::Type::DoubleClick: {
      // Double-click on a tube inserts a waypoint (TubeEdge.handleDoubleClick). The waypoint
      // spheres carry no double-click handler on the web; only a Tube hit acts.
      const auto hit = pickAt(ctx, ev.ndcX, ev.ndcY);
      if (hit.has_value() && hit->kind == PickResult::Kind::Tube) {
        insertWaypointAt(ctx, hit->id, hit->point);
      }
      return;
    }

    case PointerEvent::Type::Wheel: {
      // Zoom about the cursor hit or target plane. Disabled during an entity drag
      // (PivotControls sets controls.enabled = false for the gesture).
      if (s.mode == InteractionState::Mode::Idle || s.mode == InteractionState::Mode::Select) {
        zoomTowardPoint(*ctx.camera, zoomAnchor(ctx, ev.ndcX, ev.ndcY),
                        std::pow(kWheelDollyBase, ev.wheel));
      }
      return;
    }
  }
}

void handleKey(InteractionState& s, const InteractionContext& ctx, const KeyEvent& ev) {
  if (ctx.app == nullptr || ctx.workshop == nullptr) return;
  // NEVER while a text field is active (ImGui WantTextInput mirror of isEditingTarget) —
  // guards ALL keyboard rules (WorkshopView:117 / TubesLayer:465).
  if (ev.textFieldActive) return;

  if (ev.key == KeyEvent::Key::Escape) {
    // WorkshopView clears selection and the workshopStore-owned pending latch together.
    s.mode = InteractionState::Mode::Idle;
    s.transientWaypoints.clear();
    s.dragMoved = false;
    clearSelections(ctx);
    s.pending = std::nullopt;
    return;
  }

  // Delete/Backspace. Web listener registration runs the tube handler first; native
  // dispatches in that same precedence: tube/waypoint selection wins over part deletion.
  const std::optional<WorkshopSelection> sel = ctx.workshop->selected;
  if (sel.has_value() && sel->kind == WorkshopSelection::Kind::Tube) {
    // TubesLayer:468-471 — deleting a tube = deleting its edge.
    // E17 1B.3: the tube label must come first; deleteEdge would mark "Delete wire".
    ctx.app->markUserEdit("Delete tube");
    tubes::deleteTubeEdge(*ctx.app, *ctx.workshop, sel->id, ctx.writeback);
    return;
  }
  if (sel.has_value() && sel->kind == WorkshopSelection::Kind::Waypoint &&
      sel->waypointIndex.has_value()) {
    // TubesLayer:473-479 — remove the interior waypoint, freeze autoRouted, RESELECT THE
    // TUBE, schedule writeback.
    const TubeRoute* route = ctx.workshop->routes.find(sel->id);
    if (route == nullptr) return;
    ctx.app->markUserEdit("Delete waypoint");  // E17 1B.3: before the store write
    TubeRoute next = *route;
    next.waypoints.clear();
    for (std::size_t i = 0; i < route->waypoints.size(); i++) {
      if (static_cast<int>(i) != *sel->waypointIndex) next.waypoints.push_back(route->waypoints[i]);
    }
    next.autoRouted = false;
    setRoute(*ctx.workshop, sel->id, next);
    select(*ctx.workshop, WorkshopSelection{WorkshopSelection::Kind::Tube, sel->id, std::nullopt});
    scheduleWriteback(ctx, sel->id);
    return;
  }
  // WorkshopView:122-129 — delete the selected part; deleteNode clears selectedNodeId and
  // syncToGraph (the view's subscription) prunes the rest.
  if (ctx.app->selectedNodeId.has_value()) {
    ctx.app->deleteNode(*ctx.app->selectedNodeId);
    select(*ctx.workshop, std::nullopt);
  }
}

}  // namespace cryo::app::workshop
