// ============================================================================================
// workshop_state_test.cpp (labels cpu;app) — the split workshopState.ts persistence and
// workshopStore.ts live-action port contract (N8/W1):
//   - OrderedRecord upsert semantics (JS `{...old, [k]: v}` key-order rules);
//   - the sanitizeWorkshop drop-rule table (one case per silent-drop rule, the autoRouted
//     default, non-finite injections, v1-missing/non-object sections, and the JS
//     Object.entries-over-an-array parity corner);
//   - syncToGraph determinism (seed order = nodes order, the (col−2)·0.6 cell walk incl. the
//     row wrap at 5, occupancy skip, prune, selection GC part vs tube/waypoint, the changed
//     flag);
//   - collisionsEqual sorted-multiset semantics + the setCollisions structural no-op guard;
//   - patchWorkshop byte gates: the malformed-junk fixture (mirror of
//     design_roundtrip_test.cpp:163-194) stays byte-identical through an unvisited
//     loadDesign → serializeDesign, and an actual state edit replaces the subtree with
//     exactly {transforms, routes} — byte-idempotent on re-open/save.
// ============================================================================================
#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/app/app_state.hpp"
#include "cryo/app/graph_types.hpp"
#include "cryo/app/workshop_state.hpp"
#include "design_file.hpp"
#include "golden.hpp"
#include "graph_io.hpp"

using namespace cryo;
using namespace cryo::app;
using cryo::testing::check;
using cryo::testing::exitCode;
using cryo::testing::fail;

namespace {

using ojson = nlohmann::ordered_json;

PartNode makeNode(const std::string& id) {
  PartNode n;
  n.id = id;
  n.data = defaultPartData(PartKind::Txv);
  return n;
}

PartEdge makeEdge(const std::string& id, const std::string& source, const std::string& target) {
  PartEdge e;
  e.id = id;
  e.source = source;
  e.target = target;
  return e;
}

template <typename T>
std::vector<std::string> keysOf(const OrderedRecord<T>& r) {
  std::vector<std::string> keys;
  for (const auto& [k, v] : r) {
    (void)v;
    keys.push_back(k);
  }
  return keys;
}

// ---- (a) OrderedRecord upsert position semantics --------------------------------------------
void orderedRecordSemantics() {
  OrderedRecord<int> r;
  r.upsert("a", 1);
  r.upsert("b", 2);
  r.upsert("a", 3);  // existing key: overwrite in place, position kept
  r.upsert("c", 4);  // new key: appends
  check(r.size() == 3, "OrderedRecord: 3 entries after re-upsert");
  check((keysOf(r) == std::vector<std::string>{"a", "b", "c"}),
        "OrderedRecord: existing key keeps its position, new key appends");
  const int* a = r.find("a");
  check(a != nullptr && *a == 3, "OrderedRecord: upsert overwrote the value in place");
  check(r.contains("b") && !r.contains("z"), "OrderedRecord: contains");

  OrderedRecord<int> reordered;
  reordered.upsert("b", 2);
  reordered.upsert("a", 3);
  reordered.upsert("c", 4);
  check(r != reordered, "OrderedRecord: operator== is order-sensitive (order is byte-relevant)");
}

// ---- (b) sanitizeWorkshop rule table ---------------------------------------------------------

// 9 txv nodes t1..t9, 10 edges e1..e10, and a workshop section exercising one entry per
// silent-drop rule (workshopState.ts sanitizeWorkshop). Valid survivors: transforms t9 (first) and t1
// (last); routes e1, e6, e7, e8 — all in DOCUMENT order.
std::string sanitizeFixture() {
  ojson doc = ojson::object();
  doc["version"] = 5;
  doc["app"] = "cryo-studio";
  ojson nodes = ojson::array();
  for (int i = 1; i <= 9; i++) {
    ojson n = ojson::object();
    n["id"] = "t" + std::to_string(i);
    n["type"] = "txv";
    n["position"] = ojson::parse(R"({"x":0,"y":0})");
    n["data"] = ojson::parse(R"({"kind":"txv","superheat":6})");
    nodes.push_back(std::move(n));
  }
  doc["nodes"] = std::move(nodes);
  ojson edges = ojson::array();
  for (int i = 1; i <= 10; i++) {
    ojson e = ojson::object();
    e["id"] = "e" + std::to_string(i);
    e["source"] = "t1";
    e["target"] = "t2";
    edges.push_back(std::move(e));
  }
  doc["edges"] = std::move(edges);
  doc["workshop"] = ojson::parse(R"({
    "transforms": {
      "t9": {"position":[0.25,0,0.5],"rotationY":1.5},
      "ghost": {"position":[0,0,0],"rotationY":0},
      "t2": "not-an-object",
      "t3": {"position":[1,2],"rotationY":0},
      "t4": {"position":[1,"x",3],"rotationY":0},
      "t5": {"rotationY":0},
      "t6": {"position":[1,2,3]},
      "t7": {"position":[1,2,3],"rotationY":"0"},
      "t8": {"position":[0,0,0],"rotationY":true},
      "t1": {"position":[0.1,0,0.2],"rotationY":0.5}
    },
    "routes": {
      "e1": {"waypoints":[[0.1,0.2,0.3],[0.4,0.5,0.6]],"gaugeId":"3/8","autoRouted":false},
      "ghost-edge": {"waypoints":[],"gaugeId":"3/8","autoRouted":true},
      "e2": {"waypoints":[],"gaugeId":"9/16","autoRouted":true},
      "e3": {"waypoints":[],"gaugeId":5,"autoRouted":true},
      "e4": {"waypoints":"nope","gaugeId":"3/8"},
      "e5": {"waypoints":[[1,2]],"gaugeId":"3/8"},
      "e9": 42,
      "e10": {"waypoints":[]},
      "e6": {"waypoints":[[1,2,3]],"gaugeId":"1/4"},
      "e7": {"waypoints":[],"gaugeId":"1/2"},
      "e8": {"waypoints":[[4,5,6]],"gaugeId":"3/8","autoRouted":"yes"}
    }
  })");
  return doc.dump();
}

void sanitizeRuleTable() {
  DesignFile df;
  auto r = df.open(sanitizeFixture());
  check(r.ok, "sanitize: fixture opens", r.error);
  auto g = graph_io::readGraph(df);
  check(g.ok && g.nodes.size() == 9 && g.edges.size() == 10, "sanitize: graph reifies");
  const WorkshopFileSection sec = graph_io::sanitizeWorkshop(df, g.nodes, g.edges);

  // Transforms: orphan id, non-object entry, wrong-length / non-number position, missing
  // position, missing / non-number / boolean rotationY all drop; survivors keep doc order.
  check((keysOf(sec.transforms) == std::vector<std::string>{"t9", "t1"}),
        "sanitize: transform drop table (survivors t9,t1 in document order)");
  const PartTransform* t9 = sec.transforms.find("t9");
  check(t9 != nullptr && t9->position == std::array<double, 3>{0.25, 0, 0.5} &&
            t9->rotationY == 1.5,
        "sanitize: valid transform copied verbatim");
  const PartTransform* t1 = sec.transforms.find("t1");
  check(t1 != nullptr && t1->position == std::array<double, 3>{0.1, 0, 0.2} &&
            t1->rotationY == 0.5,
        "sanitize: second valid transform copied verbatim");

  // Routes: orphan id, unknown gauge, non-string gauge, missing gauge, non-array waypoints,
  // bad vec3 inside, non-object entry all drop; survivors keep doc order.
  check((keysOf(sec.routes) == std::vector<std::string>{"e1", "e6", "e7", "e8"}),
        "sanitize: route drop table (survivors e1,e6,e7,e8 in document order)");
  const TubeRoute* e1 = sec.routes.find("e1");
  check(e1 != nullptr && e1->waypoints.size() == 2 &&
            e1->waypoints[0] == std::array<double, 3>{0.1, 0.2, 0.3} &&
            e1->waypoints[1] == std::array<double, 3>{0.4, 0.5, 0.6} && e1->gaugeId == "3/8" &&
            !e1->autoRouted,
        "sanitize: valid route copied verbatim (explicit autoRouted false)");
  const TubeRoute* e6 = sec.routes.find("e6");
  check(e6 != nullptr && e6->gaugeId == "1/4" && !e6->autoRouted,
        "sanitize: missing autoRouted + hand-authored waypoints defaults to MANUAL (false)");
  const TubeRoute* e7 = sec.routes.find("e7");
  check(e7 != nullptr && e7->gaugeId == "1/2" && e7->autoRouted,
        "sanitize: missing autoRouted + empty waypoints defaults to auto (true)");
  const TubeRoute* e8 = sec.routes.find("e8");
  check(e8 != nullptr && !e8->autoRouted,
        "sanitize: non-boolean autoRouted falls back to the waypoints.empty() default");
}

void sanitizeNonFinite() {
  // Non-finite doubles reach sanitize through a patched document — and, ON THE WEB ONLY,
  // through overflow literals (JSON.parse("1e999") → Infinity, then isVec3 drops the entry).
  // Natively nlohmann REJECTS overflow literals at parse (out_of_range.406 — the whole file
  // refuses to open), a gate-review-recorded load divergence for that hand-authored corner;
  // the isVec3 / finite gates below stay load-bearing for the patched-document path.
  DesignFile df;
  check(df.open(sanitizeFixture()).ok, "sanitize: non-finite fixture opens");
  ojson& w = df.mutableDocument()["workshop"];
  w["transforms"]["t9"]["position"][1] = std::numeric_limits<double>::infinity();
  w["transforms"]["t1"]["rotationY"] = std::numeric_limits<double>::quiet_NaN();
  w["routes"]["e1"]["waypoints"][1][2] = -std::numeric_limits<double>::infinity();
  auto g = graph_io::readGraph(df);
  const WorkshopFileSection sec = graph_io::sanitizeWorkshop(df, g.nodes, g.edges);
  check(sec.transforms.empty(), "sanitize: non-finite position / rotationY drop the transform");
  check((keysOf(sec.routes) == std::vector<std::string>{"e6", "e7", "e8"}),
        "sanitize: a non-finite waypoint component drops the whole route");
}

void sanitizeSectionShapes() {
  // v1 file: no workshop key at all -> empty section.
  DesignFile df;
  check(df.open(R"({"version":1,"app":"cryobench","nodes":[],"edges":[]})").ok,
        "sanitize: v1 fixture opens");
  auto g = graph_io::readGraph(df);
  WorkshopFileSection sec = graph_io::sanitizeWorkshop(df, g.nodes, g.edges);
  check(sec.transforms.empty() && sec.routes.empty(), "sanitize: v1 (missing section) -> empty");
  check(sec == WorkshopFileSection{}, "sanitize: empty section compares equal to default");

  // Non-object section values -> empty (web `typeof raw !== 'object' || raw === null`).
  df.mutableDocument()["workshop"] = 42;
  sec = graph_io::sanitizeWorkshop(df, g.nodes, g.edges);
  check(sec == WorkshopFileSection{}, "sanitize: numeric section -> empty");
  df.mutableDocument()["workshop"] = nullptr;
  sec = graph_io::sanitizeWorkshop(df, g.nodes, g.edges);
  check(sec == WorkshopFileSection{}, "sanitize: null section -> empty");
  df.mutableDocument()["workshop"] = ojson::parse("[1,2,3]");
  sec = graph_io::sanitizeWorkshop(df, g.nodes, g.edges);
  check(sec == WorkshopFileSection{},
        "sanitize: array section -> empty (JS typeof passes, member lookups miss)");
  df.mutableDocument()["workshop"] = ojson::parse(R"({"transforms":7,"routes":"x"})");
  sec = graph_io::sanitizeWorkshop(df, g.nodes, g.edges);
  check(sec == WorkshopFileSection{}, "sanitize: non-object subtrees -> empty");
}

void sanitizeArraySubtreeJsParity() {
  // JS Object.entries over an ARRAY yields index-string keys ("0", "1", ...), so a node
  // literally named "0" adopts transforms[0] on the web; items() over an array mirrors that.
  const std::string src =
      R"({"version":5,"app":"cryo-studio",)"
      R"("nodes":[{"id":"0","type":"txv","position":{"x":0,"y":0},)"
      R"("data":{"kind":"txv","superheat":6}}],)"
      R"("edges":[],)"
      R"("workshop":{"transforms":[{"position":[1,2,3],"rotationY":0.5}],"routes":{}}})";
  DesignFile df;
  auto r = df.open(src);
  check(r.ok, "sanitize: array-subtree fixture opens", r.error);
  auto g = graph_io::readGraph(df);
  const WorkshopFileSection sec = graph_io::sanitizeWorkshop(df, g.nodes, g.edges);
  const PartTransform* t = sec.transforms.find("0");
  check(t != nullptr && t->position == std::array<double, 3>{1, 2, 3} && t->rotationY == 0.5,
        "sanitize: array transforms subtree adopts by index key (Object.entries parity)");
}

// ---- (c) syncToGraph determinism -------------------------------------------------------------
void syncSeedsDeterministically() {
  WorkshopState s;
  std::vector<PartNode> nodes;
  for (int i = 0; i < 6; i++) nodes.push_back(makeNode("n" + std::to_string(i)));
  const std::vector<PartEdge> edges{makeEdge("e1", "n0", "n1")};
  check(syncToGraph(s, nodes, edges), "sync: first call reports change");
  check(s.transforms.size() == 6, "sync: every node seeded");
  // The (col−2)·0.6 cell walk, row wrap at 5 (cell 5 -> col 0, row 1).
  const std::array<std::array<double, 3>, 6> want{{{-1.2, 0, 0},
                                                   {-0.6, 0, 0},
                                                   {0, 0, 0},
                                                   {0.6, 0, 0},
                                                   {1.2, 0, 0},
                                                   {-1.2, 0, 0.6}}};
  std::size_t i = 0;
  for (const auto& [id, t] : s.transforms) {
    check(id == nodes[i].id, "sync: seed order = nodes order @" + std::to_string(i));
    check(t.position == want[i], "sync: bench cell walk @" + std::to_string(i));
    check(t.rotationY == 0.0, "sync: seeded rotationY 0 @" + std::to_string(i));
    i++;
  }
  const TubeRoute* r = s.routes.find("e1");
  check(s.routes.size() == 1 && r != nullptr && r->waypoints.empty() && r->gaugeId == "3/8" &&
            r->autoRouted,
        "sync: edge seeded with defaultRouteSeed {[], 3/8, true}");
  // Determinism / changed flag: a second call is a structural no-op.
  check(!syncToGraph(s, nodes, edges), "sync: second call reports no change");
  check(s.transforms.size() == 6 && s.routes.size() == 1, "sync: second call left state intact");
}

void syncOccupancyAndPrune() {
  WorkshopState s;
  // "keep" sits 0.224 m from cell 0's center (hypot(0.2, 0.1) < 0.3 -> occupied).
  setTransform(s, "keep", PartTransform{{-1.0, 0, 0.1}, 0.7});
  setTransform(s, "dead", PartTransform{{0, 0, 0}, 0});  // orphan -> pruned
  setRoute(s, "gone", TubeRoute{{}, "1/2", false});      // orphan -> pruned
  const std::vector<PartNode> nodes{makeNode("keep"), makeNode("fresh")};
  const std::vector<PartEdge> edges{makeEdge("er", "keep", "fresh")};
  check(syncToGraph(s, nodes, edges), "sync: prune+seed reports change");
  check(s.transforms.size() == 2 && !s.transforms.contains("dead"),
        "sync: orphan transform pruned");
  const PartTransform* kept = s.transforms.find("keep");
  check(kept != nullptr && kept->position == std::array<double, 3>{-1.0, 0, 0.1} &&
            kept->rotationY == 0.7,
        "sync: kept transform untouched");
  const PartTransform* fresh = s.transforms.find("fresh");
  check(fresh != nullptr && fresh->position == std::array<double, 3>{-0.6, 0, 0},
        "sync: occupied cell 0 skipped -> seeds at cell 1");
  check(!s.routes.contains("gone") && s.routes.contains("er"),
        "sync: orphan route pruned, live edge seeded");

  // Outside the 0.3 occupancy radius the cell stays free: 0.35 m away does not block cell 0.
  WorkshopState s2;
  setTransform(s2, "far", PartTransform{{-0.85, 0, 0}, 0});
  const std::vector<PartNode> nodes2{makeNode("far"), makeNode("fresh")};
  syncToGraph(s2, nodes2, {});
  const PartTransform* fresh2 = s2.transforms.find("fresh");
  check(fresh2 != nullptr && fresh2->position == std::array<double, 3>{-1.2, 0, 0},
        "sync: a transform outside the 0.3 radius leaves cell 0 free");
}

void syncPlacedChain() {
  WorkshopState s;
  setTransform(s, "b", PartTransform{{-1.2, 0, 0}, 0});  // occupies cell 0
  const std::vector<PartNode> nodes{makeNode("a"), makeNode("b"), makeNode("c")};
  check(syncToGraph(s, nodes, {}), "sync: chain seed reports change");
  // placed starts [b@cell0]; "a" seeds cell 1 and joins placed IMMEDIATELY, so "c" sees it
  // and seeds cell 2 (nodes order, not record order, drives the walk).
  const PartTransform* a = s.transforms.find("a");
  const PartTransform* c = s.transforms.find("c");
  check(a != nullptr && a->position == std::array<double, 3>{-0.6, 0, 0},
        "sync: first new node takes the next free cell");
  check(c != nullptr && c->position == std::array<double, 3>{0, 0, 0},
        "sync: freshly seeded transforms join `placed` immediately");
  check((keysOf(s.transforms) == std::vector<std::string>{"b", "a", "c"}),
        "sync: record order = kept-first, then new nodes in nodes order");
}

void syncSelectionGC() {
  WorkshopState s;
  const std::vector<PartNode> nodes{makeNode("alive")};
  const std::vector<PartEdge> edges{makeEdge("e-alive", "alive", "alive")};
  syncToGraph(s, nodes, edges);

  select(s, WorkshopSelection{WorkshopSelection::Kind::Part, "alive", std::nullopt});
  check(!syncToGraph(s, nodes, edges), "GC: live part selection is a no-op");
  check(s.selected.has_value(), "GC: live part selection kept");

  select(s, WorkshopSelection{WorkshopSelection::Kind::Part, "zombie", std::nullopt});
  check(syncToGraph(s, nodes, edges), "GC: dead part selection reports change (only change)");
  check(!s.selected.has_value(), "GC: dead part selection cleared");

  // Tube selections are judged against EDGE ids: "alive" is a node id, dead as a tube.
  select(s, WorkshopSelection{WorkshopSelection::Kind::Tube, "alive", std::nullopt});
  check(syncToGraph(s, nodes, edges) && !s.selected.has_value(),
        "GC: tube selection uses edge ids (node id clears)");

  select(s, WorkshopSelection{WorkshopSelection::Kind::Waypoint, "e-alive", 1});
  check(!syncToGraph(s, nodes, edges) && s.selected.has_value(),
        "GC: waypoint selection on a live edge kept");

  select(s, WorkshopSelection{WorkshopSelection::Kind::Waypoint, "e-dead", 0});
  check(syncToGraph(s, nodes, edges) && !s.selected.has_value(),
        "GC: waypoint selection on a pruned edge cleared");
}

// ---- (d) collisionsEqual + setCollisions guard -----------------------------------------------
void collisionSemantics() {
  using K = TubeCollision::Kind;
  const TubeCollision a{"e1", K::Part, "n1"};
  const TubeCollision b{"e1", K::Tube, "e2"};
  const TubeCollision c{"e2", K::Tube, "e1"};
  check(collisionKey(a) == "e1|part|n1", "collisionKey: part format");
  check(collisionKey(b) == "e1|tube|e2", "collisionKey: tube format");
  check(collisionsEqual({a, b, c}, {c, a, b}), "collisionsEqual: order-insensitive");
  check(!collisionsEqual({a, b}, {a, b, c}), "collisionsEqual: length mismatch");
  check(!collisionsEqual({a, a, b}, {a, b, b}),
        "collisionsEqual: MULTISET semantics (duplicate counts matter)");
  check(!collisionsEqual({TubeCollision{"e1", K::Part, "x"}}, {TubeCollision{"e1", K::Tube, "x"}}),
        "collisionsEqual: kind participates in the key");

  WorkshopState s;
  check(!setCollisions(s, {}), "setCollisions: empty -> empty is a no-op");
  check(setCollisions(s, {a, b}), "setCollisions: real change replaces");
  check(!setCollisions(s, {b, a}), "setCollisions: reordered-equal list is a structural no-op");
  check(s.collisions.size() == 2 && s.collisions[0] == a && s.collisions[1] == b,
        "setCollisions: the no-op keeps the ORIGINAL list (no churn)");
  check(setCollisions(s, {a}), "setCollisions: shrink replaces");
  check(s.collisions.size() == 1 && s.collisions[0] == a, "setCollisions: replaced list adopted");
}

// ---- (e) patchWorkshop byte gates ------------------------------------------------------------

void patchWorkshopDirect() {
  // The design_roundtrip_test.cpp:163-194 fixture, verbatim: malformed workshop junk + an
  // unknown top-level key.
  const std::string src =
      R"({"version":3,"app":"cryo-studio","nodes":[],"edges":[],)"
      R"("ambient":{"T":298.15,"relHumidity":0.45},)"
      R"("workshop":{"transforms":{"a":[1,2,3]},"routes":["r1","r2"]},)"
      R"("customKey":{"nested":true,"n":7})"
      R"(})";
  DesignFile df;
  check(df.open(src).ok, "direct: junk fixture opens");
  const std::string canon = df.save();
  auto g = graph_io::readGraph(df);

  // (a) empty state == sanitize(junk) -> the subtree is left COMPLETELY untouched.
  graph_io::patchWorkshop(df, WorkshopFileSection{}, g.nodes, g.edges);
  check(df.save() == canon, "direct: two-step guard leaves the junk subtree untouched");

  // (b) a non-empty state replaces the subtree; a repeated identical patch is then stable
  // through the numeric-aware != guard (no rewrite, tokens preserved).
  WorkshopFileSection sec;
  sec.transforms.upsert("a", PartTransform{{1, 2, 3}, 0});
  graph_io::patchWorkshop(df, sec, g.nodes, g.edges);
  const std::string after = df.save();
  check(after != canon && after.find("\"r1\"") == std::string::npos,
        "direct: state change replaces the junk subtree");
  graph_io::patchWorkshop(df, sec, g.nodes, g.edges);
  check(df.save() == after, "direct: repeated identical patch is byte-stable");
}

void patchWorkshopThroughAppState() {
  // Fixture: a one-node design generated from a seed store (so the ambient/plate sections
  // match state defaults and the byte gate isolates the workshop behavior), with the
  // design_roundtrip malformed-junk workshop + an unknown top-level key spliced in.
  AppState seed;
  const std::string nodeId = seed.addPart(PartKind::Compressor, Vec2{0, 0});
  ojson doc = ojson::parse(seed.serializeDesign());
  doc["workshop"] = ojson::parse(R"({"transforms":{"a":[1,2,3]},"routes":["r1","r2"]})");
  doc["customKey"] = ojson::parse(R"({"nested":true,"n":7})");
  const std::string fixture = doc.dump(2);

  DesignFile ref;
  check(ref.open(fixture).ok, "appstate: junk fixture opens");
  const std::string canon = ref.save();

  // Unvisited: loadDesign -> serializeDesign must be byte-identical, junk intact.
  AppState s;
  auto lr = s.loadDesign(fixture);
  check(lr.ok, "appstate: junk fixture loads", lr.error);
  check(s.workshop.transforms.empty() && s.workshop.routes.empty(),
        "appstate: junk sanitizes to the empty state");
  const std::string out1 = s.serializeDesign();
  check(out1 == canon, "appstate: unvisited serialize is byte-identical to the canonical save");
  check(out1.find("\"r1\"") != std::string::npos, "appstate: junk routes array still present");

  // Mutate the state -> the junk is GONE, replaced by exactly {transforms, routes}.
  setTransform(s.workshop, nodeId, PartTransform{{0.6, 0, 0}, 0.25});
  const std::string out2 = s.serializeDesign();
  check(out2.find("\"r1\"") == std::string::npos, "appstate: junk gone after a state edit");
  ojson reparsed = ojson::parse(out2);
  const ojson& w = reparsed["workshop"];
  std::vector<std::string> keys;
  for (const auto& el : w.items()) keys.push_back(el.key());
  check((keys == std::vector<std::string>{"transforms", "routes"}),
        "appstate: workshop keys are exactly transforms,routes in order");
  check(w["transforms"][nodeId]["position"] == ojson::array({0.6, 0, 0}) &&
            w["transforms"][nodeId]["rotationY"] == 0.25,
        "appstate: desired transform object written ({position, rotationY})");
  check(w["routes"].is_object() && w["routes"].empty(),
        "appstate: junk routes array replaced by the empty object");
  check(reparsed["customKey"]["nested"] == true && reparsed["customKey"]["n"] == 7,
        "appstate: unknown top-level key preserved through the workshop rewrite");

  // Byte-idempotent through a plain re-open/save AND through a full AppState reload.
  DesignFile df2;
  check(df2.open(out2).ok && df2.save() == out2,
        "appstate: edited output is byte-idempotent (DesignFile re-open/save)");
  AppState s2;
  check(s2.loadDesign(out2).ok && s2.serializeDesign() == out2,
        "appstate: edited output is byte-idempotent (AppState reload)");
  const PartTransform* t = s2.workshop.transforms.find(nodeId);
  check(t != nullptr && t->position == std::array<double, 3>{0.6, 0, 0} && t->rotationY == 0.25,
        "appstate: edited transform round-trips through the reload");
}

void run() {
  orderedRecordSemantics();
  sanitizeRuleTable();
  sanitizeNonFinite();
  sanitizeSectionShapes();
  sanitizeArraySubtreeJsParity();
  syncSeedsDeterministically();
  syncOccupancyAndPrune();
  syncPlacedChain();
  syncSelectionGC();
  collisionSemantics();
  patchWorkshopDirect();
  patchWorkshopThroughAppState();
}

}  // namespace

int main() {
  try {
    run();
  } catch (const std::exception& e) {
    fail("workshop_state_test threw", e.what());
  }
  return exitCode();
}
