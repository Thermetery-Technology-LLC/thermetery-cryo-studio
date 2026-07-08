// ============================================================================================
// workshop_state.cpp — the Workshop 3D sub-store actions (N8/W1): a 1:1 port of
// src/store/workshopStore.ts (241 lines @ aadc8e5) onto the WorkshopState value type. The
// contract (OrderedRecord JS-object key semantics, the bench-grid constants, the pinned
// syncToGraph order) lives in cryo/app/workshop_state.hpp; the json-facing halves
// (sanitizeWorkshop/patchWorkshop) live in graph_io.cpp, mirroring readGraph.
//
// DOUBLE precision throughout, statement order and float fold order verbatim from the web
// source (line refs below). Strict SI: meters, radians.
// ============================================================================================
#include "cryo/app/workshop_state.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_set>

#include "cryo/app/graph_types.hpp"   // PartNode/PartEdge (syncToGraph inputs)
#include "cryo/app/tubes/gauges.hpp"  // kDefaultGaugeId (defaultRouteSeed)

namespace cryo::app {

namespace {

// ---- bench-grid auto-placement (workshopStore.ts:59-91; module-private on the web) ----------

/// Cells per bench row before wrapping to the next row (deeper on the bench; :66).
constexpr int kBenchGridCols = 5;

// Center of bench-grid cell `index` (row-major scan, centered on x; :69-73). col/row are
// exact small integers on both sides (JS `%` / Math.floor on non-negative ints == C++ int
// arithmetic), so the double folds below match the web bit-for-bit.
std::array<double, 3> benchCell(int index) {
  const int col = index % kBenchGridCols;
  const int row = index / kBenchGridCols;
  return {(col - (kBenchGridCols - 1) / 2.0) * kBenchGridSpacing, 0.0,
          row * kBenchGridSpacing};
}

// occupies (:75-79): hypot over the bench plane, strict `<` SPACING/2.
bool occupies(const PartTransform& t, const std::array<double, 3>& cell) {
  const double dx = t.position[0] - cell[0];
  const double dz = t.position[2] - cell[2];
  return std::hypot(dx, dz) < kBenchGridSpacing / 2;
}

// First free bench-grid cell given the transforms already placed (:82-87).
std::array<double, 3> nextFreeCell(const std::vector<PartTransform>& placed) {
  for (int i = 0;; i++) {
    const std::array<double, 3> cell = benchCell(i);
    const bool taken = std::any_of(placed.begin(), placed.end(),
                                   [&](const PartTransform& t) { return occupies(t, cell); });
    if (!taken) return cell;
  }
}

// defaultRouteSeed (:89-91).
TubeRoute defaultRouteSeed() { return TubeRoute{{}, tubes::kDefaultGaugeId, true}; }

}  // namespace

// --------------------------------------------------------------------------------------------
// Collision-list structural equality (workshopStore.ts:97-107)
// --------------------------------------------------------------------------------------------

std::string collisionKey(const TubeCollision& c) {
  return c.edgeId + "|" + toString(c.kind) + "|" + c.otherId;
}

// Sorted-multiset compare of collisionKey values. The web sorts by UTF-16 code units and we
// sort byte-wise, but any consistent total order yields the same multiset-equality verdict.
bool collisionsEqual(const std::vector<TubeCollision>& a, const std::vector<TubeCollision>& b) {
  if (a.size() != b.size()) return false;
  std::vector<std::string> ka;
  ka.reserve(a.size());
  for (const TubeCollision& c : a) ka.push_back(collisionKey(c));
  std::vector<std::string> kb;
  kb.reserve(b.size());
  for (const TubeCollision& c : b) kb.push_back(collisionKey(c));
  std::sort(ka.begin(), ka.end());
  std::sort(kb.begin(), kb.end());
  return ka == kb;
}

// --------------------------------------------------------------------------------------------
// Actions (workshopStore.ts:115-171)
// --------------------------------------------------------------------------------------------

// setTransform / setRoute: plain upsert (:115-116) — JS `{...old, [k]: v}` keeps an existing
// key's position and appends a new one, exactly OrderedRecord::upsert.
void setTransform(WorkshopState& s, const std::string& nodeId, const PartTransform& t) {
  s.transforms.upsert(nodeId, t);
}

void setRoute(WorkshopState& s, const std::string& edgeId, const TubeRoute& r) {
  s.routes.upsert(edgeId, r);
}

// select: assign (:117).
void select(WorkshopState& s, std::optional<WorkshopSelection> sel) {
  s.selected = std::move(sel);
}

// Structural no-op guard (:121-123): routeSync calls this after every pass; an unchanged list
// must not create new state (it would re-trigger effects that depend on the store and loop).
// The returned flag is that guard's observable effect.
bool setCollisions(WorkshopState& s, std::vector<TubeCollision> next) {
  if (collisionsEqual(s.collisions, next)) return false;
  s.collisions = std::move(next);
  return true;
}

// syncToGraph (:125-171) — the pinned order: prune transforms → seed new nodes → prune routes
// → seed new edges → selection GC → replace-only-when-changed. The collision list is NOT
// touched (the web set() replaces only transforms/routes/selected; routeSync refreshes
// collisions on the next pass).
bool syncToGraph(WorkshopState& s, const std::vector<PartNode>& nodes,
                 const std::vector<PartEdge>& edges) {
  std::unordered_set<std::string> nodeIds;
  nodeIds.reserve(nodes.size());
  for (const PartNode& n : nodes) nodeIds.insert(n.id);
  std::unordered_set<std::string> edgeIds;
  edgeIds.reserve(edges.size());
  for (const PartEdge& e : edges) edgeIds.insert(e.id);
  bool changed = false;

  // prune orphan transforms, keep the rest (record order preserved)
  OrderedRecord<PartTransform> transforms;
  for (const auto& [id, t] : s.transforms) {
    if (nodeIds.count(id) != 0) {
      transforms.upsert(id, t);
    } else {
      changed = true;
    }
  }
  // seed new parts onto free bench-grid cells (deterministic: node order). `placed` starts as
  // the kept transforms' values in record order; every seeded transform joins it immediately
  // so later seeds see earlier ones (:138-145).
  std::vector<PartTransform> placed;
  placed.reserve(transforms.size() + nodes.size());
  for (const auto& [id, t] : transforms) {
    (void)id;
    placed.push_back(t);
  }
  for (const PartNode& n : nodes) {
    if (transforms.contains(n.id)) continue;
    const PartTransform t{nextFreeCell(placed), 0.0};
    transforms.upsert(n.id, t);
    placed.push_back(t);
    changed = true;
  }

  // prune orphan routes, seed new edges (edges-array order; :147-158)
  OrderedRecord<TubeRoute> routes;
  for (const auto& [id, r] : s.routes) {
    if (edgeIds.count(id) != 0) {
      routes.upsert(id, r);
    } else {
      changed = true;
    }
  }
  for (const PartEdge& e : edges) {
    if (!routes.contains(e.id)) {
      routes.upsert(e.id, defaultRouteSeed());
      changed = true;
    }
  }

  // a selection that points at a pruned part/tube is cleared (:160-168; Tube AND Waypoint
  // selections both name an edge id)
  std::optional<WorkshopSelection> selected = s.selected;
  if (selected.has_value()) {
    const bool alive = selected->kind == WorkshopSelection::Kind::Part
                           ? nodeIds.count(selected->id) != 0
                           : edgeIds.count(selected->id) != 0;
    if (!alive) {
      selected = std::nullopt;
      changed = true;
    }
  }

  if (changed) {
    s.transforms = std::move(transforms);
    s.routes = std::move(routes);
    s.selected = std::move(selected);
  }
  return changed;
}

}  // namespace cryo::app
