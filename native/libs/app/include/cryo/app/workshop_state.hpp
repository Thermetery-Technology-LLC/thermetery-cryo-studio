// ============================================================================================
// cryo/app/workshop_state.hpp — C++ mirror of the Workshop 3D sub-store contract
// (src/store/workshopStore.ts, 241 lines @ aadc8e5). N8.0 [F] CONTRACT FILE — port modules
// must not edit it. Lane W1 implements src/workshop_state.cpp to these semantics.
//
// The graph store (AppState nodes/edges) stays the single source of truth for WHAT exists;
// this state only knows WHERE things sit in 3D. Strict SI: meters, radians.
//
// INSERTION ORDER IS LOAD-BEARING. The web stores transforms/routes as plain JS objects and
// serializeDesign dumps them as-is, so JS first-insertion key order == file key order ==
// seed/patch order. OrderedRecord<T> below reproduces that: upsert of an EXISTING key keeps
// its position (JS `{...old, [k]: v}` preserves first-insertion order); a NEW key appends.
// Never replace it with std::map/unordered_map. RECORDED DEVIATION (gate review): ES2015
// additionally enumerates integer-LIKE string keys first in ascending numeric order —
// reachable only through hand-authored files with pure-integer node/edge ids (app ids always
// carry a kind prefix); native keeps document order there, and unvisited designs stay
// byte-preserved either way via patchWorkshop's two-step guard.
//
// Web-parity semantics pinned for W1 (workshopStore.ts line refs):
//   - benchCell(i): col = i % 5, row = floor(i / 5) →
//     [(col − 2)·0.6, 0, row·0.6]  (row-major, X-centered on the 5-wide row; :69-73).
//   - occupies(t, cell): hypot(dx, dz) < 0.3 (SPACING/2; :75-79). nextFreeCell scans i = 0…
//     over benchCell(i) for the first cell no placed transform occupies (:82-87).
//   - defaultRouteSeed() = { waypoints: [], gaugeId: "3/8", autoRouted: true } (:89-91).
//   - setTransform/setRoute: plain upsert (:115-116). select: assign (:117).
//   - setCollisions: STRUCTURAL NO-OP GUARD — only assign when collisionsEqual(current, next)
//     is false; equality = sorted multiset compare of "edgeId|kind|otherId" keys (:98-107,
//     :121-123). Returns whether the list was replaced (the web guard's observable effect:
//     no store churn ⇒ no effect re-trigger loops).
//   - syncToGraph(nodes, edges) (:125-171), IN THIS ORDER:
//       1. prune orphan transforms (rebuild keeping ids ∈ nodeIds, original order; drop ⇒
//          changed);
//       2. seed NEW nodes in nodes-array order at nextFreeCell(placed) with rotationY 0,
//          each seeded transform joins `placed` immediately (placed starts as the kept
//          transforms' values in their record order);
//       3. prune orphan routes (same rebuild rule), then seed defaultRouteSeed() for every
//          edge id not present, in edges-array order;
//       4. selection GC: a selection whose id was pruned (kind Part → nodeIds, Tube/Waypoint
//          → edgeIds) clears to nullopt;
//       5. all four fields are replaced ONLY when something changed (returns changed).
//     NATIVE MIRROR RULE (plan Phase E doctrine): syncToGraph runs only while the Workshop
//     view is mounted (WorkshopView mount + graph-shape change), exactly like the web's
//     subscription — never from loadDesign, never from headless paths except the pinned
//     workshop CLI modes (--auto-route / dumps), which sync explicitly.
//
// sanitizeWorkshop (workshopStore.ts:198-241) is json-facing and therefore lives in the
// PRIVATE graph_io.hpp (mirroring readGraph); its rules, byte-pinned:
//   - non-object/null raw → empty section; v1 files (no workshop key) → empty section;
//   - transforms: skip ids ∉ nodeIds; entry must be an object; position must be a length-3
//     all-finite number array; rotationY a finite number; values copied fresh;
//   - routes: skip ids ∉ edgeIds; entry must be an object; gaugeId must be a string AND a
//     known gauge id (gaugeById ≠ nullopt — unknown gauges DROP the route); waypoints must be
//     an array of vec3s (every entry length-3 all-finite); autoRouted = the boolean when
//     present, ELSE waypoints.empty() (hand-authored waypoints default to manual);
//   - anything malformed is dropped SILENTLY (regenerates through syncToGraph).
//
// AppState coupling (implemented by W1 in app_state.cpp; pinned here):
//   - loadDesign: after readGraph, reify workshop = sanitizeWorkshop(doc["workshop"],
//     nodeIds, edgeIds) into AppState::workshop {transforms, routes}; selected = nullopt;
//     collisions cleared. (Web: appStore.ts:1080-1084 + setState :1182-1186.)
//   - serializeDesign: graph_io::patchWorkshop(doc, state) with the TWO-STEP GUARD:
//       (a) if encode(sanitizeWorkshop(doc["workshop"], docIds)) == encode(state) → leave the
//           subtree UNTOUCHED. This keeps unvisited designs byte-identical INCLUDING ones
//           carrying malformed junk (design_roundtrip_test.cpp:163-194 pins that fixture) —
//           a recorded deviation from the web, which re-emits the sanitized store on every
//           save. Sanitize-drops-on-save still happens the moment the state actually changes
//           (= web parity for every edited file), documented at Gate N8.
//       (b) else if doc["workshop"] != desired (nlohmann numeric-aware deep compare) →
//           doc["workshop"] = desired; the != guard preserves original integer/float tokens
//           when values are semantically equal (graph_io writeNumIfChanged precedent).
//     desired = ojson {"transforms": {...}, "routes": {...}} — exactly the two keys, in that
//     order (web serializeDesign appStore.ts:1028), records in state insertion order, route
//     objects in web key order {waypoints, gaugeId, autoRouted}, transform objects
//     {position, rotationY}.
//   - The empty-design ctor already seeds doc["workshop"] = {transforms:{}, routes:{}}
//     (app_state.cpp:296-299); an empty state encodes identically, so (a) holds for new docs.
// ============================================================================================
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace cryo::app {

// --------------------------------------------------------------------------------------------
// OrderedRecord — JS-object-semantics ordered map (first-insertion key order preserved)
// --------------------------------------------------------------------------------------------

template <typename T>
class OrderedRecord {
 public:
  using Entry = std::pair<std::string, T>;
  using const_iterator = typename std::vector<Entry>::const_iterator;
  using iterator = typename std::vector<Entry>::iterator;

  /// JS `obj[key] = value`: overwrite in place when the key exists (position kept), append
  /// otherwise.
  void upsert(const std::string& key, T value) {
    for (auto& e : entries_) {
      if (e.first == key) {
        e.second = std::move(value);
        return;
      }
    }
    entries_.emplace_back(key, std::move(value));
  }

  const T* find(const std::string& key) const {
    for (const auto& e : entries_) {
      if (e.first == key) return &e.second;
    }
    return nullptr;
  }
  T* find(const std::string& key) {
    for (auto& e : entries_) {
      if (e.first == key) return &e.second;
    }
    return nullptr;
  }
  bool contains(const std::string& key) const { return find(key) != nullptr; }

  std::size_t size() const { return entries_.size(); }
  bool empty() const { return entries_.empty(); }
  void clear() { entries_.clear(); }

  const_iterator begin() const { return entries_.begin(); }
  const_iterator end() const { return entries_.end(); }
  iterator begin() { return entries_.begin(); }
  iterator end() { return entries_.end(); }

  friend bool operator==(const OrderedRecord& a, const OrderedRecord& b) {
    return a.entries_ == b.entries_;  // order-sensitive by design (order is byte-relevant)
  }
  friend bool operator!=(const OrderedRecord& a, const OrderedRecord& b) { return !(a == b); }

 private:
  std::vector<Entry> entries_;
};

// --------------------------------------------------------------------------------------------
// Value types (workshopStore.ts:16-42)
// --------------------------------------------------------------------------------------------

struct PartTransform {
  /// Bench-space position of the part origin, m.
  std::array<double, 3> position{0, 0, 0};
  /// Rotation about the vertical (Y) axis, rad.
  double rotationY{0};

  friend bool operator==(const PartTransform& a, const PartTransform& b) {
    return a.position == b.position && a.rotationY == b.rotationY;
  }
  friend bool operator!=(const PartTransform& a, const PartTransform& b) { return !(a == b); }
};

struct TubeRoute {
  /// INTERIOR waypoints, m; endpoints always derive from the port poses.
  std::vector<std::array<double, 3>> waypoints;
  /// Tube gauge id — must be a known id from tubes/gauges (sanitize drops unknown ids).
  std::string gaugeId;
  /// True while the route is auto-generated (regenerated on part move).
  bool autoRouted{true};

  friend bool operator==(const TubeRoute& a, const TubeRoute& b) {
    return a.waypoints == b.waypoints && a.gaugeId == b.gaugeId && a.autoRouted == b.autoRouted;
  }
  friend bool operator!=(const TubeRoute& a, const TubeRoute& b) { return !(a == b); }
};

/// One detected tube collision (tubes/collision port). Part ⇒ otherId is a node id the tube
/// passes through; Tube ⇒ otherId is the other edge id (each tube of a colliding pair carries
/// its own entry).
struct TubeCollision {
  enum class Kind : uint8_t { Part, Tube };
  std::string edgeId;
  Kind kind{Kind::Part};
  std::string otherId;

  friend bool operator==(const TubeCollision& a, const TubeCollision& b) {
    return a.edgeId == b.edgeId && a.kind == b.kind && a.otherId == b.otherId;
  }
};

inline constexpr const char* toString(TubeCollision::Kind k) {
  switch (k) {
    case TubeCollision::Kind::Part: return "part";
    case TubeCollision::Kind::Tube: return "tube";
  }
  return "part";
}

struct WorkshopSelection {
  enum class Kind : uint8_t { Part, Tube, Waypoint };
  Kind kind{Kind::Part};
  std::string id;
  /// Present iff kind == Waypoint (interior waypoint index on edge `id`).
  std::optional<int> waypointIndex;

  friend bool operator==(const WorkshopSelection& a, const WorkshopSelection& b) {
    return a.kind == b.kind && a.id == b.id && a.waypointIndex == b.waypointIndex;
  }
};

/// Shape of the `workshop` design-file section (workshopStore.ts:179-182).
struct WorkshopFileSection {
  OrderedRecord<PartTransform> transforms;
  OrderedRecord<TubeRoute> routes;

  friend bool operator==(const WorkshopFileSection& a, const WorkshopFileSection& b) {
    return a.transforms == b.transforms && a.routes == b.routes;
  }
  friend bool operator!=(const WorkshopFileSection& a, const WorkshopFileSection& b) {
    return !(a == b);
  }
};

// --------------------------------------------------------------------------------------------
// State + actions (workshopStore.ts:44-171) — W1 implements in src/workshop_state.cpp
// --------------------------------------------------------------------------------------------

/// Grid spacing between auto-placed parts, m (exported on the web; BENCH_GRID_COLS = 5 and
/// the 0.3 occupancy radius are module-private — pin them in the .cpp).
inline constexpr double kBenchGridSpacing = 0.6;

struct WorkshopState {
  OrderedRecord<PartTransform> transforms;
  OrderedRecord<TubeRoute> routes;
  std::optional<WorkshopSelection> selected;
  std::vector<TubeCollision> collisions;
};

/// Canonical key for structural equality of collision lists: "edgeId|kind|otherId".
std::string collisionKey(const TubeCollision& c);

/// Sorted-multiset compare of collisionKey values (workshopStore.ts:102-107).
bool collisionsEqual(const std::vector<TubeCollision>& a, const std::vector<TubeCollision>& b);

void setTransform(WorkshopState& s, const std::string& nodeId, const PartTransform& t);
void setRoute(WorkshopState& s, const std::string& edgeId, const TubeRoute& r);
void select(WorkshopState& s, std::optional<WorkshopSelection> sel);

/// Replace the collision list; no-op (returns false) when structurally unchanged.
bool setCollisions(WorkshopState& s, std::vector<TubeCollision> next);

struct PartNode;  // graph_types.hpp
struct PartEdge;

/// Seed defaults for new node/edge ids (bench-grid auto-placement), prune orphans, GC the
/// selection. Returns true iff anything changed. Semantics pinned in the header block above.
bool syncToGraph(WorkshopState& s, const std::vector<PartNode>& nodes,
                 const std::vector<PartEdge>& edges);

}  // namespace cryo::app
