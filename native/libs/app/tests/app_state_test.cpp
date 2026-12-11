#include "cryo/plate/adaptive_plate.hpp"
// ============================================================================================
// app_state_test.cpp (labels cpu;app) — the composed web-store action contract as pure
// transitions (app_state.hpp). Mirrors the direct graphActions/cycleSlice/plateInput/
// plateMeshState/plateSlice/design-file suites where a corresponding rule exists:
//   - the full staleness matrix (move/select never stale; delete/add/connect/updateNodeData/
//     setEdgeLine-real-change do; setAmbient IFF a result exists; failRunCycle NOT stale;
//     clear/setGraph reset);
//   - onConnect replacement filter (same source handle → 1 edge; same target handle → replace);
//   - setEdgeLine no-op branches (missing edge / unchanged / clear-when-absent) + real change;
//   - addPart id template + advanceNodeCounter (load "compressor-7" → addPart yields "-8");
//   - applyPlateToLoop 3 branches with VERBATIM reason strings + the success write;
//   - effectiveChannelSpec fromCycle (fabricated ok SystemResult with a statePoint id '4') and
//     manual (quality clamp, compressor-refrigerant fallback);
//   - effectiveTcoolant both modes; totalLoad;
//   - loadDesign for each committed fixture (node/edge counts + ambient rule) + the open→
//     serializeDesign byte round-trip for the current v5 fixtures (the round-trip gate) +
//     minimal-v1's v1→v5 enrichment accepted; serialize of a NEW design (addPart) → loadDesign
//     accepts it;
//   - N8/W1 workshop coupling: loadDesign reifies the workshop section (sanitizeWorkshop) and
//     an UNVISITED design — empty or carrying real transforms/routes — serializes
//     byte-identically (patchWorkshop guard step (a)).
// ============================================================================================
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <sstream>
#include <string>
#include <variant>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/app/app_state.hpp"
#include "cryo/app/demos.hpp"
#include "cryo/app/graph_types.hpp"
#include "cryo/app/loadmap.hpp"
#include "cryo/app/plate_geometry.hpp"  // proposePorts — E18 2B.1 centred-import case
#include "cryo/plate/channels/label.hpp"  // resolveChannelPorts — E18 2B.1 centred-import case
#include "cryo/plate/design_lower.hpp"
#include "cryo/app/plate_material.hpp"  // E9 (D-E9-6) catalog resolution / run-gate predicate
#include "cryo/plate/channels/jetChf.hpp"  // E12ε F5/F7 — the ENGINE verdict on a reloaded spec
#include "cryo/plate/sample.hpp"    // makeBoxMesh — v0.5 flooded-pool apply-to-loop real run
#include "cryo/plate/simulate.hpp"  // simulatePlate — v0.5 flooded-pool apply-to-loop real run
#include "cryo/plate/stl.hpp"       // meshBounds — E18 2B.1 centred-import case
#include "cryo/plate/voxelize.hpp"  // MAX_STRUCTURAL_CELLS — pins the D-V4-2 reader saturation
#include "design_file.hpp"  // DesignFile — the canonical save() the round-trip gate compares to
#include "golden.hpp"
#include "json_adapters.hpp"  // cryo_core src: to_json for the run-input field compare (E18 2E.2)

namespace fs = std::filesystem;
using namespace cryo;
using namespace cryo::app;
using cryo::testing::check;
using cryo::testing::exitCode;
using cryo::testing::fail;
using cryo::testing::validationRoot;

namespace {

std::string readFile(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

// ---- E4/P1.3 mesh-import fixtures -----------------------------------------------------------
// This test binary does not link cryo_plate (app_state.hpp only forward-declares
// cryo::plate::RotAxis; see its doc comment) so fixtures are hand-rolled rather than built via
// cryo::plate::makeBoxMesh. An axis-aligned box's 12 triangles (2 per face, from its 8
// corners) — every triangle shares a corner with at least one other, so splitComponents welds
// the whole box into ONE component.
TriangleMesh testBox(double x0, double y0, double z0, double x1, double y1, double z1) {
  const std::array<std::array<double, 3>, 8> c{{
      {x0, y0, z0}, {x1, y0, z0}, {x1, y1, z0}, {x0, y1, z0},
      {x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1},
  }};
  const int faces[6][4] = {
      {0, 1, 2, 3}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7},
  };
  std::vector<float> pos;
  pos.reserve(6 * 2 * 9);
  auto push = [&](int i) {
    for (int a = 0; a < 3; a++) {
      pos.push_back(static_cast<float>(c[static_cast<size_t>(i)][static_cast<size_t>(a)]));
    }
  };
  for (const auto& f : faces) {
    push(f[0]); push(f[1]); push(f[2]);
    push(f[0]); push(f[2]); push(f[3]);
  }
  return {pos};
}

// Concatenate two meshes' positions (mirrors the concatMeshes helper the web test uses).
TriangleMesh concatTwo(const TriangleMesh& a, const TriangleMesh& b) {
  std::vector<float> pos = a.positions;
  pos.insert(pos.end(), b.positions.begin(), b.positions.end());
  return {pos};
}

struct TestBounds {
  std::array<double, 3> min{};
  std::array<double, 3> max{};
};

TestBounds boundsOf(const TriangleMesh& m) {
  TestBounds b;
  b.min = {HUGE_VAL, HUGE_VAL, HUGE_VAL};
  b.max = {-HUGE_VAL, -HUGE_VAL, -HUGE_VAL};
  for (size_t i = 0; i + 2 < m.positions.size(); i += 3) {
    for (int a = 0; a < 3; a++) {
      const double v = m.positions[i + static_cast<size_t>(a)];
      if (v < b.min[static_cast<size_t>(a)]) b.min[static_cast<size_t>(a)] = v;
      if (v > b.max[static_cast<size_t>(a)]) b.max[static_cast<size_t>(a)] = v;
    }
  }
  return b;
}

// A small linear graph the store can operate on: compressor-a -> condenser-b.
void seedTwoNodeGraph(AppState& s) {
  PartNode a;
  a.id = "compressor-a";
  a.position = Vec2{0, 0};
  a.data = defaultPartData(PartKind::Compressor);
  PartNode b;
  b.id = "condenser-b";
  b.position = Vec2{100, 0};
  b.data = defaultPartData(PartKind::Condenser);
  s.setGraph({a, b}, {});  // setGraph resets stale to false
}

EngineJobToken claimEngine(AppState& s, EngineJobKind kind) {
  s.engineReady({});
  const auto started = startEngineJob(s.engineCoordinator, kind);
  check(started.has_value(), "test fixture claims a ready engine job");
  if (!started) return EngineJobToken{kind, 0};
  s.engineCoordinator = started->coordinator;
  return started->token;
}

PlateResultPresentationProvenance solvedProvenance(const std::string& label) {
  PlateResultPresentationProvenance provenance;
  provenance.loadSources = {
      HeatSourceRect{0, 0, 0.01, 0.01, 77, label, std::nullopt},
  };
  provenance.channelsCorrelation = BoilingCorrelation::Kandlikar;
  provenance.channelCycleContext = PlateChannelCycleContext{"previous-loop", 77, 4};
  return provenance;
}

// ---- staleness matrix ----------------------------------------------------------------------
void stalenessMatrix() {
  // moveNode never stale.
  {
    AppState s;
    seedTwoNodeGraph(s);
    s.cycleStale = false;
    s.moveNode("compressor-a", Vec2{5, 5});
    check(!s.cycleStale, "moveNode never marks stale");
    // position actually moved.
    auto it = std::find_if(s.nodes.begin(), s.nodes.end(),
                           [](const PartNode& n) { return n.id == "compressor-a"; });
    check(it != s.nodes.end() && it->position.x == 5 && it->position.y == 5,
          "moveNode updates position");
  }
  // setSelectedNode never stale.
  {
    AppState s;
    seedTwoNodeGraph(s);
    s.cycleStale = false;
    s.setSelectedNode(std::string("condenser-b"));
    check(!s.cycleStale, "setSelectedNode never marks stale");
    check(s.selectedNodeId == std::optional<std::string>("condenser-b"), "selection set");
  }
  // deleteEdge marks stale.
  {
    AppState s;
    seedTwoNodeGraph(s);
    s.onConnect(Connection{"compressor-a", "condenser-b", std::string("out"), std::string("in")});
    s.cycleStale = false;
    s.deleteEdge("ecompressor-a:out-condenser-b:in");
    check(s.cycleStale, "deleteEdge marks stale");
    check(s.edges.empty(), "deleteEdge removed the edge");
  }
  // deleteNode marks stale + removes incident edges + clears matching selection.
  {
    AppState s;
    seedTwoNodeGraph(s);
    s.onConnect(Connection{"compressor-a", "condenser-b", std::string("out"), std::string("in")});
    s.setSelectedNode(std::string("compressor-a"));
    s.cycleStale = false;
    s.deleteNode("compressor-a");
    check(s.cycleStale, "deleteNode marks stale");
    check(s.nodes.size() == 1 && s.nodes[0].id == "condenser-b", "deleteNode removed the node");
    check(s.edges.empty(), "deleteNode removed incident edges");
    check(!s.selectedNodeId.has_value(), "deleteNode cleared selection pointing at it");
  }
  // deleteNode does NOT clear a selection pointing elsewhere.
  {
    AppState s;
    seedTwoNodeGraph(s);
    s.setSelectedNode(std::string("condenser-b"));
    s.deleteNode("compressor-a");
    check(s.selectedNodeId == std::optional<std::string>("condenser-b"),
          "deleteNode keeps unrelated selection");
  }
  // addPart marks stale (also covered below).
  {
    AppState s;
    s.cycleStale = false;
    s.addPart(PartKind::Txv, Vec2{0, 0});
    check(s.cycleStale, "addPart marks stale");
  }
  // onConnect marks stale.
  {
    AppState s;
    seedTwoNodeGraph(s);
    s.cycleStale = false;
    s.onConnect(Connection{"compressor-a", "condenser-b", std::string("out"), std::string("in")});
    check(s.cycleStale, "onConnect marks stale");
  }
  // updateNodeData marks stale.
  {
    AppState s;
    seedTwoNodeGraph(s);
    s.cycleStale = false;
    auto it = std::find_if(s.nodes.begin(), s.nodes.end(),
                           [](const PartNode& n) { return n.id == "compressor-a"; });
    CompressorData d = std::get<CompressorData>(it->data);
    d.speed = 60.0;
    s.updateNodeData("compressor-a", PartData{d});
    check(s.cycleStale, "updateNodeData marks stale");
    auto it2 = std::find_if(s.nodes.begin(), s.nodes.end(),
                            [](const PartNode& n) { return n.id == "compressor-a"; });
    check(std::get<CompressorData>(it2->data).speed == 60.0, "updateNodeData applied the patch");
  }
  // setAmbient stale IFF a cycleResult exists.
  {
    AppState s;
    s.cycleStale = false;
    s.setAmbient(300.0, std::nullopt);
    check(!s.cycleStale, "setAmbient with no result does NOT mark stale");
    check(s.ambient.T == 300.0, "setAmbient patched T");
    check(s.ambient.relHumidity == 0.45, "setAmbient left RH untouched (nullopt)");

    auto res = std::make_shared<SystemResult>();
    res->ok = true;
    s.cycleResult = res;
    s.cycleStale = false;
    s.setAmbient(std::nullopt, 0.6);
    check(s.cycleStale, "setAmbient WITH a result marks stale");
    check(s.ambient.relHumidity == 0.6, "setAmbient patched RH");
  }
  // failRunCycle NOT stale.
  {
    AppState s;
    s.cycleStale = true;
    const EngineJobToken token = claimEngine(s, EngineJobKind::Cycle);
    s.failRunCycle(token, "boom");
    check(!s.cycleStale, "failRunCycle result is NOT stale");
    check(s.cycleResult && !s.cycleResult->ok &&
              s.cycleResult->error == std::optional<std::string>("boom"),
          "failRunCycle produced an error-shaped result");
    check(s.cycleResult->loops.empty() && s.cycleResult->netCapacity == 0 &&
              s.cycleResult->systemCOP == 0,
          "failRunCycle result has empty loops + zeros");
    check(!s.cycleRunning() && s.workerStatus() == WorkerStatus::Ready,
          "failRunCycle clears running + sets Ready");
  }
  // clearGraph resets result/stale/compileErrors.
  {
    AppState s;
    seedTwoNodeGraph(s);
    s.cycleResult = std::make_shared<SystemResult>();
    s.cycleStale = true;
    s.compileErrors = {"x"};
    s.clearGraph();
    check(s.nodes.empty() && s.edges.empty(), "clearGraph empties the graph");
    check(!s.cycleResult && !s.cycleStale && s.compileErrors.empty(),
          "clearGraph resets result/stale/compileErrors");
  }
  // setGraph resets result/stale/compileErrors.
  {
    AppState s;
    s.cycleResult = std::make_shared<SystemResult>();
    s.cycleStale = true;
    s.compileErrors = {"y"};
    seedTwoNodeGraph(s);
    check(s.nodes.size() == 2, "setGraph installed nodes");
    check(!s.cycleResult && !s.cycleStale && s.compileErrors.empty(),
          "setGraph resets result/stale/compileErrors");
  }
}

// ---- onConnect replacement filter ----------------------------------------------------------
void onConnectReplacement() {
  // Two connects from the SAME source handle collapse to one edge (the newer one).
  {
    AppState s;
    PartNode a{"compressor-1", Vec2{0, 0}, defaultPartData(PartKind::Compressor)};
    PartNode b{"condenser-1", Vec2{0, 0}, defaultPartData(PartKind::Condenser)};
    PartNode c{"evaporator-1", Vec2{0, 0}, defaultPartData(PartKind::Evaporator)};
    s.setGraph({a, b, c}, {});
    s.onConnect(Connection{"compressor-1", "condenser-1", std::string("out"), std::string("in")});
    s.onConnect(Connection{"compressor-1", "evaporator-1", std::string("out"), std::string("in")});
    check(s.edges.size() == 1, "same source handle → single edge after replacement");
    check(s.edges[0].target == "evaporator-1", "the newer edge survives");
    check(s.edges[0].id == "ecompressor-1:out-evaporator-1:in", "onConnect id template");
  }
  // Two connects into the SAME target handle collapse to one edge.
  {
    AppState s;
    PartNode a{"compressor-1", Vec2{0, 0}, defaultPartData(PartKind::Compressor)};
    PartNode b{"condenser-1", Vec2{0, 0}, defaultPartData(PartKind::Condenser)};
    PartNode c{"evaporator-1", Vec2{0, 0}, defaultPartData(PartKind::Evaporator)};
    s.setGraph({a, b, c}, {});
    s.onConnect(Connection{"compressor-1", "condenser-1", std::string("out"), std::string("in")});
    s.onConnect(Connection{"evaporator-1", "condenser-1", std::string("out"), std::string("in")});
    check(s.edges.size() == 1, "same target handle → single edge after replacement");
    check(s.edges[0].source == "evaporator-1", "the newer incoming edge survives");
  }
  // Default handles ('out'/'in') apply in the comparison when the connection omits them.
  {
    AppState s;
    PartNode a{"compressor-1", Vec2{0, 0}, defaultPartData(PartKind::Compressor)};
    PartNode b{"condenser-1", Vec2{0, 0}, defaultPartData(PartKind::Condenser)};
    PartNode c{"evaporator-1", Vec2{0, 0}, defaultPartData(PartKind::Evaporator)};
    s.setGraph({a, b, c}, {});
    // First with explicit 'out', then omit the handle — same effective source handle → replace.
    s.onConnect(Connection{"compressor-1", "condenser-1", std::string("out"), std::string("in")});
    s.onConnect(Connection{"compressor-1", "evaporator-1", std::nullopt, std::nullopt});
    check(s.edges.size() == 1, "omitted handle defaults to 'out'/'in' in the replacement filter");
    check(s.edges[0].id == "ecompressor-1:out-evaporator-1:in",
          "omitted handle still uses defaults in the id");
    check(!s.edges[0].sourceHandle.has_value() && !s.edges[0].targetHandle.has_value(),
          "omitted handles stored as absent (defaults applied only at use time)");
  }
  // Distinct handles do NOT collide (cascade cold-in vs hot-in on the same target).
  {
    AppState s;
    PartNode a{"compressor-1", Vec2{0, 0}, defaultPartData(PartKind::Compressor)};
    PartNode b{"compressor-2", Vec2{0, 0}, defaultPartData(PartKind::Compressor)};
    PartNode hx{"cascadehx-1", Vec2{0, 0}, defaultPartData(PartKind::Cascadehx)};
    s.setGraph({a, b, hx}, {});
    s.onConnect(Connection{"compressor-1", "cascadehx-1", std::string("out"), std::string("hot-in")});
    s.onConnect(Connection{"compressor-2", "cascadehx-1", std::string("out"), std::string("cold-in")});
    check(s.edges.size() == 2, "distinct target handles coexist (no false replacement)");
  }
}

// ---- setEdgeLine no-op + real change --------------------------------------------------------
void setEdgeLineBranches() {
  AppState s;
  PartNode a{"compressor-1", Vec2{0, 0}, defaultPartData(PartKind::Compressor)};
  PartNode b{"condenser-1", Vec2{0, 0}, defaultPartData(PartKind::Condenser)};
  s.setGraph({a, b}, {});
  s.onConnect(Connection{"compressor-1", "condenser-1", std::string("out"), std::string("in")});
  const std::string eid = "ecompressor-1:out-condenser-1:in";

  // Missing edge: no-op (no stale re-flag).
  s.cycleStale = false;
  s.setEdgeLine("no-such-edge", LineSpec{});
  check(!s.cycleStale, "setEdgeLine on a missing edge is a no-op (not stale)");

  // Clear when already absent: no-op.
  s.cycleStale = false;
  s.setEdgeLine(eid, std::nullopt);
  check(!s.cycleStale, "setEdgeLine clear-when-absent is a no-op (not stale)");

  // Real change: set a line → stale, line stored.
  LineSpec line;
  line.length = 6.0;
  line.innerDiameter = 0.01;
  line.bendCount = 2.0;
  line.heatGain = 5.0;
  s.cycleStale = false;
  s.setEdgeLine(eid, line);
  check(s.cycleStale, "setEdgeLine real change marks stale");
  auto it = std::find_if(s.edges.begin(), s.edges.end(),
                         [&](const PartEdge& e) { return e.id == eid; });
  check(it != s.edges.end() && it->line.has_value() && it->line->length == 6.0 &&
            it->line->heatGain == std::optional<double>(5.0),
        "setEdgeLine stored the line");

  // Deep-equal write of the SAME line: no-op.
  s.cycleStale = false;
  LineSpec sameLine = line;
  s.setEdgeLine(eid, sameLine);
  check(!s.cycleStale, "setEdgeLine deep-equal write is a no-op (not stale)");

  // A differing field (heatGain) is a real change.
  s.cycleStale = false;
  LineSpec changed = line;
  changed.heatGain = 7.0;
  s.setEdgeLine(eid, changed);
  check(s.cycleStale, "setEdgeLine differing heatGain marks stale");

  // Clearing a present line is a real change.
  s.cycleStale = false;
  s.setEdgeLine(eid, std::nullopt);
  check(s.cycleStale, "setEdgeLine clearing a present line marks stale");
  auto it2 = std::find_if(s.edges.begin(), s.edges.end(),
                          [&](const PartEdge& e) { return e.id == eid; });
  check(it2 != s.edges.end() && !it2->line.has_value(), "line cleared");

  // segments deep-equal guard: same segments → no-op, differing segment → change.
  LineSpec seg;
  seg.length = 5.0;
  seg.innerDiameter = 0.01;
  seg.bendCount = 2.0;
  seg.segments = std::vector<LineSegment>{
      LineSegment{2.5, 0.01, 1.0, std::nullopt, std::nullopt},
      LineSegment{2.5, 0.01, 1.0, std::nullopt, std::nullopt}};
  s.setEdgeLine(eid, seg);
  s.cycleStale = false;
  s.setEdgeLine(eid, seg);
  check(!s.cycleStale, "setEdgeLine identical segments is a no-op");
  LineSpec seg2 = seg;
  seg2.segments->at(0).length = 2.4;
  seg2.segments->at(1).length = 2.6;  // keep the aggregate consistent, differ per-segment
  s.cycleStale = false;
  s.setEdgeLine(eid, seg2);
  check(s.cycleStale, "setEdgeLine differing segment lengths marks stale");
}

// ---- addPart id template + advanceNodeCounter ----------------------------------------------
void addPartAndCounter() {
  // Fresh store: first addPart uses counter 1.
  {
    AppState s;
    std::string id = s.addPart(PartKind::Compressor, Vec2{0, 0});
    check(id == "compressor-1", "first addPart id is <kind>-1", id);
    check(s.selectedNodeId == std::optional<std::string>("compressor-1"),
          "addPart selects the new node");
    std::string id2 = s.addPart(PartKind::Condenser, Vec2{0, 0});
    check(id2 == "condenser-2", "counter increments across kinds", id2);
  }
  // Loading ids like "compressor-7" advances the counter → next addPart is <kind>-8.
  {
    AppState s;
    PartNode n{"compressor-7", Vec2{0, 0}, defaultPartData(PartKind::Compressor)};
    s.setGraph({n}, {});
    std::string id = s.addPart(PartKind::Txv, Vec2{0, 0});
    check(id == "txv-8", "advanceNodeCounter: after loading -7, addPart yields -8", id);
  }
  // Demo-style ids (no trailing -<digits>) do NOT advance the counter.
  {
    AppState s;
    PartNode n{"demo1-comp", Vec2{0, 0}, defaultPartData(PartKind::Compressor)};
    s.setGraph({n}, {});
    std::string id = s.addPart(PartKind::Txv, Vec2{0, 0});
    check(id == "txv-1", "ids without a trailing -<digits> keep the counter at 1", id);
  }
  // The max wins across several loaded ids.
  {
    AppState s;
    PartNode n1{"compressor-3", Vec2{0, 0}, defaultPartData(PartKind::Compressor)};
    PartNode n2{"condenser-11", Vec2{0, 0}, defaultPartData(PartKind::Condenser)};
    PartNode n3{"txv-5", Vec2{0, 0}, defaultPartData(PartKind::Txv)};
    s.setGraph({n1, n2, n3}, {});
    std::string id = s.addPart(PartKind::Coldplate, Vec2{0, 0});
    check(id == "coldplate-12", "advanceNodeCounter takes the max (11) + 1", id);
  }
  // Mirror the web allocator's overflow policy: 1e9 is accepted, anything larger is ignored.
  {
    AppState s;
    PartNode tooLarge{"compressor-1000000001", Vec2{0, 0},
                      defaultPartData(PartKind::Compressor)};
    PartNode overflowSized{"condenser-999999999999999999999999999999", Vec2{0, 0},
                           defaultPartData(PartKind::Condenser)};
    PartNode boundary{"txv-1000000000", Vec2{0, 0}, defaultPartData(PartKind::Txv)};
    s.setGraph({tooLarge, overflowSized, boundary}, {});
    const std::string id = s.addPart(PartKind::Evaporator, Vec2{0, 0});
    check(id == "evaporator-1000000001",
          "advanceNodeCounter accepts 1e9 and ignores larger suffixes", id);
  }
}

// v0.5 (D-V5-5 δ, Lane E): a compact flooded-pool run for the apply-to-loop pool bridge — the
// flooded_test.cpp recipe (synthetic constant-property SatTable + 20×20×10 mm solid box). Mirrors
// the web plateSlice.test.ts helper so the native apply test runs the REAL flooded solver rather
// than hand-assembling a result.
SatTable syntheticFloodedTable() {
  const int n = 16;
  SatTable t;
  t.fluid = "TESTFLUID";
  t.Pcrit = 4e6;
  t.Tcrit = 374;
  t.molarMass = 0.102;
  t.P.resize(n);
  const double pLo = 5e4;
  const double pHi = 5e5;
  for (int i = 0; i < n; ++i)
    t.P[static_cast<std::size_t>(i)] =
        std::exp(std::log(pLo) + ((std::log(pHi) - std::log(pLo)) * i) / (n - 1));
  const auto c = [n](double v) { return std::vector<double>(static_cast<std::size_t>(n), v); };
  t.Tbubble = c(250);
  t.Tdew = c(250);
  t.hF = c(200000);
  t.hG = c(400000);
  t.rhoF = c(1200);
  t.rhoG = c(10);
  t.muF = c(2e-4);
  t.muG = c(1e-5);
  t.kF = c(0.09);
  t.kG = c(0.012);
  t.cpF = c(1400);
  t.cpG = c(900);
  t.sigma = c(0.01);
  return t;
}

PlateSimInput floodedBoxInput() {
  PlateSimInput in;
  in.mesh = cryo::plate::makeBoxMesh({0, 0, 0}, {0.02, 0.02, 0.01});
  in.voxelSize = 1e-3;
  in.material = {"copper", 390};
  in.hCoolant = 0;
  in.Tcoolant = std::numeric_limits<double>::quiet_NaN();
  in.wettedMode = WettedMode::FloodedPool;
  in.floodLevel = 0.5;
  in.floodVaporH = 40;
  in.flooded = FloodedPoolSpec{"TESTFLUID", 3e5, std::nullopt};
  in.load.sources.push_back({0.005, 0.005, 0.01, 0.01, 100, std::nullopt});
  return in;
}

// ---- applyPlateToLoop flooded-pool bridge (v0.5 D-V5-5 δ, Lane E) ---------------------------
void applyPlateToLoopFloodedPool() {
  // REAL run path: a converged compact flooded-pool solve (channel-less) whose totalPower the
  // bridge imposes on the sole cold-plate node as a flooded imposed load (evapDP 0, flooded true).
  {
    const PlateSimResult res = cryo::plate::simulatePlate(floodedBoxInput(), syntheticFloodedTable());
    check(res.ok, "flooded-pool apply: run ok", res.error.value_or(""));
    check(!res.channels.has_value(), "flooded-pool apply: no channels block");
    check(res.totalPower > 0, "flooded-pool apply: positive totalPower");

    AppState s;
    PartNode p{"coldplate-1", Vec2{0, 0}, defaultPartData(PartKind::Coldplate)};
    s.setGraph({p}, {});
    s.plate.wettedMode = WettedMode::FloodedPool;
    s.plate.result = std::make_shared<PlateSimResult>(res);
    s.cycleStale = false;
    s.plate.resultInputRevision = s.plateInputRevision;
    auto r = s.applyPlateToLoop();
    check(r.ok, "flooded-pool apply: success");
    check(r.reason.empty(), "flooded-pool apply: success reason empty");
    check(s.cycleStale, "flooded-pool apply: marks stale (via updateNodeData)");
    auto it = std::find_if(s.nodes.begin(), s.nodes.end(),
                           [](const PartNode& n) { return n.id == "coldplate-1"; });
    const auto& cp = std::get<ColdPlateData>(it->data);
    check(cp.Q == res.totalPower, "flooded-pool apply: totalPower written to Q");
    check(cp.evapDP == 0, "flooded-pool apply: evapDP zeroed (no channel flow)");
    check(cp.flooded == true, "flooded-pool apply: flooded imposed load");
    check(cp.linkedToPlateLab == false, "flooded-pool apply: cold-plate unlinked");
  }
  // An unconverged flooded-pool result is not applicable — the byte-frozen channels reason stands.
  {
    AppState s;
    PartNode p{"coldplate-1", Vec2{0, 0}, defaultPartData(PartKind::Coldplate)};
    s.setGraph({p}, {});
    s.plate.wettedMode = WettedMode::FloodedPool;
    auto res = std::make_shared<PlateSimResult>();
    res->ok = false;  // no channels, not converged
    s.plate.result = res;
    s.plate.resultInputRevision = s.plateInputRevision;
    auto r = s.applyPlateToLoop();
    check(!r.ok, "flooded-pool apply: unconverged pool result fails");
    check(r.reason ==
              "No per-channel plate result to apply — run the plate sim with channels enabled.",
          "verbatim reason: unconverged pool falls through to channels reason", r.reason);
  }
}

// ---- applyPlateToLoop 3 branches + success write -------------------------------------------
void applyPlateToLoopBranches() {
  // Branch A: no per-channel result.
  {
    AppState s;
    PartNode p{"coldplate-1", Vec2{0, 0}, defaultPartData(PartKind::Coldplate)};
    s.setGraph({p}, {});
    s.plate.resultInputRevision = s.plateInputRevision;
    auto r = s.applyPlateToLoop();
    check(!r.ok, "applyPlateToLoop with no channel result fails");
    check(r.reason ==
              "No per-channel plate result to apply — run the plate sim with channels enabled.",
          "verbatim reason: no channel result", r.reason);
  }
  // Build a plate result WITH channels for the remaining branches.
  auto plateResultWithChannels = [](double duty, double totalDP) {
    auto res = std::make_shared<PlateSimResult>();
    res->ok = true;
    PlateChannelsResult ch;
    ch.duty = duty;
    ch.totalDP = totalDP;
    res->channels = ch;
    return res;
  };
  // Branch B: zero cold-plate parts.
  {
    AppState s;
    PartNode c{"compressor-1", Vec2{0, 0}, defaultPartData(PartKind::Compressor)};
    s.setGraph({c}, {});
    s.plate.result = plateResultWithChannels(123.0, 456.0);
    s.plate.resultInputRevision = s.plateInputRevision;
    auto r = s.applyPlateToLoop();
    check(!r.ok, "applyPlateToLoop with no cold-plate fails");
    check(r.reason == "The graph has no cold-plate part to receive the plate results.",
          "verbatim reason: no cold-plate", r.reason);
  }
  // Branch C: multiple cold-plate parts.
  {
    AppState s;
    PartNode p1{"coldplate-1", Vec2{0, 0}, defaultPartData(PartKind::Coldplate)};
    PartNode p2{"coldplate-2", Vec2{0, 0}, defaultPartData(PartKind::Coldplate)};
    s.setGraph({p1, p2}, {});
    s.plate.result = plateResultWithChannels(123.0, 456.0);
    s.plate.resultInputRevision = s.plateInputRevision;
    auto r = s.applyPlateToLoop();
    check(!r.ok, "applyPlateToLoop with multiple cold-plates fails");
    check(r.reason == "Multiple cold-plate parts in the graph — apply the values manually.",
          "verbatim reason: multiple cold-plates", r.reason);
  }
  // Success: single cold-plate gets Q + evapDP, unlinks, marks stale.
  {
    AppState s;
    PartNode p{"coldplate-1", Vec2{0, 0}, defaultPartData(PartKind::Coldplate)};
    s.setGraph({p}, {});
    s.plate.result = plateResultWithChannels(777.0, 8888.0);
    s.cycleStale = false;
    s.plate.resultInputRevision = s.plateInputRevision;
    auto r = s.applyPlateToLoop();
    check(r.ok, "applyPlateToLoop success");
    check(r.reason.empty(), "success reason is empty");
    check(s.cycleStale, "applyPlateToLoop marks stale (via updateNodeData)");
    auto it = std::find_if(s.nodes.begin(), s.nodes.end(),
                           [](const PartNode& n) { return n.id == "coldplate-1"; });
    const auto& cp = std::get<ColdPlateData>(it->data);
    check(cp.Q == 777.0, "duty written to Q");
    check(cp.evapDP == 8888.0, "totalDP written to evapDP");
    check(cp.linkedToPlateLab == false, "cold-plate unlinked from plate lab");
  }
}

// ---- effectiveTcoolant + totalLoad ---------------------------------------------------------
void effectiveTcoolantAndLoad() {
  // fromCycle with a solved cycle → low-stage Te.
  {
    AppState s;
    s.plate.tcoolantMode = TcoolantMode::FromCycle;
    auto res = std::make_shared<SystemResult>();
    res->ok = true;
    LoopResult loop;
    loop.Te = 233.0;
    res->loops.push_back(loop);
    s.cycleResult = res;
    check(s.effectiveTcoolant() == 233.0, "effectiveTcoolant fromCycle uses low-stage Te");
  }
  // fromCycle without a solved cycle → manual fallback.
  {
    AppState s;
    s.plate.tcoolantMode = TcoolantMode::FromCycle;
    s.plate.tcoolantManual = 250.0;
    check(s.effectiveTcoolant() == 250.0, "effectiveTcoolant fromCycle falls back to manual");
  }
  // manual mode always uses the manual value even with a solved cycle.
  {
    AppState s;
    s.plate.tcoolantMode = TcoolantMode::Manual;
    s.plate.tcoolantManual = 260.0;
    auto res = std::make_shared<SystemResult>();
    res->ok = true;
    LoopResult loop;
    loop.Te = 233.0;
    res->loops.push_back(loop);
    s.cycleResult = res;
    check(s.effectiveTcoolant() == 260.0, "effectiveTcoolant manual ignores the cycle");
  }
  // totalLoad sums source powers (default load = one 400 W source).
  {
    AppState s;
    check(s.totalLoad() == 400.0, "totalLoad of the default single source is 400 W");
    s.plate.load.sources.push_back(HeatSourceRect{0, 0, 0.01, 0.01, 150, std::nullopt});
    check(s.totalLoad() == 550.0, "totalLoad sums multiple sources");
    // Source-body watts are plate power: totalLoad is the total the linked-coldplate Q mirror
    // writes, so the builder inspector's "Link to Plate Lab" never disagrees with the load map.
    SourceBodySpec die;
    die.id = "die";
    die.power = 120;
    s.plate.sourceBodies = {die};
    check(s.totalLoad() == 670.0 &&
              s.totalLoad() == totalPlatePower(s.plate.load.sources, s.plate.sourceBodies),
          "totalLoad adds source-body power (rects 550 W + die 120 W)");
  }
}

// ---- effectiveChannelSpec: fromCycle + manual ----------------------------------------------
void effectiveChannelSpecBranches() {
  PortBox inletBox;
  inletBox.min = {0, 0, 0};
  inletBox.max = {0.01, 0.01, 0.01};
  PortBox outletBox;
  outletBox.min = {0.02, 0, 0};
  outletBox.max = {0.03, 0.01, 0.01};

  // Disabled → nullopt.
  {
    AppState s;
    s.plate.channels.enabled = false;
    check(!s.effectiveChannelSpec().has_value(), "effectiveChannelSpec disabled → nullopt");
  }
  // Enabled but ports unset → nullopt.
  {
    AppState s;
    s.plate.channels.enabled = true;
    check(!s.effectiveChannelSpec().has_value(),
          "effectiveChannelSpec without ports → nullopt");
  }
  // fromCycle without a solved cycle → nullopt.
  {
    AppState s;
    s.plate.channels.enabled = true;
    s.plate.channels.source = ChannelsSource::FromCycle;
    s.plate.channels.inlet = PortRegion{inletBox};
    s.plate.channels.outlet = PortRegion{outletBox};
    check(!s.effectiveChannelSpec().has_value(),
          "fromCycle without a solved cycle → nullopt");
  }
  // fromCycle with a solved cycle carrying a statePoint id '4'.
  {
    AppState s;
    s.plate.channels.enabled = true;
    s.plate.channels.source = ChannelsSource::FromCycle;
    s.plate.channels.inlet = PortRegion{inletBox};
    s.plate.channels.outlet = PortRegion{outletBox};
    s.plate.channels.correlation = BoilingCorrelation::Kandlikar;

    auto res = std::make_shared<SystemResult>();
    res->ok = true;
    LoopResult loop;
    loop.refrigerant = "R290";
    loop.massFlow = 0.012;
    StatePoint p3;
    p3.id = "3";
    p3.P = 9e5;
    p3.h = 250000;
    StatePoint p4;
    p4.id = "4";
    p4.P = 3e5;
    p4.h = 240000;
    loop.statePoints = {p3, p4};
    res->loops.push_back(loop);
    s.cycleResult = res;

    auto spec = s.effectiveChannelSpec();
    check(spec.has_value(), "fromCycle with a solved cycle → a spec");
    if (spec) {
      check(spec->refrigerant == "R290", "fromCycle refrigerant from loop");
      check(spec->mdotTotal == 0.012, "fromCycle mdotTotal from loop massFlow");
      check(spec->inletPressure == 3e5, "fromCycle inletPressure from statePoint '4'");
      check(spec->inletEnthalpy == 240000, "fromCycle inletEnthalpy from statePoint '4'");
      check(spec->correlation == std::optional<BoilingCorrelation>(BoilingCorrelation::Kandlikar),
            "fromCycle carries the UI correlation");
      check(!spec->inletQuality.has_value(), "fromCycle does NOT set inletQuality");
    }
  }
  // fromCycle solved but missing statePoint '4' → nullopt.
  {
    AppState s;
    s.plate.channels.enabled = true;
    s.plate.channels.source = ChannelsSource::FromCycle;
    s.plate.channels.inlet = PortRegion{inletBox};
    s.plate.channels.outlet = PortRegion{outletBox};
    auto res = std::make_shared<SystemResult>();
    res->ok = true;
    LoopResult loop;
    loop.refrigerant = "R290";
    StatePoint p1;
    p1.id = "1";
    loop.statePoints = {p1};
    res->loops.push_back(loop);
    s.cycleResult = res;
    check(!s.effectiveChannelSpec().has_value(),
          "fromCycle missing statePoint '4' → nullopt");
  }
  // manual with explicit refrigerant + quality clamp.
  {
    AppState s;
    s.plate.channels.enabled = true;
    s.plate.channels.source = ChannelsSource::Manual;
    s.plate.channels.inlet = PortRegion{inletBox};
    s.plate.channels.outlet = PortRegion{outletBox};
    s.plate.channels.refrigerantManual = std::string("R134a");
    s.plate.channels.mdotManual = 0.007;
    s.plate.channels.inletPressureManual = 4e5;
    s.plate.channels.inletQualityManual = 1.5;  // out of range → clamps to 1
    auto spec = s.effectiveChannelSpec();
    check(spec.has_value(), "manual with explicit refrigerant → a spec");
    if (spec) {
      check(spec->refrigerant == "R134a", "manual uses refrigerantManual");
      check(spec->mdotTotal == 0.007, "manual mdotTotal");
      check(spec->inletPressure == 4e5, "manual inletPressure");
      check(spec->inletEnthalpy == 0, "manual inletEnthalpy is 0 (worker resolves)");
      check(spec->inletQuality == std::optional<double>(1.0), "manual inletQuality clamps to 1");
    }
  }
  // manual with a negative quality clamps to 0.
  {
    AppState s;
    s.plate.channels.enabled = true;
    s.plate.channels.source = ChannelsSource::Manual;
    s.plate.channels.inlet = PortRegion{inletBox};
    s.plate.channels.outlet = PortRegion{outletBox};
    s.plate.channels.refrigerantManual = std::string("R134a");
    s.plate.channels.inletQualityManual = -0.3;
    auto spec = s.effectiveChannelSpec();
    check(spec && spec->inletQuality == std::optional<double>(0.0),
          "manual inletQuality clamps to 0");
  }
  // E7ζ supercritical (integration Part 3): a fixed-R744 spec from inlet T + ṁ + operating P,
  // ignoring the cycle/manual source; null when ṁ/P are non-positive. Mirror of the web
  // selectEffectiveChannelSpec sc tests.
  {
    AppState s;
    s.plate.channels.enabled = true;
    s.plate.channels.phase = ChannelPhase::Supercritical;
    s.plate.channels.source = ChannelsSource::FromCycle;  // not consulted for supercritical
    s.plate.channels.inlet = PortRegion{inletBox};
    s.plate.channels.outlet = PortRegion{outletBox};
    s.plate.channels.inletTemperature = 305.0;
    s.plate.channels.mdotManual = 0.015;
    s.plate.channels.inletPressureManual = 8e6;
    auto spec = s.effectiveChannelSpec();
    check(spec.has_value(), "supercritical → a spec (source not consulted)");
    if (spec) {
      check(spec->refrigerant == "R744", "supercritical fixed R744");
      check(spec->mdotTotal == 0.015 && spec->inletPressure == 8e6 && spec->inletEnthalpy == 0,
            "supercritical ṁ/operating P/enthalpy-0 (worker resolves)");
      check(spec->phase == std::optional<ChannelPhase>(ChannelPhase::Supercritical) &&
                spec->inletTemperature == std::optional<double>(305.0),
            "supercritical phase + inletTemperature ride the spec");
      check(!spec->inletQuality.has_value() && !spec->correlation.has_value(),
            "supercritical spec carries no quality/correlation");
    }
    s.plate.channels.mdotManual = 0;
    check(!s.effectiveChannelSpec().has_value(), "supercritical non-positive ṁ → nullopt");
  }
  // manual WITHOUT refrigerantManual falls back to the first compressor's refrigerant.
  {
    AppState s;
    PartNode c{"compressor-1", Vec2{0, 0},
               CompressorData{"R507A", 12e-6, 48.0, 0.85, 0.02, 0.65, 0.1, std::nullopt}};
    s.setGraph({c}, {});
    s.plate.channels.enabled = true;
    s.plate.channels.source = ChannelsSource::Manual;
    s.plate.channels.inlet = PortRegion{inletBox};
    s.plate.channels.outlet = PortRegion{outletBox};
    s.plate.channels.refrigerantManual = std::nullopt;
    auto spec = s.effectiveChannelSpec();
    check(spec.has_value(), "manual falls back to compressor refrigerant → a spec");
    check(spec && spec->refrigerant == "R507A", "manual fallback picks the first compressor");
  }
  // manual with no refrigerant available at all → nullopt.
  {
    AppState s;
    s.plate.channels.enabled = true;
    s.plate.channels.source = ChannelsSource::Manual;
    s.plate.channels.inlet = PortRegion{inletBox};
    s.plate.channels.outlet = PortRegion{outletBox};
    s.plate.channels.refrigerantManual = std::nullopt;
    check(!s.effectiveChannelSpec().has_value(),
          "manual with no compressor + no manual refrigerant → nullopt");
  }
}

// ---- beginRunCycle / finishRunCycle basics --------------------------------------------------
void runCyclePhases() {
  // No graph → compile fails, compileErrors set, nullopt, cycleRunning untouched.
  {
    AppState s;
    auto spec = s.beginRunCycle();
    check(!spec.has_value(), "beginRunCycle on an empty graph returns nullopt");
    check(!s.compileErrors.empty(), "beginRunCycle sets compileErrors on failure");
    check(!s.cycleRunning(), "beginRunCycle failure leaves cycleRunning untouched");
  }
  // finishRunCycle merges domes without clobbering, clears stale, navigates unless stay.
  {
    AppState s;
    s.domes.emplace("R290", SaturationDome{});
    s.domes["R290"].fluid = "existing";
    std::map<std::string, SaturationDome> newDomes;
    SaturationDome d290;
    d290.fluid = "new-should-not-win";
    newDomes.emplace("R290", d290);
    SaturationDome d507;
    d507.fluid = "R507A";
    newDomes.emplace("R507A", d507);

    auto res = std::make_shared<SystemResult>();
    res->ok = true;
    s.cycleStale = true;
    const EngineJobToken token = claimEngine(s, EngineJobKind::Cycle);
    s.finishRunCycle(token, res, newDomes, /*stay=*/false);
    check(s.cycleResult == res, "finishRunCycle installs the result");
    check(!s.cycleStale, "finishRunCycle clears stale");
    check(s.view == AppView::Results, "finishRunCycle navigates to Results (not stay)");
    check(!s.cycleRunning() && s.workerStatus() == WorkerStatus::Ready,
          "finishRunCycle clears running + Ready");
    check(s.domes["R290"].fluid == "existing", "finishRunCycle does NOT clobber an existing dome");
    check(s.domes.count("R507A") == 1 && s.domes["R507A"].fluid == "R507A",
          "finishRunCycle merges a new dome");
  }
  // stay=true keeps the current view.
  {
    AppState s;
    s.view = AppView::Workshop;
    auto res = std::make_shared<SystemResult>();
    res->ok = true;
    const EngineJobToken token = claimEngine(s, EngineJobKind::Cycle);
    s.finishRunCycle(token, res, {}, /*stay=*/true);
    check(s.view == AppView::Workshop, "finishRunCycle stay=true keeps the current view");
  }
  // A graph/ambient edit keeps the claim alive but revokes this run's publish rights.
  {
    AppState s;
    const DemoDesign& demo = demos().front();
    s.setGraph(demo.nodes, demo.edges);
    auto previous = std::make_shared<SystemResult>();
    previous->ok = false;
    previous->error = "previous";
    s.cycleResult = previous;
    s.engineReady({});
    const auto run = s.beginRunCycle();
    check(run.has_value(), "input-revision cycle fixture admits a run");
    if (run) {
      s.setAmbient(300.0, std::nullopt);
      auto obsolete = std::make_shared<SystemResult>();
      obsolete->ok = true;
      s.finishRunCycle(run->token, obsolete, {}, /*stay=*/false);
      check(s.cycleResult == previous && s.cycleStale && s.view == AppView::Builder,
            "an in-flight ambient edit prevents obsolete cycle publication");
      check(!s.engineCoordinator.active.has_value(),
            "an input-stale cycle completion still releases its own claim");
    }
  }
  // A successful design adoption also revokes an older run without losing the loaded state.
  {
    AppState s;
    const DemoDesign& demo = demos().front();
    s.setGraph(demo.nodes, demo.edges);
    s.engineReady({});
    const auto run = s.beginRunCycle();
    check(run.has_value(), "design-adoption cycle fixture admits a run");
    if (run) {
      const auto loaded = s.loadDesign(
          R"({"version":5,"app":"cryo-studio","nodes":[],"edges":[]})");
      check(loaded.ok, "replacement design loads while the old cycle is in flight", loaded.error);
      auto obsolete = std::make_shared<SystemResult>();
      obsolete->ok = true;
      s.finishRunCycle(run->token, obsolete, {}, /*stay=*/false);
      check(s.nodes.empty() && !s.cycleResult && s.view == AppView::Builder,
            "obsolete cycle completion leaves the newly loaded design authoritative");
      check(!s.engineCoordinator.active.has_value(),
            "design-invalidated cycle completion releases its own claim");
    }
  }
}

void engineCoordinatorAdmission() {
  AppState s;
  const DemoDesign& demo = demos().front();
  s.setGraph(demo.nodes, demo.edges);
  auto mesh = std::make_shared<TriangleMesh>();
  mesh->positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
  s.setPlateMesh(mesh, std::string("plate.stl"));

  check(!s.beginRunCycle().has_value(), "booting availability refuses a valid cycle");
  check(s.workerStatus() == WorkerStatus::Booting,
        "a refused booting request leaves status booting");

  s.engineReady({});
  auto cycle = s.beginRunCycle();
  check(cycle.has_value() && s.cycleRunning(), "ready engine admits and owns a cycle");
  check(s.workerStatus() == WorkerStatus::Busy, "cycle ownership derives busy status");
  check(!s.beginRunPlate().has_value(), "an active cycle refuses a plate request");
  check(!s.plate.running, "a refused plate request leaves plate state untouched");

  auto result = std::make_shared<SystemResult>();
  result->ok = true;
  const EngineJobToken stale{EngineJobKind::Cycle, cycle->token.generation + 1};
  s.finishRunCycle(stale, result, {}, /*stay=*/true);
  check(!s.cycleResult && s.workerStatus() == WorkerStatus::Busy,
        "a stale cycle completion neither publishes nor releases ownership");
  s.finishRunCycle(cycle->token, result, {}, /*stay=*/true);
  check(s.cycleResult == result && s.workerStatus() == WorkerStatus::Ready,
        "the owning cycle completion publishes and releases");

  auto plate = s.beginRunPlate();
  check(plate.has_value() && s.plate.running, "released engine admits a plate request");
  check(!s.beginRunCycle().has_value(), "an active plate refuses a cycle request");
  auto plateResult = std::make_shared<PlateSimResult>();
  plateResult->ok = true;
  check(s.finishRunPlate(plate->token, plateResult),
        "the owning plate completion is accepted");
  check(s.plate.result == plateResult && s.workerStatus() == WorkerStatus::Ready,
        "the owning plate completion publishes and releases");
}

// ---- plate run phases -----------------------------------------------------------------------
void runPlatePhases() {
  // No mesh → nullopt (early return), running untouched.
  {
    AppState s;
    auto in = s.beginRunPlate();
    check(!in.has_value(), "beginRunPlate with no mesh → nullopt");
    check(!s.plate.running, "beginRunPlate with no mesh leaves running false");
  }
  // With a mesh → input assembled, running + indeterminate "starting" progress.
  {
    AppState s;
    auto mesh = std::make_shared<TriangleMesh>();
    // one triangle (9 floats) so meshTriangles = 1.
    mesh->positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    s.setPlateMesh(mesh, std::string("plate.stl"));
    s.plate.load.sources[0].label = "solved source";
    check(s.plate.meshTriangles == 1, "setPlateMesh: triangles = positions/9");
    check(s.plate.meshBounds.has_value(), "setPlateMesh computed bounds");

    s.engineReady({});
    auto in = s.beginRunPlate();
    check(in.has_value(), "beginRunPlate with a mesh → an input");
    check(s.plate.running, "beginRunPlate sets running");
    check(s.plate.progress.has_value() && !s.plate.progress->pct.has_value() &&
              s.plate.progress->note == "starting",
          "beginRunPlate sets indeterminate 'starting' progress");
    if (in) {
      check(in->input.voxelSize == s.plate.voxelSize, "beginRunPlate carries voxelSize");
      check(in->input.Tcoolant == s.effectiveTcoolant(),
            "beginRunPlate Tcoolant = effectiveTcoolant");
      check(!in->input.channels.has_value(), "beginRunPlate channels absent when disabled");
    }

    // setPlateProgress updates progress.
    s.setPlateProgress(in->token, 0.5, "solving");
    check(s.plate.progress->pct == std::optional<double>(0.5) &&
              s.plate.progress->note == "solving",
          "setPlateProgress updates pct + note");

    // finishRunPlate installs the result + clears running/progress.
    auto ok = std::make_shared<PlateSimResult>();
    ok->ok = true;
    check(s.finishRunPlate(in->token, ok), "finishRunPlate accepts the owning generation");
    check(s.plate.result == ok, "finishRunPlate installs the result");
    check(s.plate.resultPresentationProvenance.has_value() &&
              s.plate.resultPresentationProvenance->loadSources.size() == 1 &&
              s.plate.resultPresentationProvenance->loadSources[0].label ==
                  std::optional<std::string>("solved source") &&
              !s.plate.resultPresentationProvenance->channelsCorrelation.has_value(),
          "finishRunPlate pairs the result with its presentation inputs");
    s.plate.load.sources[0].label = "later edit";
    check(s.plate.resultPresentationProvenance->loadSources[0].label ==
              std::optional<std::string>("solved source"),
          "later load-map edits cannot rewrite result provenance");
    check(!s.plate.running && !s.plate.progress.has_value(),
          "finishRunPlate clears running + progress");
  }
  // D-V4-8 (0.4.2 review MAJOR-1): the poolFromCycle provenance signal, built by the REAL
  // beginRunPlate path (not hand-injected — the false-green pattern the review caught). Set IFF a
  // floodedPool run's pool spec resolved From cycle; false for a manual pool source and for a bath
  // (whose pool state never comes from the cycle even though channels.source defaults to FromCycle).
  {
    // Flooded pool, source From cycle, solved loop ⇒ poolFromCycle true, NO channels context.
    AppState s;
    auto mesh = std::make_shared<TriangleMesh>();
    mesh->positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    s.setPlateMesh(mesh, std::string("pool.stl"));
    s.plate.wettedMode = WettedMode::FloodedPool;
    s.plate.channels.source = ChannelsSource::FromCycle;  // the default — explicit for the claim
    auto res = std::make_shared<SystemResult>();
    res->ok = true;
    LoopResult loop;
    loop.loopId = "cascade-low";
    loop.refrigerant = "R1150";
    loop.Pe = 521600;
    loop.Te = 203.35;
    res->loops.push_back(loop);
    s.cycleResult = res;
    s.engineReady({});
    auto in = s.beginRunPlate();
    check(in.has_value(), "D-V4-8: flooded-from-cycle beginRunPlate assembles");
    check(in.has_value() && in->input.flooded.has_value() &&
              in->input.flooded->refrigerant == "R1150" && in->input.flooded->pressure == 521600,
          "D-V4-8: the pool spec resolved off the cycle loop");
    auto ok = std::make_shared<PlateSimResult>();
    ok->ok = true;
    check(s.finishRunPlate(in->token, ok), "D-V4-8: finishRunPlate accepts");
    check(s.plate.resultPresentationProvenance.has_value() &&
              s.plate.resultPresentationProvenance->poolFromCycle,
          "D-V4-8: poolFromCycle SET for a flooded-from-cycle run");
    check(!s.plate.resultPresentationProvenance->channelCycleContext.has_value(),
          "D-V4-8: a pool run carries NO channels cycle context (the MAJOR-1 mutual exclusion)");
  }
  {
    // Flooded pool, MANUAL source ⇒ poolFromCycle false.
    AppState s;
    auto mesh = std::make_shared<TriangleMesh>();
    mesh->positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    s.setPlateMesh(mesh, std::string("pool.stl"));
    s.plate.wettedMode = WettedMode::FloodedPool;
    s.plate.channels.source = ChannelsSource::Manual;
    s.plate.channels.refrigerantManual = "R1150";
    s.plate.channels.inletPressureManual = 521600;
    s.engineReady({});
    auto in = s.beginRunPlate();
    check(in.has_value() && in->input.flooded.has_value(),
          "D-V4-8: manual pool spec resolves");
    auto ok = std::make_shared<PlateSimResult>();
    ok->ok = true;
    check(s.finishRunPlate(in->token, ok), "D-V4-8: manual finishRunPlate accepts");
    check(s.plate.resultPresentationProvenance.has_value() &&
              !s.plate.resultPresentationProvenance->poolFromCycle,
          "D-V4-8: poolFromCycle FALSE for a manual pool source");
  }
  {
    // Bath (default FromCycle channels source, solved cycle) ⇒ poolFromCycle false — the bath
    // pool state comes from the bath UI keys, never the cycle.
    AppState s;
    auto mesh = std::make_shared<TriangleMesh>();
    mesh->positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    s.setPlateMesh(mesh, std::string("pot.stl"));
    s.plate.wettedMode = WettedMode::Bath;
    auto res = std::make_shared<SystemResult>();
    res->ok = true;
    LoopResult loop;
    loop.loopId = "loop-1";
    loop.refrigerant = "R290";
    loop.Pe = 3e5;
    loop.Te = 250;
    res->loops.push_back(loop);
    s.cycleResult = res;
    s.engineReady({});
    auto in = s.beginRunPlate();
    check(in.has_value(), "D-V4-8: bath beginRunPlate assembles");
    auto ok = std::make_shared<PlateSimResult>();
    ok->ok = true;
    check(s.finishRunPlate(in->token, ok), "D-V4-8: bath finishRunPlate accepts");
    check(s.plate.resultPresentationProvenance.has_value() &&
              !s.plate.resultPresentationProvenance->poolFromCycle,
          "D-V4-8: poolFromCycle FALSE for a bath (pool state is never from the cycle)");
  }
  // D-V4-2: maxTotalCells round-trips through serializeDesign → loadDesign (a modeled optional);
  // absent ⇒ no key (byte-identical to pre-V4), and load is authoritative both ways.
  {
    AppState s;
    const DemoDesign& demo = demos().front();
    s.setGraph(demo.nodes, demo.edges);
    s.plate.maxTotalCells = 8'000'000;
    const std::string withCap = s.serializeDesign();
    check(withCap.find("maxTotalCells") != std::string::npos,
          "D-V4-2: serializeDesign emits maxTotalCells when set");
    AppState s2;
    const auto r = s2.loadDesign(withCap);
    check(r.ok && s2.plate.maxTotalCells == std::optional<int64_t>(8'000'000),
          "D-V4-2: maxTotalCells round-trips through load");
    AppState s3;
    s3.setGraph(demo.nodes, demo.edges);
    const std::string noCap = s3.serializeDesign();
    check(noCap.find("maxTotalCells") == std::string::npos,
          "D-V4-2: absent maxTotalCells emits no key (byte-identical to pre-V4)");
    s2.loadDesign(noCap);  // s2 held 8M; loading a cap-less design must CLEAR the stale override
    check(!s2.plate.maxTotalCells.has_value(),
          "D-V4-2: loading a design without maxTotalCells clears a stale override");
  }
  // D-V4-2 reader sanitizer bounds (v0.4 review lens-2 NOTE-1 + MINOR-1) — mirror of the web
  // designFile.test.ts pins: a fractional value FLOORS; 0 / negative / fractional-below-1 /
  // non-number reject to ABSENT (and clear a stale override — load is authoritative both ways);
  // an over-INT64_MAX value SATURATES above the structural ceiling instead of UB-narrowing to a
  // negative cap, preserving the web's GRID_CAP_UNSUPPORTED refusal.
  {
    const auto designWithCap = [](const std::string& value) {
      return std::string(R"({"version":5,"app":"cryo-studio","nodes":[],"edges":[],)") +
             R"("plate":{"maxTotalCells":)" + value + "}}";
    };
    // Fractional >= 1 floors (mirror: 1234567.9 -> 1234567).
    {
      AppState s;
      const auto r = s.loadDesign(designWithCap("1234567.9"));
      check(r.ok && s.plate.maxTotalCells == std::optional<int64_t>(1'234'567),
            "D-V4-2 reader: fractional cap floors (1234567.9 -> 1234567)");
    }
    // 0 / -5 / 0.5 / "x" / null reject to absent (mirror of the web bad-value loop; `null` added
    // at the D-V4-7 review NOTE-2 — the web twin always iterated [0,-5,0.5,'x',null]).
    for (const std::string& bad : {std::string("0"), std::string("-5"), std::string("0.5"),
                                   std::string("\"x\""), std::string("null")}) {
      AppState s;
      s.plate.maxTotalCells = 123;  // stale override — rejection must CLEAR, not keep
      const auto r = s.loadDesign(designWithCap(bad));
      check(r.ok && !s.plate.maxTotalCells.has_value(),
            "D-V4-2 reader: invalid cap rejects to absent (" + bad + ")");
    }
    // Over-INT64_MAX (1e19): saturates ABOVE the structural ceiling — positive, > the engine's
    // real MAX_STRUCTURAL_CELLS (the functional tie to the constant cryo_core cannot include),
    // so voxelize refuses with GRID_CAP_UNSUPPORTED exactly like the web. The old raw cast was
    // UB and landed INT64_MIN (negative) on x86-64, skipping the structural gate.
    {
      AppState s;
      const auto r = s.loadDesign(designWithCap("1e19"));
      check(r.ok && s.plate.maxTotalCells.has_value() && *s.plate.maxTotalCells > 0 &&
                *s.plate.maxTotalCells > cryo::plate::MAX_STRUCTURAL_CELLS,
            "D-V4-2 reader: over-INT64_MAX cap saturates above MAX_STRUCTURAL_CELLS (lens-2 MINOR-1)");
    }
  }
  // D-V4-7: maxSolidCells round-trips through serializeDesign → loadDesign (a modeled optional);
  // absent ⇒ no key (byte-identical to pre-V4.1), and load is authoritative both ways.
  {
    AppState s;
    const DemoDesign& demo = demos().front();
    s.setGraph(demo.nodes, demo.edges);
    s.plate.maxSolidCells = 2'000'000;
    const std::string withCap = s.serializeDesign();
    check(withCap.find("maxSolidCells") != std::string::npos,
          "D-V4-7: serializeDesign emits maxSolidCells when set");
    AppState s2;
    const auto r = s2.loadDesign(withCap);
    check(r.ok && s2.plate.maxSolidCells == std::optional<int64_t>(2'000'000),
          "D-V4-7: maxSolidCells round-trips through load");
    AppState s3;
    s3.setGraph(demo.nodes, demo.edges);
    const std::string noCap = s3.serializeDesign();
    check(noCap.find("maxSolidCells") == std::string::npos,
          "D-V4-7: absent maxSolidCells emits no key (byte-identical to pre-V4.1)");
    s2.loadDesign(noCap);  // s2 held 2M; loading a cap-less design must CLEAR the stale override
    check(!s2.plate.maxSolidCells.has_value(),
          "D-V4-7: loading a design without maxSolidCells clears a stale override");
  }
  // D-V4-7 reader sanitizer bounds — mirror of the web designFile.test.ts + the D-V4-2 native block:
  // a fractional value FLOORS; 0 / negative / fractional-below-1 / non-number reject to ABSENT (and
  // clear a stale override); an over-INT64_MAX value SATURATES above the structural ceiling.
  {
    const auto designWithSolidCap = [](const std::string& value) {
      return std::string(R"({"version":5,"app":"cryo-studio","nodes":[],"edges":[],)") +
             R"("plate":{"maxSolidCells":)" + value + "}}";
    };
    {
      AppState s;
      const auto r = s.loadDesign(designWithSolidCap("1234567.9"));
      check(r.ok && s.plate.maxSolidCells == std::optional<int64_t>(1'234'567),
            "D-V4-7 reader: fractional solid cap floors (1234567.9 -> 1234567)");
    }
    for (const std::string& bad : {std::string("0"), std::string("-5"), std::string("0.5"),
                                   std::string("\"x\""), std::string("null")}) {
      AppState s;
      s.plate.maxSolidCells = 123;  // stale override — rejection must CLEAR, not keep
      const auto r = s.loadDesign(designWithSolidCap(bad));
      check(r.ok && !s.plate.maxSolidCells.has_value(),
            "D-V4-7 reader: invalid solid cap rejects to absent (" + bad + ")");
    }
    {
      AppState s;
      const auto r = s.loadDesign(designWithSolidCap("1e19"));
      check(r.ok && s.plate.maxSolidCells.has_value() && *s.plate.maxSolidCells > 0 &&
                *s.plate.maxSolidCells > cryo::plate::MAX_STRUCTURAL_CELLS,
            "D-V4-7 reader: over-INT64_MAX solid cap saturates above MAX_STRUCTURAL_CELLS");
    }
  }
  // E9/α (D-E9-6): material density/cp round-trip through serializeDesign → loadDesign as
  // modeled optionals riding the material object; absent ⇒ no keys (pre-E9 designs stay
  // byte-identical); load is authoritative both ways (a stale density/cp is cleared by a
  // density/cp-less material).
  {
    AppState s;
    const DemoDesign& demo = demos().front();
    s.setGraph(demo.nodes, demo.edges);
    s.plate.material = cryo::PlateMaterial{"Copper", 390, 8960.0, 385.0};
    const std::string withRhoCp = s.serializeDesign();
    check(withRhoCp.find("\"density\"") != std::string::npos &&
              withRhoCp.find("\"cp\"") != std::string::npos,
          "E9 (D-E9-6): serializeDesign emits density/cp when set");
    AppState s2;
    const auto r = s2.loadDesign(withRhoCp);
    check(r.ok && s2.plate.material.density == std::optional<double>(8960.0) &&
              s2.plate.material.cp == std::optional<double>(385.0),
          "E9 (D-E9-6): density/cp round-trip through load");
    AppState s3;
    s3.setGraph(demo.nodes, demo.edges);
    const std::string noRhoCp = s3.serializeDesign();
    check(noRhoCp.find("\"density\"") == std::string::npos,
          "E9 (D-E9-6): the default material emits no density key (pre-E9 byte-identical)");
    s2.loadDesign(noRhoCp);  // s2 held density/cp; a density/cp-less material must CLEAR them
    check(!s2.plate.material.density.has_value() && !s2.plate.material.cp.has_value(),
          "E9 (D-E9-6): loading a density/cp-less design clears stale values");
    // A wrong-typed density rejects the whole material field (from_json throws; the reader's
    // catch keeps the default material) — the web sanitizePersistedPlate mirror.
    AppState s4;
    const auto rBad = s4.loadDesign(
        R"({"version":5,"app":"cryo-studio","nodes":[],"edges":[],)"
        R"("plate":{"material":{"name":"Weirdium","k":123,"density":"heavy"}}})");
    check(rBad.ok && s4.plate.material.name == "Copper" && s4.plate.material.k == 390 &&
              !s4.plate.material.density.has_value(),
          "E9 (D-E9-6): wrong-typed density drops the WHOLE material field (default kept)");
  }
  // E9/α (D-E9-6) CATALOG RESOLUTION — the transient run gate is satisfied from EVERY path that
  // establishes a preset material, with NO material-combo round-trip (the reported MAJOR: only
  // plateMaterialForKind, i.e. the combo handler, ever wrote density/cp, so a fresh app or a
  // loaded design showing "Copper" could not march). The store stays density/cp-free (D-E9-6's
  // byte-identity rule is preserved verbatim, re-pinned below) — resolution happens at the
  // transient seam and in the run gate via materialTransientCapable.
  {
    // 1. App start: the default material, untouched, marches.
    AppState fresh;
    check(fresh.plate.material.name == "Copper" && fresh.plate.material.k == 390,
          "E9 resolution: the store default is still the bare {Copper, 390} reference");
    check(!fresh.plate.material.density.has_value() && !fresh.plate.material.cp.has_value(),
          "E9 resolution: the store default stays density/cp-free (D-E9-6 documents unchanged)");
    check(materialTransientCapable(fresh.plate.material),
          "E9 resolution: a FRESH app start is transient-capable (no combo round-trip)");

    // 2. Design load: a saved design carrying only name+k (every pre-E9 design) marches, and the
    //    document is NOT rewritten by the adoption — an unvisited load still serializes verbatim.
    const std::string presetDesign =
        R"({"version":5,"app":"cryo-studio","nodes":[],"edges":[],)"
        R"("plate":{"material":{"name":"Copper","k":390}}})";
    AppState loaded;
    check(loaded.loadDesign(presetDesign).ok, "E9 resolution: preset-material design loads");
    check(!loaded.plate.material.density.has_value() && !loaded.plate.material.cp.has_value(),
          "E9 resolution: load does not write density/cp into the store");
    check(materialTransientCapable(loaded.plate.material),
          "E9 resolution: a design REFERENCING a preset is transient-capable on load");
    check(loaded.serializeDesign().find("\"density\"") == std::string::npos,
          "E9 resolution: re-serializing that design emits no density key (byte-stable)");
    AppState loadedAl;
    check(loadedAl
              .loadDesign(R"({"version":5,"app":"cryo-studio","nodes":[],"edges":[],)"
                          R"("plate":{"material":{"name":"Aluminum 6061","k":167}}})")
              .ok,
          "E9 resolution: aluminum-preset design loads");
    check(materialTransientCapable(loadedAl.plate.material),
          "E9 resolution: an Aluminum reference is transient-capable on load");

    // 3. A truly custom material is untouched and stays incapable (the gate keeps its message).
    AppState custom;
    check(custom
              .loadDesign(R"({"version":5,"app":"cryo-studio","nodes":[],"edges":[],)"
                          R"("plate":{"material":{"name":"Weirdium","k":390}}})")
              .ok,
          "E9 resolution: k-only custom design loads");
    check(!materialTransientCapable(custom.plate.material),
          "E9 resolution: a k-only CUSTOM material is NOT transient-capable");

    // 4. Plate DESIGN PRESETS (loadPlateDesignPreset seeds `plate.material = preset->material`,
    //    another bare preset reference) march too.
    for (const PlateDesignPreset& preset : plateDesignPresets()) {
      check(materialTransientCapable(preset.material),
            "E9 resolution: design preset '" + preset.id + "' has a transient-capable material");
    }
    check(!plateDesignPresets().empty(), "E9 resolution: design presets exist to check");
    if (!plateDesignPresets().empty()) {
      AppState presetState;
      presetState.loadPlateDesignPreset(plateDesignPresets().front().id);
      check(materialTransientCapable(presetState.plate.material),
            "E9 resolution: loadPlateDesignPreset leaves a transient-capable material");
    }

    // 5. STEADY PATH UNAFFECTED: plateInput() — the input byte-compared against
    //    cryo::plate::lowerDesign's in --check-input-vs-lower — carries the material verbatim.
    //    (The steady solve reads material.k alone; density/cp are transient-only inputs.)
    AppState steady;
    check(steady.loadDesign(presetDesign).ok, "E9 resolution: steady-path fixture loads");
    auto mesh = std::make_shared<TriangleMesh>();
    mesh->positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    steady.setPlateMesh(mesh, std::string("plate.stl"));
    const std::optional<PlateSimInput> in = steady.plateInput();
    check(in.has_value() && in->material.name == "Copper" && in->material.k == 390 &&
              !in->material.density.has_value() && !in->material.cp.has_value(),
          "E9 resolution: the STEADY plate input is byte-unchanged (no drive-by density/cp)");
  }
  // E9/α (D-E9-7/12): the transient spec block + per-source powerProfile round-trip through
  // serializeDesign → loadDesign; absent ⇒ no key (byte-stable for pre-E9 designs); load is
  // authoritative (a design without them CLEARS stale config). The transient config is the
  // app-level mirror of cryo::plate::TransientSpec (lowered at the cryostudio seam).
  {
    AppState s;
    s.plate.load = LoadMap{{HeatSourceRect{0.015, 0.015, 0.03, 0.03, 400, std::string("die")}}};
    PlateTransientConfig tc;
    tc.durationS = 30;
    tc.dtMaxS = 0.5;
    tc.maxSteps = 200;
    // R-19: refineAfterBreakpoint was set on NO fixture, so the writer could drop it and the
    // byte-idempotence check below could not tell — both sides of that comparison come from the
    // writer, so an omitted key is absent from both and the equality holds. Deleting
    // app_state.cpp's emit line failed nothing; a saved design silently lost the key, and
    // transient.cpp's value_or(0) then marched a DIFFERENT schedule (no post-breakpoint refinement
    // nodes) than the in-session run. Non-default so absent-vs-present is distinguishable.
    tc.refineAfterBreakpoint = 2;
    tc.frameBudgetBytes = 536870912;
    tc.keyframeStride = 8;
    // Non-default (the reader defaults keepPeak to TRUE, so `true` round-trips even if dropped).
    tc.keepPeak = false;
    tc.junctionLimitK = 358.15;
    tc.maxStepCellProduct = 4000000000;
    s.plate.transient = tc;
    PlateSourcePowerProfile sp;
    sp.label = "die";  // binds to the single labeled load source
    sp.breakpoints = {{0.0, 0.0}, {5.0, 2000.0}, {30.0, 2000.0}};
    s.plate.transientProfiles = {sp};

    const std::string withT = s.serializeDesign();
    check(withT.find("\"transient\"") != std::string::npos,
          "E9 (D-E9-12): serializeDesign emits the transient spec block when set");
    check(withT.find("\"powerProfile\"") != std::string::npos &&
              withT.find("\"breakpoints\"") != std::string::npos,
          "E9 (D-E9-7): serializeDesign emits per-source powerProfile riding the labeled source");
    // The transient block sits at the ihsBlock-neighbor position: for this rig (no ihsBlock/caps)
    // that is after `load`, before `meshName` (the web transientRaw re-emit slot).
    check(withT.find("\"transient\"") > withT.find("\"load\"") &&
              withT.find("\"transient\"") < withT.find("\"meshName\""),
          "E9 (D-E9-12): the transient block lands at the ihsBlock-neighbor key position");
    // R-19: assert the WRITER emits each sub-key by name. Byte-idempotence compares two
    // writer-produced strings and so is blind to a writer-side omission; only a presence check on
    // the serialized text can see it (the idiom already used for maxTotalCells at :1142/:1204/:1259).
    check(withT.find("\"refineAfterBreakpoint\"") != std::string::npos,
          "E9 (D-E9-12): the writer emits refineAfterBreakpoint");
    // NOTE the JSON key is `frames.budgetBytes`; `frameBudgetBytes` is only the C++ field name.
    check(withT.find("\"budgetBytes\"") != std::string::npos,
          "E9 (D-E9-12): the writer emits frames.budgetBytes");
    check(withT.find("\"keepPeak\"") != std::string::npos,
          "E9 (D-E9-12): the writer emits keepPeak");

    AppState s2;
    const auto r = s2.loadDesign(withT);
    check(r.ok && s2.plate.transient.has_value() && s2.plate.transient->durationS == 30 &&
              s2.plate.transient->dtMaxS == 0.5 &&
              s2.plate.transient->maxSteps == std::optional<int64_t>(200) &&
              s2.plate.transient->keyframeStride == std::optional<int64_t>(8) &&
              s2.plate.transient->junctionLimitK == std::optional<double>(358.15) &&
              s2.plate.transient->maxStepCellProduct == std::optional<int64_t>(4000000000) &&
              // R-19: these three were previously set on the fixture but never asserted on
              // read-back, so a reader-side drop was invisible too.
              s2.plate.transient->refineAfterBreakpoint == std::optional<int>(2) &&
              s2.plate.transient->frameBudgetBytes == std::optional<int64_t>(536870912) &&
              s2.plate.transient->keepPeak == false,
          "E9 (D-E9-12): the transient spec round-trips through load");
    check(s2.plate.transientProfiles.size() == 1 &&
              s2.plate.transientProfiles[0].label == "die" &&
              s2.plate.transientProfiles[0].breakpoints.size() == 3 &&
              s2.plate.transientProfiles[0].breakpoints[1][0] == 5.0 &&
              s2.plate.transientProfiles[0].breakpoints[1][1] == 2000.0,
          "E9 (D-E9-7): the per-source powerProfile round-trips through load");
    check(s2.serializeDesign() == withT,
          "E9 (D-E9-12): a transient-bearing design save is byte-idempotent");

    AppState s3;
    s3.plate.load = LoadMap{{HeatSourceRect{0.015, 0.015, 0.03, 0.03, 400, std::string("die")}}};
    const std::string noT = s3.serializeDesign();
    check(noT.find("\"transient\"") == std::string::npos &&
              noT.find("\"powerProfile\"") == std::string::npos,
          "E9 (D-E9-12): absent transient/powerProfile emit no keys (pre-E9 byte-identical)");
    s2.loadDesign(noT);  // s2 held a transient config; a config-less design must CLEAR it
    check(!s2.plate.transient.has_value() && s2.plate.transientProfiles.empty(),
          "E9 (D-E9-12): loading a design without a transient block clears stale config");

    // A malformed spec (dtMaxS <= 0) drops the whole transient config (the ihsBlock rule).
    AppState s4;
    const auto rBad = s4.loadDesign(
        R"({"version":5,"app":"cryo-studio","nodes":[],"edges":[],)"
        R"("plate":{"transient":{"durationS":30,"step":{"dtMaxS":0}}}})");
    check(rBad.ok && !s4.plate.transient.has_value(),
          "E9 (D-E9-12): a malformed transient spec (dtMaxS<=0) stays absent");

    // E9/γ (D-E9γ-6): a non-γ save emits NO gamma key (present-IFF — α/β saves byte-stable).
    check(withT.find("\"gamma\"") == std::string::npos,
          "E9gamma (D-E9gamma-6): a non-gamma transient save emits no gamma key");
    // The gamma block round-trips (enabled + faithful knobs), lands INSIDE the transient
    // block, and the save is byte-idempotent.
    AppState s5;
    s5.plate.load = LoadMap{{HeatSourceRect{0.015, 0.015, 0.03, 0.03, 400, std::string("die")}}};
    PlateTransientConfig gc;
    gc.durationS = 30;
    gc.dtMaxS = 0.5;
    gc.poolDynamic = true;
    gc.poolMacroStepK = 4;
    gc.gammaEnabled = true;
    gc.gammaTauPulldownS = 6.5;
    gc.gammaEvapWallJK = 120.0;
    s5.plate.transient = gc;
    const std::string withG = s5.serializeDesign();
    check(withG.find("\"gamma\"") != std::string::npos &&
              withG.find("\"enabled\"") != std::string::npos &&
              withG.find("\"gamma\"") > withG.find("\"pool\""),
          "E9gamma (D-E9gamma-6): the gamma block emits after the pool block");
    AppState s6;
    const auto rG = s6.loadDesign(withG);
    check(rG.ok && s6.plate.transient.has_value() && s6.plate.transient->gammaEnabled &&
              s6.plate.transient->gammaTauPulldownS == std::optional<double>(6.5) &&
              s6.plate.transient->gammaEvapWallJK == std::optional<double>(120.0) &&
              !s6.plate.transient->gammaTauCondenserS.has_value() &&
              !s6.plate.transient->gammaRewetFraction.has_value(),
          "E9gamma (D-E9gamma-6): the gamma block round-trips with faithful knobs");
    check(s6.serializeDesign() == withG,
          "E9gamma (D-E9gamma-6): a gamma-bearing design save is byte-idempotent");
    // A foreign explicit-disabled gamma block canonicalizes to ABSENT on save (the recorded
    // B-2 posture, same class as the explicit-frozen pool block).
    AppState s7;
    const auto rOff = s7.loadDesign(
        R"({"version":5,"app":"cryo-studio","nodes":[],"edges":[],)"
        R"("plate":{"transient":{"durationS":30,"step":{"dtMaxS":0.5},)"
        R"("gamma":{"enabled":false,"tauPulldownS":9}}}})");
    check(rOff.ok && s7.plate.transient.has_value() && !s7.plate.transient->gammaEnabled &&
              !s7.plate.transient->gammaTauPulldownS.has_value(),
          "E9gamma (D-E9gamma-6): an explicit-disabled gamma block parses to OFF (knobs dropped)");
  }
  // E12beta (D-E12-3): the `plate.jet` authoring surface — serialize -> load -> identical spec,
  // absent-section back-compat (no key, and a jet-less design CLEARS a stale session jet), the
  // drive XOR on both sides of the file, and the lowering onto FloodedPoolSpec::jet. This closes
  // E1's recorded gap ("no design-file key, UI selector or CLI reader authors a jet block").
  {
    AppState s;
    s.plate.wettedMode = WettedMode::FloodedPool;
    s.plate.channels.source = ChannelsSource::Manual;
    s.plate.channels.refrigerantManual = "R404A";
    s.plate.channels.inletPressureManual = 120000;
    PlateJetUI jet;                 // E1's reference array: N9 / d 1 mm / pitch 5 mm / H 4 mm
    jet.jets = 9;
    jet.nozzleDiameter = 1e-3;
    jet.pitch = 5e-3;
    jet.standoff = 4e-3;
    jet.target = FloodedJetTarget{0.003, 0.0, 0.02, 0.06};
    jet.drive = JetDrive::Velocity;
    jet.nozzleVelocity = 1.5;
    s.plate.jet = jet;

    const std::string withJ = s.serializeDesign();
    // Writer-side presence, by name: byte-idempotence compares two writer-produced strings and is
    // blind to a writer-side omission (the R-19 lesson from the transient block above).
    check(withJ.find("\"jet\"") != std::string::npos &&
              withJ.find("\"nozzleDiameter\"") != std::string::npos &&
              withJ.find("\"standoff\"") != std::string::npos &&
              withJ.find("\"target\"") != std::string::npos,
          "E12beta (D-E12-3): serializeDesign emits the jet block when set");
    check(withJ.find("\"jet\"") > withJ.find("\"wettedMode\"") &&
              withJ.find("\"jet\"") < withJ.find("\"voxelSize\""),
          "E12beta (D-E12-3): the jet block lands with the pool keys (after floodVaporH, "
          "before voxelSize)");
    // The DRIVE XOR, written: exactly one of the two keys exists in the file. Both is the engine's
    // spec error that DROPS the credit, so a design must never carry both.
    check(withJ.find("\"nozzleVelocity\"") != std::string::npos &&
              withJ.find("\"volumetricFlow\"") == std::string::npos,
          "E12beta (D-E12-5): the file carries exactly the selected drive key");

    AppState s2;
    const auto rJ = s2.loadDesign(withJ);
    check(rJ.ok && s2.plate.jet.has_value() && s2.plate.jet->jets == 9 &&
              s2.plate.jet->nozzleDiameter == 1e-3 && s2.plate.jet->pitch == 5e-3 &&
              s2.plate.jet->standoff == 4e-3 && s2.plate.jet->target.x == 0.003 &&
              s2.plate.jet->target.y == 0.0 && s2.plate.jet->target.w == 0.02 &&
              s2.plate.jet->target.d == 0.06 && s2.plate.jet->drive == JetDrive::Velocity &&
              s2.plate.jet->nozzleVelocity == 1.5 && !s2.plate.jet->chfMultiplier.has_value(),
          "E12beta (D-E12-3): the jet block round-trips field-for-field through load");
    check(s2.serializeDesign() == withJ,
          "E12beta (D-E12-3): a jet-bearing design save is byte-idempotent");

    // ---- lowering: the persisted state reaches the RUNTIME pool spec, verbatim ----
    auto mesh = std::make_shared<TriangleMesh>();
    mesh->positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    s2.setPlateMesh(mesh, std::string("pool.stl"));
    const std::optional<FloodedPoolSpec> lowered = s2.effectiveFloodedSpec();
    check(lowered.has_value() && lowered->jet.has_value() && lowered->jet->jets == 9 &&
              lowered->jet->nozzleDiameter == 1e-3 && lowered->jet->pitch == 5e-3 &&
              lowered->jet->standoff == 4e-3 && lowered->jet->target.w == 0.02 &&
              lowered->jet->target.d == 0.06 &&
              lowered->jet->nozzleVelocity == std::optional<double>(1.5) &&
              !lowered->jet->volumetricFlow.has_value() &&
              !lowered->jet->chfMultiplier.has_value(),
          "E12beta (D-E12-3): effectiveFloodedSpec lowers the jet onto FloodedPoolSpec::jet "
          "(drive EXCLUSIVE)");
    // The jet is pool GEOMETRY, not pool state: it must not leak outside floodedPool mode.
    s2.plate.wettedMode = WettedMode::AllExceptBase;
    check(!s2.effectiveFloodedSpec().has_value(),
          "E12beta: no pool spec (and so no jet) outside floodedPool mode");
    s2.plate.wettedMode = WettedMode::FloodedPool;
    // And the run provenance records that a jet was ASKED for — the fact the RESULT cannot supply
    // (jetApplied == false reads the same for "no jet" and "jet dropped"). Built by the REAL
    // beginRunPlate path, never hand-injected (the D-V4-8 review lesson).
    s2.engineReady({});
    auto reqJ = s2.beginRunPlate();
    check(reqJ.has_value() && reqJ->input.flooded.has_value() &&
              reqJ->input.flooded->jet.has_value(),
          "E12beta: beginRunPlate submits the jet-bearing pool spec");
    auto okJ = std::make_shared<PlateSimResult>();
    okJ->ok = true;
    check(s2.finishRunPlate(reqJ->token, okJ), "E12beta: finishRunPlate accepts the jet run");
    check(s2.plate.resultPresentationProvenance.has_value() &&
              s2.plate.resultPresentationProvenance->jetRequested,
          "E12beta: jetRequested SET for a jet-bearing run");
    // ... and this run ran the CORRELATION (no authored chfMultiplier), so the readout must not be
    // able to blame an override for a clamp (review A2).
    check(!s2.plate.resultPresentationProvenance->jetOverride.has_value(),
          "E12beta (A2): no jetOverride on a correlation run");
    // The escape hatch, through the same REAL path: the authored number reaches the provenance.
    s2.plate.jet->chfMultiplier = 7.0;
    auto reqO = s2.beginRunPlate();
    check(reqO.has_value(), "E12beta: beginRunPlate submits the override-bearing pool spec");
    auto okO = std::make_shared<PlateSimResult>();
    okO->ok = true;
    check(s2.finishRunPlate(reqO->token, okO), "E12beta: finishRunPlate accepts the override run");
    check(s2.plate.resultPresentationProvenance.has_value() &&
              s2.plate.resultPresentationProvenance->jetOverride == std::optional<double>(7.0),
          "E12beta (A2): the AUTHORED chfMultiplier reaches the result provenance");

    // ---- volumetric-flow drive: the OTHER key, and only it ----
    AppState s3;
    s3.plate.wettedMode = WettedMode::FloodedPool;
    PlateJetUI qJet = jet;
    qJet.drive = JetDrive::VolumetricFlow;
    qJet.volumetricFlow = 7.5e-6;
    qJet.chfMultiplier = 2.25;  // the LABELED escape hatch rides present-IFF-authored
    s3.plate.jet = qJet;
    const std::string withQ = s3.serializeDesign();
    check(withQ.find("\"volumetricFlow\"") != std::string::npos &&
              withQ.find("\"nozzleVelocity\"") == std::string::npos &&
              withQ.find("\"chfMultiplier\"") != std::string::npos,
          "E12beta (D-E12-5/6): the flow drive and the escape hatch serialize (velocity absent)");
    AppState s4;
    check(s4.loadDesign(withQ).ok && s4.plate.jet.has_value() &&
              s4.plate.jet->drive == JetDrive::VolumetricFlow &&
              s4.plate.jet->volumetricFlow == 7.5e-6 &&
              s4.plate.jet->chfMultiplier == std::optional<double>(2.25),
          "E12beta (D-E12-5/6): the flow drive + override round-trip");
    // Switching the drive on a LOADED document must ERASE the stale key, not leave both behind.
    s4.plate.jet->drive = JetDrive::Velocity;
    s4.plate.jet->nozzleVelocity = 2.0;
    const std::string switched = s4.serializeDesign();
    check(switched.find("\"nozzleVelocity\"") != std::string::npos &&
              switched.find("\"volumetricFlow\"") == std::string::npos,
          "E12beta (D-E12-5): switching the drive erases the stale drive key from the document");

    // ---- E12γ (R7): the THIRD drive round-trips, exclusive, with its advanced CR ----
    {
      AppState c1;
      c1.plate.wettedMode = WettedMode::FloodedPool;
      PlateJetUI cJet = jet;
      cJet.drive = JetDrive::FromCycle;
      c1.plate.jet = cJet;
      const std::string bare = c1.serializeDesign();
      const nlohmann::json bareJet = nlohmann::json::parse(bare)["plate"]["jet"];
      check(bareJet.value("fromCycle", false) && !bareJet.contains("nozzleVelocity") &&
                !bareJet.contains("volumetricFlow") && !bareJet.contains("circulationRatio"),
            "E12gamma (R7): the from-cycle drive serializes ALONE — no authored drive key, and no "
            "circulationRatio invented (absent is the resolver's 1.0 floor, not a written value)");
      AppState c2;
      check(c2.loadDesign(bare).ok && c2.plate.jet.has_value() &&
                c2.plate.jet->drive == JetDrive::FromCycle &&
                !c2.plate.jet->circulationRatio.has_value(),
            "E12gamma (R7): the from-cycle drive round-trips with CR still ABSENT");
      // And it LOWERS as the engine's from-cycle spec, on a manual pool as much as a cycle one —
      // the selector is what stops a user authoring this, the engine's hard drop is the backstop,
      // and the lowering must not quietly rewrite the drive to something resolvable.
      c2.plate.channels.source = ChannelsSource::Manual;
      c2.plate.channels.refrigerantManual = "R404A";
      c2.plate.channels.inletPressureManual = 120000;
      const std::optional<FloodedPoolSpec> lowBare = c2.effectiveFloodedSpec();
      check(lowBare.has_value() && lowBare->jet.has_value() && lowBare->jet->fromCycle &&
                !lowBare->jet->nozzleVelocity.has_value() &&
                !lowBare->jet->volumetricFlow.has_value() &&
                !lowBare->jet->circulationRatio.has_value(),
            "E12gamma (R7): the from-cycle drive lowers EXCLUSIVE onto FloodedJetSpec::fromCycle");

      // The advanced circulation ratio: authored, written, read back, lowered — never clamped.
      c2.plate.jet->circulationRatio = 3.5;
      const std::string withCr = c2.serializeDesign();
      check(nlohmann::json::parse(withCr)["plate"]["jet"].value("circulationRatio", 0.0) == 3.5,
            "E12gamma (R7): an authored circulationRatio serializes verbatim");
      AppState c3;
      check(c3.loadDesign(withCr).ok && c3.plate.jet.has_value() &&
                c3.plate.jet->circulationRatio == std::optional<double>(3.5),
            "E12gamma (R7): circulationRatio round-trips VERBATIM (never clamped, never defaulted)");
      c3.plate.channels.source = ChannelsSource::Manual;
      c3.plate.channels.refrigerantManual = "R404A";
      c3.plate.channels.inletPressureManual = 120000;
      const std::optional<FloodedPoolSpec> lowCr = c3.effectiveFloodedSpec();
      check(lowCr.has_value() && lowCr->jet.has_value() &&
                lowCr->jet->circulationRatio == std::optional<double>(3.5),
            "E12gamma (R7): circulationRatio reaches the runtime spec");
      // CR rides the from-cycle drive ONLY. Toggling the drive away must not leave it behind, in
      // the document or in the lowered spec — a stray CR is what all three readers call malformed.
      c3.plate.jet->drive = JetDrive::Velocity;
      const std::string switchedAway = c3.serializeDesign();
      const nlohmann::json awayJet = nlohmann::json::parse(switchedAway)["plate"]["jet"];
      check(!awayJet.contains("circulationRatio") && !awayJet.contains("fromCycle") &&
                awayJet.contains("nozzleVelocity"),
            "E12gamma (R7): switching off the from-cycle drive erases BOTH its keys");
      const std::optional<FloodedPoolSpec> lowAway = c3.effectiveFloodedSpec();
      check(lowAway.has_value() && lowAway->jet.has_value() && !lowAway->jet->fromCycle &&
                !lowAway->jet->circulationRatio.has_value(),
            "E12gamma (R7): …and the lowered spec carries neither");
    }

    // ---- absent-section back-compat ----
    AppState s5;
    s5.plate.wettedMode = WettedMode::FloodedPool;
    const std::string noJ = s5.serializeDesign();
    check(noJ.find("\"jet\"") == std::string::npos,
          "E12beta (D-E12-3): an absent jet emits NO key (pre-E12beta designs byte-identical)");
    s4.loadDesign(noJ);  // s4 held a jet; a jet-less design must CLEAR it (load-authoritative)
    check(!s4.plate.jet.has_value(),
          "E12beta (D-E12-3): loading a design without a jet block clears a stale session jet");
    s5.plate.channels.source = ChannelsSource::Manual;
    s5.plate.channels.refrigerantManual = "R404A";
    s5.plate.channels.inletPressureManual = 120000;
    const std::optional<FloodedPoolSpec> bare = s5.effectiveFloodedSpec();
    check(bare.has_value() && !bare->jet.has_value(),
          "E12beta (D-E12-3): a jet-less pool spec carries NO jet (the byte-frozen path)");

    // ---- malformed blocks stay ABSENT (the ihsBlock rule); shared structural validation ----
    const std::string head =
        R"({"version":5,"app":"cryo-studio","nodes":[],"edges":[],"plate":{"jet":)";
    const std::string tail = R"(}})";
    const std::string good =
        R"({"jets":9,"nozzleDiameter":0.001,"pitch":0.005,"standoff":0.004,)"
        R"("target":{"x":0,"y":0,"w":0.02,"d":0.06},"nozzleVelocity":1})";
    {
      AppState g;
      check(g.loadDesign(head + good + tail).ok && g.plate.jet.has_value(),
            "E12beta: the control (well-formed hand-authored block) parses");
    }
    const std::string upperBound =
        R"({"jets":2147483647,"nozzleDiameter":0.001,"pitch":0.005,"standoff":0.004,)"
        R"("target":{"x":0,"y":0,"w":0.02,"d":0.06},"nozzleVelocity":1})";
    {
      AppState g;
      check(g.loadDesign(head + upperBound + tail).ok && g.plate.jet.has_value() &&
                g.plate.jet->jets == cryo::FLOODED_JET_COUNT_MAX,
            "E12beta: the inclusive structural jet-count maximum parses");
    }
    // CROSS-NUMBERING: rows 1-11 are the SHARED malformed set, in this order, in all three reader
    // tables (this one, design_lower_jet_test.cpp's two-reader-equality table, and the web
    // designFile.test.ts table). E12ε moved the old zero-extent row OUT of this table — a
    // zero-extent target is now PRESERVED (finding 7, pinned below) — and added rows 3, 10, 11.
    // Then come the NINE E12γ from-cycle rows.
    //
    // SCOPE OF THE E12γ BLOCK, stated honestly (E12γ review, lens 2 §2.8): the positional
    // correspondence of the from-cycle rows is with designFile.test.ts ONLY.
    // design_lower_jet_test.cpp runs THIRTEEN E12γ rows rather than nine: it adds `CR above 10`,
    // `CR below 1`, `CR zero` and `CR negative`, which are the lowering reader's own range rows.
    // Its coverage is a strict superset, so nothing is missed; what is not true is that a reader
    // can line the three from-cycle blocks up by index.
    struct BadCase { const char* json; const char* why; };
    const BadCase bad[] = {
        {R"({"jets":9,"nozzleDiameter":0.001,"pitch":0.005,"standoff":0.004,)"
         R"("target":{"x":0,"y":0,"w":0.02,"d":0.06},"nozzleVelocity":1,"volumetricFlow":1e-5})",
         "1. both drives (the D-E12-5 spec error)"},
        {R"({"jets":9,"nozzleDiameter":0.001,"pitch":0.005,"standoff":0.004,)"
         R"("target":{"x":0,"y":0,"w":0.02,"d":0.06}})", "2. neither drive"},
        // E12ε F6: a ZERO velocity is still a SUPPLIED velocity, so this is the same XOR violation
        // as row 1. The old positivity-based test could not see it and laundered two supplied
        // drives into one valid flow drive — the engine's own XOR is on has_value().
        {R"({"jets":9,"nozzleDiameter":0.001,"pitch":0.005,"standoff":0.004,)"
         R"("target":{"x":0,"y":0,"w":0.02,"d":0.06},"nozzleVelocity":0,"volumetricFlow":1e-5})",
         "3. a zero velocity AND a flow — still TWO supplied drives"},
        {R"({"jets":0,"nozzleDiameter":0.001,"pitch":0.005,"standoff":0.004,)"
         R"("target":{"x":0,"y":0,"w":0.02,"d":0.06},"nozzleVelocity":1})", "4. jets < 1"},
        {R"({"jets":1.5,"nozzleDiameter":0.001,"pitch":0.005,"standoff":0.004,)"
         R"("target":{"x":0,"y":0,"w":0.02,"d":0.06},"nozzleVelocity":1})",
         "5. fractional jets"},
        {R"({"jets":2147483648,"nozzleDiameter":0.001,"pitch":0.005,"standoff":0.004,)"
         R"("target":{"x":0,"y":0,"w":0.02,"d":0.06},"nozzleVelocity":1})",
         "6. jets above the structural maximum"},
        {R"({"jets":9,"nozzleDiameter":0,"pitch":0.005,"standoff":0.004,)"
         R"("target":{"x":0,"y":0,"w":0.02,"d":0.06},"nozzleVelocity":1})",
         "7. nozzleDiameter <= 0"},
        {R"({"jets":9,"nozzleDiameter":0.001,"pitch":0.005,"standoff":-1,)"
         R"("target":{"x":0,"y":0,"w":0.02,"d":0.06},"nozzleVelocity":1})", "8. standoff < 0"},
        {R"({"jets":9,"nozzleDiameter":0.001,"pitch":0.005,"standoff":0.004,"nozzleVelocity":1})",
         "9. no target"},
        // E12ε: present-but-NOT-A-NUMBER cannot be preserved (there is no double for the optional
        // to hold), so it takes the spec's reject arm and drops the whole block rather than
        // reading as an absent key and letting some other key become the authority.
        {R"({"jets":9,"nozzleDiameter":0.001,"pitch":0.005,"standoff":0.004,)"
         R"("target":{"x":0,"y":0,"w":0.02,"d":0.06},"nozzleVelocity":"1"})",
         "10. a drive present but not a number"},
        {R"({"jets":9,"nozzleDiameter":0.001,"pitch":0.005,"standoff":0.004,)"
         R"("target":{"x":0,"y":0,"w":0.02,"d":0.06},"nozzleVelocity":1,"chfMultiplier":"2.5"})",
         "11. an escape hatch present but not a number"},
        // ---- E12γ (R7): the from-cycle rows, added to all three readers together ----
        {R"({"jets":9,"nozzleDiameter":0.001,"pitch":0.005,"standoff":0.004,)"
         R"("target":{"x":0,"y":0,"w":0.02,"d":0.06},"fromCycle":true,"nozzleVelocity":1})",
         "E12gamma 1/9 fromCycle + velocity (two of three drives)"},
        {R"({"jets":9,"nozzleDiameter":0.001,"pitch":0.005,"standoff":0.004,)"
         R"("target":{"x":0,"y":0,"w":0.02,"d":0.06},"fromCycle":true,"volumetricFlow":1e-5})",
         "E12gamma 2/9 fromCycle + flow (two of three drives)"},
        {R"({"jets":9,"nozzleDiameter":0.001,"pitch":0.005,"standoff":0.004,)"
         R"("target":{"x":0,"y":0,"w":0.02,"d":0.06},"fromCycle":true,"nozzleVelocity":1,)"
         R"("volumetricFlow":1e-5})", "E12gamma 3/9 all three drives"},
        {R"({"jets":9,"nozzleDiameter":0.001,"pitch":0.005,"standoff":0.004,)"
         R"("target":{"x":0,"y":0,"w":0.02,"d":0.06},"fromCycle":false})",
         "E12gamma 4/9 fromCycle false is not a drive (so: neither drive)"},
        {R"({"jets":9,"nozzleDiameter":0.001,"pitch":0.005,"standoff":0.004,)"
         R"("target":{"x":0,"y":0,"w":0.02,"d":0.06},"fromCycle":"yes"})",
         "E12gamma 5/9 fromCycle non-boolean is not a drive"},
        {R"({"jets":9,"nozzleDiameter":0.001,"pitch":0.005,"standoff":0.004,)"
         R"("target":{"x":0,"y":0,"w":0.02,"d":0.06},"fromCycle":true,"circulationRatio":10.0001})",
         "E12gamma 6/9 CR just past the ceiling"},
        {R"({"jets":9,"nozzleDiameter":0.001,"pitch":0.005,"standoff":0.004,)"
         R"("target":{"x":0,"y":0,"w":0.02,"d":0.06},"fromCycle":true,"circulationRatio":0.999})",
         "E12gamma 7/9 CR just under the floor"},
        {R"({"jets":9,"nozzleDiameter":0.001,"pitch":0.005,"standoff":0.004,)"
         R"("target":{"x":0,"y":0,"w":0.02,"d":0.06},"nozzleVelocity":1,"circulationRatio":2})",
         "E12gamma 8/9 CR on a non-from-cycle drive"},
        {R"({"jets":9,"nozzleDiameter":0.001,"pitch":0.005,"standoff":0.004,)"
         R"("target":{"x":0,"y":0,"w":0.02,"d":0.06},"fromCycle":true,"circulationRatio":"lots"})",
         "E12gamma 9/9 non-numeric CR"},
    };
    for (const BadCase& c : bad) {
      AppState b;
      const auto rb = b.loadDesign(head + c.json + tail);
      check(rb.ok && !b.plate.jet.has_value(),
            std::string("E12beta: a malformed jet block stays absent — ") + c.why);
    }
    // E12γ (R7): the CLOSED range is closed at BOTH ends — the endpoints are accepted verbatim, so
    // a reader that had turned the range into an open one, or clamped instead of refusing, fails
    // here rather than passing the malformed table by rejecting everything.
    struct CrOk { const char* json; double expect; const char* what; };
    const CrOk crOk[] = {
        {R"({"jets":9,"nozzleDiameter":0.001,"pitch":0.005,"standoff":0.004,)"
         R"("target":{"x":0,"y":0,"w":0.02,"d":0.06},"fromCycle":true,"circulationRatio":1})",
         1.0, "CR at the 1.0 floor"},
        {R"({"jets":9,"nozzleDiameter":0.001,"pitch":0.005,"standoff":0.004,)"
         R"("target":{"x":0,"y":0,"w":0.02,"d":0.06},"fromCycle":true,"circulationRatio":10})",
         10.0, "CR at the 10.0 ceiling"},
    };
    for (const CrOk& c : crOk) {
      AppState a;
      check(a.loadDesign(head + c.json + tail).ok && a.plate.jet.has_value() &&
                a.plate.jet->drive == JetDrive::FromCycle &&
                a.plate.jet->circulationRatio == std::optional<double>(c.expect),
            std::string("E12gamma (R7): ") + c.what + " is ACCEPTED and carried verbatim");
    }

    // `null` reads as ABSENT for an optional key (the E9/α density/cp house rule): the array loads
    // on the correlation path, it does not reject the block.
    {
      AppState n;
      check(n.loadDesign(head +
                         R"({"jets":9,"nozzleDiameter":0.001,"pitch":0.005,"standoff":0.004,)"
                         R"("target":{"x":0,"y":0,"w":0.02,"d":0.06},"nozzleVelocity":1,)"
                         R"("chfMultiplier":null})" + tail).ok &&
                n.plate.jet.has_value() && !n.plate.jet->chfMultiplier.has_value(),
            "E12eps: a NULL escape hatch reads as absent (the correlation path), block intact");
    }

    // ---- E12ε F5/F6/F7: structurally sound but engine-invalid values are PRESERVED ----------
    // THE DECISION, ONCE, FOR ALL THREE READERS: PRESERVE. Structure is the reader's, VALUE is the
    // engine's. Dropping an authored value is not "no opinion" — it is a different and MORE
    // GENEROUS one. The old reader dropped `chfMultiplier: 0`, which promotes the spec off the
    // override path and onto the CORRELATION path where it can earn up to the full 3.00× cap: the
    // author asked for zero and the app handed them the correlation's number. That is authorable
    // in the SHIPPED product — the override field in controls_panel.cpp has min 0.0 — and
    // jetToOjson writes it faithfully, so the inversion happened on the very next load.
    struct KeepCase {
      const char* json;
      const char* why;
      bool wantOverride;
      double overrideValue;
    };
    const KeepCase keep[] = {
        {R"({"jets":9,"nozzleDiameter":0.001,"pitch":0.005,"standoff":0.004,)"
         R"("target":{"x":0,"y":0,"w":0.02,"d":0.06},"nozzleVelocity":1,"chfMultiplier":0})",
         "F5: a ZERO override survives the read verbatim", true, 0.0},
        {R"({"jets":9,"nozzleDiameter":0.001,"pitch":0.005,"standoff":0.004,)"
         R"("target":{"x":0,"y":0,"w":0.02,"d":0.06},"nozzleVelocity":1,"chfMultiplier":-1})",
         "F5: a NEGATIVE override survives the read verbatim", true, -1.0},
        {R"({"jets":9,"nozzleDiameter":0.001,"pitch":0.005,"standoff":0.004,)"
         R"("target":{"x":0,"y":0,"w":0,"d":0.06},"nozzleVelocity":1})",
         "F7: a zero-extent target keeps the ARRAY (the panel authors and warns, never deletes)",
         false, 0.0},
        {R"({"jets":9,"nozzleDiameter":0.001,"pitch":0.005,"standoff":0.004,)"
         R"("target":{"x":0,"y":0,"w":0,"d":0},"nozzleVelocity":1})",
         "F7: a fully empty target keeps the array", false, 0.0},
        {R"({"jets":9,"nozzleDiameter":0.001,"pitch":0.005,"standoff":0.004,)"
         R"("target":{"x":0,"y":0,"w":0.02,"d":0.06},"nozzleVelocity":0})",
         "F6: a SOLE zero velocity is ONE supplied drive", false, 0.0},
        {R"({"jets":9,"nozzleDiameter":0.001,"pitch":0.005,"standoff":0.004,)"
         R"("target":{"x":0,"y":0,"w":0.02,"d":0.06},"volumetricFlow":0})",
         "F6: a SOLE zero flow is ONE supplied drive", false, 0.0},
    };
    for (const KeepCase& c : keep) {
      AppState k;
      const auto rk = k.loadDesign(head + c.json + tail);
      check(rk.ok && k.plate.jet.has_value(),
            std::string("E12eps: the block is PRESERVED — ") + c.why);
      if (!rk.ok || !k.plate.jet.has_value()) continue;
      if (c.wantOverride) {
        check(k.plate.jet->chfMultiplier.has_value() &&
                  *k.plate.jet->chfMultiplier == c.overrideValue,
              std::string("E12eps: the authored override is VERBATIM — ") + c.why);
      }
    }
    // The zero-extent and zero-drive states carry their exact authored numbers, and the drive the
    // reader selects is the SUPPLIED one, not the positive one.
    {
      AppState z;
      check(z.loadDesign(head +
                         R"({"jets":9,"nozzleDiameter":0.001,"pitch":0.005,"standoff":0.004,)"
                         R"("target":{"x":0,"y":0,"w":0,"d":0.06},"nozzleVelocity":0})" + tail)
                    .ok &&
                z.plate.jet.has_value() && z.plate.jet->target.w == 0.0 &&
                z.plate.jet->target.d == 0.06 && z.plate.jet->drive == JetDrive::Velocity &&
                z.plate.jet->nozzleVelocity == 0.0,
            "E12eps: extents and the supplied drive round-trip at their authored values");
    }
    // FULL ROUND-TRIP (F5): author 0 → save → reload → the ENGINE hard-drops it, no credit at all.
    // The rig is one that EARNS a credit on the correlation path, so the claim has stakes.
    {
      const cryo::plate::JetChfSat sat{1205.8, 32.58, 177600, 0.008};
      // The pool spec comes out of the REAL seam (effectiveFloodedSpec → lowerJetUi), so this
      // exercises the shipped lowering, not a hand-built spec.
      const auto configured = [](AppState& s, const PlateJetUI& j) {
        s.plate.wettedMode = WettedMode::FloodedPool;
        s.plate.channels.source = ChannelsSource::Manual;
        s.plate.channels.refrigerantManual = "R404A";
        s.plate.channels.inletPressureManual = 120000;
        s.plate.jet = j;
      };
      PlateJetUI rig;
      rig.jets = 36;
      rig.nozzleDiameter = 2e-3;
      rig.pitch = 10e-3;
      rig.standoff = 8e-3;
      rig.target = cryo::FloodedJetTarget{0, 0, 0.06, 0.06};
      rig.drive = JetDrive::Velocity;
      rig.nozzleVelocity = 1.0;

      AppState ctrl;
      configured(ctrl, rig);
      const std::optional<FloodedPoolSpec> ctrlSpec = ctrl.effectiveFloodedSpec();
      check(ctrlSpec.has_value() && ctrlSpec->jet.has_value(),
            "E12eps F5 control: the array lowers");
      const cryo::plate::JetChfResult control =
          cryo::plate::jetChfMultiplier(*ctrlSpec->jet, sat);
      check(control.applied && control.multiplier > 1.4,
            "E12eps F5 control: the same array with NO override earns a real correlation credit");

      PlateJetUI zeroed = rig;
      zeroed.chfMultiplier = 0.0;  // what the shipped panel lets the user type (field min 0.0)
      AppState a;
      configured(a, zeroed);
      const std::string bytes = a.serializeDesign();
      check(bytes.find("\"chfMultiplier\"") != std::string::npos,
            "E12eps F5: the authored 0 is WRITTEN (not dropped on save)");
      AppState b2;
      check(b2.loadDesign(bytes).ok && b2.plate.jet.has_value() &&
                b2.plate.jet->chfMultiplier.has_value() && *b2.plate.jet->chfMultiplier == 0.0,
            "E12eps F5: the authored 0 SURVIVES the reload");
      b2.plate.channels.source = ChannelsSource::Manual;
      b2.plate.channels.refrigerantManual = "R404A";
      b2.plate.channels.inletPressureManual = 120000;
      const std::optional<FloodedPoolSpec> reSpec = b2.effectiveFloodedSpec();
      check(reSpec.has_value() && reSpec->jet.has_value() &&
                reSpec->jet->chfMultiplier == std::optional<double>(0.0),
            "E12eps F5: the reloaded 0 LOWERS onto the pool spec");
      const cryo::plate::JetChfResult verdict = cryo::plate::jetChfMultiplier(*reSpec->jet, sat);
      check(!verdict.applied && verdict.multiplier == 1.0 && !verdict.capped && !verdict.floored,
            "E12eps F5: the ENGINE hard-drops the reloaded 0 — NO correlation credit");
      bool sawSpecInvalid = false, sawFloored = false, sawOverride = false;
      for (const cryo::plate::JetChfReason r : verdict.reasons) {
        if (r == cryo::plate::JetChfReason::SpecInvalid) sawSpecInvalid = true;
        if (r == cryo::plate::JetChfReason::Floored) sawFloored = true;
        if (r == cryo::plate::JetChfReason::Override) sawOverride = true;
      }
      check(sawSpecInvalid && !sawFloored && !sawOverride,
            "E12eps F5: the reason is specInvalid — 0 is REFUSED, never quietly floored to 1.00x");
      // save → load → save is byte-identical, so the refusal is stable across sessions rather
      // than decaying into a credit on the second load.
      check(b2.serializeDesign() == bytes, "E12eps F5: save→load→save is byte-identical");

      // F7 twin, same seam: a zero-extent footprint reloads intact and the engine drops it as
      // TargetRange — the ARRAY survives, the CREDIT does not.
      PlateJetUI flat = rig;
      flat.target = cryo::FloodedJetTarget{0, 0, 0, 0};
      AppState f;
      configured(f, flat);
      const std::string flatBytes = f.serializeDesign();
      AppState f2;
      check(f2.loadDesign(flatBytes).ok && f2.plate.jet.has_value() &&
                f2.plate.jet->target.w == 0.0 && f2.plate.jet->target.d == 0.0 &&
                f2.plate.jet->jets == 36,
            "E12eps F7: the zero-extent footprint reloads to the SAME state, array intact");
      f2.plate.channels.source = ChannelsSource::Manual;
      f2.plate.channels.refrigerantManual = "R404A";
      f2.plate.channels.inletPressureManual = 120000;
      const std::optional<FloodedPoolSpec> flatSpec = f2.effectiveFloodedSpec();
      check(flatSpec.has_value() && flatSpec->jet.has_value(), "E12eps F7: it lowers");
      const cryo::plate::JetChfResult flatVerdict =
          cryo::plate::jetChfMultiplier(*flatSpec->jet, sat);
      bool sawTargetRange = false;
      for (const cryo::plate::JetChfReason r : flatVerdict.reasons) {
        if (r == cryo::plate::JetChfReason::TargetRange) sawTargetRange = true;
      }
      check(!flatVerdict.applied && flatVerdict.multiplier == 1.0 && sawTargetRange,
            "E12eps F7: the ENGINE hard-drops it as targetRange — no credit, array kept");
      check(f2.serializeDesign() == flatBytes, "E12eps F7: save→load→save is byte-identical");
    }
  }
  // A real from-cycle channels request snapshots the actual correlation and owning loop/TXV,
  // then later UI/graph edits cannot rewrite the accepted result's presentation context.
  {
    AppState s;
    const DemoDesign& demo = demos().front();
    s.setGraph(demo.nodes, demo.edges);
    auto mesh = std::make_shared<TriangleMesh>();
    mesh->positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    s.setPlateMesh(mesh, std::string("plate.stl"));

    PortBox inletBox;
    inletBox.min = {0, 0, 0};
    inletBox.max = {0.01, 0.01, 0.01};
    PortBox outletBox;
    outletBox.min = {0.02, 0, 0};
    outletBox.max = {0.03, 0.01, 0.01};
    s.plate.channels.enabled = true;
    s.plate.channels.source = ChannelsSource::FromCycle;
    s.plate.channels.inlet = PortRegion{inletBox};
    s.plate.channels.outlet = PortRegion{outletBox};
    s.plate.channels.correlation = BoilingCorrelation::Kandlikar;

    auto cycle = std::make_shared<SystemResult>();
    cycle->ok = true;
    LoopResult loop;
    loop.loopId = "demo1-comp";
    loop.refrigerant = "R290";
    loop.massFlow = 0.012;
    loop.Qevap = 875;
    StatePoint p4;
    p4.id = "4";
    p4.P = 3e5;
    p4.h = 240000;
    loop.statePoints = {p4};
    cycle->loops = {loop};
    s.cycleResult = cycle;
    s.engineReady({});

    const auto run = s.beginRunPlate();
    check(run.has_value() && run->input.channels.has_value(),
          "channel provenance fixture admits a real channels request");
    if (run && run->input.channels) {
      check(run->input.channels->correlation ==
                std::optional<BoilingCorrelation>(BoilingCorrelation::Kandlikar),
            "channel provenance fixture solves with Kandlikar");
      auto result = std::make_shared<PlateSimResult>();
      result->ok = true;
      result->channels = PlateChannelsResult{};
      check(s.finishRunPlate(run->token, result),
            "channel provenance fixture accepts the owning completion");
      check(s.plate.resultPresentationProvenance.has_value() &&
                s.plate.resultPresentationProvenance->channelsCorrelation ==
                    std::optional<BoilingCorrelation>(BoilingCorrelation::Kandlikar) &&
                s.plate.resultPresentationProvenance->channelCycleContext.has_value() &&
                s.plate.resultPresentationProvenance->channelCycleContext->loopId ==
                    "demo1-comp" &&
                s.plate.resultPresentationProvenance->channelCycleContext->loopQevap == 875 &&
                s.plate.resultPresentationProvenance->channelCycleContext->txvSuperheat ==
                    std::optional<double>(6),
            "accepted channel result carries Kandlikar and the owning 6 K TXV context");

      s.plate.channels.correlation = BoilingCorrelation::GungorWinterton;
      for (PartNode& node : s.nodes) {
        if (node.id == "demo1-txv") std::get<TxvData>(node.data).superheat = 9;
      }
      s.markPlateInputChanged();
      check(s.plate.resultPresentationProvenance->channelsCorrelation ==
                std::optional<BoilingCorrelation>(BoilingCorrelation::Kandlikar) &&
                s.plate.resultPresentationProvenance->channelCycleContext->txvSuperheat ==
                    std::optional<double>(6),
            "later correlation/TXV edits preserve the accepted channel provenance");
    }
  }
  // A stale plate generation cannot publish progress/result or clean up a newer owner.
  {
    AppState s;
    auto mesh = std::make_shared<TriangleMesh>();
    mesh->positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    s.setPlateMesh(mesh, std::string("plate.stl"));
    s.engineReady({});
    const auto oldRun = s.beginRunPlate();
    check(oldRun.has_value(), "stale-progress fixture admits the old plate generation");
    if (oldRun) {
      const EngineJobToken newerToken{EngineJobKind::Plate, oldRun->token.generation + 1};
      const EngineCoordinator newerOwner{EngineAvailability::Ready,
                                           newerToken.generation + 1, newerToken};
      auto newerResult = std::make_shared<PlateSimResult>();
      newerResult->ok = true;
      newerResult->Tmax = 999;
      s.engineCoordinator = newerOwner;
      s.plate.running = true;
      s.plate.progress = PlateProgress{0.75, "new owner"};
      s.plate.result = newerResult;

      s.setPlateProgress(oldRun->token, 0.9, "stale progress");
      check(s.plate.progress.has_value() &&
                s.plate.progress->pct == std::optional<double>(0.75) &&
                s.plate.progress->note == "new owner",
            "stale plate progress cannot overwrite the newer owner");

      auto staleResult = std::make_shared<PlateSimResult>();
      staleResult->ok = true;
      check(!s.finishRunPlate(oldRun->token, staleResult),
            "stale plate completion reports that it was rejected");
      check(s.engineCoordinator.availability == newerOwner.availability &&
                s.engineCoordinator.nextGeneration == newerOwner.nextGeneration &&
                ownsEngineJob(s.engineCoordinator, newerToken) && s.plate.running &&
                s.plate.result == newerResult && s.plate.progress.has_value() &&
                s.plate.progress->note == "new owner",
            "stale plate completion cannot publish or clean up the newer owner");

      s.setPlateProgress(newerToken, 0.8, "owned progress");
      check(s.plate.progress.has_value() &&
                s.plate.progress->pct == std::optional<double>(0.8) &&
                s.plate.progress->note == "owned progress",
            "the current plate generation can publish progress");
    }
  }
  // A committed plate-input edit revokes publication but not cleanup for the owning run.
  {
    AppState s;
    auto mesh = std::make_shared<TriangleMesh>();
    mesh->positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    s.setPlateMesh(mesh, std::string("plate.stl"));
    auto previous = std::make_shared<PlateSimResult>();
    previous->ok = true;
    previous->Tmax = 280;
    s.plate.result = previous;
    const PlateResultPresentationProvenance previousProvenance =
        solvedProvenance("previous solve");
    s.plate.resultPresentationProvenance = previousProvenance;
    s.engineReady({});
    const auto run = s.beginRunPlate();
    check(run.has_value(), "input-revision plate fixture admits a run");
    if (run) {
      s.plate.hCoolant = 7000;
      s.markPlateInputChanged();
      s.setPlateProgress(run->token, 0.5, "obsolete progress");
      check(s.plate.progress.has_value() && s.plate.progress->note == "starting",
            "an input-stale plate callback cannot publish progress");
      auto obsolete = std::make_shared<PlateSimResult>();
      obsolete->ok = true;
      obsolete->Tmax = 999;
      check(!s.finishRunPlate(run->token, obsolete),
            "an input-stale plate completion reports no publication");
      check(s.plate.result == previous && !s.plate.running && !s.plate.progress.has_value(),
            "input-stale plate completion preserves the old result and cleans up atomically");
      check(s.plate.resultPresentationProvenance.has_value() &&
                s.plate.resultPresentationProvenance->loadSources[0].label ==
                    std::optional<std::string>("previous solve") &&
                s.plate.resultPresentationProvenance->channelsCorrelation ==
                    previousProvenance.channelsCorrelation &&
                s.plate.resultPresentationProvenance->channelCycleContext.has_value() &&
                s.plate.resultPresentationProvenance->channelCycleContext->loopId ==
                    "previous-loop",
            "input-stale plate completion preserves the old result provenance");
      check(!s.engineCoordinator.active.has_value(),
            "input-stale plate completion releases its own claim");
    }
  }
  // failRunPlate → error-shaped result with NaNs, running/progress cleared.
  {
    AppState s;
    auto mesh = std::make_shared<TriangleMesh>();
    mesh->positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    s.setPlateMesh(mesh, std::string("plate.stl"));
    s.plate.load.sources[0].label = "failed solve source";
    PortSphere inlet;
    inlet.center = {0, 0, 0};
    inlet.radius = 0.01;
    PortSphere outlet;
    outlet.center = {0.03, 0, 0};
    outlet.radius = 0.01;
    s.plate.channels.enabled = true;
    s.plate.channels.source = ChannelsSource::Manual;
    s.plate.channels.refrigerantManual = std::string("R290");
    s.plate.channels.inlet = PortRegion{inlet};
    s.plate.channels.outlet = PortRegion{outlet};
    s.engineReady({});
    const auto run = s.beginRunPlate();
    check(run.has_value() && run->input.channels.has_value(),
          "failRunPlate fixture admits a real default-correlation channels request");
    if (!run) return;
    s.failRunPlate(run->token, "mesh exploded");
    check(s.plate.result && !s.plate.result->ok &&
              s.plate.result->error == std::optional<std::string>("mesh exploded"),
          "failRunPlate produced an error-shaped result");
    check(std::isnan(s.plate.result->Tmax) && std::isnan(s.plate.result->Rjc) &&
              std::isnan(s.plate.result->residual),
          "failRunPlate wrote NaNs where the TS writes NaN");
    check(s.plate.result->totalPower == 0 && s.plate.result->wettedArea == 0,
          "failRunPlate zeros totalPower/wettedArea");
    check(s.plate.resultPresentationProvenance.has_value() &&
              s.plate.resultPresentationProvenance->loadSources[0].label ==
                  std::optional<std::string>("failed solve source") &&
              s.plate.resultPresentationProvenance->channelsCorrelation ==
                  std::optional<BoilingCorrelation>(BoilingCorrelation::GungorWinterton) &&
              !s.plate.resultPresentationProvenance->channelCycleContext.has_value(),
          "failRunPlate pairs the error result with its default-correlation presentation inputs");
    check(!s.plate.running && !s.plate.progress.has_value(),
          "failRunPlate clears running + progress");
  }
}

// ---- loadDesign per fixture + round-trip ----------------------------------------------------
struct FixtureExpect {
  std::string name;
  size_t nodes;
  size_t edges;
  bool hasAmbient;      // file carried an ambient block
  double ambientT;      // expected resulting ambient.T (default 298.15 kept when absent)
  double ambientRH;
  bool v4;              // historical name: true for current v5 fixtures (byte gate applies)
};

void loadDesignFixtures(const fs::path& designsDir) {
  const std::vector<FixtureExpect> fixtures = {
      {"demo1-r290-chiller.json", 4, 4, true, 298.15, 0.45, true},
      {"demo2-cascade.json", 7, 8, true, 298.15, 0.45, true},
      {"segmented-suction-v4.json", 4, 4, true, 298.15, 0.45, true},
      {"minimal-v1.json", 4, 4, false, 298.15, 0.45, false},
  };

  for (const auto& fx : fixtures) {
    const fs::path path = designsDir / fx.name;
    check(fs::exists(path), "fixture present: " + fx.name, path.string());
    if (!fs::exists(path)) continue;
    const std::string text = readFile(path);

    AppState s;
    // Set a distinctive ambient so the "keep current" rule is observable on minimal-v1.
    s.ambient.T = 298.15;
    s.ambient.relHumidity = 0.45;
    auto r = s.loadDesign(text);
    check(r.ok, "loadDesign ok: " + fx.name, r.error);
    if (!r.ok) continue;

    check(s.nodes.size() == fx.nodes,
          "loadDesign node count: " + fx.name + " = " + std::to_string(s.nodes.size()));
    check(s.edges.size() == fx.edges,
          "loadDesign edge count: " + fx.name + " = " + std::to_string(s.edges.size()));
    check(std::fabs(s.ambient.T - fx.ambientT) < 1e-9,
          "loadDesign ambient T: " + fx.name);
    check(std::fabs(s.ambient.relHumidity - fx.ambientRH) < 1e-9,
          "loadDesign ambient RH: " + fx.name);
    // Resets.
    check(!s.cycleResult && !s.cycleStale && s.compileErrors.empty() &&
              !s.selectedNodeId.has_value(),
          "loadDesign resets result/stale/compileErrors/selection: " + fx.name);

    // Round-trip gate: serializeDesign of the freshly-loaded, UNEDITED store must equal the
    // opened document's canonical save() form byte-for-byte (patch-in-place is a true no-op —
    // node/edge/ambient/plate tokens, "Infinity", segments all survive). We compare against
    // DesignFile::save() rather than the raw fixture text because save() canonicalizes number
    // formatting (0.000016 → 1.6e-05) and drops the trailing newline; the design-file model
    // itself is only byte-idempotent under save()→open()→save(), never against the TS-emitted
    // source text (design_roundtrip_test uses the same save()-based gate).
    const std::string serialized = s.serializeDesign();
    if (fx.v4) {
      DesignFile canonDf;
      auto cr = canonDf.open(text);
      check(cr.ok, "round-trip: fixture re-opens for canonical save: " + fx.name, cr.error);
      const std::string canon = cr.ok ? canonDf.save() : std::string{};
      check(serialized == canon,
            "round-trip: serializeDesign byte-equals DesignFile::save() (v5): " + fx.name,
            serialized == canon
                ? ""
                : ("first diff at byte " +
                   std::to_string(std::distance(
                       serialized.begin(),
                       std::mismatch(serialized.begin(), serialized.end(), canon.begin(),
                                     canon.begin() + std::min(serialized.size(), canon.size()))
                           .first))));
    } else {
      // minimal-v1: no ambient/workshop/plate sections in the file; serializeDesign ENRICHES the
      // document with them (mirrors the web serializeDesign, which always emits ambient/workshop/
      // plate). It must re-open cleanly and be idempotent under a second serialize.
      AppState s2;
      auto r2 = s2.loadDesign(serialized);
      check(r2.ok, "round-trip: v1 re-serialization re-opens: " + fx.name, r2.error);
      if (r2.ok) {
        check(s2.serializeDesign() == serialized,
              "round-trip: v1 serialize is idempotent after enrichment: " + fx.name);
        check(s2.nodes.size() == fx.nodes && s2.edges.size() == fx.edges,
              "round-trip: v1 re-open preserves node/edge counts: " + fx.name);
      }
    }
  }
}

// ---- ambient plausibility rule --------------------------------------------------------------
void ambientPlausibility() {
  // Implausible T (1000) + RH (5) → keep the current setting.
  {
    const std::string src =
        R"({"version":4,"app":"cryo-studio","nodes":[],"edges":[],)"
        R"("ambient":{"T":1000,"relHumidity":5}})";
    AppState s;
    s.ambient.T = 297.0;
    s.ambient.relHumidity = 0.5;
    auto r = s.loadDesign(src);
    check(r.ok, "implausible-ambient fixture loads", r.error);
    check(s.ambient.T == 297.0, "implausible T rejected, current kept");
    check(s.ambient.relHumidity == 0.5, "implausible RH rejected, current kept");
  }
  // Plausible values adopted.
  {
    const std::string src =
        R"({"version":4,"app":"cryo-studio","nodes":[],"edges":[],)"
        R"("ambient":{"T":305,"relHumidity":0.6}})";
    AppState s;
    auto r = s.loadDesign(src);
    check(r.ok, "plausible-ambient fixture loads", r.error);
    check(s.ambient.T == 305.0 && s.ambient.relHumidity == 0.6,
          "plausible ambient adopted");
  }
  // Boundary: T must be strictly inside (200,350); T=200 rejected, T=350 rejected.
  {
    const std::string src =
        R"({"version":4,"app":"cryo-studio","nodes":[],"edges":[],"ambient":{"T":200}})";
    AppState s;
    s.ambient.T = 298.15;
    s.loadDesign(src);
    check(s.ambient.T == 298.15, "T=200 (boundary) rejected");
  }
}

// ---- loadDesign rejects a non-design file ---------------------------------------------------
void loadDesignRejects() {
  AppState s;
  auto r = s.loadDesign(R"({"app":"something-else","nodes":[],"edges":[]})");
  check(!r.ok, "loadDesign rejects a non-cryo file");
  check(!r.error.empty(), "loadDesign reports an error string");
  // A malformed JSON is rejected too.
  auto r2 = s.loadDesign("{not json");
  check(!r2.ok, "loadDesign rejects malformed JSON");
}

// ---- serialize a NEW (addPart) design → loadDesign accepts its own output ------------------
void serializeNewDesignRoundTrips() {
  AppState s;
  // Build a minimal valid ring via addPart + onConnect.
  std::string comp = s.addPart(PartKind::Compressor, Vec2{0, 0});
  std::string cond = s.addPart(PartKind::Condenser, Vec2{100, 0});
  std::string txv = s.addPart(PartKind::Txv, Vec2{100, 100});
  std::string plate = s.addPart(PartKind::Coldplate, Vec2{0, 100});
  s.onConnect(Connection{comp, cond, std::string("out"), std::string("in")});
  s.onConnect(Connection{cond, txv, std::string("out"), std::string("in")});
  s.onConnect(Connection{txv, plate, std::string("out"), std::string("in")});
  s.onConnect(Connection{plate, comp, std::string("out"), std::string("in")});

  const std::string json = s.serializeDesign();
  // Parse to confirm shape + key presence.
  auto parsed = nlohmann::json::parse(json);
  check(parsed["version"] == 5, "new-design serialize stamps v5");
  check(parsed["app"] == "cryo-studio", "new-design app tag");
  check(parsed["nodes"].size() == 4, "new-design has 4 nodes");
  check(parsed["edges"].size() == 4, "new-design has 4 edges");
  check(parsed.contains("ambient") && parsed.contains("workshop") && parsed.contains("plate"),
        "new-design carries ambient/workshop/plate sections");

  // loadDesign accepts its own output; the graph round-trips.
  AppState s2;
  auto r = s2.loadDesign(json);
  check(r.ok, "loadDesign accepts a serialized new design", r.error);
  check(s2.nodes.size() == 4 && s2.edges.size() == 4,
        "serialized new design re-loads with the same graph");
  // Serialize is idempotent on the re-loaded store.
  check(s2.serializeDesign() == json, "new-design serialize is idempotent");

  // The added coldplate carries defaultPartData.
  auto it = std::find_if(s2.nodes.begin(), s2.nodes.end(),
                         [&](const PartNode& n) { return n.id == plate; });
  check(it != s2.nodes.end() && kindOf(it->data) == PartKind::Coldplate,
        "serialized coldplate reifies");
}


// v5 (E4/P1): floodLevel + meshImport + wettedMode floodedPool round-trip. The wettedMode
// byte pin is the toString-trap gate: the pre-E4 2-way ternary silently serialized any third
// enum value as "allExceptBase" — this check fails against that implementation.
void v5SchemaRoundTrips() {
  AppState s;
  s.plate.wettedMode = WettedMode::FloodedPool;
  s.plate.floodLevel = 0.65;
  s.plate.meshImport.loadFace = LoadFace::NegY;
  s.plate.meshImport.center = true;
  s.plate.meshImport.hiddenBodies = {1, 2};

  const std::string json = s.serializeDesign();
  check(json.find("\"wettedMode\": \"floodedPool\"") != std::string::npos,
        "v5: wettedMode serializes as floodedPool (toString switch, not the ternary)", json);
  check(json.find("\"floodLevel\": 0.65") != std::string::npos, "v5: floodLevel serialized");
  check(json.find("\"loadFace\": \"-y\"") != std::string::npos, "v5: meshImport.loadFace serialized");

  AppState re;
  AppState::LoadResult lr = re.loadDesign(json);
  check(lr.ok, "v5: reloads", lr.error);
  check(re.plate.wettedMode == WettedMode::FloodedPool, "v5: wettedMode round-trips");
  check(re.plate.floodLevel == 0.65, "v5: floodLevel round-trips");
  check(re.plate.meshImport.loadFace == LoadFace::NegY && re.plate.meshImport.center &&
            re.plate.meshImport.hiddenBodies == std::vector<int>({1, 2}),
        "v5: meshImport round-trips");
  check(re.serializeDesign() == json, "v5: serialize is byte-idempotent through a reload");

  // Hostile meshImport sanitizes field-by-field to identity defaults (mirror of the web
  // sanitizeMeshImport vitest case).
  nlohmann::json doc = nlohmann::json::parse(json);
  doc["plate"]["meshImport"] = {{"loadFace", "diagonal"},
                                {"center", "yes"},
                                {"hiddenBodies", {0, -1, 2.5, "x", 3}}};
  AppState hostile;
  AppState::LoadResult hr = hostile.loadDesign(doc.dump());
  check(hr.ok, "v5: hostile meshImport still loads", hr.error);
  check(hostile.plate.meshImport.loadFace == LoadFace::NegZ && !hostile.plate.meshImport.center &&
            hostile.plate.meshImport.hiddenBodies == std::vector<int>({0, 3}),
        "v5: hostile meshImport sanitized to defaults / filtered ints");

  // v5 amendment (E4/P2): floodVaporH. Canonical-absent at 0 — the default-0 serialize above
  // must NOT have emitted the key (pre-P2 v5 fixtures stay byte-identical).
  check(json.find("floodVaporH") == std::string::npos,
        "v5.1: floodVaporH absent from a default (0) save — canonical-absent", json);

  // Present (> 0): emitted immediately after floodLevel, round-trips, byte-idempotent.
  AppState sv;
  sv.plate.wettedMode = WettedMode::FloodedPool;
  sv.plate.floodLevel = 0.65;
  sv.plate.floodVaporH = 40.0;
  const std::string jv = sv.serializeDesign();
  const std::size_t posLevel = jv.find("\"floodLevel\"");
  const std::size_t posVapor = jv.find("\"floodVaporH\": 40.0");
  const std::size_t posVoxel = jv.find("\"voxelSize\"");
  check(posVapor != std::string::npos, "v5.1: floodVaporH > 0 serialized", jv);
  check(posLevel < posVapor && posVapor < posVoxel,
        "v5.1: floodVaporH sits between floodLevel and voxelSize (pinned key order)");
  AppState rv;
  AppState::LoadResult lrv = rv.loadDesign(jv);
  check(lrv.ok, "v5.1: floodVaporH file reloads", lrv.error);
  check(rv.plate.floodVaporH == 40.0, "v5.1: floodVaporH round-trips");
  check(rv.serializeDesign() == jv, "v5.1: floodVaporH serialize is byte-idempotent");

  // Absent means 0 (NOT keep-session): loading a no-key file into a session with a non-zero
  // value must reset it — otherwise open→save would silently rewrite an adiabatic design.
  AppState rz;
  rz.plate.floodVaporH = 75.0;
  AppState::LoadResult lrz = rz.loadDesign(json);
  check(lrz.ok, "v5.1: no-key file reloads", lrz.error);
  check(rz.plate.floodVaporH == 0.0, "v5.1: absent floodVaporH adopts as 0 (canonical-absent)");
  check(rz.serializeDesign() == json, "v5.1: no-key save is byte-idempotent through a reload");

  // Malformed / negative values adopt as 0 (parse-side gate mirrors the web loader).
  nlohmann::json bad = nlohmann::json::parse(jv);
  bad["plate"]["floodVaporH"] = "warm";
  AppState rb;
  rb.plate.floodVaporH = 75.0;
  check(rb.loadDesign(bad.dump()).ok && rb.plate.floodVaporH == 0.0,
        "v5.1: malformed floodVaporH adopts as 0");
  bad["plate"]["floodVaporH"] = -12.0;
  AppState rn;
  rn.plate.floodVaporH = 75.0;
  check(rn.loadDesign(bad.dump()).ok && rn.plate.floodVaporH == 0.0,
        "v5.1: negative floodVaporH adopts as 0");
}

// E7δ: bath UI keys on the channels section (runtime-only BathSpec re-derived from them). Default
// bath config is canonical-absent (the whole block omitted — keeps pre-δ v5 fixtures byte-
// identical); a non-default (runnable) bath serializes all 7 keys, round-trips byte-idempotently,
// and reassembles the runtime BathSpec via effectiveBathSpec().
void bathUiKeysRoundTrip() {
  // Default bath ⇒ the block is absent from a save (canonical-absent, the floodVaporH pattern).
  AppState def;
  const std::string defJson = def.serializeDesign();
  check(defJson.find("bathFamily") == std::string::npos &&
            defJson.find("bathSeal") == std::string::npos,
        "E7δ: default bath config emits no bath keys (canonical-absent)", defJson);

  // A runnable dry-ice pot: wettedMode bath + non-default bath config incl. a seal.
  AppState s;
  s.plate.wettedMode = WettedMode::Bath;
  s.plate.channels.bathFamily = BathFamily::NaturalConvection;
  s.plate.channels.bathFluid = "IPA";
  s.plate.channels.bathTemp = 210.0;
  s.plate.channels.bathPouredBasis = "mass";
  s.plate.channels.bathPouredValue = 0.006;
  s.plate.channels.bathSeal = PortRegion{PortBox{{0.006, 0.006, 0.0225}, {0.034, 0.034, 0.05}}};

  const std::string json = s.serializeDesign();
  check(json.find("\"wettedMode\": \"bath\"") != std::string::npos, "E7δ: wettedMode bath", json);
  check(json.find("\"bathFamily\": \"naturalConvection\"") != std::string::npos,
        "E7δ: bathFamily serialized", json);
  check(json.find("\"bathPouredBasis\": \"mass\"") != std::string::npos,
        "E7δ: bathPouredBasis serialized", json);
  check(json.find("\"bathSeal\"") != std::string::npos, "E7δ: bathSeal serialized", json);

  AppState re;
  AppState::LoadResult lr = re.loadDesign(json);
  check(lr.ok, "E7δ: bath design reloads", lr.error);
  check(re.plate.wettedMode == WettedMode::Bath, "E7δ: wettedMode round-trips");
  check(re.plate.channels.bathFamily == BathFamily::NaturalConvection &&
            re.plate.channels.bathFluid == "IPA" && re.plate.channels.bathTemp == 210.0 &&
            re.plate.channels.bathPouredBasis == "mass" &&
            re.plate.channels.bathPouredValue == 0.006 && re.plate.channels.bathSeal.has_value(),
        "E7δ: every bath UI key round-trips");
  check(re.serializeDesign() == json, "E7δ: bath serialize is byte-idempotent through a reload");

  // effectiveBathSpec reassembles the runtime BathSpec (naturalConvection ⇒ bathTemp, volume/mass
  // discriminant honored; no seal ⇒ nullopt so the engine emits BATH_SOURCE_MISSING).
  auto spec = re.effectiveBathSpec();
  check(spec.has_value(), "E7δ: effectiveBathSpec resolves a runnable bath");
  if (spec.has_value()) {
    check(spec->family == BathFamily::NaturalConvection && spec->fluid == "IPA" &&
              spec->bathTemp.has_value() && *spec->bathTemp == 210.0 && !spec->pressure.has_value(),
          "E7δ: naturalConvection spec carries bathTemp, not pressure");
    check(spec->poured.massKg.has_value() && *spec->poured.massKg == 0.006 &&
              !spec->poured.volumeM3.has_value(),
          "E7δ: mass poured basis honored");
  }
  re.plate.channels.bathSeal.reset();
  check(!re.effectiveBathSpec().has_value(), "E7δ: no seal ⇒ effectiveBathSpec nullopt");
}

// persist F3 + ui#2: the bath vapor-loop discriminant. F3 — the loop key is strictly default⇒absent
// (Open = default = absent), so re-saving a pre-δ-final non-default-bath OPEN design does NOT insert
// bathLoop:"open" (byte-identical to the ε base); a CLOSED loop persists. ui#2 — a naturalConvection
// bath has no vapor loop to close, so a persisted Closed there coerces to Open on load (sanitizer)
// and never derives a closed spec (effectiveBathSpec) — the design loads runnable.
// E7ζ (integration Part 3): the supercritical phase rides the same emit-gated phase key as
// singlePhase — persists as "supercritical", round-trips, and an unknown persisted phase coerces
// to TwoPhase (the 3-way whitelist). Mirror of the web designFile.test.ts sc cases.
void supercriticalPhaseRoundTrips() {
  AppState src;
  src.plate.channels.enabled = true;
  src.plate.channels.phase = ChannelPhase::Supercritical;
  src.plate.channels.inletTemperature = 305.0;
  const std::string json = src.serializeDesign();
  check(json.find("\"phase\": \"supercritical\"") != std::string::npos,
        "sc: a supercritical phase persists phase:\"supercritical\"", json);
  check(json.find("\"inletTemperature\"") != std::string::npos,
        "sc: the phase pair carries inletTemperature", json);

  AppState re;
  check(re.loadDesign(json).ok, "sc: a supercritical design reloads");
  check(re.plate.channels.phase == ChannelPhase::Supercritical &&
            re.plate.channels.inletTemperature == 305.0,
        "sc: phase + inletTemperature round-trip");

  // Unknown persisted phase ⇒ TwoPhase (the whitelist; mirrors the web sanitizer).
  std::string doctored = json;
  const std::string needle = "\"supercritical\"";
  doctored.replace(doctored.find(needle), needle.size(), "\"plasma\"");
  AppState re2;
  check(re2.loadDesign(doctored).ok, "sc: an unknown-phase design still reloads");
  check(re2.plate.channels.phase == ChannelPhase::TwoPhase,
        "sc: an unknown persisted phase coerces to twoPhase");
}

void bathLoopEmitAndCoercion() {
  const PortRegion seal{PortBox{{0.006, 0.006, 0.0225}, {0.034, 0.034, 0.05}}};

  // F3: an OPEN non-default (Novec649) nucleatePool bath omits the bathLoop key entirely.
  {
    AppState s;
    s.plate.wettedMode = WettedMode::Bath;
    s.plate.channels.bathFamily = BathFamily::NucleatePool;
    s.plate.channels.bathFluid = "Novec649";  // non-default ⇒ the bath block is emitted
    s.plate.channels.bathLoop = BathLoop::Open;  // the default ⇒ canonical-absent
    s.plate.channels.bathSeal = seal;
    const std::string json = s.serializeDesign();
    check(json.find("bathFluid") != std::string::npos, "F3: non-default bath block IS emitted", json);
    check(json.find("bathLoop") == std::string::npos,
          "F3: an open loop inserts NO bathLoop key (pre-δ-final byte-identical)", json);
  }

  // F3: a CLOSED nucleatePool bath persists bathLoop:"closed".
  {
    AppState s;
    s.plate.wettedMode = WettedMode::Bath;
    s.plate.channels.bathFamily = BathFamily::NucleatePool;
    s.plate.channels.bathFluid = "Water";
    s.plate.channels.bathLoop = BathLoop::Closed;
    s.plate.channels.bathSeal = seal;
    const std::string json = s.serializeDesign();
    check(json.find("\"bathLoop\": \"closed\"") != std::string::npos,
          "F3: a closed loop persists bathLoop:\"closed\"", json);
    // Round-trips as Closed for a nucleatePool bath.
    AppState re;
    check(re.loadDesign(json).ok, "F3: closed nucleatePool design reloads");
    check(re.plate.channels.bathLoop == BathLoop::Closed, "F3: nucleatePool closed loop round-trips");
    const auto spec = re.effectiveBathSpec();
    check(spec.has_value() && spec->loop.has_value() && *spec->loop == BathLoop::Closed,
          "F3: nucleatePool closed loop derives a closed spec");
  }

  // ui#2: a naturalConvection bath with a persisted Closed loop coerces to Open on load and never
  // derives a closed spec (the design loads runnable; the engine refusal is the backstop only).
  {
    AppState src;
    src.plate.wettedMode = WettedMode::Bath;
    src.plate.channels.bathFamily = BathFamily::NaturalConvection;
    src.plate.channels.bathFluid = "IPA";
    src.plate.channels.bathLoop = BathLoop::Closed;  // invalid pairing persisted in the file
    src.plate.channels.bathSeal = seal;
    const std::string json = src.serializeDesign();
    check(json.find("\"bathLoop\": \"closed\"") != std::string::npos,
          "ui#2: the source file carries the (invalid) closed loop", json);
    AppState re;
    check(re.loadDesign(json).ok, "ui#2: naturalConvection+closed design reloads");
    check(re.plate.channels.bathLoop == BathLoop::Open,
          "ui#2: sanitizer coerces naturalConvection closed loop → open on load");
    const auto spec = re.effectiveBathSpec();
    check(spec.has_value() && !spec->loop.has_value(),
          "ui#2: effectiveBathSpec derives no closed loop for a naturalConvection bath");
  }
}

// E4/P3 M2: commanded compressor charge — canonical-absent node key. Valid (> 0) values
// adopt + round-trip byte-idempotently; junk/0/negative stay unadopted and the patch ERASES
// the doc key on save (web sanitizeNode-drops-on-open parity); a native clear erases too.
void commandedChargeRoundTrips() {
  const auto designJson = [](const char* chargeField) {
    return std::string(R"json({"version": 5, "app": "cryo-studio", "nodes": [{
      "id": "compressor-1", "position": {"x": 0, "y": 0},
      "data": {"kind": "compressor", "refrigerant": "R290", "displacement": 1e-05,
        "speed": 50, "etaVolumetric": 0.9, "etaVolSlope": 0, "etaIsentropic": 0.7,
        "heatLossFraction": 0)json") +
           chargeField + R"json(}}], "edges": []})json";
  };
  {
    AppState s;
    AppState::LoadResult lr = s.loadDesign(designJson(R"(, "refrigerantCharge": 250)"));
    check(lr.ok, "charge: design with charge loads", lr.error);
    const auto& d = std::get<CompressorData>(s.nodes[0].data);
    check(d.refrigerantCharge.has_value() && *d.refrigerantCharge == 250.0,
          "charge: 250 g adopted onto the node");
    const std::string saved = s.serializeDesign();
    check(saved.find("\"refrigerantCharge\": 250") != std::string::npos,
          "charge: serialized back", saved);
    AppState re;
    check(re.loadDesign(saved).ok && re.serializeDesign() == saved,
          "charge: serialize is byte-idempotent through a reload");
  }
  {
    AppState s;
    check(s.loadDesign(designJson(R"(, "refrigerantCharge": "heavy")")).ok,
          "charge: junk value still loads");
    check(!std::get<CompressorData>(s.nodes[0].data).refrigerantCharge.has_value(),
          "charge: junk not adopted");
    check(s.serializeDesign().find("refrigerantCharge") == std::string::npos,
          "charge: junk key erased on save (web drop-on-open parity)");
    AppState z;
    check(z.loadDesign(designJson(R"(, "refrigerantCharge": -50)")).ok &&
              !std::get<CompressorData>(z.nodes[0].data).refrigerantCharge.has_value(),
          "charge: negative not adopted");
  }
  {
    AppState s;
    check(s.loadDesign(designJson(R"(, "refrigerantCharge": 250)")).ok, "charge: reload");
    std::get<CompressorData>(s.nodes[0].data).refrigerantCharge = std::nullopt;  // native clear
    check(s.serializeDesign().find("refrigerantCharge") == std::string::npos,
          "charge: native clear erases the doc key");
  }
  {
    AppState s;
    check(s.loadDesign(designJson("")).ok, "charge: absent key loads");
    check(!std::get<CompressorData>(s.nodes[0].data).refrigerantCharge.has_value(),
          "charge: absent stays absent");
    check(s.serializeDesign().find("refrigerantCharge") == std::string::npos,
          "charge: absent key not invented on save");
  }
}

// ---- E4/P1.3: mesh-import derivation (importPlateMesh / setMeshImport) ---------------------
// Transliterates the P1.2 store test list (src/store/appStore.test.ts contract, see
// P1.2-web-ui.md) against a hand-rolled two-body fixture: body 0 = box [0,1]x[0,2]x[0,3] (12
// tri, distinct extents per axis so a rotation's effect on the bbox is unambiguous), body 1 =
// box [100,101]^3 (12 tri), well separated so no vertex welds across bodies. Concatenated with
// body 0 first, so component 0 == body 0 / component 1 == body 1 (smallest-triangle-index
// order) for every case below.
void meshImportDerivation() {
  auto twoBodyMesh = []() { return concatTwo(testBox(0, 0, 0, 1, 2, 3), testBox(100, 100, 100, 101, 101, 101)); };

  // 1. Fresh import: resets meshImport to identity defaults, splits into 2 bodies, merged
  //    triangle count = sum, bounds span both.
  {
    AppState s;
    auto raw = std::make_shared<TriangleMesh>(twoBodyMesh());
    s.importPlateMesh(raw, "part.stl");
    check(s.plate.bodies.size() == 2, "importPlateMesh: splits into 2 bodies",
          std::to_string(s.plate.bodies.size()));
    check(s.plate.meshImport.loadFace == LoadFace::NegZ && !s.plate.meshImport.center &&
              s.plate.meshImport.hiddenBodies.empty(),
          "importPlateMesh: fresh name resets meshImport to identity defaults");
    check(s.plate.meshTriangles == 24, "importPlateMesh: merged triangle count = sum of both bodies",
          std::to_string(s.plate.meshTriangles));
    check(s.plate.meshName == std::optional<std::string>("part.stl"), "importPlateMesh: meshName set");
    if (check(s.plate.meshBounds.has_value(), "importPlateMesh: bounds computed"); s.plate.meshBounds) {
      const auto& [mn, mx] = *s.plate.meshBounds;
      check(mn[0] == 0 && mn[1] == 0 && mn[2] == 0 && mx[0] == 101 && mx[1] == 101 && mx[2] == 101,
            "importPlateMesh: merged bbox spans both bodies");
    }
  }

  // 2. setMeshImport(hiddenBodies=[1]): merged shrinks to body 0's bounds; bodies stays length
  //    2 (hidden included); hiddenBodies preserved.
  {
    AppState s;
    auto raw = std::make_shared<TriangleMesh>(twoBodyMesh());
    s.importPlateMesh(raw, "part.stl");
    MeshImportSettings next = s.plate.meshImport;
    next.hiddenBodies = {1};
    s.setMeshImport(next);
    check(s.plate.bodies.size() == 2, "setMeshImport(hide 1): bodies list still carries both");
    check(s.plate.meshTriangles == 12, "setMeshImport(hide 1): merged triangles = body 0 only",
          std::to_string(s.plate.meshTriangles));
    check(s.plate.meshImport.hiddenBodies == std::vector<int>({1}),
          "setMeshImport(hide 1): hiddenBodies preserved");
    if (check(s.plate.meshBounds.has_value(), "setMeshImport(hide 1): bounds computed");
        s.plate.meshBounds) {
      const auto& [mn, mx] = *s.plate.meshBounds;
      check(mn[0] == 0 && mn[1] == 0 && mn[2] == 0 && mx[0] == 1 && mx[1] == 2 && mx[2] == 3,
            "setMeshImport(hide 1): merged bbox = body 0's bbox");
    }
  }

  // 3. setMeshImport(loadFace='-y'): rotates (axis x, turns 1: (x,y,z)->(x,-z,y)); component
  //    indices are stable across the face change (exact-permutation rotation never changes
  //    welding), so hiddenBodies=[1] keeps hiding the SAME physical body (body 1).
  {
    AppState s;
    auto raw = std::make_shared<TriangleMesh>(twoBodyMesh());
    s.importPlateMesh(raw, "part.stl");
    MeshImportSettings next = s.plate.meshImport;
    next.hiddenBodies = {1};
    next.loadFace = LoadFace::NegY;
    s.setMeshImport(next);
    check(s.plate.meshTriangles == 12,
          "setMeshImport(loadFace -y): still only body 0 visible (index stable across rotation)");
    if (check(s.plate.meshBounds.has_value(), "setMeshImport(loadFace -y): bounds computed");
        s.plate.meshBounds) {
      const auto& [mn, mx] = *s.plate.meshBounds;
      // body 0 was x:[0,1] y:[0,2] z:[0,3] -> rotated x:[0,1] y:[-3,0] z:[0,2] (dims swap
      // unambiguously since the box's 3 axes have distinct extents).
      check(mn[0] == 0 && mn[1] == -3 && mn[2] == 0 && mx[0] == 1 && mx[1] == 0 && mx[2] == 2,
            "setMeshImport(loadFace -y): merged bbox reflects the rotation");
    }
  }

  // 4. setMeshImport(center=true): visible bbox x/y-centered at 0 with z-min 0; the hidden
  //    body (index 1) is translated by the SAME offset so a ghost stays registered.
  {
    AppState s;
    auto raw = std::make_shared<TriangleMesh>(twoBodyMesh());
    s.importPlateMesh(raw, "part.stl");
    MeshImportSettings next = s.plate.meshImport;
    next.hiddenBodies = {1};
    next.loadFace = LoadFace::NegY;
    next.center = true;
    s.setMeshImport(next);
    if (check(s.plate.meshBounds.has_value(), "setMeshImport(center): bounds computed");
        s.plate.meshBounds) {
      const auto& [mn, mx] = *s.plate.meshBounds;
      // pre-center rotated body-0 bbox x:[0,1] y:[-3,0] z:[0,2] -> offset (-0.5, 1.5, 0).
      check(mn[0] == -0.5 && mn[1] == -1.5 && mn[2] == 0 && mx[0] == 0.5 && mx[1] == 1.5 && mx[2] == 2,
            "setMeshImport(center): visible bbox x/y-centered at 0, z-min 0");
    }
    if (check(s.plate.bodies.size() == 2, "setMeshImport(center): still 2 bodies"); s.plate.bodies.size() == 2) {
      const TestBounds b1 = boundsOf(s.plate.bodies[1]);
      // body-1 pre-center rotated bbox x:[100,101] y:[-101,-100] z:[100,101] -> same offset.
      check(b1.min[0] == 99.5 && b1.min[1] == -99.5 && b1.min[2] == 100 && b1.max[0] == 100.5 &&
                b1.max[1] == -98.5 && b1.max[2] == 101,
            "setMeshImport(center): hidden body translated by the SAME offset (ghost registered)");
    }
  }

  // 5. All bodies hidden: merged mesh null, meshTriangles 0, meshBounds null; runPlate's
  //    existing no-mesh guard then covers the all-hidden case.
  {
    AppState s;
    auto raw = std::make_shared<TriangleMesh>(twoBodyMesh());
    s.importPlateMesh(raw, "part.stl");
    MeshImportSettings next = s.plate.meshImport;
    next.hiddenBodies = {0, 1};
    s.setMeshImport(next);
    check(s.plate.mesh == nullptr, "setMeshImport(hide all): mesh null");
    check(s.plate.meshTriangles == 0, "setMeshImport(hide all): meshTriangles 0");
    check(!s.plate.meshBounds.has_value(), "setMeshImport(hide all): meshBounds null");
    check(!s.beginRunPlate().has_value(),
          "setMeshImport(hide all): runPlate's no-mesh guard early-returns");
  }

  // 6. expectedMeshName flow: a loaded design's meshImport + meshName re-apply when the SAME
  //    STL name is re-imported (and the hint clears); a DIFFERENT name resets to defaults.
  {
    AppState seed;
    seed.plate.meshName = std::string("foo.stl");
    seed.plate.meshImport.loadFace = LoadFace::PosZ;
    seed.plate.meshImport.hiddenBodies = {1};
    const std::string json = seed.serializeDesign();

    AppState fresh;
    AppState::LoadResult lr = fresh.loadDesign(json);
    check(lr.ok, "meshImportDerivation: seed design loads", lr.error);
    check(fresh.plate.expectedMeshName == std::optional<std::string>("foo.stl"),
          "meshImportDerivation: loadDesign surfaces the meshName hint");
    check(fresh.plate.meshImport.loadFace == LoadFace::PosZ &&
              fresh.plate.meshImport.hiddenBodies == std::vector<int>({1}),
          "meshImportDerivation: loadDesign carries the saved meshImport");

    auto raw = std::make_shared<TriangleMesh>(twoBodyMesh());
    fresh.importPlateMesh(raw, "foo.stl");
    check(!fresh.plate.expectedMeshName.has_value(),
          "importPlateMesh: matching name clears the expectedMeshName hint");
    check(fresh.plate.meshImport.loadFace == LoadFace::PosZ &&
              fresh.plate.meshImport.hiddenBodies.empty() && fresh.hasUnresolvedGeometryBindings(),
          "importPlateMesh: legacy filename preserves orientation but requires visibility review");
    fresh.resolveGeometryBinding("");

    fresh.plate.result = std::make_shared<const PlateSimResult>();
    fresh.plate.resultPresentationProvenance = solvedProvenance("pre-import result");
    fresh.importPlateMesh(raw, "other.stl");
    check(fresh.plate.meshImport.loadFace == LoadFace::PosZ && !fresh.plate.meshImport.center &&
              fresh.plate.meshImport.hiddenBodies.empty(),
          "importPlateMesh: exact geometry keeps settings despite a filename change");
    check(!fresh.plate.result && !fresh.plate.resultPresentationProvenance.has_value(),
          "importPlateMesh: resets the prior result/provenance pair");
  }

  // 7. setPlateMesh (non-import geometry, e.g. the procedural sample plate) clears the import
  //    pipeline: rawImport/bodies null, meshImport back to identity defaults.
  {
    AppState s;
    auto raw = std::make_shared<TriangleMesh>(twoBodyMesh());
    s.importPlateMesh(raw, "part.stl");
    check(s.plate.bodies.size() == 2, "precondition: import pipeline populated");
    s.plate.result = std::make_shared<const PlateSimResult>();
    s.plate.resultPresentationProvenance = solvedProvenance("pre-replacement result");

    auto sample = std::make_shared<TriangleMesh>();
    sample->positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    s.setPlateMesh(sample, std::string("sample"));
    check(s.plate.rawImport == nullptr, "setPlateMesh: clears rawImport");
    check(s.plate.bodies.empty(), "setPlateMesh: clears bodies");
    check(s.plate.meshImport.loadFace == LoadFace::NegZ && !s.plate.meshImport.center &&
              s.plate.meshImport.hiddenBodies.empty(),
          "setPlateMesh: resets meshImport to identity defaults");
    check(!s.plate.result && !s.plate.resultPresentationProvenance.has_value(),
          "setPlateMesh: resets the prior result/provenance pair");
  }

  // 8. Out-of-range hiddenBodies entries (no matching component on a 2-body mesh) are ignored
  //    by the derivation (merged = both) but preserved verbatim in state.
  {
    AppState s;
    auto raw = std::make_shared<TriangleMesh>(twoBodyMesh());
    s.importPlateMesh(raw, "part.stl");
    MeshImportSettings next = s.plate.meshImport;
    next.hiddenBodies = {7};
    s.setMeshImport(next);
    check(s.plate.meshTriangles == 24, "setMeshImport(out-of-range hide): both bodies stay visible",
          std::to_string(s.plate.meshTriangles));
    check(s.plate.meshImport.hiddenBodies == std::vector<int>({7}),
          "setMeshImport(out-of-range hide): the index is preserved verbatim in state");
  }

  // 9. Re-derivation resets a prior result — the merged solve mesh changed, so a stale sim
  //    must not survive a visibility/face/center edit (web plateMeshState.ts parity).
  {
    AppState s;
    auto raw = std::make_shared<TriangleMesh>(twoBodyMesh());
    s.importPlateMesh(raw, "part.stl");
    s.plate.result = std::make_shared<const PlateSimResult>();
    s.plate.resultPresentationProvenance = solvedProvenance("pre-rederive result");
    MeshImportSettings next = s.plate.meshImport;
    next.hiddenBodies = {1};
    s.setMeshImport(next);
    check(s.plate.result == nullptr, "setMeshImport(re-derive): prior result reset");
    check(!s.plate.resultPresentationProvenance.has_value(),
          "setMeshImport(re-derive): prior result provenance reset");
  }

  // 9a. Without a live raw import, mesh-import settings affect only the next import and must
  //     preserve the still-valid result/provenance pair.
  {
    AppState s;
    auto sample = std::make_shared<TriangleMesh>();
    sample->positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    s.setPlateMesh(sample, std::string("sample"));
    auto result = std::make_shared<const PlateSimResult>();
    s.plate.result = result;
    s.plate.resultPresentationProvenance = solvedProvenance("preserved result");
    MeshImportSettings next = s.plate.meshImport;
    next.center = true;
    s.setMeshImport(next);
    check(s.plate.result == result && s.plate.resultPresentationProvenance.has_value() &&
              s.plate.resultPresentationProvenance->loadSources[0].label ==
                  std::optional<std::string>("preserved result"),
          "setMeshImport(no raw import): preserves the result/provenance pair");
  }

  // 10. loadDesign with a LIVE import re-derives with the adopted settings — the pipeline
  //     must never contradict the just-loaded meshImport (web loadDesign parity).
  {
    AppState seed;
    seed.plate.meshName = std::string("part.stl");
    seed.plate.meshImport.hiddenBodies = {1};
    const std::string json = seed.serializeDesign();

    AppState s;
    auto raw = std::make_shared<TriangleMesh>(twoBodyMesh());
    s.importPlateMesh(raw, "part.stl");
    check(s.plate.meshTriangles == 24, "loadDesign(live import) precondition: both visible");
    s.plate.result = std::make_shared<const PlateSimResult>();
    s.plate.resultPresentationProvenance = solvedProvenance("pre-load result");
    AppState::LoadResult lr = s.loadDesign(json);
    check(lr.ok, "loadDesign(live import): loads", lr.error);
    check(s.plate.meshImport.hiddenBodies.empty() && s.hasUnresolvedGeometryBindings(),
          "loadDesign(live import): legacy visibility indices require review");
    check(s.plate.meshTriangles == 24,
          "loadDesign(live import): unverified legacy indices do not hide a different component",
          std::to_string(s.plate.meshTriangles));
    check(s.plate.bodies.size() == 2, "loadDesign(live import): ghost bodies intact");
    check(!s.plate.expectedMeshName.has_value(),
          "loadDesign(live import): matching name leaves no re-import hint");
    check(!s.plate.result && !s.plate.resultPresentationProvenance.has_value(),
          "loadDesign(live import): resets the prior result/provenance pair");
  }

  // 10a. A file WITHOUT a meshImport key leaves the live derivation untouched (presence-based
  //      adoption: a v4 design must not churn or reset the session pipeline).
  {
    AppState s;
    auto raw = std::make_shared<TriangleMesh>(twoBodyMesh());
    s.importPlateMesh(raw, "part.stl");
    MeshImportSettings next = s.plate.meshImport;
    next.hiddenBodies = {1};
    s.setMeshImport(next);
    const std::string v4 =
        R"({"version":4,"app":"cryo-studio","nodes":[],"edges":[],"plate":{"meshName":"part.stl"}})";
    AppState::LoadResult lr = s.loadDesign(v4);
    check(lr.ok, "loadDesign(no meshImport key): loads", lr.error);
    check(s.plate.meshImport.hiddenBodies == std::vector<int>({1}),
          "loadDesign(no meshImport key): session settings kept");
    check(s.plate.meshTriangles == 12, "loadDesign(no meshImport key): derivation untouched");
  }

  // 11. Zero-offset derivation preserves -0.0f coordinates: the components are REUSED, never
  //     run through translateMesh (float(double(-0.0f) + 0.0) flushes to +0.0f) — the web
  //     skips the copy the same way. Bit-parity pin for the default center=false path.
  {
    AppState s;
    TriangleMesh raw = twoBodyMesh();
    raw.positions[2] = -0.0f;  // body 0, first vertex's z
    s.importPlateMesh(std::make_shared<TriangleMesh>(std::move(raw)), "part.stl");
    check(s.plate.bodies.size() == 2 && s.plate.bodies[0].positions.size() > 2 &&
              s.plate.bodies[0].positions[2] == 0.0f &&
              std::signbit(s.plate.bodies[0].positions[2]),
          "deriveImportedMesh(zero offset): -0.0f survives bit-exactly");
  }

  // 12. loadFaceRotation table, pinned SEMANTICALLY for all six faces: a marker vertex pushed
  //     along the face's outward normal lands at the mesh's z-minimum after the mapped
  //     rotation (through deriveImportedMesh — the app test target has no plate include path).
  {
    struct Case {
      LoadFace face;
      std::array<float, 3> outward;
    };
    const Case cases[] = {
        {LoadFace::NegZ, {0, 0, -5}}, {LoadFace::PosZ, {0, 0, 5}},
        {LoadFace::NegY, {0, -5, 0}}, {LoadFace::PosY, {0, 5, 0}},
        {LoadFace::NegX, {-5, 0, 0}}, {LoadFace::PosX, {5, 0, 0}},
    };
    for (const Case& c : cases) {
      TriangleMesh m;
      m.positions = {0.25f, 0.5f,         0.75f,        1.0f,         0.25f, 0.5f,
                     c.outward[0], c.outward[1], c.outward[2]};
      MeshImportSettings settings;
      settings.loadFace = c.face;
      const DerivedImport out = deriveImportedMesh(m, settings);
      float zmin = out.merged.positions[2];
      for (std::size_t k = 2; k < out.merged.positions.size(); k += 3) {
        zmin = std::min(zmin, out.merged.positions[k]);
      }
      check(out.merged.positions[8] == -5.0f && zmin == -5.0f,
            std::string("loadFaceRotation: ") + toString(c.face) + " marker lands at z-min");
    }
  }

  // 13. Float-token hiddenBodies integers ("[1.0]") are adopted — the web rule is VALUE
  //     integrality (Number.isInteger; all JSON numbers are doubles to JS), not token type.
  //     Rejecting the token would silently unhide the body the web hides.
  {
    AppState s;
    auto raw = std::make_shared<TriangleMesh>(twoBodyMesh());
    s.importPlateMesh(raw, "part.stl");
    const std::string legacyDoc =
        R"({"version":5,"app":"cryo-studio","nodes":[],"edges":[],"plate":{"meshName":"part.stl",)"
        R"("meshImport":{"loadFace":"-z","center":false,"hiddenBodies":[1.0]}}})";
    auto embeddedDoc = nlohmann::ordered_json::parse(s.serializeDesign());
    embeddedDoc["plate"]["meshImport"] = nlohmann::ordered_json::parse(legacyDoc)["plate"]["meshImport"];
    const std::string doc = embeddedDoc.dump();
    AppState::LoadResult lr = s.loadDesign(doc);
    check(lr.ok, "loadDesign(float-token hide): loads", lr.error);
    check(s.plate.meshImport.hiddenBodies == std::vector<int>({1}),
          "loadDesign(float-token hide): 1.0 adopted as integer 1");
    check(s.plate.meshTriangles == 12, "loadDesign(float-token hide): body 1 hidden");
  }
}

// ---- beginRunPlate flooded assembly (E4/P2) --------------------------------------------------
// Pins effectiveFloodedSpec directly and its threading through beginRunPlate: only wettedMode floodedPool
// carries a pool spec; manual source reuses the channels keys (refrigerantManual with the
// compressor fallback + inletPressureManual, requiring non-empty refrigerant && pressure > 0);
// fromCycle reads cycleResult loops[0] refrigerant + Pe. Unresolvable ⇒ flooded stays nullopt
// (the engine emits FLOODED_SOURCE_MISSING — floodedPool never falls back).
void beginRunPlateFloodedAssembly() {
  const auto withMesh = [](AppState& s) {
    auto mesh = std::make_shared<TriangleMesh>();
    mesh->positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    s.setPlateMesh(mesh, std::string("plate.stl"));
  };

  // E19 no-cap: the machine's per-run budget is runtime-only on AppState (nullopt by default, so
  // tests do not see the machine) and plateInput() carries it onto the run input.
  {
    AppState s;
    withMesh(s);
    check(!s.hostMemoryBudget.has_value(), "E19: AppState has no memory budget by default");
    auto none = s.plateInput();
    check(none && !none->hostMemoryBudgetBytes.has_value(), "E19: no budget gives an absent field");
    const std::string saved = s.serializeDesign();
    s.hostMemoryBudget = 42;
    auto in = s.plateInput();
    check(in && in->hostMemoryBudgetBytes == std::optional<std::uint64_t>(42),
          "E19: plateInput() copies hostMemoryBudget");
    check(s.serializeDesign() == saved, "E19: the budget is not saved in the design");
  }

  // E19 no-cap (S5): Run's stage A at the app boundary. A budget the grid's lower bound does not
  // fit refuses Run with the solve's own error and HOST_MEMORY_EXCEEDED text, and takes no claim;
  // with no budget the same plate is admitted.
  {
    AppState s;
    s.setPlateMesh(std::make_shared<TriangleMesh>(
                       cryo::plate::makeBoxMesh({0, 0, 0}, {0.01, 0.01, 0.01})),
                   std::string("box.stl"));
    s.engineReady({});
    s.hostMemoryBudget = 1;
    const WorkerStatus before = s.workerStatus();
    const std::optional<PlateSimInput> input = s.plateInput();
    const std::optional<PlateSimResult> engine =
        input ? cryo::plate::hostMemoryStageARefusal(*input) : std::nullopt;
    check(engine.has_value(), "E19: the engine's stage A refuses budget 1");
    check(!s.beginRunPlate().has_value() && !s.plate.running,
          "E19: budget 1: beginRunPlate returns nullopt and starts nothing");
    const auto& r = s.plate.result;
    check(r && !r->ok && r->error == std::optional<std::string>("Not enough memory for this run"),
          "E19: budget 1: the result carries 'Not enough memory for this run'");
    check(r && r->warnings.size() == 1 && r->warnings[0].code == "HOST_MEMORY_EXCEEDED" &&
              r->warnings[0].severity == WarningSeverity::Critical &&
              r->warnings[0].message.rfind("This run needs at least ", 0) == 0 &&
              r->warnings[0].message.find(" grid cells; this machine can give one run 0.0 GB. "
                                          "Use a coarser voxel size or Adaptive meshing.") !=
                  std::string::npos,
          "E19: budget 1: one HOST_MEMORY_EXCEEDED with the 'at least' text");
    check(r && engine && r->warnings.size() == 1 && engine->warnings.size() == 1 &&
              r->warnings[0].message == engine->warnings[0].message && r->error == engine->error,
          "E19: budget 1: the app's texts are the engine's, byte for byte");
    check(s.workerStatus() == before, "E19: budget 1: the engine is not claimed");
    s.hostMemoryBudget.reset();
    const auto run = s.beginRunPlate();
    check(run.has_value() && s.plate.running && !run->input.hostMemoryBudgetBytes,
          "E19: no budget: the same plate is admitted");
    if (run) s.cancelRunPlate(run->token);
  }

  // Lead ruling 13 at the app boundary: a design whose own total key is below its grid is not
  // refused for memory at Run, whatever the budget; Run starts, and the solve answers with
  // GRID_TOO_LARGE before it allocates the mask, as on a machine with room.
  {
    AppState s;
    s.setPlateMesh(std::make_shared<TriangleMesh>(
                       cryo::plate::makeBoxMesh({0, 0, 0}, {0.01, 0.01, 0.01})),
                   std::string("box.stl"));
    s.engineReady({});
    const std::optional<PlateSimInput> probe = s.plateInput();
    const cryo::plate::MeshBounds bb = probe ? cryo::plate::meshBounds(probe->mesh) : cryo::plate::MeshBounds{};
    const int64_t total =
        probe ? cryo::plate::voxelGridEstimate({bb.max[0] - bb.min[0], bb.max[1] - bb.min[1],
                                                bb.max[2] - bb.min[2]},
                                               probe->voxelSize)
                    .total
              : 0;
    check(total > 1, "E19 ruling 13: the box has a grid", std::to_string(total));
    s.plate.maxTotalCells = total - 1;
    s.hostMemoryBudget = 1;
    const auto run = s.beginRunPlate();
    check(run.has_value() && s.plate.running,
          "E19 ruling 13: a total key below the grid with budget 1: Run is not refused for memory",
          s.plate.result && s.plate.result->error ? *s.plate.result->error : "(no result)");
    if (run) {
      const PlateSimResult r = cryo::plate::simulatePlate(run->input, std::nullopt);
      bool memory = false;
      bool tooLarge = false;
      for (const auto& w : r.warnings) {
        memory = memory || w.code == "HOST_MEMORY_EXCEEDED";
        tooLarge = tooLarge || w.code == "GRID_TOO_LARGE";
      }
      check(!r.ok && r.error == std::optional<std::string>("Voxel grid too large") && tooLarge && !memory,
            "E19 ruling 13: the submitted run is refused with GRID_TOO_LARGE, not for memory",
            r.error.value_or("(admitted)"));
      s.cancelRunPlate(run->token);
    }
  }

  // manual source with an explicit refrigerant + positive pressure → flooded set.
  {
    AppState s;
    withMesh(s);
    s.plate.wettedMode = WettedMode::FloodedPool;
    s.plate.channels.source = ChannelsSource::Manual;
    s.plate.channels.refrigerantManual = std::string("R290");
    s.plate.channels.inletPressureManual = 3e5;
    auto effective = s.effectiveFloodedSpec();
    check(effective.has_value(), "effectiveFloodedSpec manual: spec assembled");
    if (effective) {
      check(effective->refrigerant == "R290", "effectiveFloodedSpec manual: refrigerantManual used");
      check(effective->pressure == 3e5, "effectiveFloodedSpec manual: inletPressureManual used");
    }
    auto in = s.plateInput();
    check(in.has_value(), "flooded manual: beginRunPlate returns an input");
    check(in && in->flooded.has_value(), "flooded manual: flooded spec assembled");
    if (in && in->flooded) {
      check(in->flooded->refrigerant == "R290", "flooded manual: refrigerantManual used");
      check(in->flooded->pressure == 3e5, "flooded manual: inletPressureManual used");
    }
    // channels.enabled is false and the ports are unset — the pool spec must not care.
    check(in && !in->channels.has_value(),
          "flooded manual: no channels spec rides along (disabled)");
  }
  // Gate-P2 review fix (MAJOR): flooded mode with a FULLY-ENABLED, resolvable channels config
  // still yields NO channels spec — effectiveChannelSpec short-circuits (web parity: flooded
  // replaces the E1 march, never both at once; without this the channels-first worker
  // dispatch would run prepareChannelsRun where the web runs prepareFloodedRun).
  {
    AppState s;
    withMesh(s);
    s.plate.wettedMode = WettedMode::FloodedPool;
    s.plate.channels.enabled = true;
    s.plate.channels.source = ChannelsSource::Manual;
    s.plate.channels.refrigerantManual = std::string("R290");
    s.plate.channels.mdotManual = 0.005;
    s.plate.channels.inletPressureManual = 3e5;
    s.plate.channels.inlet = PortRegion{PortBox{}};
    s.plate.channels.outlet = PortRegion{PortBox{}};
    check(!s.effectiveChannelSpec().has_value(),
          "flooded: effectiveChannelSpec null even with enabled+ports+manual (web parity)");
    check(s.effectiveFloodedSpec().has_value(),
          "flooded: effectiveFloodedSpec ignores enabled and port state");
    auto in = s.plateInput();
    check(in && !in->channels.has_value() && in->flooded.has_value(),
          "flooded: enabled channels config rides along as POOL spec only, never channels");
  }
  // Gate-P2 review fix (MINOR): a non-finite manual pressure never resolves a pool spec
  // (web Number.isFinite parity).
  {
    AppState s;
    withMesh(s);
    s.plate.wettedMode = WettedMode::FloodedPool;
    s.plate.channels.source = ChannelsSource::Manual;
    s.plate.channels.refrigerantManual = std::string("R290");
    s.plate.channels.inletPressureManual = std::numeric_limits<double>::infinity();
    check(!s.effectiveFloodedSpec().has_value(),
          "effectiveFloodedSpec manual: +inf pressure ⇒ nullopt");
    auto in = s.plateInput();
    check(in && !in->flooded.has_value(), "flooded manual: +inf pressure ⇒ no pool spec");
  }
  // Other wetted modes never carry a pool spec, whatever the channels keys say.
  {
    AppState s;
    withMesh(s);
    s.plate.wettedMode = WettedMode::AllExceptBase;
    s.plate.channels.source = ChannelsSource::Manual;
    s.plate.channels.refrigerantManual = std::string("R290");
    s.plate.channels.inletPressureManual = 3e5;
    check(!s.effectiveFloodedSpec().has_value(),
          "effectiveFloodedSpec: non-floodedPool mode ⇒ nullopt");
    auto in = s.plateInput();
    check(in && !in->flooded.has_value(), "flooded: non-floodedPool mode ⇒ no pool spec");
  }
  // manual WITHOUT refrigerantManual falls back to the first compressor's refrigerant.
  {
    AppState s;
    withMesh(s);
    PartNode c{"compressor-1", Vec2{0, 0},
               CompressorData{"R507A", 12e-6, 48.0, 0.85, 0.02, 0.65, 0.1, std::nullopt}};
    s.setGraph({c}, {});
    s.plate.wettedMode = WettedMode::FloodedPool;
    s.plate.channels.source = ChannelsSource::Manual;
    s.plate.channels.refrigerantManual = std::nullopt;
    s.plate.channels.inletPressureManual = 2e5;
    auto effective = s.effectiveFloodedSpec();
    check(effective.has_value() && effective->refrigerant == "R507A" && effective->pressure == 2e5,
          "effectiveFloodedSpec manual: compressor-refrigerant fallback");
    auto in = s.plateInput();
    check(in && in->flooded.has_value(), "flooded manual: compressor-refrigerant fallback");
    if (in && in->flooded) {
      check(in->flooded->refrigerant == "R507A",
            "flooded manual: fallback picks the first compressor");
      check(in->flooded->pressure == 2e5, "flooded manual: fallback keeps the manual pressure");
    }
  }
  // manual with no refrigerant available at all → flooded stays nullopt.
  {
    AppState s;
    withMesh(s);
    s.plate.wettedMode = WettedMode::FloodedPool;
    s.plate.channels.source = ChannelsSource::Manual;
    s.plate.channels.refrigerantManual = std::nullopt;
    check(!s.effectiveFloodedSpec().has_value(),
          "effectiveFloodedSpec manual: no refrigerant ⇒ nullopt");
    auto in = s.plateInput();
    check(in && !in->flooded.has_value(),
          "flooded manual: no compressor + no manual refrigerant ⇒ nullopt");
  }
  // manual with a non-positive pressure → flooded stays nullopt.
  {
    AppState s;
    withMesh(s);
    s.plate.wettedMode = WettedMode::FloodedPool;
    s.plate.channels.source = ChannelsSource::Manual;
    s.plate.channels.refrigerantManual = std::string("R290");
    s.plate.channels.inletPressureManual = 0;
    check(!s.effectiveFloodedSpec().has_value(),
          "effectiveFloodedSpec manual: pressure 0 ⇒ nullopt");
    auto in = s.plateInput();
    check(in && !in->flooded.has_value(), "flooded manual: pressure 0 ⇒ nullopt");
  }
  // fromCycle with a solved cycle → loops[0] refrigerant + Pe.
  {
    AppState s;
    withMesh(s);
    s.plate.wettedMode = WettedMode::FloodedPool;
    s.plate.channels.source = ChannelsSource::FromCycle;
    auto res = std::make_shared<SystemResult>();
    res->ok = true;
    LoopResult loop;
    loop.refrigerant = "R290";
    loop.Pe = 2.8e5;
    res->loops.push_back(loop);
    s.cycleResult = res;
    auto effective = s.effectiveFloodedSpec();
    check(effective.has_value() && effective->refrigerant == "R290" && effective->pressure == 2.8e5,
          "effectiveFloodedSpec fromCycle: loop refrigerant + Pe");
    auto in = s.plateInput();
    check(in && in->flooded.has_value(), "flooded fromCycle: spec assembled");
    if (in && in->flooded) {
      check(in->flooded->refrigerant == "R290", "flooded fromCycle: loop refrigerant");
      check(in->flooded->pressure == 2.8e5, "flooded fromCycle: loop Pe as the pool pressure");
    }
  }
  // fromCycle without a solved cycle → flooded stays nullopt.
  {
    AppState s;
    withMesh(s);
    s.plate.wettedMode = WettedMode::FloodedPool;
    s.plate.channels.source = ChannelsSource::FromCycle;
    check(!s.effectiveFloodedSpec().has_value(),
          "effectiveFloodedSpec fromCycle: no solved cycle ⇒ nullopt");
    auto in = s.plateInput();
    check(in && !in->flooded.has_value(), "flooded fromCycle: no solved cycle ⇒ nullopt");
  }
}

// ---- beginRunPlate chargeInverse assembly (E4/P3 M2) ------------------------------------------
// Truth table for the level-from-charge inverse attach on the flooded fromCycle branch:
// present IFF THE COMPRESSOR OF loops[0] (node id == loop id — compile pins loop.id = comp.id;
// Gate-P3 fix: the old first-node rule cross-wired cascade circuits) carries refrigerantCharge
// (grams, > 0) AND cycleResult loops[0] carries the M10 charge inventory. Then commandedKg =
// grams/1000, externalInventoryKg = Σ ChargeItem.mass over segments ≠ evaporator, mdotTotal =
// loop massFlow. A manual pool source NEVER attaches it.
void beginRunPlateChargeInverseAssembly() {
  const auto withMesh = [](AppState& s) {
    auto mesh = std::make_shared<TriangleMesh>();
    mesh->positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    s.setPlateMesh(mesh, std::string("plate.stl"));
  };
  const auto compressorNode = [](std::optional<double> chargeG) -> PartNode {
    return PartNode{"compressor-1", Vec2{0, 0},
                    CompressorData{"R290", 12e-6, 48.0, 0.85, 0.02, 0.65, 0.1, chargeG}};
  };
  const auto chargeItem = [](ChargeSegment segment, double massKg) -> ChargeItem {
    ChargeItem item;
    item.segment = segment;
    item.volume = 1e-5;
    item.meanDensity = massKg / 1e-5;
    item.mass = massKg;
    return item;
  };
  // Solved single-loop cycle with the M10 charge inventory: evaporator 0.032 kg + external
  // items summing 0.085 kg (suction 0.010 + condenser 0.055 + liquid 0.020).
  const auto solvedCycle = [&](bool withCharge) -> std::shared_ptr<SystemResult> {
    auto res = std::make_shared<SystemResult>();
    res->ok = true;
    LoopResult loop;
    loop.loopId = "compressor-1";  // compile pins loop.id = comp.id (the Gate-P3 id-match)
    loop.refrigerant = "R290";
    loop.Pe = 2.8e5;
    loop.massFlow = 0.0042;
    if (withCharge) {
      LoopResult::Charge charge;
      charge.items.push_back(chargeItem(ChargeSegment::SuctionLine, 0.010));
      charge.items.push_back(chargeItem(ChargeSegment::Condenser, 0.055));
      charge.items.push_back(chargeItem(ChargeSegment::Evaporator, 0.032));
      charge.items.push_back(chargeItem(ChargeSegment::LiquidLine, 0.020));
      charge.total = 0.117;
      loop.charge = charge;
    }
    res->loops.push_back(loop);
    return res;
  };

  // fromCycle + compressor charge + cycle inventory ⇒ attached with the correct sums.
  {
    AppState s;
    withMesh(s);
    s.setGraph({compressorNode(250.0)}, {});  // setGraph resets cycleResult — set it after.
    s.plate.wettedMode = WettedMode::FloodedPool;
    s.plate.channels.source = ChannelsSource::FromCycle;
    s.cycleResult = solvedCycle(true);
    auto effective = s.effectiveFloodedSpec();
    check(effective && effective->chargeInverse.has_value(),
          "effectiveFloodedSpec chargeInverse: attached (fromCycle + charge + inventory)");
    if (effective && effective->chargeInverse) {
      const FloodedChargeInverse& ci = *effective->chargeInverse;
      check(ci.commandedKg == 0.25,
            "effectiveFloodedSpec chargeInverse: commandedKg = grams/1000");
      check(std::abs(ci.externalInventoryKg - 0.085) < 1e-15,
            "effectiveFloodedSpec chargeInverse: external inventory excludes evaporator");
      check(ci.mdotTotal == 0.0042,
            "effectiveFloodedSpec chargeInverse: mdotTotal = loop massFlow");
    }
    auto in = s.plateInput();
    check(in && in->flooded.has_value(), "chargeInverse: pool spec assembled");
    check(in && in->flooded && in->flooded->chargeInverse.has_value(),
          "chargeInverse: attached (fromCycle + charge + inventory)");
    if (in && in->flooded && in->flooded->chargeInverse) {
      const FloodedChargeInverse& ci = *in->flooded->chargeInverse;
      check(ci.commandedKg == 0.25, "chargeInverse: commandedKg = grams/1000",
            std::to_string(ci.commandedKg));
      check(std::abs(ci.externalInventoryKg - 0.085) < 1e-15,
            "chargeInverse: externalInventoryKg = Σ non-evaporator item mass",
            std::to_string(ci.externalInventoryKg));
      check(ci.mdotTotal == 0.0042, "chargeInverse: mdotTotal = loop massFlow",
            std::to_string(ci.mdotTotal));
    }
  }
  // manual source ⇒ NEVER attached, even with a charged compressor and a solved cycle.
  {
    AppState s;
    withMesh(s);
    s.setGraph({compressorNode(250.0)}, {});
    s.plate.wettedMode = WettedMode::FloodedPool;
    s.plate.channels.source = ChannelsSource::Manual;
    s.plate.channels.refrigerantManual = std::string("R290");
    s.plate.channels.inletPressureManual = 3e5;
    s.cycleResult = solvedCycle(true);
    auto effective = s.effectiveFloodedSpec();
    check(effective && !effective->chargeInverse.has_value(),
          "effectiveFloodedSpec chargeInverse: manual source never attaches it");
    auto in = s.plateInput();
    check(in && in->flooded.has_value(), "chargeInverse manual: pool spec assembled");
    check(in && in->flooded && !in->flooded->chargeInverse.has_value(),
          "chargeInverse manual: never attached on the manual source");
  }
  // no commanded charge on the compressor ⇒ absent (pool spec still assembled).
  {
    AppState s;
    withMesh(s);
    s.setGraph({compressorNode(std::nullopt)}, {});
    s.plate.wettedMode = WettedMode::FloodedPool;
    s.plate.channels.source = ChannelsSource::FromCycle;
    s.cycleResult = solvedCycle(true);
    auto effective = s.effectiveFloodedSpec();
    check(effective && !effective->chargeInverse.has_value(),
          "effectiveFloodedSpec chargeInverse: no node charge ⇒ absent");
    auto in = s.plateInput();
    check(in && in->flooded.has_value() && !in->flooded->chargeInverse.has_value(),
          "chargeInverse: no node charge ⇒ absent");
  }
  // non-positive node charge (native edit) ⇒ absent (the > 0 gate).
  {
    AppState s;
    withMesh(s);
    s.setGraph({compressorNode(0.0)}, {});
    s.plate.wettedMode = WettedMode::FloodedPool;
    s.plate.channels.source = ChannelsSource::FromCycle;
    s.cycleResult = solvedCycle(true);
    auto effective = s.effectiveFloodedSpec();
    check(effective && !effective->chargeInverse.has_value(),
          "effectiveFloodedSpec chargeInverse: zero node charge ⇒ absent");
    auto in = s.plateInput();
    check(in && in->flooded.has_value() && !in->flooded->chargeInverse.has_value(),
          "chargeInverse: zero node charge ⇒ absent");
  }
  // charge on the node but no cycle charge inventory ⇒ absent.
  {
    AppState s;
    withMesh(s);
    s.setGraph({compressorNode(250.0)}, {});
    s.plate.wettedMode = WettedMode::FloodedPool;
    s.plate.channels.source = ChannelsSource::FromCycle;
    s.cycleResult = solvedCycle(false);
    auto effective = s.effectiveFloodedSpec();
    check(effective && !effective->chargeInverse.has_value(),
          "effectiveFloodedSpec chargeInverse: no loop charge inventory ⇒ absent");
    auto in = s.plateInput();
    check(in && in->flooded.has_value() && !in->flooded->chargeInverse.has_value(),
          "chargeInverse: no loop charge inventory ⇒ absent");
  }
  // Loop-id rule: only the compressor that owns loops[0] may arm its charge inverse.
  {
    AppState s;
    withMesh(s);
    // Gate-P3 id-match: a charged SIBLING-circuit compressor never arms the inverse for
    // loops[0] ("compressor-1"), even when it comes first in node order …
    PartNode chargedSibling{"compressor-2", Vec2{1, 0},
                            CompressorData{"R507A", 12e-6, 48.0, 0.85, 0.02, 0.65, 0.1, 250.0}};
    s.setGraph({chargedSibling, compressorNode(std::nullopt)}, {});
    s.plate.wettedMode = WettedMode::FloodedPool;
    s.plate.channels.source = ChannelsSource::FromCycle;
    s.cycleResult = solvedCycle(true);
    auto effective = s.effectiveFloodedSpec();
    check(effective && !effective->chargeInverse.has_value(),
          "effectiveFloodedSpec chargeInverse: charged sibling never arms loops[0]");
    auto in = s.plateInput();
    check(in && in->flooded.has_value() && !in->flooded->chargeInverse.has_value(),
          "chargeInverse: charged sibling-circuit compressor never arms loops[0]");
    // … while a charge on the loops[0] compressor arms even with the sibling first.
    s.setGraph({chargedSibling, compressorNode(300.0)}, {});
    s.cycleResult = solvedCycle(true);  // setGraph resets cycleResult
    auto effective2 = s.effectiveFloodedSpec();
    check(effective2 && effective2->chargeInverse.has_value() &&
              effective2->chargeInverse->commandedKg == 0.3,
          "effectiveFloodedSpec chargeInverse: loops[0] compressor arms despite sibling order");
    auto in2 = s.plateInput();
    check(in2 && in2->flooded && in2->flooded->chargeInverse.has_value() &&
              in2->flooded->chargeInverse->commandedKg == 0.3,
          "chargeInverse: loops[0]-compressor charge arms despite a sibling first in order");
  }
  // no compressor at all ⇒ absent (the pool spec itself still resolves fromCycle).
  {
    AppState s;
    withMesh(s);
    s.plate.wettedMode = WettedMode::FloodedPool;
    s.plate.channels.source = ChannelsSource::FromCycle;
    s.cycleResult = solvedCycle(true);
    auto effective = s.effectiveFloodedSpec();
    check(effective && !effective->chargeInverse.has_value(),
          "effectiveFloodedSpec chargeInverse: no compressor node ⇒ absent");
    auto in = s.plateInput();
    check(in && in->flooded.has_value() && !in->flooded->chargeInverse.has_value(),
          "chargeInverse: no compressor node ⇒ absent");
  }
}

void seedChillerGraph(AppState& s, bool thermalEvaporator);

// From-cycle power searches carry the live compiled graph and ambient. Flooded-pool runs
// also carry the charge of the cold loop's compressor when it is specified.
void beginRunPlateCoupledRouting() {
  const auto withMesh = [](AppState& s) {
    auto mesh = std::make_shared<TriangleMesh>();
    mesh->positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    s.setPlateMesh(mesh, std::string("plate.stl"));
  };
  const DemoDesign* demo = findDemo("r290-chiller-1kw");
  check(demo != nullptr, "coupled routing fixture: r290-chiller-1kw demo present");
  if (demo == nullptr) return;
  // The cold loop id IS the compressor id (compile pins loop.id = comp.id); stamp a commanded charge
  // on demo1-comp so commandedChargeKg = grams/1000 mirrors selectEffectiveFloodedSpec's source.
  const auto stampedNodes = [&](std::optional<double> chargeG) {
    std::vector<PartNode> nodes = demo->nodes;
    for (PartNode& n : nodes) {
      if (n.id == "demo1-comp") std::get<CompressorData>(n.data).refrigerantCharge = chargeG;
    }
    return nodes;
  };
  // A solved single-loop cycle whose loops[0] owns "demo1-comp" (loopId match) with R290 + Pe, so
  // effectiveFloodedSpec resolves fromCycle and commandedChargeKgForColdLoop finds the compressor.
  const auto solvedCycle = []() {
    auto res = std::make_shared<SystemResult>();
    res->ok = true;
    LoopResult loop;
    loop.loopId = "demo1-comp";
    loop.refrigerant = "R290";
    loop.Pe = 2.8e5;
    res->loops.push_back(loop);
    return res;
  };
  const auto configure = [&](AppState& s, std::optional<double> chargeG) {
    withMesh(s);
    s.setGraph(stampedNodes(chargeG), demo->edges);  // setGraph resets cycleResult — set it after.
    s.plate.wettedMode = WettedMode::FloodedPool;
    s.plate.channels.source = ChannelsSource::FromCycle;
    s.plate.solveFor = SolveForUiState{true, "die", 358.15};
    s.setAmbient(300.0, 0.5);
    s.cycleResult = solvedCycle();
    s.engineReady({});
  };

  // Positive: the coupled condition holds (floodedPool ∧ fromCycle ∧ pool resolved; D-V6-3 drops the
  // solveFor conjunct) ⇒ coupledCycleSpec present (compiled + ambient), commandedKg set.
  {
    AppState s;
    configure(s, 500.0);
    auto req = s.beginRunPlate();
    check(req.has_value(), "coupled routing: beginRunPlate assembles a request");
    check(req && req->input.wettedMode == WettedMode::FloodedPool &&
              req->input.flooded.has_value() && req->input.solveFor.has_value(),
          "coupled routing: from-cycle flooded-pool solve-for input");
    check(req && req->coupledCycleSpec.has_value(),
          "coupled routing: coupledCycleSpec attached under the coupled condition");
    if (req && req->coupledCycleSpec) {
      check(!req->coupledCycleSpec->loops.empty(),
            "coupled routing: a genuine compiled cycle spec (loops present)");
      check(req->coupledCycleSpec->ambient.has_value() &&
                req->coupledCycleSpec->ambient->T == 300.0 &&
                req->coupledCycleSpec->ambient->relHumidity == std::optional<double>(0.5),
            "coupled routing: ambient attached exactly as beginRunCycle does");
    }
    check(req && req->commandedChargeKg == std::optional<double>(0.5),
          "coupled routing: commandedChargeKg = grams/1000 off the loops[0] compressor");
  }
  // commandedChargeKgForColdLoop absent branch: no node charge ⇒ coupledCycleSpec still present,
  // commandedChargeKg absent (the routing does not depend on the charge).
  {
    AppState s;
    configure(s, std::nullopt);
    auto req = s.beginRunPlate();
    check(req && req->coupledCycleSpec.has_value() && !req->commandedChargeKg.has_value(),
          "coupled routing: no compressor charge ⇒ coupled spec present, commandedChargeKg absent");
  }
  // Negated conjunct — manual pool (channels.source != fromCycle): the pool spec still resolves from
  // the manual refrigerant, but the coupled path is NOT taken.
  {
    AppState s;
    configure(s, 500.0);
    s.plate.channels.source = ChannelsSource::Manual;
    s.plate.channels.refrigerantManual = std::string("R290");
    s.plate.channels.inletPressureManual = 3e5;
    auto req = s.beginRunPlate();
    check(req && req->input.flooded.has_value() && !req->coupledCycleSpec.has_value(),
          "coupled routing: a manual pool source is NOT rerouted to the coupled engine");
  }
  // A thermal chiller lacks a direct-expansion cold plate whose load could be searched.
  {
    AppState s;
    configure(s, 500.0);
    seedChillerGraph(s, true);
    s.plate.wettedMode = WettedMode::AllExceptBase;
    check(s.platePowerSearchUsesCycle() && !s.beginRunPlate() && s.plate.result &&
              !s.plate.result->ok && !s.plate.result->solveForResult && !s.plate.running,
          "coupled routing: a thermal evaporator cannot silently run a fixed-temperature power search");
    s.plate.tcoolantMode = TcoolantMode::Manual;
    auto req = s.beginRunPlate();
    check(req && !req->coupledCycleSpec && !s.platePowerSearchUsesCycle(),
          "coupled routing: explicit manual HTC still admits an independent plate power search");
  }
  // D-V6-3: a from-cycle flooded FORWARD run (solveFor OFF) now ALSO routes to the coupled engine —
  // the coupled-forward mode (one cycle solve at Q_total; refuse if the loop cannot absorb the load,
  // else the floated-pool solve + merged envelope warnings). The v0.5 solveFor requirement is dropped.
  {
    AppState s;
    configure(s, 500.0);
    s.plate.solveFor.enabled = false;
    auto req = s.beginRunPlate();
    check(req && req->input.flooded.has_value() && !req->input.solveFor.has_value() &&
              req->coupledCycleSpec.has_value(),
          "coupled routing (D-V6-3): a from-cycle flooded run WITHOUT solveFor routes coupled-forward");
  }
  // An unresolved From-cycle pool cannot fall back to an independent power search.
  {
    AppState s;
    configure(s, 500.0);
    s.cycleResult.reset();
    check(!s.plateRunInputs() && !s.beginRunPlate() && !s.engineCoordinator.active,
          "coupled routing: a pool power search requires its solved initial refrigerant state");
    s.cycleResult = solvedCycle();
    s.setAmbient(301.0, 0.5);
    check(!s.beginRunPlate() && s.platePowerSearchBlocker().has_value(),
          "coupled routing: an old pool state cannot seed a power search after the graph changes");
  }
  {
    AppState s;
    configure(s, std::nullopt);
    const DemoDesign* cascade = findDemo("thermetery-cascade-neu2178-neu2183");
    if (!cascade) { check(false, "coupled routing: cascade demo exists"); return; }
    s.setGraph(cascade->nodes, cascade->edges);
    s.plate.wettedMode = WettedMode::InternalChannels;
    const auto run = s.plateRunInputs();
    check(!s.cycleResult && run && run->coupledCycleSpec && run->input.solveFor &&
              run->coupledCycleSpec->loops.size() == 2 && !run->commandedChargeKg,
          "coupled routing: open the unlinked, 300 W Thermetery cascade and immediately search the live graph");
    s.cycleResult = solvedCycle();
    s.cycleStale = true;
    s.plate.tcoolantManual = 390.0;
    const auto req = s.beginRunPlate();
    check(req && run && req->coupledCycleSpec && req->input.Tcoolant == run->input.Tcoolant,
          "coupled routing: an old result and the manual fallback cannot supply the inverse boundary");
    s.setAmbient(315.0, 0.45);
    check(req && !s.finishRunPlate(req->token, std::make_shared<PlateSimResult>()),
          "coupled routing: an ambient edit invalidates an in-flight coupled search");
    s.clearGraph();
    check(!s.beginRunPlate() && s.plate.result && !s.plate.result->ok &&
              !s.plate.result->solveForResult && !s.engineCoordinator.active,
          "coupled routing: a missing graph publishes a refusal with no allowable watts");
    s.plate.discretization = DiscretizationSpec{};
    s.plate.discretization->mode = DiscretizationMode::Adaptive;
    const auto prepare = s.beginPreparePlate();
    check(prepare && s.plate.preparing, "coupled routing: geometry can still be prepared without a cycle");
  }
  {
    AppState s;
    configure(s, std::nullopt);
    s.plate.wettedMode = WettedMode::InternalChannels;
    s.plate.tcoolantMode = TcoolantMode::Manual;
    s.plate.channels.enabled = true;
    check(s.platePowerSearchUsesCycle() && !s.beginRunPlate(),
          "coupled routing: a cycle-fed two-phase inlet cannot be frozen across trial powers");
    s.plate.channels.phase = ChannelPhase::SinglePhase;
    check(!s.platePowerSearchUsesCycle() && !s.beginRunPlate(),
          "coupled routing: incomplete single-phase channels cannot silently become uniform HTC");
    s.plate.channels.inlet = PortRegion{};
    s.plate.channels.outlet = PortRegion{};
    s.plate.tcoolantMode = TcoolantMode::FromCycle;
    check(s.platePowerSearchUsesCycle() && !s.beginRunPlate(),
          "coupled routing: single-phase flow cannot reuse cycle temperature on unfed wetted faces");
    s.plate.tcoolantMode = TcoolantMode::Manual;
    const auto req = s.beginRunPlate();
    check(req && req->input.channels && !req->coupledCycleSpec,
          "coupled routing: single-phase cooling with an explicit manual fallback remains independent");
  }
  {
    AppState s;
    configure(s, std::nullopt);
    s.plate.wettedMode = WettedMode::InternalChannels;
    s.plate.solveFor.enabled = false;
    auto previous = solvedCycle();
    previous->loops.front().Qevap = 300.;
    s.cycleResult = previous;
    const auto req = s.beginRunPlate();
    check(req && !req->coupledCycleSpec && s.finishRunPlate(req->token, std::make_shared<PlateSimResult>()) &&
              s.plate.resultPresentationProvenance &&
              s.plate.resultPresentationProvenance->fixedCoolantCycleDutyW == 300.,
          "coupled routing: forward field retains the original 300 W boundary's operating duty");
  }
}

// ---- E18 2E.2, spec 2E acceptance test 3: const run inputs equal the request -----------------
// plateRunInputs() and cycleRunInputs() are const accessors over exactly what beginRunPlate and
// beginRunCycle submit (the requests are built from them). On a flooded From-cycle state with a
// solved cycle, on a single-phase channels state with a non-default coolant, and on demo1, the
// accessor's output matches the request field by field, and the accessor calls leave
// plate.running, engineCoordinator.active, compileErrors and both revisions unchanged.

std::string jsonDump(const nlohmann::json& j) { return j.dump(); }

/// Every PlateSimInput field compared on its own, down to every nested member: doubles bit for
/// bit, structs through their cryo_core JSON adapters where one exists (DiscretizationSpec,
/// PlateMaterial, LoadMap, ChannelFlowSpec, IhsBlockSpec, PortRegion), the rest member by member
/// (FloodedPoolSpec with its chargeInverse and jet, BathSpec, SolveForSpec, SourceBodySpec with
/// its regions, InterfaceSpec, warmStart->T element by element, sourceBodyComponents).
void expectSameRunInput(const PlateSimInput& a, const PlateSimInput& b, const std::string& what) {
  const auto same = [&](bool equal, const char* field) {
    check(equal, what + ": input." + field + " matches the request");
  };
  const auto optDouble = [](const std::optional<double>& x, const std::optional<double>& y) {
    return x.has_value() == y.has_value() && (!x.has_value() || std::memcmp(&*x, &*y, sizeof(double)) == 0);
  };
  const auto bits = [](double x, double y) { return std::memcmp(&x, &y, sizeof(double)) == 0; };
  same(a.discretization.has_value() == b.discretization.has_value() &&
           (!a.discretization || jsonDump(*a.discretization) == jsonDump(*b.discretization)),
       "discretization");
  same(a.mesh.positions == b.mesh.positions, "mesh.positions");
  same(bits(a.voxelSize, b.voxelSize), "voxelSize");
  same(jsonDump(a.material) == jsonDump(b.material), "material");
  same(bits(a.hCoolant, b.hCoolant), "hCoolant");
  same(bits(a.Tcoolant, b.Tcoolant), "Tcoolant");
  same(a.wettedMode == b.wettedMode, "wettedMode");
  same(optDouble(a.floodLevel, b.floodLevel), "floodLevel");
  same(optDouble(a.floodVaporH, b.floodVaporH), "floodVaporH");
  same(a.flooded.has_value() == b.flooded.has_value(), "flooded presence");
  if (a.flooded && b.flooded) {
    same(a.flooded->refrigerant == b.flooded->refrigerant, "flooded.refrigerant");
    same(bits(a.flooded->pressure, b.flooded->pressure), "flooded.pressure");
    same(a.flooded->chargeInverse.has_value() == b.flooded->chargeInverse.has_value(),
         "flooded.chargeInverse presence");
    if (a.flooded->chargeInverse && b.flooded->chargeInverse) {
      same(bits(a.flooded->chargeInverse->commandedKg, b.flooded->chargeInverse->commandedKg) &&
               bits(a.flooded->chargeInverse->externalInventoryKg,
                    b.flooded->chargeInverse->externalInventoryKg) &&
               bits(a.flooded->chargeInverse->mdotTotal, b.flooded->chargeInverse->mdotTotal),
           "flooded.chargeInverse");
    }
    same(a.flooded->jet.has_value() == b.flooded->jet.has_value(), "flooded.jet presence");
    if (a.flooded->jet && b.flooded->jet) {
      const FloodedJetSpec& ja = *a.flooded->jet;
      const FloodedJetSpec& jb = *b.flooded->jet;
      same(ja.jets == jb.jets && bits(ja.nozzleDiameter, jb.nozzleDiameter) &&
               optDouble(ja.nozzleVelocity, jb.nozzleVelocity) &&
               optDouble(ja.volumetricFlow, jb.volumetricFlow) && ja.fromCycle == jb.fromCycle &&
               optDouble(ja.circulationRatio, jb.circulationRatio) && bits(ja.pitch, jb.pitch) &&
               bits(ja.standoff, jb.standoff) && bits(ja.target.x, jb.target.x) &&
               bits(ja.target.y, jb.target.y) && bits(ja.target.w, jb.target.w) &&
               bits(ja.target.d, jb.target.d) && optDouble(ja.chfMultiplier, jb.chfMultiplier),
           "flooded.jet");
    }
  }
  same(jsonDump(a.load) == jsonDump(b.load), "load");
  same(optDouble(a.hAmbient, b.hAmbient), "hAmbient");
  same(optDouble(a.Tambient, b.Tambient), "Tambient");
  same(a.maxIterations == b.maxIterations, "maxIterations");
  same(optDouble(a.tolerance, b.tolerance), "tolerance");
  same(a.maxTotalCells == b.maxTotalCells, "maxTotalCells");
  same(a.maxSolidCells == b.maxSolidCells, "maxSolidCells");
  same(a.channels.has_value() == b.channels.has_value() &&
           (!a.channels || jsonDump(*a.channels) == jsonDump(*b.channels)),
       "channels");
  same(a.bath.has_value() == b.bath.has_value(), "bath presence");
  if (a.bath && b.bath) {
    same(a.bath->family == b.bath->family && a.bath->fluid == b.bath->fluid &&
             a.bath->loop == b.bath->loop && optDouble(a.bath->pressure, b.bath->pressure) &&
             optDouble(a.bath->bathTemp, b.bath->bathTemp) &&
             optDouble(a.bath->poured.volumeM3, b.bath->poured.volumeM3) &&
             optDouble(a.bath->poured.massKg, b.bath->poured.massKg) &&
             jsonDump(a.bath->seal) == jsonDump(b.bath->seal),
         "bath");
  }
  same(a.solveFor.has_value() == b.solveFor.has_value() &&
           (!a.solveFor || (a.solveFor->label == b.solveFor->label &&
                            bits(a.solveFor->maxJunctionTemp, b.solveFor->maxJunctionTemp))),
       "solveFor");
  same(a.ihsBlock.has_value() == b.ihsBlock.has_value() &&
           (!a.ihsBlock || jsonDump(*a.ihsBlock) == jsonDump(*b.ihsBlock)),
       "ihsBlock");
  bool bodies = a.sourceBodies.size() == b.sourceBodies.size();
  for (std::size_t i = 0; bodies && i < a.sourceBodies.size(); ++i) {
    const SourceBodySpec& ba = a.sourceBodies[i];
    const SourceBodySpec& bb = b.sourceBodies[i];
    bodies = ba.id == bb.id && bits(ba.x, bb.x) && bits(ba.y, bb.y) && bits(ba.w, bb.w) &&
             bits(ba.d, bb.d) && bits(ba.h, bb.h) && bits(ba.power, bb.power) &&
             ba.material.has_value() == bb.material.has_value() &&
             (!ba.material || jsonDump(*ba.material) == jsonDump(*bb.material)) &&
             ba.component == bb.component && ba.regions.size() == bb.regions.size();
    for (std::size_t r = 0; bodies && r < ba.regions.size(); ++r) {
      const HeatRegionSpec& ra = ba.regions[r];
      const HeatRegionSpec& rb = bb.regions[r];
      bodies = ra.id == rb.id && bits(ra.x, rb.x) && bits(ra.y, rb.y) && bits(ra.z, rb.z) &&
               bits(ra.w, rb.w) && bits(ra.d, rb.d) && bits(ra.h, rb.h) &&
               bits(ra.power, rb.power);
    }
  }
  same(bodies, "sourceBodies");
  bool interfaces = a.interfaces.size() == b.interfaces.size();
  for (std::size_t i = 0; interfaces && i < a.interfaces.size(); ++i) {
    interfaces = a.interfaces[i].a == b.interfaces[i].a && a.interfaces[i].b == b.interfaces[i].b &&
                 bits(a.interfaces[i].resistance, b.interfaces[i].resistance) &&
                 optDouble(a.interfaces[i].timThicknessMm, b.interfaces[i].timThicknessMm) &&
                 optDouble(a.interfaces[i].timK, b.interfaces[i].timK);
  }
  same(interfaces, "interfaces");
  same(a.warmStart.has_value() == b.warmStart.has_value(), "warmStart presence");
  if (a.warmStart && b.warmStart) {
    bool field = a.warmStart->T.size() == b.warmStart->T.size();
    for (std::size_t i = 0; field && i < a.warmStart->T.size(); ++i) {
      field = bits(a.warmStart->T[i], b.warmStart->T[i]);
    }
    same(field, "warmStart.T");
  }
  bool components = a.sourceBodyComponents.size() == b.sourceBodyComponents.size();
  for (std::size_t i = 0; components && i < a.sourceBodyComponents.size(); ++i) {
    components = a.sourceBodyComponents[i].has_value() == b.sourceBodyComponents[i].has_value() &&
                 (!a.sourceBodyComponents[i] ||
                  a.sourceBodyComponents[i]->positions == b.sourceBodyComponents[i]->positions);
  }
  same(components, "sourceBodyComponents");
}

std::string specDumpOrAbsent(const std::optional<SystemSpec>& spec) {
  return spec.has_value() ? nlohmann::json(*spec).dump() : std::string("absent");
}

struct RunSideEffects {
  bool running;
  bool active;
  std::vector<std::string> compileErrors;
  uint64_t cycleRevision;
  uint64_t plateRevision;
};

RunSideEffects sideEffectsOf(const AppState& s) {
  return RunSideEffects{s.plate.running, s.engineCoordinator.active.has_value(), s.compileErrors,
                        s.cycleInputRevision, s.plateInputRevision};
}

void expectNoSideEffects(const RunSideEffects& before, const AppState& s, const std::string& what) {
  check(s.plate.running == before.running, what + ": plate.running unchanged");
  check(s.engineCoordinator.active.has_value() == before.active,
        what + ": engineCoordinator.active unchanged");
  check(s.compileErrors == before.compileErrors, what + ": compileErrors unchanged");
  check(s.cycleInputRevision == before.cycleRevision &&
            s.plateInputRevision == before.plateRevision,
        what + ": both revisions unchanged");
}

/// plateRunInputs() then beginRunPlate(): the accessor is side-effect free and every request
/// field equals the accessor's.
void expectPlateRunInputsEqualRequest(AppState& s, const std::string& what) {
  const RunSideEffects before = sideEffectsOf(s);
  const std::optional<PlateRunInputs> run = s.plateRunInputs();
  const std::optional<PlateRunInputs> again = s.plateRunInputs();
  expectNoSideEffects(before, s, what + " (plateRunInputs)");
  check(before.active == false && before.running == false, what + ": nothing runs before");
  check(run.has_value() && again.has_value(), what + ": plateRunInputs returns the run's inputs");
  const std::optional<PlateRunRequest> req = s.beginRunPlate();
  check(req.has_value(), what + ": beginRunPlate admits the run");
  check(s.plate.running && s.engineCoordinator.active.has_value(),
        what + ": beginRunPlate (not the accessor) claims and sets running");
  if (!run.has_value() || !req.has_value()) return;
  expectSameRunInput(run->input, req->input, what);
  check(run->coolantFluid == req->coolantFluid, what + ": coolantFluid matches the request");
  check(specDumpOrAbsent(run->coupledCycleSpec) == specDumpOrAbsent(req->coupledCycleSpec),
        what + ": coupledCycleSpec matches the request (ambient included)");
  check(run->commandedChargeKg == req->commandedChargeKg,
        what + ": commandedChargeKg matches the request");
  check(specDumpOrAbsent(again->coupledCycleSpec) == specDumpOrAbsent(run->coupledCycleSpec) &&
            again->coolantFluid == run->coolantFluid,
        what + ": a second accessor call returns the same fields");
}

void loadE2E2Fixture(AppState& s, const fs::path& designsDir, const std::string& name) {
  std::ifstream in(designsDir / name, std::ios::binary);
  std::stringstream text;
  text << in.rdbuf();
  const AppState::LoadResult loaded = s.loadDesign(text.str());
  check(loaded.ok, "2E.2 fixture loads: " + name, loaded.error);
  if (s.plate.expectedMeshName.has_value() &&
      *s.plate.expectedMeshName == cryo::plate::kSampleMeshName) {
    s.setPlateMesh(std::make_shared<TriangleMesh>(cryo::plate::generateSamplePlate()),
                   std::string(cryo::plate::kSampleMeshName));
  }
  s.engineReady({});
}

void constRunInputsEqualTheRequest(const fs::path& designsDir) {
  // (a) A flooded From-cycle pool with a solved cycle: the coupled routing attaches the compiled
  // spec (ambient included) and the commanded charge.
  {
    const DemoDesign* demo = findDemo("r290-chiller-1kw");
    check(demo != nullptr, "2E.2: r290-chiller-1kw demo present");
    if (demo != nullptr) {
      AppState s;
      auto mesh = std::make_shared<TriangleMesh>(cryo::plate::generateSamplePlate());
      s.setPlateMesh(mesh, std::string(cryo::plate::kSampleMeshName));
      std::vector<PartNode> nodes = demo->nodes;
      for (PartNode& n : nodes) {
        if (n.id == "demo1-comp") std::get<CompressorData>(n.data).refrigerantCharge = 450.0;
      }
      s.setGraph(nodes, demo->edges);
      s.plate.wettedMode = WettedMode::FloodedPool;
      s.plate.channels.source = ChannelsSource::FromCycle;
      s.plate.tcoolantMode = TcoolantMode::FromCycle;
      auto res = std::make_shared<SystemResult>();
      res->ok = true;
      LoopResult loop;
      loop.loopId = "demo1-comp";
      loop.refrigerant = "R290";
      loop.Pe = 2.8e5;
      loop.Te = 263.15;
      res->loops.push_back(loop);
      s.cycleResult = res;
      s.setAmbient(301.5, 0.4);
      s.markPlateInputChanged();
      s.engineReady({});
      const std::optional<PlateRunInputs> run = s.plateRunInputs();
      check(run && run->input.flooded.has_value() && run->coupledCycleSpec.has_value() &&
                run->commandedChargeKg == std::optional<double>(0.45) &&
                !run->coolantFluid.has_value(),
            "2E.2 (a): the flooded From-cycle inputs carry the coupled spec and the charge");
      check(run && run->coupledCycleSpec && run->coupledCycleSpec->ambient.has_value() &&
                run->coupledCycleSpec->ambient->T == 301.5,
            "2E.2 (a): the coupled spec carries the ambient");
      expectPlateRunInputsEqualRequest(s, "2E.2 (a) flooded From-cycle");
    }
  }
  // (b) Single-phase channels on a non-default coolant (E1 fixture switched to single phase).
  {
    AppState s;
    loadE2E2Fixture(s, designsDir, "plate-e1-sample-r134a.design.json");
    s.plate.channels.phase = ChannelPhase::SinglePhase;
    s.plate.channels.inletTemperature = 300;
    cryo::CoolantFluidSpec meg;
    meg.kind = cryo::CoolantFluidKind::Incomp;
    meg.name = "MEG";
    meg.massFraction = 0.3;
    s.plate.channels.fluid = meg;
    s.markPlateInputChanged();
    const std::optional<PlateRunInputs> run = s.plateRunInputs();
    check(run && run->input.channels.has_value() &&
              run->coolantFluid == std::optional<cryo::CoolantFluidSpec>(meg) &&
              !run->coupledCycleSpec.has_value(),
          "2E.2 (b): single-phase channels carry the authored coolant");
    expectPlateRunInputsEqualRequest(s, "2E.2 (b) single-phase MEG");
  }
  // (b') The same coolant on a two-phase run never reaches the prep.
  {
    AppState s;
    loadE2E2Fixture(s, designsDir, "plate-e1-sample-r134a.design.json");
    cryo::CoolantFluidSpec meg;
    meg.kind = cryo::CoolantFluidKind::Incomp;
    meg.name = "MEG";
    meg.massFraction = 0.3;
    s.plate.channels.fluid = meg;
    s.markPlateInputChanged();
    const std::optional<PlateRunInputs> run = s.plateRunInputs();
    check(run && !run->coolantFluid.has_value(),
          "2E.2 (b'): a two-phase run carries no coolantFluid");
    expectPlateRunInputsEqualRequest(s, "2E.2 (b') two-phase");
  }
  // No plate input: the accessor is nullopt exactly when plateInput() is.
  {
    AppState s;
    s.engineReady({});
    check(!s.plateRunInputs().has_value() && !s.plateInput().has_value(),
          "2E.2: no mesh gives no run inputs");
  }
  // (c) demo1: cycleRunInputs() then beginRunCycle().
  {
    AppState s;
    loadE2E2Fixture(s, designsDir, "demo1-r290-chiller.json");
    s.setAmbient(296.0, 0.55);
    s.compileErrors = {"sentinel"};
    const RunSideEffects before = sideEffectsOf(s);
    const CompileOutput out = s.cycleRunInputs();
    expectNoSideEffects(before, s, "2E.2 (c) cycleRunInputs");
    check(out.spec.has_value() && out.errors.empty(), "2E.2 (c): demo1 compiles");
    check(out.spec && out.spec->ambient.has_value() && out.spec->ambient->T == 296.0 &&
              out.spec->ambient->relHumidity == std::optional<double>(0.55),
          "2E.2 (c): cycleRunInputs attaches the ambient");
    const std::optional<CycleRunRequest> req = s.beginRunCycle();
    check(req.has_value(), "2E.2 (c): beginRunCycle admits the run");
    check(req && out.spec && nlohmann::json(req->spec).dump() == nlohmann::json(*out.spec).dump(),
          "2E.2 (c): the cycle spec matches the request, ambient included");
    check(s.compileErrors == out.errors, "2E.2 (c): beginRunCycle still writes compileErrors");
  }
  // (c') A graph that does not compile: the accessor reports the errors without writing them;
  // beginRunCycle writes the same errors and admits nothing.
  {
    AppState s;
    s.engineReady({});
    const DemoDesign* demo = findDemo("r290-chiller-1kw");
    if (demo != nullptr) {
      std::vector<PartNode> nodes = demo->nodes;
      nodes.pop_back();
      s.setGraph(nodes, {});
    }
    s.compileErrors.clear();
    const CompileOutput out = s.cycleRunInputs();
    check(!out.spec.has_value() && !out.errors.empty() && s.compileErrors.empty(),
          "2E.2 (c'): cycleRunInputs reports compile errors without writing compileErrors");
    check(!s.beginRunCycle().has_value() && s.compileErrors == out.errors &&
              !s.engineCoordinator.active.has_value(),
          "2E.2 (c'): beginRunCycle writes the same errors and claims nothing");
  }
}

// ---- N8/W1: workshop section coupling (loadDesign reify + serializeDesign patch guard) ------
void workshopSectionCoupling(const fs::path& designsDir) {
  using ojson = nlohmann::ordered_json;

  // 1. segmented-suction-v4.json carries an EMPTY workshop section: loadDesign reifies the
  //    empty state (selection/collisions reset too) and the unedited serialize stays
  //    byte-identical to the canonical save() — patchWorkshop's guard step (a) holds.
  {
    const fs::path path = designsDir / "segmented-suction-v4.json";
    check(fs::exists(path), "workshop: fixture present", path.string());
    const std::string text = readFile(path);
    AppState s;
    auto r = s.loadDesign(text);
    check(r.ok, "workshop: fixture loads", r.error);
    check(s.workshop.transforms.empty() && s.workshop.routes.empty() &&
              !s.workshop.selected.has_value() && s.workshop.collisions.empty(),
          "workshop: empty file section reifies to the empty state");
    DesignFile ref;
    check(ref.open(text).ok, "workshop: fixture re-opens for the canonical save");
    check(s.serializeDesign() == ref.save(),
          "workshop: unedited serialize byte-equals DesignFile::save()");
  }

  // 2. A web-authored design carrying real transforms+routes: loadDesign adopts them and an
  //    UNVISITED serialize is byte-identical (guard step (a) on a non-empty section). The
  //    graph half of the fixture is generated from a seed store so the ambient/plate sections
  //    match state defaults; the workshop subtree is spliced in verbatim (web-shaped,
  //    integer rotationY token included — a rewrite would restamp it 0.0 and fail the gate).
  {
    AppState seed;
    const std::string comp = seed.addPart(PartKind::Compressor, Vec2{0, 0});
    const std::string cond = seed.addPart(PartKind::Condenser, Vec2{100, 0});
    seed.onConnect(Connection{comp, cond, std::string("out"), std::string("in")});
    check(seed.edges.size() == 1, "workshop: seed edge exists");
    const std::string edgeId = seed.edges[0].id;

    ojson doc = ojson::parse(seed.serializeDesign());
    ojson transforms = ojson::object();
    transforms[comp] = ojson::parse(R"({"position":[-1.2,0,0],"rotationY":0})");
    transforms[cond] = ojson::parse(R"({"position":[0.25,0,0.5],"rotationY":1.5707963267948966})");
    doc["workshop"]["transforms"] = std::move(transforms);
    doc["workshop"]["routes"][edgeId] = ojson::parse(
        R"({"waypoints":[[0.1,0.2,0.3],[0.4,0.5,0.6]],"gaugeId":"5/8","autoRouted":false})");
    const std::string fixture = doc.dump(2);

    AppState s;
    auto r = s.loadDesign(fixture);
    check(r.ok, "workshop: authored fixture loads", r.error);
    check(s.workshop.transforms.size() == 2 && s.workshop.routes.size() == 1,
          "workshop: transforms+routes adopted");
    const PartTransform* t = s.workshop.transforms.find(cond);
    check(t != nullptr && t->position == std::array<double, 3>{0.25, 0, 0.5} &&
              t->rotationY == 1.5707963267948966,
          "workshop: transform values adopted verbatim");
    const TubeRoute* route = s.workshop.routes.find(edgeId);
    check(route != nullptr && route->waypoints.size() == 2 &&
              route->waypoints[1] == std::array<double, 3>{0.4, 0.5, 0.6} &&
              route->gaugeId == "5/8" && !route->autoRouted,
          "workshop: route values adopted verbatim");

    DesignFile ref;
    check(ref.open(fixture).ok, "workshop: authored fixture re-opens");
    check(s.serializeDesign() == ref.save(),
          "workshop: unvisited authored design serialize is byte-identical");
  }
}

// E8/α (D-E8-8): the meshed-IHS slab + split TIMs round-trip through serializeDesign / loadDesign
// byte-identically (with AND without the slab), mirror of the web designFile.test round-trip.
void ihsBlockRoundTrips() {
  {
    AppState s;
    s.plate.ihsBlock = IhsBlockSpec{0.01, 0.01, 0.04, 0.04, 3.0};
    s.plate.load.sources.clear();
    HeatSourceRect r{0.025, 0.025, 0.01, 0.01, 200.0, std::string("die")};
    r.tim1R = 5.0;
    r.tim2R = 3.0;
    s.plate.load.sources.push_back(r);
    const std::string saved = s.serializeDesign();
    check(saved.find("\"ihsBlock\"") != std::string::npos, "ihs: ihsBlock serialized", saved);
    check(saved.find("\"tim1R\": 5") != std::string::npos, "ihs: tim1R rides the raw load", saved);
    check(saved.find("\"thicknessMm\": 3") != std::string::npos, "ihs: thicknessMm serialized");
    AppState re;
    check(re.loadDesign(saved).ok, "ihs: reload ok");
    check(re.plate.ihsBlock.has_value() && re.plate.ihsBlock->thicknessMm == 3.0,
          "ihs: slab adopted on load");
    check(!re.plate.load.sources.empty() && re.plate.load.sources[0].tim1R.has_value() &&
              *re.plate.load.sources[0].tim1R == 5.0,
          "ihs: tim1R adopted on load");
    check(re.serializeDesign() == saved, "ihs: serialize byte-idempotent through a reload");
  }
  {
    // Absent slab ⇒ no key emitted (pre-E8 designs stay byte-identical); loading a no-slab design
    // over a with-slab state CLEARS the stale slab (load authoritative).
    AppState s;
    check(s.serializeDesign().find("ihsBlock") == std::string::npos,
          "ihs: absent ⇒ no ihsBlock key");
    s.plate.ihsBlock = IhsBlockSpec{0, 0, 0.01, 0.01, 2.0};
    const std::string noSlab = AppState{}.serializeDesign();
    check(s.loadDesign(noSlab).ok, "ihs: load a no-slab design over a with-slab state");
    check(!s.plate.ihsBlock.has_value(), "ihs: loading a no-slab design clears the stale slab");
  }
  {
    // E8/α review persistence MAJOR-1: preset apply is AUTHORITATIVE for the slab — a stale
    // ihsBlock (from a loaded slab-bearing design) must never leak a phantom lid into a preset.
    // Sequence: slab in state → loadPlateDesignPreset → cleared, input carries none, save clean.
    AppState s;
    s.plate.ihsBlock = IhsBlockSpec{0.01, 0.01, 0.04, 0.04, 3.0};
    s.loadPlateDesignPreset("waterblock");
    check(!s.plate.ihsBlock.has_value(), "ihs preset: apply clears the stale slab");
    const std::optional<PlateSimInput> in = s.plateInput();
    check(in.has_value() && !in->ihsBlock.has_value(),
          "ihs preset: the derived input carries no phantom slab");
    check(s.serializeDesign().find("ihsBlock") == std::string::npos,
          "ihs preset: serialization is clean after the preset");
  }
  {
    // E9 (D-E9-7/12), the same authority rule for the transient state. The dangerous half is the
    // SEPARATE label-keyed profile store: every shipped preset labels its single source "die", so
    // a leaked profile resolves against the preset's own die, emits no TRANSIENT_PROFILE_UNMATCHED,
    // and silently drives it with the previous design's schedule — then serializeDesign re-attaches
    // it by label.
    AppState s;
    PlateTransientConfig cfg;
    cfg.durationS = 300.0;
    cfg.dtMaxS = 0.5;
    s.plate.transient = cfg;
    PlateSourcePowerProfile prof;
    prof.label = "die";
    prof.breakpoints = {{0.0, 200.0}, {10.0, 500.0}};
    s.plate.transientProfiles = {prof};
    s.loadPlateDesignPreset("waterblock");
    check(!s.plate.transient.has_value(), "transient preset: apply clears the stale spec");
    check(s.plate.transientProfiles.empty(),
          "transient preset: apply clears the stale label-keyed profiles");
    const std::string saved = s.serializeDesign();
    check(saved.find("\"transient\"") == std::string::npos,
          "transient preset: serialization emits no transient block after the preset");
    check(saved.find("powerProfile") == std::string::npos,
          "transient preset: serialization re-attaches no per-source powerProfile");
  }
  {
    // E8/α review persistence MINOR-1: malformed persisted values are REJECTED, mirroring the
    // web sanitize paths — a malformed slab stays absent; a malformed tim split drops the whole
    // load-map field (the get<LoadMap> catch), like sanitizeLoadMap returning null.
    AppState s;
    const auto load = [&](const char* plateBody) {
      return s.loadDesign(std::string(R"json({"version": 5, "app": "cryo-studio", "nodes": [],
        "edges": [], "plate": {)json") + plateBody + "}}");
    };
    check(load(R"("ihsBlock": {"x": 0, "y": 0, "w": 1, "d": 1, "thicknessMm": "bad"})").ok,
          "ihs malformed: slab design still loads");
    check(!s.plate.ihsBlock.has_value(), "ihs malformed: non-finite thicknessMm rejects the slab");
    AppState s2;
    const std::string defaultLoadJson = [] {
      AppState fresh;
      return nlohmann::json::parse(fresh.serializeDesign())["plate"]["load"].dump();
    }();
    check(s2.loadDesign(std::string(R"json({"version": 5, "app": "cryo-studio", "nodes": [],
        "edges": [], "plate": {"load": {"sources": [{"x": 0, "y": 0, "w": 1, "d": 1,
        "power": 1, "tim1R": "bad"}]}}})json")).ok,
          "ihs malformed: tim-split design still loads");
    check(nlohmann::json::parse(s2.serializeDesign())["plate"]["load"].dump() == defaultLoadJson,
          "ihs malformed: a malformed tim split drops the whole load-map field (default kept)");
  }
}

// E14 (D-E14-6): the app writer and document patcher both own the optional source face. The
// core ADL adapter alone is insufficient: a fresh or renamed source has no document node from
// which an omitted face could survive as an extension.
void loadSourceFaceRoundTrips() {
  using ojson = nlohmann::ordered_json;
  const std::array<LoadFaceDir, 6> faces = {
      LoadFaceDir::NegX, LoadFaceDir::PosX, LoadFaceDir::NegY,
      LoadFaceDir::PosY, LoadFaceDir::NegZ, LoadFaceDir::PosZ};
  for (const LoadFaceDir face : faces) {
    AppState fresh;
    HeatSourceRect source{0, 0, 0.01, 0.01, 100, std::string("die")};
    source.face = face;
    fresh.plate.load.sources = {source};
    const std::string saved = fresh.serializeDesign();
    const ojson doc = ojson::parse(saved);
    check(doc.at("plate").at("load").at("sources").at(0).value("face", "") ==
              std::string(toString(face)),
          std::string("source face: fresh source persists ") + toString(face));
    AppState reloaded;
    check(reloaded.loadDesign(saved).ok && reloaded.plate.load.sources.size() == 1 &&
              reloaded.plate.load.sources[0].face == face,
          std::string("source face: fresh source reloads ") + toString(face));
    check(reloaded.serializeDesign() == saved,
          std::string("source face: byte-idempotent for ") + toString(face));
  }

  AppState untagged;
  untagged.plate.load.sources = {
      HeatSourceRect{0, 0, 0.01, 0.01, 100, std::string("die")}};
  const std::string absent = untagged.serializeDesign();
  ojson authored = ojson::parse(absent);
  check(!authored.at("plate").at("load").at("sources").at(0).contains("face"),
        "source face: an untagged source emits no face key");
  AppState absentReload;
  check(absentReload.loadDesign(absent).ok &&
            !absentReload.plate.load.sources[0].face.has_value() &&
            absentReload.serializeDesign() == absent,
        "source face: absent stays absent and byte-identical through reload");

  authored["plate"]["load"]["sources"][0]["foreignSource"] =
      ojson{{"keep", "source-extension"}};
  const ojson foreign = authored["plate"]["load"]["sources"][0]["foreignSource"];
  AppState added;
  check(added.loadDesign(authored.dump(2)).ok,
        "source face: untagged document with extension loads");
  added.plate.load.sources[0].face = LoadFaceDir::PosZ;
  const ojson addedDoc = ojson::parse(added.serializeDesign());
  const ojson& addedSource = addedDoc.at("plate").at("load").at("sources").at(0);
  check(addedSource.value("face", "") == "+z" && addedSource.at("foreignSource") == foreign,
        "source face: adding a face patches the document while preserving extensions");

  authored["plate"]["load"]["sources"][0]["face"] = "+z";
  const std::string withFace = authored.dump(2);
  AppState changed;
  check(changed.loadDesign(withFace).ok &&
            changed.plate.load.sources[0].face == LoadFaceDir::PosZ,
        "source face: tagged document reifies the face");
  check(changed.serializeDesign() == withFace,
        "source face: untouched tagged document stays byte-identical with foreign keys");
  changed.plate.load.sources[0].face = LoadFaceDir::NegX;
  const ojson changedDoc = ojson::parse(changed.serializeDesign());
  const ojson& changedSource = changedDoc.at("plate").at("load").at("sources").at(0);
  check(changedSource.value("face", "") == "-x" &&
            changedSource.at("foreignSource") == foreign,
        "source face: changing a face replaces the old value and preserves extensions");

  AppState cleared;
  check(cleared.loadDesign(withFace).ok, "source face: clear fixture loads");
  cleared.plate.load.sources[0].face.reset();
  const std::string clearedSaved = cleared.serializeDesign();
  const ojson clearedDoc = ojson::parse(clearedSaved);
  const ojson& clearedSource = clearedDoc.at("plate").at("load").at("sources").at(0);
  check(!clearedSource.contains("face") && clearedSource.at("foreignSource") == foreign,
        "source face: clearing erases the owned key and preserves extensions");
  AppState clearedReload;
  check(clearedReload.loadDesign(clearedSaved).ok &&
            !clearedReload.plate.load.sources[0].face.has_value(),
        "source face: clearing survives reload as the legacy underside placement");

  AppState renamed;
  check(renamed.loadDesign(withFace).ok, "source face: rename fixture loads");
  renamed.plate.load.sources[0].label = "renamed die";
  const std::string renamedSaved = renamed.serializeDesign();
  const ojson renamedDoc = ojson::parse(renamedSaved);
  const ojson& renamedSource = renamedDoc.at("plate").at("load").at("sources").at(0);
  check(renamedSource.value("face", "") == "+z" &&
            renamedSource.at("label") == "renamed die",
        "source face: renaming a labeled source retains its modeled face");
  AppState renamedReload;
  check(renamedReload.loadDesign(renamedSaved).ok &&
            renamedReload.plate.load.sources[0].face == LoadFaceDir::PosZ,
        "source face: renamed source reopens on its original face");
}

// Open-core compatibility: editing a modeled native plate field must not destructively rewrite
// extensions the native app does not model. This exercises all three preservation levels, nested
// modeled objects, plus source deletion/reordering through the label-first matching policy.
void unknownPlateKeysSurviveKnownEdits() {
  const std::string authored = R"json({
    "version": 5,
    "app": "cryo-studio",
    "nodes": [],
    "edges": [],
    "plate": {
      "hCoolant": 250,
      "foreignPlate": {"owner": "web-next", "keep": [1, true]},
      "material": {
        "name": "Copper",
        "k": 390,
        "foreignMaterial": {"temper": "H02"}
      },
      "load": {
        "foreignLoad": {"extensionVersion": 7},
        "sources": [{
          "x": 0,
          "y": 0,
          "w": 0.01,
          "d": 0.01,
          "power": 100,
          "label": "first",
          "foreignSource": {"calibration": "first"},
          "vendorHint": "retain-first"
        }, {
          "x": 0.02,
          "y": 0,
          "w": 0.01,
          "d": 0.01,
          "power": 200,
          "label": "second",
          "foreignSource": {"calibration": "second"},
          "vendorHint": "retain-second",
          "tec": {
            "qMax": 20,
            "dtMax": 60,
            "iMax": 4,
            "vMax": 10,
            "thRef": 300,
            "current": 2,
            "foreignTec": "keep-tec"
          },
          "powerProfile": {
            "breakpoints": [{
              "tS": 0,
              "powerW": 200,
              "foreignBreakpoint": "bp-at-0"
            }, {
              "tS": 5,
              "powerW": 300,
              "foreignBreakpoint": "bp-at-5"
            }],
            "foreignPowerProfile": {"keep": "profile-extension"}
          }
        }]
      },
      "channels": {
        "enabled": false,
        "foreignChannels": {"owner": "web-next"},
        "inlet": {
          "shape": "box",
          "min": [0, 0, 0],
          "max": [0.01, 0.01, 0.01],
          "foreignPort": "keep-port"
        }
      },
      "transient": {
        "durationS": 20,
        "foreignTransient": "keep-transient",
        "step": {
          "dtMaxS": 0.5,
          "foreignStep": {"keep": true}
        },
        "frames": {
          "keepPeak": true,
          "foreignFrames": ["keep"]
        }
      },
      "meshImport": {
        "foreignMeshImport": {"keep": "mesh-extension"}
      }
    }
  })json";

  AppState state;
  const auto loaded = state.loadDesign(authored);
  check(loaded.ok, "unknown-key preservation: authored design loads", loaded.error);
  check(state.plate.load.sources.size() == 2,
        "unknown-key preservation: modeled sources were reified");
  if (!loaded.ok || state.plate.load.sources.size() != 2) return;

  // Delete the first source. The second's unique label must select its original document node,
  // so its foreign source fields do not become attached to (or disappear with) the first source.
  state.plate.hCoolant = 321.0;
  state.plate.load.sources.erase(state.plate.load.sources.begin());
  state.plate.load.sources[0].power = 222.0;
  const nlohmann::json saved = nlohmann::json::parse(state.serializeDesign());
  const nlohmann::json& plate = saved.at("plate");
  const nlohmann::json& savedSource = plate.at("load").at("sources").at(0);
  check(plate.at("hCoolant") == 321.0,
        "unknown-key preservation: modeled plate field updates");
  check(savedSource.at("label") == "second" && savedSource.at("power") == 222.0,
        "unknown-key preservation: deletion keeps the surviving modeled source");
  check(savedSource.at("foreignSource") ==
            nlohmann::json::parse(R"({"calibration":"second"})"),
        "unknown-key preservation: deletion retains the surviving source extension");
  check(savedSource.at("vendorHint") == "retain-second",
        "unknown-key preservation: deletion retains source scalar extension");
  check(savedSource.at("tec").at("foreignTec") == "keep-tec",
        "unknown-key preservation: nested TEC extension survives");
  check(savedSource.at("powerProfile").at("foreignPowerProfile") ==
            nlohmann::json::parse(R"({"keep":"profile-extension"})"),
        "unknown-key preservation: nested power-profile extension survives");
  check(savedSource.at("powerProfile").at("breakpoints").at(0).at("foreignBreakpoint") ==
            "bp-at-0",
        "unknown-key preservation: nested breakpoint extension survives");

  check(plate.at("foreignPlate") ==
            nlohmann::json::parse(R"({"owner":"web-next","keep":[1,true]})"),
        "unknown-key preservation: plate extension survives");
  check(plate.at("material").at("foreignMaterial") ==
            nlohmann::json::parse(R"({"temper":"H02"})"),
        "unknown-key preservation: material extension survives");
  check(plate.at("load").at("foreignLoad") ==
            nlohmann::json::parse(R"({"extensionVersion":7})"),
        "unknown-key preservation: load extension survives");
  check(plate.at("channels").at("foreignChannels") ==
            nlohmann::json::parse(R"({"owner":"web-next"})"),
        "unknown-key preservation: channels extension survives");
  check(plate.at("channels").at("inlet").at("foreignPort") == "keep-port",
        "unknown-key preservation: port extension survives");
  check(plate.at("transient").at("foreignTransient") == "keep-transient",
        "unknown-key preservation: transient extension survives");
  check(plate.at("transient").at("step").at("foreignStep") ==
            nlohmann::json::parse(R"({"keep":true})"),
        "unknown-key preservation: transient step extension survives");
  check(plate.at("transient").at("frames").at("foreignFrames") ==
            nlohmann::json::parse(R"(["keep"])"),
        "unknown-key preservation: transient frames extension survives");
  check(plate.at("meshImport").at("foreignMeshImport") ==
            nlohmann::json::parse(R"({"keep":"mesh-extension"})"),
        "unknown-key preservation: mesh-import extension survives");

  // Reordering unique labels must move the extension with its source rather than with the slot.
  AppState reordered;
  const auto reorderLoaded = reordered.loadDesign(authored);
  check(reorderLoaded.ok, "unknown-key preservation: reorder fixture loads", reorderLoaded.error);
  if (!reorderLoaded.ok || reordered.plate.load.sources.size() != 2) return;
  std::swap(reordered.plate.load.sources[0], reordered.plate.load.sources[1]);
  const nlohmann::json reorderSaved = nlohmann::json::parse(reordered.serializeDesign());
  const nlohmann::json& reorderedSources = reorderSaved.at("plate").at("load").at("sources");
  check(reorderedSources.at(0).at("label") == "second" &&
            reorderedSources.at(0).at("vendorHint") == "retain-second" &&
            reorderedSources.at(1).at("label") == "first" &&
            reorderedSources.at(1).at("vendorHint") == "retain-first",
        "unknown-key preservation: unique labels carry source extensions through a reorder");

  // Deleting one labeled source while adding a fresh-labeled one in the same save must NOT donate
  // the deleted source's document node (and its extensions) to the newcomer: a desired source
  // whose unique label is absent from the document is NEW, not a positional heir.
  AppState deleteAdd;
  const auto deleteAddLoaded = deleteAdd.loadDesign(authored);
  check(deleteAddLoaded.ok, "unknown-key preservation: delete+add fixture loads",
        deleteAddLoaded.error);
  if (!deleteAddLoaded.ok || deleteAdd.plate.load.sources.size() != 2) return;
  deleteAdd.plate.load.sources.erase(deleteAdd.plate.load.sources.begin() + 1);
  deleteAdd.plate.load.sources.push_back(
      HeatSourceRect{0.04, 0, 0.01, 0.01, 50, std::string("third")});
  const nlohmann::json deleteAddSaved = nlohmann::json::parse(deleteAdd.serializeDesign());
  const nlohmann::json& deleteAddSources = deleteAddSaved.at("plate").at("load").at("sources");
  check(deleteAddSources.size() == 2 && deleteAddSources.at(0).at("label") == "first" &&
            deleteAddSources.at(1).at("label") == "third",
        "unknown-key preservation: delete+add keeps the modeled source list");
  check(!deleteAddSources.at(1).contains("foreignSource") &&
            !deleteAddSources.at(1).contains("vendorHint") &&
            !deleteAddSources.at(1).contains("tec") &&
            !deleteAddSources.at(1).contains("powerProfile"),
        "unknown-key preservation: a deleted source's extensions never migrate to a new label");
  check(deleteAddSources.at(0).at("vendorHint") == "retain-first",
        "unknown-key preservation: delete+add leaves the untouched source's extension in place");

  // Deleting the first breakpoint must re-key the survivor by its unique tS, not by slot: the
  // surviving tS=5 breakpoint keeps ITS extension and never inherits the deleted one's.
  AppState bpDelete;
  const auto bpLoaded = bpDelete.loadDesign(authored);
  check(bpLoaded.ok, "unknown-key preservation: breakpoint fixture loads", bpLoaded.error);
  if (!bpLoaded.ok || bpDelete.plate.transientProfiles.size() != 1 ||
      bpDelete.plate.transientProfiles[0].breakpoints.size() != 2) {
    check(false, "unknown-key preservation: breakpoint fixture reifies one 2-point profile");
    return;
  }
  bpDelete.plate.transientProfiles[0].breakpoints.erase(
      bpDelete.plate.transientProfiles[0].breakpoints.begin());
  const nlohmann::json bpSaved = nlohmann::json::parse(bpDelete.serializeDesign());
  const nlohmann::json& bpArr =
      bpSaved.at("plate").at("load").at("sources").at(1).at("powerProfile").at("breakpoints");
  check(bpArr.size() == 1 && bpArr.at(0).at("tS") == 5.0 &&
            bpArr.at(0).at("foreignBreakpoint") == "bp-at-5",
        "unknown-key preservation: breakpoint deletion re-keys extensions by tS, not position");
}

// ============================================================================================
// E13/P2 (D-E13-17) — the persisted `plate.loop` block and the SEPARATE loop Run path.
// Acceptance (xi): slot/key order, canonical forms, load-authority, preset clear, malformed ⇒
// absent, the blocker strings, the begin/finish/fail revision gate, the hottest-station alias
// and applyPlateLoopToLoop.
// ============================================================================================
PlateLoopUI manualLoopUi(int branches, int stations) {
  PlateLoopUI ui;
  ui.enabled = true;
  ui.branches = branches;
  ui.stationsPerBranch = stations;
  ui.source = LoopInletSource::Manual;
  ui.fluidManual = "R134a";
  ui.phaseManual = LoopPhase::TwoPhase;
  ui.mdotManual = 0.02;
  ui.pressureManual = 3e5;
  ui.qualityManual = 0.2;
  ui.temperatureManual = 300.0;
  return ui;
}

void plateLoopPersistence() {
  // A design with NO loop writes no key (absent ⇒ byte-identical to every pre-E13/P2 design).
  {
    AppState s;
    check(s.serializeDesign().find("\"loop\"") == std::string::npos,
          "loop: absent ⇒ no `loop` key");
  }
  // The authored 2 × 2 block round-trips with exactly the spec'd keys, AT THE SLOT after
  // `interfaces` and before `transient`.
  {
    AppState s;
    SourceBodySpec body;
    body.id = "die 1";
    body.x = 0.01;
    body.y = 0.01;
    body.w = 0.016;
    body.d = 0.016;
    body.h = 0.002;
    body.power = 100.0;
    s.plate.sourceBodies = {body};
    s.plate.interfaces = {InterfaceSpec{"die 1", "plate", 5.0, std::nullopt, std::nullopt}};
    PlateTransientConfig tc;
    tc.durationS = 300.0;
    tc.dtMaxS = 0.5;
    s.plate.transient = tc;
    PlateLoopUI ui = manualLoopUi(2, 2);
    ui.powerScales = {1.0, 1.0, 1.5, 1.5};
    s.plate.loop = ui;

    const std::string saved = s.serializeDesign();
    const nlohmann::ordered_json doc = nlohmann::ordered_json::parse(saved);
    std::vector<std::string> plateKeys;
    for (auto it = doc.at("plate").begin(); it != doc.at("plate").end(); ++it) {
      plateKeys.push_back(it.key());
    }
    const auto at = [&](const char* k) {
      return std::find(plateKeys.begin(), plateKeys.end(), std::string(k)) - plateKeys.begin();
    };
    check(at("interfaces") + 1 == at("loop") && at("loop") + 1 == at("transient"),
          "loop: the block sits between `interfaces` and `transient` in the writer's order");

    std::vector<std::string> loopKeys;
    for (auto it = doc.at("plate").at("loop").begin(); it != doc.at("plate").at("loop").end();
         ++it) {
      loopKeys.push_back(it.key());
    }
    check(loopKeys == std::vector<std::string>{"enabled", "branches", "stationsPerBranch",
                                               "inlet", "powerScales"},
          "loop: the block's key order is enabled/branches/stationsPerBranch/inlet/powerScales");
    std::vector<std::string> inletKeys;
    const nlohmann::ordered_json& inletJson = doc.at("plate").at("loop").at("inlet");
    for (auto it = inletJson.begin(); it != inletJson.end(); ++it) inletKeys.push_back(it.key());
    check(inletKeys == std::vector<std::string>{"source", "fluid", "phase", "mdotTotal",
                                                "pressure", "quality", "temperature"},
          "loop: every manual inlet key persists, in the writer's order");
    check(inletJson.at("source") == "manual" && inletJson.at("fluid") == "R134a" &&
              inletJson.at("phase") == "twoPhase" && inletJson.at("mdotTotal") == 0.02 &&
              inletJson.at("pressure") == 300000.0 && inletJson.at("quality") == 0.2 &&
              inletJson.at("temperature") == 300.0,
          "loop: the inlet values persist verbatim (SI)");
    check(doc.at("plate").at("loop").at("powerScales") ==
              nlohmann::ordered_json::array({1.0, 1.0, 1.5, 1.5}),
          "loop: a non-canonical scale vector persists branch-major");

    AppState re;
    check(re.loadDesign(saved).ok, "loop: reload ok");
    check(re.plate.loop.has_value() && re.plate.loop->branches == 2 &&
              re.plate.loop->stationsPerBranch == 2 &&
              re.plate.loop->source == LoopInletSource::Manual &&
              re.plate.loop->phaseManual == LoopPhase::TwoPhase &&
              re.plate.loop->mdotManual == 0.02 && re.plate.loop->pressureManual == 300000.0 &&
              re.plate.loop->qualityManual == 0.2 && re.plate.loop->temperatureManual == 300.0 &&
              re.plate.loop->powerScales == std::vector<double>{1.0, 1.0, 1.5, 1.5} &&
              re.plate.loop->e0Reference == E0Reference::Inlet,
          "loop: the whole block adopts on load");
    check(re.serializeDesign() == saved, "loop: serialize is byte-idempotent through a reload");
  }
  // All-ones scales canonicalize to NO key; `e0Reference` is present-IFF Mean.
  {
    AppState s;
    PlateLoopUI ui = manualLoopUi(2, 2);
    ui.powerScales = {1.0, 1.0, 1.0, 1.0};
    s.plate.loop = ui;
    const std::string saved = s.serializeDesign();
    check(saved.find("powerScales") == std::string::npos,
          "loop: an all-ones scale vector emits NO powerScales key");
    check(saved.find("e0Reference") == std::string::npos,
          "loop: e0Reference is absent under the Inlet default");
    s.plate.loop->e0Reference = E0Reference::Mean;
    const std::string mean = s.serializeDesign();
    check(mean.find("\"e0Reference\": \"mean\"") != std::string::npos,
          "loop: e0Reference is written present-IFF Mean", mean);
    AppState re;
    check(re.loadDesign(mean).ok && re.plate.loop.has_value() &&
              re.plate.loop->e0Reference == E0Reference::Mean &&
              re.plate.loop->powerScales.empty(),
          "loop: the Mean reference and the canonical empty scale vector adopt on load");
  }
  // Load authority: a design WITHOUT the key clears a stale loop; preset apply clears it too.
  {
    AppState s;
    s.plate.loop = manualLoopUi(2, 1);
    const std::string noLoop = AppState{}.serializeDesign();
    check(s.loadDesign(noLoop).ok, "loop: load a no-loop design over a with-loop state");
    check(!s.plate.loop.has_value(), "loop: loading a no-loop design CLEARS the stale block");
    s.plate.loop = manualLoopUi(2, 1);
    s.loadPlateDesignPreset("waterblock");
    check(!s.plate.loop.has_value(), "loop preset: apply clears the stale block");
    check(s.serializeDesign().find("\"loop\"") == std::string::npos,
          "loop preset: serialization is clean after the preset");
  }
  // Malformed ⇒ absent (the ihsBlock rule), one arm per validated field.
  {
    AppState s;
    const auto loadPlate = [&](const char* plateBody) {
      return s.loadDesign(std::string(R"json({"version": 5, "app": "cryo-studio", "nodes": [],
        "edges": [], "plate": {)json") +
                          plateBody + "}}");
    };
    const char* kGood =
        R"json("loop": {"enabled": true, "branches": 1, "stationsPerBranch": 1,
         "inlet": {"source": "manual", "fluid": "R134a", "phase": "twoPhase",
                   "mdotTotal": 0.02, "pressure": 300000, "quality": 0.2, "temperature": 300}})json";
    check(loadPlate(kGood).ok && s.plate.loop.has_value(),
          "loop malformed: the control block IS adopted");
    struct Arm {
      const char* body;
      const char* why;
    };
    const Arm arms[] = {
        {R"json("loop": 7)json", "a non-object loop"},
        {R"json("loop": {"branches": 1, "stationsPerBranch": 1, "inlet": {}})json",
         "a loop with no `enabled`"},
        {R"json("loop": {"enabled": true, "branches": 0, "stationsPerBranch": 1,
          "inlet": {"source": "manual", "fluid": "R134a", "phase": "twoPhase",
                    "mdotTotal": 0.02, "pressure": 300000, "quality": 0.2, "temperature": 300}})json",
         "branches below 1"},
        {R"json("loop": {"enabled": true, "branches": 17, "stationsPerBranch": 1,
          "inlet": {"source": "manual", "fluid": "R134a", "phase": "twoPhase",
                    "mdotTotal": 0.02, "pressure": 300000, "quality": 0.2, "temperature": 300}})json",
         "branches above the ceiling"},
        {R"json("loop": {"enabled": true, "branches": 1, "stationsPerBranch": 9,
          "inlet": {"source": "manual", "fluid": "R134a", "phase": "twoPhase",
                    "mdotTotal": 0.02, "pressure": 300000, "quality": 0.2, "temperature": 300}})json",
         "stationsPerBranch above the ceiling"},
        {R"json("loop": {"enabled": true, "branches": 1.5, "stationsPerBranch": 1,
          "inlet": {"source": "manual", "fluid": "R134a", "phase": "twoPhase",
                    "mdotTotal": 0.02, "pressure": 300000, "quality": 0.2, "temperature": 300}})json",
         "a non-integral branch count"},
        {R"json("loop": {"enabled": true, "branches": 1, "stationsPerBranch": 1,
          "inlet": {"source": "whatever", "fluid": "R134a", "phase": "twoPhase",
                    "mdotTotal": 0.02, "pressure": 300000, "quality": 0.2, "temperature": 300}})json",
         "an unknown inlet source"},
        {R"json("loop": {"enabled": true, "branches": 1, "stationsPerBranch": 1,
          "inlet": {"source": "manual", "fluid": "R134a", "phase": "supercritical",
                    "mdotTotal": 0.02, "pressure": 300000, "quality": 0.2, "temperature": 300}})json",
         "a supercritical phase (P2b, refused at the app boundary)"},
        {R"json("loop": {"enabled": true, "branches": 1, "stationsPerBranch": 1,
          "inlet": {"source": "manual", "fluid": "R134a", "phase": "twoPhase",
                    "mdotTotal": 0, "pressure": 300000, "quality": 0.2, "temperature": 300}})json",
         "a non-positive mdotTotal"},
        {R"json("loop": {"enabled": true, "branches": 1, "stationsPerBranch": 1,
          "inlet": {"source": "manual", "fluid": "R134a", "phase": "twoPhase",
                    "mdotTotal": 0.02, "pressure": 300000, "quality": 1.5, "temperature": 300}})json",
         "a quality outside [0, 1]"},
        {R"json("loop": {"enabled": true, "branches": 2, "stationsPerBranch": 1,
          "inlet": {"source": "manual", "fluid": "R134a", "phase": "twoPhase",
                    "mdotTotal": 0.02, "pressure": 300000, "quality": 0.2, "temperature": 300},
          "powerScales": [1, 1, 1]})json",
         "a powerScales length that is not B*S"},
        {R"json("loop": {"enabled": true, "branches": 2, "stationsPerBranch": 1,
          "inlet": {"source": "manual", "fluid": "R134a", "phase": "twoPhase",
                    "mdotTotal": 0.02, "pressure": 300000, "quality": 0.2, "temperature": 300},
          "powerScales": [1, -1]})json",
         "a non-positive power scale"},
    };
    for (const Arm& arm : arms) {
      const auto res = loadPlate(arm.body);
      check(res.ok && !s.plate.loop.has_value(),
            std::string("loop malformed ⇒ absent: ") + arm.why);
      check(loadPlate(kGood).ok && s.plate.loop.has_value(), "loop malformed: re-arm the control");
    }
  }
}

void plateLoopInletAndBlocker() {
  // Manual: the authored keys ride through; the quality is CLAMPED and rides only for TwoPhase,
  // the temperature only for SinglePhase (the prep resolves exactly one of them).
  {
    AppState s;
    PlateLoopUI ui = manualLoopUi(1, 1);
    ui.qualityManual = 1.4;  // out of range in the store ⇒ clamped at the engine boundary
    s.plate.loop = ui;
    const std::optional<PlateLoopInlet> inlet = s.effectiveLoopInlet();
    check(inlet.has_value() && inlet->fluid == "R134a" && inlet->phase == LoopPhase::TwoPhase &&
              inlet->mdotTotal == 0.02 && inlet->pressure == 300000.0 && inlet->enthalpy == 0.0 &&
              inlet->quality == std::optional<double>(1.0) && !inlet->temperature.has_value(),
          "effectiveLoopInlet manual/twoPhase: quality clamped, no temperature, enthalpy 0");
    s.plate.loop->phaseManual = LoopPhase::SinglePhase;
    const std::optional<PlateLoopInlet> sp = s.effectiveLoopInlet();
    check(sp.has_value() && sp->phase == LoopPhase::SinglePhase && !sp->quality.has_value() &&
              sp->temperature == std::optional<double>(300.0),
          "effectiveLoopInlet manual/singlePhase: temperature carried, no quality");
    s.plate.loop->mdotManual = 0.0;
    check(!s.effectiveLoopInlet().has_value(),
          "effectiveLoopInlet refuses a non-positive mass flow");
  }
  // FromCycle: loops[0].refrigerant/massFlow + state point '4' P/h + temperature = loops[0].Te.
  {
    AppState s;
    PlateLoopUI ui = manualLoopUi(1, 1);
    ui.source = LoopInletSource::FromCycle;
    s.plate.loop = ui;
    check(!s.effectiveLoopInlet().has_value(),
          "effectiveLoopInlet fromCycle without a solved cycle ⇒ nullopt");
    auto res = std::make_shared<SystemResult>();
    res->ok = true;
    LoopResult loop;
    loop.refrigerant = "R744";
    loop.massFlow = 0.031;
    loop.Te = 233.15;
    StatePoint p4;
    p4.id = "4";
    p4.P = 1.4e6;
    p4.h = 2.2e5;
    loop.statePoints = {p4};
    res->loops.push_back(loop);
    s.cycleResult = res;
    const std::optional<PlateLoopInlet> inlet = s.effectiveLoopInlet();
    check(inlet.has_value() && inlet->fluid == "R744" && inlet->phase == LoopPhase::TwoPhase &&
              inlet->mdotTotal == 0.031 && inlet->pressure == 1.4e6 && inlet->enthalpy == 2.2e5 &&
              !inlet->quality.has_value() && inlet->temperature == std::optional<double>(233.15),
          "effectiveLoopInlet fromCycle: loops[0] + p4 (P, h) + Te carried VERBATIM");
  }
  // loopRunBlocker: the pinned strings, in authoring order.
  {
    AppState s;
    check(s.loopRunBlocker() == std::optional<std::string>("no loop of plates configured"),
          "blocker: no loop of plates configured");
    PlateLoopUI ui = manualLoopUi(1, 1);
    ui.enabled = false;
    s.plate.loop = ui;
    check(s.loopRunBlocker() == std::optional<std::string>("loop of plates is disabled"),
          "blocker: loop of plates is disabled");
    s.plate.loop->enabled = true;
    check(s.loopRunBlocker() == std::optional<std::string>("no mesh loaded"),
          "blocker: no mesh loaded");
    auto mesh = std::make_shared<TriangleMesh>();
    mesh->positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    s.setPlateMesh(mesh, std::string("plate.stl"));
    check(!s.loopRunBlocker().has_value(),
          "blocker: a manual inlet on a meshed uniform-h plate is runnable");
    s.plate.wettedMode = WettedMode::FloodedPool;
    check(s.loopRunBlocker() ==
              std::optional<std::string>("loop stations must be uniform-h or channels plates — "
                                         "flooded pool and bath are not supported (P2b)"),
          "blocker: flooded pool", s.loopRunBlocker().value_or("<none>"));
    s.plate.wettedMode = WettedMode::Bath;
    check(s.loopRunBlocker().has_value() &&
              s.loopRunBlocker()->find("flooded pool and bath") != std::string::npos,
          "blocker: bath takes the same refusal");
    s.plate.wettedMode = WettedMode::InternalChannels;
    s.plate.loop->source = LoopInletSource::FromCycle;
    check(s.loopRunBlocker() ==
              std::optional<std::string>("loop inlet is from the cycle but no cycle result is "
                                         "available — solve the cycle first or pick manual"),
          "blocker: from-cycle inlet without a cycle", s.loopRunBlocker().value_or("<none>"));
    s.plate.loop->source = LoopInletSource::Manual;
    s.plate.channels.enabled = true;  // no ports set ⇒ effectiveChannelSpec does not resolve
    check(s.loopRunBlocker() ==
              std::optional<std::string>("channels are enabled but their inlet did not resolve — "
                                         "fix the channels card or disable channels"),
          "blocker: channels enabled but unresolved", s.loopRunBlocker().value_or("<none>"));
  }
}

void plateLoopRunPhases() {
  const auto meshed = [](AppState& s) {
    auto mesh = std::make_shared<TriangleMesh>();
    mesh->positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    s.setPlateMesh(mesh, std::string("plate.stl"));
    s.engineReady({});
  };
  // No loop / no mesh ⇒ nullopt, and the engine slot is never claimed.
  {
    AppState s;
    s.engineReady({});
    check(!s.beginRunPlateLoop().has_value(), "beginRunPlateLoop without a loop block ⇒ nullopt");
    s.plate.loop = manualLoopUi(2, 2);
    check(!s.beginRunPlateLoop().has_value(), "beginRunPlateLoop without a mesh ⇒ nullopt");
    check(!s.plate.running, "a refused loop run leaves running false");
    meshed(s);  // the same mesh beginRunPlate needs: the slot was never claimed by the refusal
    check(s.beginRunPlate().has_value(),
          "a refused loop run never claimed the Plate slot (beginRunPlate still can)");
  }
  // E19 no-cap (S5): the loop's Run takes the same stage A. Budget 1 refuses with the memory
  // texts and claims nothing; no budget admits the same loop.
  {
    AppState s;
    meshed(s);
    s.plate.loop = manualLoopUi(1, 1);
    s.hostMemoryBudget = 1;
    check(!s.beginRunPlateLoop().has_value() && !s.plate.running,
          "E19: budget 1: beginRunPlateLoop returns nullopt and starts nothing");
    check(s.plate.result && !s.plate.result->ok &&
              s.plate.result->error == std::optional<std::string>("Not enough memory for this run") &&
              s.plate.result->warnings.size() == 1 &&
              s.plate.result->warnings[0].code == "HOST_MEMORY_EXCEEDED",
          "E19: budget 1: the loop's refusal carries the memory texts");
    s.hostMemoryBudget.reset();
    check(s.beginRunPlateLoop().has_value(), "E19: no budget: the same loop is admitted");
  }
  // The 2 × 2 assembly: ids, scaled rects, per-station provenance, the revision capture.
  {
    AppState s;
    meshed(s);
    s.plate.load.sources.clear();
    s.plate.load.sources.push_back(HeatSourceRect{0.01, 0.01, 0.02, 0.02, 120.0,
                                                  std::string("die")});
    SourceBodySpec body;
    body.id = "die 1";
    body.x = 0.01;
    body.y = 0.01;
    body.w = 0.016;
    body.d = 0.016;
    body.h = 0.002;
    body.power = 100.0;
    s.plate.sourceBodies = {body};
    ++s.plateInputRevision;  // the load-map edits the applyX helpers would have booked
    PlateLoopUI ui = manualLoopUi(2, 2);
    ui.powerScales = {1.0, 1.0, 1.5, 1.5};
    s.plate.loop = ui;

    std::optional<PlateLoopRunRequest> req = s.beginRunPlateLoop();
    check(req.has_value(), "beginRunPlateLoop with a mesh + a manual inlet ⇒ a request");
    if (!req.has_value()) return;
    check(s.plate.running && s.plate.progress.has_value() &&
              s.plate.progress->note == "starting",
          "beginRunPlateLoop sets running + indeterminate 'starting' progress");
    check(req->spec.branches.size() == 2 && req->spec.branches[0].stations.size() == 2 &&
              req->spec.branches[0].stations[0].id == "b1s1" &&
              req->spec.branches[1].stations[1].id == "b2s2",
          "beginRunPlateLoop instantiates the 2 x 2 station grid");
    check(req->spec.inlet.fluid == "R134a" && req->spec.inlet.mdotTotal == 0.02,
          "beginRunPlateLoop carries the effective inlet");
    check(req->spec.branches[0].stations[0].input.load.sources[0].power == 120.0 &&
              req->spec.branches[1].stations[0].input.load.sources[0].power == 180.0 &&
              req->spec.branches[1].stations[0].input.sourceBodies[0].power == 150.0,
          "beginRunPlateLoop scales the SCALED branch's rect AND body powers");
    check(req->stationProvenance.size() == 4 &&
              req->stationProvenance[0].loadSources[0].power == 120.0 &&
              req->stationProvenance[3].loadSources[0].power == 180.0,
          "beginRunPlateLoop captures PER-STATION provenance with that station's scaled rects");
    check(!s.beginRunPlateLoop().has_value() && !s.beginRunPlate().has_value(),
          "a live loop run owns the single Plate slot");

    // A stale revision publishes nothing but still releases the slot.
    AppState stale;
    meshed(stale);
    stale.plate.loop = manualLoopUi(1, 1);
    std::optional<PlateLoopRunRequest> staleReq = stale.beginRunPlateLoop();
    check(staleReq.has_value(), "stale-revision arm: the run starts");
    ++stale.plateInputRevision;  // the user edited the plate while the loop solved
    auto orphan = std::make_shared<PlateLoopResult>();
    orphan->ok = true;
    check(!stale.finishRunPlateLoop(staleReq->token, orphan),
          "finishRunPlateLoop on a stale revision returns false");
    check(!stale.plate.loopResult && !stale.plate.result,
          "finishRunPlateLoop on a stale revision publishes nothing");
    check(!stale.plate.running && stale.beginRunPlate().has_value(),
          "a stale finish still clears running and releases the slot");

    // The hottest station is selected and plate.result ALIASES into it.
    auto result = std::make_shared<PlateLoopResult>();
    result->ok = true;
    result->totalDuty = 640.0;
    result->dPCommon = 1234.5;
    for (int b = 0; b < 2; ++b) {
      PlateLoopBranchResult br;
      br.id = b == 0 ? "b1" : "b2";
      for (int st = 0; st < 2; ++st) {
        PlateLoopStationResult sr;
        sr.id = loopStationId(b + 1, st + 1);
        sr.plate.ok = true;
        sr.plate.Tmax = 300.0 + 10.0 * static_cast<double>(2 * b + st);
        br.stations.push_back(sr);
      }
      result->branches.push_back(br);
    }
    check(s.finishRunPlateLoop(req->token, result), "finishRunPlateLoop accepts the owner");
    check(s.plate.loopResult == result, "finishRunPlateLoop publishes the loop result");
    check(s.plate.loopStationSelected == 3, "finishRunPlateLoop selects the HOTTEST station");
    check(s.plate.result.get() == &s.plate.loopResult->branches[1].stations[1].plate,
          "plate.result ALIASES the hottest station's plate result");
    check(s.plate.resultPresentationProvenance.has_value() &&
              s.plate.resultPresentationProvenance->loadSources[0].power == 180.0,
          "the selected station's own scaled provenance is published");
    check(!s.plate.running && !s.plate.progress.has_value(),
          "finishRunPlateLoop clears running + progress");

    // selectLoopStation re-points without a re-solve; the index clamps.
    const uint64_t revisionBefore = s.plateInputRevision;
    s.selectLoopStation(0);
    check(s.plate.loopStationSelected == 0 &&
              s.plate.result.get() == &s.plate.loopResult->branches[0].stations[0].plate &&
              s.plate.resultPresentationProvenance->loadSources[0].power == 120.0,
          "selectLoopStation re-aliases the result and its provenance");
    check(s.plateInputRevision == revisionBefore, "selectLoopStation bumps no revision");
    s.selectLoopStation(99);
    check(s.plate.loopStationSelected == 3, "selectLoopStation clamps above the last station");
    s.selectLoopStation(-5);
    check(s.plate.loopStationSelected == 0, "selectLoopStation clamps below zero");

    // A plain plate run supersedes the loop readout.
    auto plain = s.beginRunPlate();
    check(plain.has_value(), "a plain plate run starts after the loop run released the slot");
    auto plainResult = std::make_shared<PlateSimResult>();
    plainResult->ok = true;
    check(s.finishRunPlate(plain->token, plainResult), "finishRunPlate accepts the owner");
    check(!s.plate.loopResult && s.plate.loopStationProvenance.empty() &&
              s.plate.loopStationSelected == 0,
          "a plain plate run CLEARS the loop readout");
  }
  // failRunPlateLoop publishes the error-shaped result.
  {
    AppState s;
    meshed(s);
    s.plate.loop = manualLoopUi(1, 1);
    std::optional<PlateLoopRunRequest> req = s.beginRunPlateLoop();
    check(req.has_value(), "fail arm: the run starts");
    if (!req.has_value()) return;
    s.failRunPlateLoop(req->token, "loop of plates unavailable");
    check(s.plate.loopResult && !s.plate.loopResult->ok &&
              s.plate.loopResult->error == std::optional<std::string>("loop of plates unavailable"),
          "failRunPlateLoop publishes the error-shaped loop result");
    check(!s.plate.result, "failRunPlateLoop drops the stale aliased plate result");
    check(!s.plate.running && s.beginRunPlate().has_value(),
          "failRunPlateLoop clears running and releases the slot");
  }
}

void applyPlateLoopToLoopBranches() {
  // No result ⇒ the loop-specific refusal.
  {
    AppState s;
    PartNode p{"coldplate-1", Vec2{0, 0}, defaultPartData(PartKind::Coldplate)};
    s.setGraph({p}, {});
    s.plate.resultInputRevision = s.plateInputRevision; s.plate.loopResultInputRevision = s.plateInputRevision;
    const auto r = s.applyPlateLoopToLoop();
    check(!r.ok && r.reason == "No loop-of-plates result to apply — run the loop first.",
          "verbatim reason: no loop result", r.reason);
  }
  const auto okLoopResult = [](double totalDuty, double dPCommon) {
    auto res = std::make_shared<PlateLoopResult>();
    res->ok = true;
    res->totalDuty = totalDuty;
    res->dPCommon = dPCommon;
    return res;
  };
  // Zero / multiple cold-plates ⇒ the BYTE-VERBATIM applyPlateToLoop refusals.
  {
    AppState s;
    PartNode c{"compressor-1", Vec2{0, 0}, defaultPartData(PartKind::Compressor)};
    s.setGraph({c}, {});
    s.plate.loopResult = okLoopResult(640.0, 1234.5);
    s.plate.resultInputRevision = s.plateInputRevision; s.plate.loopResultInputRevision = s.plateInputRevision;
    const auto r = s.applyPlateLoopToLoop();
    check(!r.ok && r.reason == "The graph has no cold-plate part to receive the plate results.",
          "verbatim reason: no cold-plate (loop)", r.reason);
  }
  {
    AppState s;
    PartNode p1{"coldplate-1", Vec2{0, 0}, defaultPartData(PartKind::Coldplate)};
    PartNode p2{"coldplate-2", Vec2{0, 0}, defaultPartData(PartKind::Coldplate)};
    s.setGraph({p1, p2}, {});
    s.plate.loopResult = okLoopResult(640.0, 1234.5);
    s.plate.resultInputRevision = s.plateInputRevision; s.plate.loopResultInputRevision = s.plateInputRevision;
    const auto r = s.applyPlateLoopToLoop();
    check(!r.ok && r.reason == "Multiple cold-plate parts in the graph — apply the values manually.",
          "verbatim reason: multiple cold-plates (loop)", r.reason);
  }
  // Success: totalDuty + dPCommon into the single cold-plate node, unlinked.
  {
    AppState s;
    PartNode p{"coldplate-1", Vec2{0, 0}, defaultPartData(PartKind::Coldplate)};
    ColdPlateData seed = std::get<ColdPlateData>(p.data);
    seed.linkedToPlateLab = true;
    p.data = PartData{seed};
    s.setGraph({p}, {});
    s.plate.loopResult = okLoopResult(640.0, 1234.5);
    s.plate.resultInputRevision = s.plateInputRevision; s.plate.loopResultInputRevision = s.plateInputRevision;
    const auto r = s.applyPlateLoopToLoop();
    check(r.ok, "applyPlateLoopToLoop succeeds on a single cold-plate", r.reason);
    const ColdPlateData& patched = std::get<ColdPlateData>(s.nodes[0].data);
    check(patched.Q == 640.0 && patched.evapDP == 1234.5 && !patched.linkedToPlateLab,
          "applyPlateLoopToLoop writes Q = totalDuty, evapDP = dPCommon and unlinks");
  }
}

// E15/M3 (D-E15-7(c)/10): the fromCycle sink's Builder coupling — the loopRunBlocker admissions
// (a solved cycle, a compiling graph, a THERMAL absorber), the request's compiled cycle spec, and
// applySecondaryLoopToEvaporator (acceptance (ii): the Evaporator node carries the realized
// return temperature and capacity rate EXACTLY, the cold-plate node is byte-untouched, the cycle
// is stale; the refusal strings follow the applyPlateToLoop shape).
PlateLoopUI fromCycleLoopUi() {
  PlateLoopUI ui = manualLoopUi(1, 1);
  ui.phaseManual = LoopPhase::SinglePhase;
  ui.fluidManual = "Water";
  ui.temperatureManual = 300.0;
  SinkSpec sink;
  sink.kind = SinkKind::FromCycle;
  ui.sink = sink;
  return ui;
}

/// A single-stage chiller graph: compressor → condenser → txv → (evaporator | coldplate) → compressor.
void seedChillerGraph(AppState& s, bool thermalEvaporator) {
  PartNode comp{"comp-1", Vec2{0, 0}, defaultPartData(PartKind::Compressor)};
  PartNode cond{"cond-1", Vec2{100, 0}, defaultPartData(PartKind::Condenser)};
  PartNode txv{"txv-1", Vec2{200, 0}, defaultPartData(PartKind::Txv)};
  PartNode abs{thermalEvaporator ? "evap-1" : "plate-1", Vec2{300, 0},
               defaultPartData(thermalEvaporator ? PartKind::Evaporator : PartKind::Coldplate)};
  PartEdge e1{"e1", "comp-1", "cond-1", std::nullopt, std::nullopt, std::nullopt};
  PartEdge e2{"e2", "cond-1", "txv-1", std::nullopt, std::nullopt, std::nullopt};
  PartEdge e3{"e3", "txv-1", abs.id, std::nullopt, std::nullopt, std::nullopt};
  PartEdge e4{"e4", abs.id, "comp-1", std::nullopt, std::nullopt, std::nullopt};
  s.setGraph({comp, cond, txv, abs}, {e1, e2, e3, e4});
}

std::shared_ptr<SystemResult> solvedCycle(double Te) {
  auto res = std::make_shared<SystemResult>();
  res->ok = true;
  LoopResult loop;
  loop.loopId = "comp-1";
  loop.refrigerant = "R134a";
  loop.Te = Te;
  res->loops.push_back(loop);
  return res;
}

void secondaryLoopFromCycleBlockerAndRequest() {
  const auto meshed = [](AppState& s) {
    auto mesh = std::make_shared<TriangleMesh>();
    mesh->positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    s.setPlateMesh(mesh, std::string("plate.stl"));
    s.engineReady({});
  };
  // No solved cycle ⇒ the pinned string, before the graph is even looked at.
  {
    AppState s;
    meshed(s);
    seedChillerGraph(s, true);
    s.plate.loop = fromCycleLoopUi();
    check(s.loopRunBlocker() ==
              std::optional<std::string>(
                  "from-cycle sink needs a solved cycle — solve the Builder cycle first (or pick "
                  "the setpoint or evaporator-UA sink)"),
          "blocker: from-cycle sink without a solved cycle", s.loopRunBlocker().value_or("<none>"));
    check(!s.beginRunPlateLoop().has_value(), "beginRunPlateLoop refuses with the blocker up");
  }
  // A solved cycle but an empty graph ⇒ the compile refusal.
  {
    AppState s;
    meshed(s);
    s.plate.loop = fromCycleLoopUi();
    s.cycleResult = solvedCycle(250.0);
    check(s.loopRunBlocker() ==
              std::optional<std::string>(
                  "from-cycle sink: the Builder graph does not compile — fix the graph first"),
          "blocker: from-cycle sink on a graph that does not compile",
          s.loopRunBlocker().value_or("<none>"));
  }
  // A DX cold plate as the absorber ⇒ SECONDARY_LOOP_NEEDS_THERMAL_EVAPORATOR named.
  {
    AppState s;
    meshed(s);
    seedChillerGraph(s, false);
    s.plate.loop = fromCycleLoopUi();
    s.cycleResult = solvedCycle(250.0);
    check(s.loopRunBlocker() ==
              std::optional<std::string>(
                  "from-cycle sink needs a thermal Evaporator part as the cold loop's heat "
                  "absorber (SECONDARY_LOOP_NEEDS_THERMAL_EVAPORATOR) — the absorber is a DX cold "
                  "plate; swap it for an Evaporator, or pick the setpoint or evaporator-UA sink"),
          "blocker: from-cycle sink on a DX cold-plate absorber",
          s.loopRunBlocker().value_or("<none>"));
  }
  // A thermal Evaporator ⇒ runnable; the inlet carries the solved Te as the placeholder anchor;
  // the request carries the compiled cycle spec with ambient attached; a setpoint sink carries none.
  {
    AppState s;
    meshed(s);
    seedChillerGraph(s, true);
    s.plate.loop = fromCycleLoopUi();
    s.cycleResult = solvedCycle(250.0);
    check(!s.loopRunBlocker().has_value(), "blocker: from-cycle sink on a thermal Evaporator is runnable",
          s.loopRunBlocker().value_or("<none>"));
    const std::optional<PlateLoopInlet> inlet = s.effectiveLoopInlet();
    check(inlet.has_value() && inlet->temperature == std::optional<double>(250.0) &&
              inlet->phase == LoopPhase::SinglePhase && inlet->enthalpy == 0.0,
          "effectiveLoopInlet fromCycle sink: the solved Te rides as the placeholder anchor");
    std::optional<PlateLoopRunRequest> req = s.beginRunPlateLoop();
    check(req.has_value(), "beginRunPlateLoop with a from-cycle sink ⇒ a request");
    if (req.has_value()) {
      check(req->spec.secondary.has_value() &&
                req->spec.secondary->sink.kind == SinkKind::FromCycle,
            "request: the secondary block carries the fromCycle sink");
      check(req->cycleSpec.has_value() && req->cycleSpec->loops.size() == 1 &&
                req->cycleSpec->loops[0].evaporator.has_value() &&
                std::holds_alternative<EvaporatorThermal>(*req->cycleSpec->loops[0].evaporator) &&
                req->cycleSpec->ambient.has_value() && req->cycleSpec->ambient->T == s.ambient.T,
            "request: cycleSpec is the compiled graph (thermal evaporator) with ambient attached");
      const EvaporatorThermal& et =
          std::get<EvaporatorThermal>(*req->cycleSpec->loops[0].evaporator);
      const EvaporatorData& ed = std::get<EvaporatorData>(s.nodes[3].data);
      check(et.UA == ed.UA && et.mediumInletT == ed.mediumInletT &&
                et.mediumFlowCapacity == ed.mediumFlowCapacity,
            "request: the compiled evaporator is the node's data verbatim");
      s.failRunPlateLoop(req->token, "test");
    }
    s.plate.loop->sink->kind = SinkKind::Setpoint;
    s.plate.loop->sink->supplyT = 300.0;
    std::optional<PlateLoopRunRequest> set = s.beginRunPlateLoop();
    check(set.has_value() && !set->cycleSpec.has_value(),
          "request: a setpoint sink carries NO cycleSpec (absent ⇒ the shipped path)");
    if (set.has_value()) s.failRunPlateLoop(set->token, "test");
  }
}

// E18 2F.1 (spec 2F, acceptance test 1, "Issues equal the run gate"): every row runs on a meshed
// uniform-h plate (channels off), and loopRunBlocker() is the first secondaryLoopIssues() entry,
// whose section and text are pinned (the pre-existing strings byte for byte). Each parser-
// invariant row is then saved and reloaded: the parser drops the whole `lines` object for it, and
// every other row's `lines` survives unchanged, so the issue list flags exactly the values a save
// would lose (the Loop card refuses to commit a flagged value; 2F.2).
PlateLoopUI secondarySetpointLoopUi() {
  PlateLoopUI ui = manualLoopUi(1, 1);
  ui.phaseManual = LoopPhase::SinglePhase;
  ui.fluidManual = "Water";
  SinkSpec sink;
  sink.kind = SinkKind::Setpoint;
  sink.supplyT = 263.15;
  ui.sink = sink;
  PumpSpec pump;
  pump.kind = PumpKind::FixedFlow;
  pump.mdot = 0.3;
  ui.pump = pump;
  SecondaryLinesSpec lines;
  lines.supply = SecondaryLineSpec{};
  lines.supply->line.length = 6.0;
  lines.supply->line.innerDiameter = 0.019;
  lines.supply->line.bendCount = 4.0;
  lines.ret = SecondaryLineSpec{};
  lines.ret->line.length = 6.0;
  lines.ret->line.innerDiameter = 0.019;
  lines.ret->uaAmbient = 1.5;
  lines.ret->tAmbient = 298.15;
  ui.lines = lines;
  return ui;
}

void secondaryLoopIssuesEqualRunGate() {
  struct Row {
    const char* name;
    void (*edit)(AppState&);
    LoopSection section;
    const char* text;
    bool invariant;  ///< a parser-invariant row: the reload drops `lines`
  };
  const Row rows[] = {
      {"both mdot and volumeFlow",
       [](AppState& s) { s.plate.loop->pump->volumeFlow = 3.3333333333333333e-4; },
       LoopSection::Pump, "a pump takes mdot or volumeFlow, not both", false},
      {"curve a0 <= 0",
       [](AppState& s) {
         s.plate.loop->pump->kind = PumpKind::Curve;
         s.plate.loop->pump->a0 = 0.0;
         s.plate.loop->pump->a2 = -187500.0;
       },
       LoopSection::Pump, "pump curve needs a positive shutoff head a0", false},
      {"curve a1 > 0",
       [](AppState& s) {
         s.plate.loop->pump->kind = PumpKind::Curve;
         s.plate.loop->pump->a0 = 135000.0;
         s.plate.loop->pump->a1 = 1.0;
       },
       LoopSection::Pump, "pump curve must be non-increasing (a1 <= 0, a2 <= 0)", false},
      {"heatToFluid on fixed flow",
       [](AppState& s) { s.plate.loop->pump->heatToFluid = true; }, LoopSection::Pump,
       "pump heat to the fluid needs the pump curve — clear heatToFluid", false},
      {"efficiency 1.2", [](AppState& s) { s.plate.loop->pump->efficiency = 1.2; },
       LoopSection::Pump, "pump efficiency must lie in (0, 1]", false},
      {"UA sink without Tsat",
       [](AppState& s) {
         s.plate.loop->sink->kind = SinkKind::EvaporatorUA;
         s.plate.loop->sink->UA = 1200.0;
       },
       LoopSection::Chiller,
       "evaporator-UA sink needs a conductance (UA, W/K) and a saturation temperature (Tsat, K)",
       false},
      {"fromCycle sink without a cycle",
       [](AppState& s) {
         seedChillerGraph(s, true);
         s.plate.loop->sink->kind = SinkKind::FromCycle;
       },
       LoopSection::Chiller,
       "from-cycle sink needs a solved cycle — solve the Builder cycle first (or pick the "
       "setpoint or evaporator-UA sink)",
       false},
      {"fromCycle sink on a graph that does not compile",
       [](AppState& s) {
         s.plate.loop->sink->kind = SinkKind::FromCycle;
         s.cycleResult = solvedCycle(250.0);
       },
       LoopSection::Chiller,
       "from-cycle sink: the Builder graph does not compile — fix the graph first", false},
      {"fromCycle sink on a DX cold plate",
       [](AppState& s) {
         seedChillerGraph(s, false);
         s.plate.loop->sink->kind = SinkKind::FromCycle;
         s.cycleResult = solvedCycle(250.0);
       },
       LoopSection::Chiller,
       "from-cycle sink needs a thermal Evaporator part as the cold loop's heat absorber "
       "(SECONDARY_LOOP_NEEDS_THERMAL_EVAPORATOR) — the absorber is a DX cold plate; swap it for "
       "an Evaporator, or pick the setpoint or evaporator-UA sink",
       false},
      {"from-cycle inlet with a sink",
       [](AppState& s) { s.plate.loop->source = LoopInletSource::FromCycle; },
       LoopSection::Chiller,
       "secondary loop needs a manual inlet — the chiller sink feeds the plate, not the cycle's "
       "cold leg (pick manual, or remove the sink)",
       false},
      {"negative ambient UA", [](AppState& s) { s.plate.loop->lines->ret->uaAmbient = -1.0; },
       LoopSection::Lines, "line ambient UA must be non-negative", false},
      {"ID 0", [](AppState& s) { s.plate.loop->lines->supply->line.innerDiameter = 0.0; },
       LoopSection::Lines, "supply line inner diameter must be positive (m)", true},
      {"uaAmbient without tAmbient",
       [](AppState& s) { s.plate.loop->lines->ret->tAmbient.reset(); }, LoopSection::Lines,
       "return line ambient UA needs an ambient temperature (tAmbient, K)", true},
      {"negative length", [](AppState& s) { s.plate.loop->lines->ret->line.length = -1.0; },
       LoopSection::Lines, "return line length must be zero or more (m)", true},
      {"negative bend count",
       [](AppState& s) { s.plate.loop->lines->supply->line.bendCount = -1.0; },
       LoopSection::Lines, "supply line bend count must be zero or more", true},
      {"non-finite heat gain",
       [](AppState& s) {
         s.plate.loop->lines->supply->line.heatGain = std::numeric_limits<double>::infinity();
       },
       LoopSection::Lines, "supply line values must be finite numbers", true},
  };

  const auto meshedUniformH = [](AppState& s) {
    auto mesh = std::make_shared<TriangleMesh>();
    mesh->positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    s.setPlateMesh(mesh, std::string("plate.stl"));
    s.plate.channels.enabled = false;  // uniform-h: the coolant is the plate's hCoolant
    s.engineReady({});
  };

  // The base loop is clean: no issue, no blocker, and its lines survive a reload.
  {
    AppState s;
    meshedUniformH(s);
    s.plate.loop = secondarySetpointLoopUi();
    check(s.secondaryLoopIssues().empty() && !s.loopRunBlocker().has_value(),
          "2F.1 issues: the base setpoint loop has no issue and runs",
          s.loopRunBlocker().value_or("<none>"));
  }

  for (const Row& row : rows) {
    const std::string name = std::string("2F.1 issues [") + row.name + "]: ";
    AppState s;
    meshedUniformH(s);
    s.plate.loop = secondarySetpointLoopUi();
    row.edit(s);
    const std::vector<LoopIssue> issues = s.secondaryLoopIssues();
    check(!issues.empty(), name + "at least one issue");
    if (issues.empty()) continue;
    check(issues.front().section == row.section, name + "the first issue carries its section",
          issues.front().text);
    check(issues.front().text == row.text, name + "the first issue's text, byte for byte",
          issues.front().text);
    check(s.loopRunBlocker() == std::optional<std::string>(issues.front().text),
          name + "loopRunBlocker() == issues.front().text", s.loopRunBlocker().value_or("<none>"));
    check(!s.beginRunPlateLoop().has_value(), name + "the run refuses");

    // Save, then reload: the parser keeps `lines` IFF the row raised no Lines invariant.
    const bool lineInvariant =
        std::any_of(issues.begin(), issues.end(), [](const LoopIssue& i) {
          return i.section == LoopSection::Lines &&
                 i.text != "line ambient UA must be non-negative";
        });
    check(lineInvariant == row.invariant,
          name + (row.invariant ? "a parser-invariant issue is raised"
                                : "no parser-invariant issue is raised"));
    const std::string saved = s.serializeDesign();
    AppState re;
    check(re.loadDesign(saved).ok && re.plate.loop.has_value(), name + "the save reloads");
    if (!re.plate.loop.has_value()) continue;
    if (row.invariant) {
      check(!re.plate.loop->lines.has_value(),
            name + "the reload drops `lines` — the value the issue blocks would be lost");
    } else {
      const nlohmann::ordered_json before = nlohmann::ordered_json::parse(saved);
      const nlohmann::ordered_json after = nlohmann::ordered_json::parse(re.serializeDesign());
      check(re.plate.loop->lines.has_value() &&
                after.at("plate").at("loop").at("lines") == before.at("plate").at("loop").at("lines"),
            name + "`lines` survives the reload unchanged");
    }
  }

  // E18 2F.1 review: a non-finite pump or sink number is an issue, and the reload shows why —
  // the parser drops the whole pump or sink object (a dropped sink silently turns the chiller
  // loop into a plain loop).
  {
    struct ObjRow {
      const char* name;
      void (*edit)(AppState&);
      LoopSection section;
      const char* text;
      bool dropsPump;  ///< else the reload drops the sink
    };
    const ObjRow objRows[] = {
        {"+inf pump mdot",
         [](AppState& s) { s.plate.loop->pump->mdot = std::numeric_limits<double>::infinity(); },
         LoopSection::Pump, "pump values must be finite numbers", true},
        {"NaN sink supplyT",
         [](AppState& s) {
           s.plate.loop->sink->supplyT = std::numeric_limits<double>::quiet_NaN();
         },
         LoopSection::Chiller, "chiller sink values must be finite numbers", false},
    };
    for (const ObjRow& row : objRows) {
      const std::string name = std::string("2F.1 issues [") + row.name + "]: ";
      AppState s;
      meshedUniformH(s);
      s.plate.loop = secondarySetpointLoopUi();
      row.edit(s);
      const std::vector<LoopIssue> issues = s.secondaryLoopIssues();
      check(issues == std::vector<LoopIssue>{LoopIssue{row.section, row.text}},
            name + "exactly the finiteness issue", issues.empty() ? "<none>" : issues.front().text);
      check(s.loopRunBlocker() == std::optional<std::string>(row.text),
            name + "loopRunBlocker() is that issue", s.loopRunBlocker().value_or("<none>"));
      check(!s.beginRunPlateLoop().has_value(), name + "the run refuses");
      AppState re;
      check(re.loadDesign(s.serializeDesign()).ok && re.plate.loop.has_value(),
            name + "the save reloads");
      if (!re.plate.loop.has_value()) continue;
      if (row.dropsPump) {
        check(!re.plate.loop->pump.has_value() && re.plate.loop->sink.has_value(),
              name + "the reload drops the pump — the value the issue blocks would be lost");
      } else {
        check(!re.plate.loop->sink.has_value() && !loopHasSecondary(*re.plate.loop),
              name + "the reload drops the sink — the chiller loop would reload as a plain loop");
      }
    }
  }

  // The parser's boundary values are NOT issues: a zero-length line, zero bends and an ambient
  // UA of 0 with its temperature reload as authored.
  {
    AppState s;
    meshedUniformH(s);
    s.plate.loop = secondarySetpointLoopUi();
    s.plate.loop->lines->supply->line.length = 0.0;
    s.plate.loop->lines->supply->line.bendCount = 0.0;
    s.plate.loop->lines->ret->uaAmbient = 0.0;
    check(s.secondaryLoopIssues().empty() && !s.loopRunBlocker().has_value(),
          "2F.1 issues: the parser's boundary values raise no issue",
          s.loopRunBlocker().value_or("<none>"));
    AppState re;
    check(re.loadDesign(s.serializeDesign()).ok && re.plate.loop.has_value() &&
              re.plate.loop->lines.has_value() && re.plate.loop->lines->supply.has_value() &&
              re.plate.loop->lines->supply->line.length == 0.0 &&
              re.plate.loop->lines->ret->uaAmbient == std::optional<double>(0.0),
          "2F.1 issues: the boundary values survive a reload");
  }
}

// E18 2F.2 (spec 2F test 3, toggle cases): the chiller-loop toggle is a user mutator through 1B's
// document history. A libs/app test cannot link the shell's loop_panel_model, so each gesture
// repeats what cryostudio::ui::setChillerLoop does (markUserEdit, the transition, one revision
// bump) inside one shell transaction; cryostudio::loop_panel_model drives the real setter
// through the same history. The sink stash is the caller's, outside AppState: it never reaches a
// history snapshot (the undo of the disable restores the sink from history, after the stash has
// been emptied) or serializeDesign().
void chillerLoopToggleIsOneUndoStep() {
  AppState s;
  seedChillerGraph(s, true);
  s.plate.loop = manualLoopUi(1, 1);
  s.plate.loop->temperatureManual = 258.15;
  std::optional<SinkSpec> stash;
  const auto gesture = [&](const char* label, auto&& body) {
    s.beginDocumentEdit();
    s.markUserEdit(label);
    body();
    s.markPlateInputChanged();
    return s.commitDocumentEdit();
  };
  const std::size_t d0 = s.editHistoryStats().undoDepth;
  const std::string savedOffBefore = s.serializeDesign();

  check(gesture("Enable chiller loop",
                [&] {
                  SinkSpec sink;
                  sink.kind = SinkKind::Setpoint;
                  sink.supplyT = s.plate.loop->temperatureManual;
                  s.plate.loop->sink = sink;
                  CoolantFluidSpec water;
                  water.kind = CoolantFluidKind::CoolProp;
                  water.name = "Water";
                  s.plate.loop->fluid = water;
                  PumpSpec pump;
                  pump.kind = PumpKind::FixedFlow;
                  pump.mdot = s.plate.loop->mdotManual;
                  s.plate.loop->pump = pump;
                  s.plate.loop->source = LoopInletSource::Manual;
                  s.plate.loop->phaseManual = LoopPhase::SinglePhase;
                }) &&
            s.editHistoryStats().undoDepth == d0 + 1 && s.undoLabel() == "Enable chiller loop",
        "2F.2 test 3: enable adds exactly one history entry", s.undoLabel());
  check(gesture("Edit chiller", [&] { s.plate.loop->sink->supplyT = 250.0; }) &&
            s.editHistoryStats().undoDepth == d0 + 2,
        "2F.2 test 3: a chiller edit is one history entry");
  check(gesture("Disable chiller loop",
                [&] {
                  stash = s.plate.loop->sink;
                  s.plate.loop->sink.reset();
                }) &&
            s.editHistoryStats().undoDepth == d0 + 3 && s.undoLabel() == "Disable chiller loop",
        "2F.2 test 3: disable adds exactly one history entry", s.undoLabel());
  const std::string savedOff = s.serializeDesign();
  check(savedOff.find("\"sink\"") == std::string::npos && stash.has_value(),
        "2F.2 test 3: the stash never appears in serializeDesign()");

  // Undo of disable: the sink comes back from history, not from the stash.
  stash.reset();
  s.undoEdit();
  check(s.plate.loop->sink.has_value() && s.plate.loop->sink->supplyT == std::optional<double>(250.0) &&
            s.plate.loop->fluid.has_value() && s.plate.loop->pump.has_value(),
        "2F.2 test 3: undo of disable restores the sink from history");
  check(s.editHistoryStats().undoDepth == d0 + 2 && s.undoLabel() == "Edit chiller",
        "2F.2 test 3: one undo walks back one step", s.undoLabel());
  // Undo of the edit and of enable: no sink, no fluid, no pump; the file is the one before.
  s.undoEdit();
  check(s.undoLabel() == "Enable chiller loop", "2F.2 test 3: the enable step is next",
        s.undoLabel());
  s.undoEdit();
  check(!s.plate.loop->sink.has_value() && !s.plate.loop->fluid.has_value() &&
            !s.plate.loop->pump.has_value(),
        "2F.2 test 3: undo of enable restores the loop as it was");
  check(s.serializeDesign() == savedOffBefore,
        "2F.2 test 3: after both undos the saved bytes equal those before the enable");
  // Redo walks forward again, one step each.
  s.redoEdit();
  check(s.plate.loop->sink.has_value() && s.editHistoryStats().undoDepth == d0 + 1,
        "2F.2 test 3: redo of enable is one step");
}

// E18 2F.6, spec 2F acceptance test 3 (the Apply case): the Evaporator Apply of the Loop card is
// one undo step, because E17 1B marks applySecondaryLoopToEvaporator ([F] rulings 32, 36, 38).
// The shell applies inside its frame transaction; this test opens and commits that transaction
// around the call, as window_app.cpp's frame does. The "run" publishes a synthetic converged
// evaporator-UA result outside any transaction (a publication is not a user edit).
void evaporatorApplyIsOneUndoStep() {
  AppState s;
  seedChillerGraph(s, true);
  s.plate.loop = manualLoopUi(1, 1);
  s.plate.loop->temperatureManual = 258.15;
  SinkSpec sink;
  sink.kind = SinkKind::EvaporatorUA;
  sink.UA = 600.0;
  sink.Tsat = 250.0;
  s.plate.loop->sink = sink;
  const auto inTransaction = [&](auto&& body) {
    s.beginDocumentEdit();
    body();
    return s.commitDocumentEdit();
  };
  const EvaporatorData before = std::get<EvaporatorData>(s.nodes[3].data);
  const std::size_t d0 = s.editHistoryStats().undoDepth;

  // A press with no secondary result is refused and adds no history entry.
  AppState::ApplyResult refused{true, {}};
  (void)inTransaction([&] { refused = s.applySecondaryLoopToEvaporator(); });
  check(!refused.ok && s.editHistoryStats().undoDepth == d0,
        "2F.6 test 3: a refused Evaporator Apply adds no history entry", refused.reason);

  // The run.
  auto res = std::make_shared<PlateLoopResult>();
  res->ok = true;
  res->totalDuty = 200.0;
  SecondaryLoopResult sec;
  sec.ret.temperature = 253.09057214463661;
  sec.supply.temperature = 252.7675004327522;
  sec.mdot = 0.27641361500517464;
  sec.closureIterations = 6;
  sec.closureConverged = true;
  sec.sinkCapacityRate = 618.39631361439217;
  sec.sinkEffectiveness = 0.2708817330211654;
  res->secondary = sec;
  s.plate.loopResult = res;
  s.plate.resultInputRevision = s.plateInputRevision;
  s.plate.loopResultInputRevision = s.plateInputRevision;
  check(s.editHistoryStats().undoDepth == d0, "2F.6 test 3: the run publication is no history entry");

  AppState::ApplyResult applied;
  check(inTransaction([&] { applied = s.applySecondaryLoopToEvaporator(); }) && applied.ok,
        "2F.6 test 3: the Evaporator Apply succeeds", applied.reason);
  check(s.editHistoryStats().undoDepth == d0 + 1 &&
            s.undoLabel() == "Apply secondary loop to evaporator",
        "2F.6 test 3: the Evaporator Apply adds exactly one history entry", s.undoLabel());
  {
    const EvaporatorData& after = std::get<EvaporatorData>(s.nodes[3].data);
    check(after.mediumInletT == sec.ret.temperature &&
              after.mediumFlowCapacity == *sec.sinkCapacityRate,
          "2F.6 test 3: the apply wrote the return T and ṁ·cp");
  }
  const std::string savedApplied = s.serializeDesign();

  s.undoEdit();
  {
    const EvaporatorData& undone = std::get<EvaporatorData>(s.nodes[3].data);
    check(undone.mediumInletT == before.mediumInletT &&
              undone.mediumFlowCapacity == before.mediumFlowCapacity && undone.UA == before.UA,
          "2F.6 test 3: undo of Apply restores the Evaporator's mediumInletT and mediumFlowCapacity");
  }
  check(s.editHistoryStats().undoDepth == d0, "2F.6 test 3: one undo walks back the whole Apply");
  s.redoEdit();
  {
    const EvaporatorData& redone = std::get<EvaporatorData>(s.nodes[3].data);
    check(redone.mediumInletT == sec.ret.temperature &&
              redone.mediumFlowCapacity == *sec.sinkCapacityRate &&
              s.serializeDesign() == savedApplied,
          "2F.6 test 3: redo re-applies the same values");
  }
}

void applySecondaryLoopToEvaporatorBranches() {
  const auto secondaryResult = [](bool withCapacity, bool converged) {
    auto res = std::make_shared<PlateLoopResult>();
    res->ok = true;
    res->totalDuty = 200.0;
    res->dPCommon = 5648.9;
    SecondaryLoopResult s;
    s.ret.temperature = 253.09057214463661;
    s.ret.enthalpy = 13138.5;
    s.supply.temperature = 252.7675004327522;
    s.mdot = 0.27641361500517464;
    s.sinkDuty = 200.0000012;
    s.closureIterations = 6;
    s.closureConverged = converged;
    if (withCapacity) {
      s.sinkCapacityRate = 618.39631361439217;
      s.sinkEffectiveness = 0.2708817330211654;
      s.closureResidualK = 9.0e-8;
    }
    res->secondary = s;
    return res;
  };
  // No result / no secondary block ⇒ the loop-specific refusal.
  {
    AppState s;
    seedChillerGraph(s, true);
    s.plate.resultInputRevision = s.plateInputRevision; s.plate.loopResultInputRevision = s.plateInputRevision;
    const auto r = s.applySecondaryLoopToEvaporator();
    check(!r.ok && r.reason == "No secondary-loop result to apply — run the loop with a sink first.",
          "verbatim reason: no secondary-loop result", r.reason);
    auto plain = std::make_shared<PlateLoopResult>();
    plain->ok = true;
    s.plate.loopResult = plain;
    s.plate.resultInputRevision = s.plateInputRevision; s.plate.loopResultInputRevision = s.plateInputRevision;
    const auto r2 = s.applySecondaryLoopToEvaporator();
    check(!r2.ok && r2.reason == "No secondary-loop result to apply — run the loop with a sink first.",
          "verbatim reason: a plain loop result carries no secondary block", r2.reason);
  }
  // A setpoint result (no capacity rate) / an unconverged UA result ⇒ refused.
  {
    AppState s;
    seedChillerGraph(s, true);
    s.plate.loopResult = secondaryResult(false, true);
    s.plate.resultInputRevision = s.plateInputRevision; s.plate.loopResultInputRevision = s.plateInputRevision;
    const auto r = s.applySecondaryLoopToEvaporator();
    check(!r.ok && r.reason == "The secondary-loop result carries no evaporator capacity rate — run "
                               "the loop with an evaporator-UA or from-cycle sink to convergence first.",
          "verbatim reason: setpoint result has no capacity rate", r.reason);
    s.plate.loopResult = secondaryResult(true, false);
    s.plate.resultInputRevision = s.plateInputRevision; s.plate.loopResultInputRevision = s.plateInputRevision;
    const auto r2 = s.applySecondaryLoopToEvaporator();
    check(!r2.ok && r2.reason.find("to convergence first") != std::string::npos,
          "an unconverged closure is refused with the same reason", r2.reason);
  }
  // Zero / multiple evaporators ⇒ the applyPlateToLoop-shaped refusals.
  {
    AppState s;
    seedChillerGraph(s, false);  // the absorber is a cold plate: no evaporator part
    s.plate.loopResult = secondaryResult(true, true);
    s.plate.resultInputRevision = s.plateInputRevision; s.plate.loopResultInputRevision = s.plateInputRevision;
    const auto r = s.applySecondaryLoopToEvaporator();
    check(!r.ok && r.reason == "The graph has no evaporator part to receive the loop results.",
          "verbatim reason: no evaporator", r.reason);
  }
  {
    AppState s;
    PartNode e1{"evap-1", Vec2{0, 0}, defaultPartData(PartKind::Evaporator)};
    PartNode e2{"evap-2", Vec2{0, 0}, defaultPartData(PartKind::Evaporator)};
    s.setGraph({e1, e2}, {});
    s.plate.loopResult = secondaryResult(true, true);
    s.plate.resultInputRevision = s.plateInputRevision; s.plate.loopResultInputRevision = s.plateInputRevision;
    const auto r = s.applySecondaryLoopToEvaporator();
    check(!r.ok && r.reason == "Multiple evaporator parts in the graph — apply the values manually.",
          "verbatim reason: multiple evaporators", r.reason);
  }
  // Success (acceptance (ii)): the Evaporator node carries T_ret and C EXACTLY, its UA is kept,
  // a cold-plate node elsewhere in the graph is byte-untouched, the cycle is stale.
  {
    AppState s;
    seedChillerGraph(s, true);
    PartNode plate{"plate-9", Vec2{500, 0}, defaultPartData(PartKind::Coldplate)};
    ColdPlateData seed = std::get<ColdPlateData>(plate.data);
    seed.Q = 123.0;
    seed.evapDP = 4.5;
    seed.linkedToPlateLab = false;
    seed.flooded = true;
    plate.data = PartData{seed};
    std::vector<PartNode> nodes = s.nodes;
    nodes.push_back(plate);
    s.setGraph(nodes, s.edges);
    s.cycleResult = solvedCycle(250.0);
    s.cycleStale = false;
    const EvaporatorData before = std::get<EvaporatorData>(s.nodes[3].data);
    s.plate.loopResult = secondaryResult(true, true);
    s.plate.resultInputRevision = s.plateInputRevision; s.plate.loopResultInputRevision = s.plateInputRevision;
    const auto r = s.applySecondaryLoopToEvaporator();
    check(r.ok, "applySecondaryLoopToEvaporator succeeds on a single thermal Evaporator", r.reason);
    const EvaporatorData& after = std::get<EvaporatorData>(s.nodes[3].data);
    check(after.mediumInletT == 253.09057214463661 && after.mediumFlowCapacity == 618.39631361439217,
          "apply writes mediumInletT == T_ret and mediumFlowCapacity == sinkCapacityRate EXACTLY");
    check(after.UA == before.UA, "apply keeps the part's UA");
    const ColdPlateData& cp = std::get<ColdPlateData>(s.nodes[4].data);
    check(cp.Q == 123.0 && cp.evapDP == 4.5 && !cp.linkedToPlateLab && cp.flooded,
          "apply leaves the cold-plate node byte-untouched (Q, evapDP, link, flooded)");
    check(s.cycleStale, "apply marks the cycle stale (via updateNodeData)");
  }
}

// E14/M4 (D-E14-12, acceptance (vii)): `component` persists as ONE integer key after `material`
// (emitted last — the struct's declaration order), resolves identically through the app import and
// both lowering doors, and the app's tag / hide / re-import bookkeeping never moves the component
// body off the part the CAD put it on.
void componentBodyRoundTrips() {
  AppState st;
  SourceBodySpec body;
  body.id = "gpu"; body.power = 60; body.component = 1;
  body.material = PlateMaterial{"silicon", 150.0};
  HeatRegionSpec hot;
  hot.id = "gpu.hot"; hot.w = 0.001; hot.d = 0.001; hot.h = 0.001; hot.power = 10;
  body.regions = {hot};
  st.plate.sourceBodies = {body};
  const auto saved = st.serializeDesign();
  {
    const nlohmann::ordered_json doc = nlohmann::ordered_json::parse(saved);
    const nlohmann::ordered_json& e = doc.at("plate").at("sourceBodies").at(0);
    std::vector<std::string> keys;
    for (auto it = e.begin(); it != e.end(); ++it) keys.push_back(it.key());
    check(keys == std::vector<std::string>{"id", "x", "y", "w", "d", "h", "power", "material",
                                           "regions", "component"},
          "component: emitted LAST, after material and regions (the struct's declaration order)");
    check(e.at("component").is_number_integer() && e.at("component") == 1,
          "component: persisted as one integer token");
  }
  AppState reopened;
  check(reopened.loadDesign(saved).ok && reopened.plate.sourceBodies.size() == 1 &&
        reopened.plate.sourceBodies[0].component == 1, "component: integer persists and reloads");
  check(reopened.serializeDesign() == saved, "component: save->load->save is byte-identical");
  reopened.plate.sourceBodies[0].component.reset();
  check(reopened.serializeDesign().find("\"component\"") == std::string::npos,
        "component: clearing removes the persisted key");
  for (const nlohmann::json& bad : {nlohmann::json(-1), nlohmann::json(1.5),
                                  nlohmann::json("1"), nlohmann::json(nullptr)}) {
    auto doc = nlohmann::json::parse(saved);
    doc["plate"]["sourceBodies"][0]["component"] = bad;
    AppState invalid;
    check(invalid.loadDesign(doc.dump()).ok && invalid.plate.sourceBodies.empty(),
          "component: malformed index never silently becomes an analytic box");
  }
  // Hidden component zero must not renumber source component one. Plate component two stays
  // at its existing world coordinates; no merged-bbox translation is introduced by tagging.
  const TriangleMesh assembly = concatTwo(concatTwo(testBox(.1,.1,.1,.102,.102,.102),
      testBox(.02,.02,-.002,.04,.04,0)), testBox(0,0,0,.06,.06,.008));
  st.plate.sourceBodies.clear();
  st.importPlateMesh(std::make_shared<TriangleMesh>(assembly), "assembly.stl");
  MeshImportSettings importedSettings = st.plate.meshImport;
  importedSettings.hiddenBodies = {0};
  st.setMeshImport(importedSettings);
  st.plate.sourceBodies = {body};
  st.refreshSourceBodyGeometry();
  const auto in = st.plateInput();
  check(in.has_value() && in->sourceBodyComponents.size() == 3 &&
        !in->sourceBodyComponents[0] && in->sourceBodyComponents[1].has_value(),
        "component: hidden slots preserve stable original indices");
  check(st.plate.meshBounds && (*st.plate.meshBounds)[0][2] == 0 &&
        st.plate.mesh->positions == st.plate.bodies[2].positions,
        "component: source removed from plate geometry without changing its datum");
  DesignFile file;
  const auto authored = st.serializeDesign();
  check(file.open(authored).ok, "component: authored import document opens");
  const auto lower = cryo::plate::lowerDesign(file, *st.plate.mesh, &st.plate.bodies,
                                             &st.plate.meshImport.hiddenBodies);
  check(lower.ok && lower.input.mesh.positions == in->mesh.positions &&
        lower.input.sourceBodyComponents[1]->positions == in->sourceBodyComponents[1]->positions,
        "component: lowerDesign with the app's component list matches plateInput");
  {  // The legacy --mesh door (legacy_plate_cli.cpp): lowerDesign with NO component list re-splits
     // the raw override itself (design_lower.cpp's splitComponents branch). That door accepts only
     // an identity import (-z, no centring, nothing hidden) and must then resolve exactly what the
     // app's import resolves: the same plate-only mesh, slot layout and CAD bounds.
    AppState legacy;
    legacy.importPlateMesh(std::make_shared<TriangleMesh>(assembly), "assembly.stl");
    legacy.plate.sourceBodies = {body};
    legacy.refreshSourceBodyGeometry();
    const auto appIn = legacy.plateInput();
    DesignFile legacyFile;
    auto legacyDocument = nlohmann::ordered_json::parse(legacy.serializeDesign());
    legacyDocument["plate"].erase("geometry");
    check(legacyFile.open(legacyDocument.dump()).ok, "component: legacy identity import document opens");
    const auto raw = cryo::plate::lowerDesign(legacyFile, assembly);  // no component list
    check(appIn.has_value() && raw.ok && raw.input.mesh.positions == appIn->mesh.positions &&
              raw.input.sourceBodyComponents.size() == 3 &&
              appIn->sourceBodyComponents.size() == 3 && !raw.input.sourceBodyComponents[0] &&
              !raw.input.sourceBodyComponents[2] && raw.input.sourceBodyComponents[1] &&
              appIn->sourceBodyComponents[1] &&
              raw.input.sourceBodyComponents[1]->positions ==
                  appIn->sourceBodyComponents[1]->positions,
          "component: legacy raw --mesh lowering splits the assembly into the app's slots");
    check(raw.ok && raw.input.sourceBodies.size() == 1 && appIn.has_value() &&
              appIn->sourceBodies.size() == 1,
          "component: legacy raw --mesh lowering carries the one body");
    if (raw.ok && raw.input.sourceBodies.size() == 1 && appIn.has_value() &&
        appIn->sourceBodies.size() == 1) {
      const SourceBodySpec& rb = raw.input.sourceBodies[0];
      const SourceBodySpec& ab = appIn->sourceBodies[0];
      check(rb.component == 1 && rb.x == ab.x && rb.y == ab.y && rb.w == ab.w && rb.d == ab.d &&
                rb.h == ab.h && rb.h == 0.0 - static_cast<double>(static_cast<float>(-.002)),
            "component: legacy raw --mesh lowering rewrites the app's CAD bounds");
    }
  }
  // D-E14-12: "Analytic box" REPLACES the component. The released die is hidden, so the box (it
  // keeps the die's CAD bounds and hangs from the plate underside) lands in the die's own slot
  // instead of under a plate-material copy of the die.
  const auto rev = st.plateInputRevision;
  tagSourceBodyComponent(st, 0, std::nullopt);
  check(st.plateInputRevision == rev + 1 &&
            st.plate.meshImport.hiddenBodies == std::vector<int>{0, 1} &&
            st.plate.mesh->positions == st.plate.bodies[2].positions &&
            (*st.plate.meshBounds)[0][2] == 0,
        "component: Analytic box hides the released component and invalidates exactly once");
  {
    const SourceBodySpec& box = st.plate.sourceBodies[0];
    const auto f = [](double v) { return static_cast<double>(static_cast<float>(v)); };
    check(!box.component && box.x == f(.02) && box.y == f(.02) && box.w == f(.04) - f(.02) &&
              box.d == f(.04) - f(.02) && box.h == 0.0 - f(-.002),
          "component: the box keeps the CAD bounds, i.e. the die's slot under the plate");
    const auto boxIn = st.plateInput();
    check(boxIn.has_value() && boxIn->sourceBodyComponents.empty() &&
              boxIn->mesh.positions == st.plate.bodies[2].positions,
          "component: the box solve sees the plate alone (no die folded into the plate solid)");
  }
  tagSourceBodyComponent(st, 0, 1);
  check(st.plateInputRevision == rev + 2 &&
            st.plate.meshImport.hiddenBodies == std::vector<int>{0} &&
            st.plate.sourceBodies[0].component == 1 &&
            st.plate.mesh->positions == st.plate.bodies[2].positions,
        "component: selecting the hidden component again shows and binds it (a round trip)");
  check(st.loadDesign(authored).ok && st.plate.mesh->positions == st.plate.bodies[2].positions,
        "component: reopening with unchanged import settings refreshes plate geometry");
  {  // Settings that DO differ take the load's own re-derive, which separates with the adopted
     // tags: the session's untagged, unhidden split must not survive the reopen.
    AppState fresh;
    fresh.importPlateMesh(std::make_shared<TriangleMesh>(assembly), "assembly.stl");
    const bool untouched = fresh.plate.meshImport.hiddenBodies.empty() &&
                           fresh.plate.mesh->positions != fresh.plate.bodies[2].positions;
    check(untouched && fresh.loadDesign(authored).ok &&
              fresh.plate.meshImport.hiddenBodies == std::vector<int>{0} &&
              fresh.plate.mesh->positions == fresh.plate.bodies[2].positions,
          "component: reopening with CHANGED import settings re-derives plate geometry");
  }
  // Exact geometry is its identity; a different filename does not invalidate a proven match.
  st.importPlateMesh(std::make_shared<TriangleMesh>(assembly), "other.stl");
  check(st.plate.sourceBodies[0].component == 1 && st.plate.meshImport.hiddenBodies == std::vector<int>{0} &&
            st.plate.mesh && st.plate.mesh->positions.size() == 108,
        "component: exact geometry retains component tags under a different filename");
  {  // The OTHER door of the same rule: OPENING a design that names a DIFFERENT mesh than the live
     // import. Its component index names nothing in the live assembly, so the tag is released —
     // it must not bind to the live part that happens to have index 1 and pull it out of the
     // plate — while the file's CAD bounds stay as the analytic box. A matching name still binds.
    nlohmann::json doc = nlohmann::json::parse(authored);
    doc["plate"].erase("geometry");  // legacy document has no identity evidence
    doc["plate"]["meshName"] = "b.stl";
    doc["plate"].erase("meshImport");  // nothing hidden: the whole live import is plate geometry
    const double savedW = doc["plate"]["sourceBodies"][0]["w"].get<double>();
    AppState wrong;
    wrong.importPlateMesh(std::make_shared<TriangleMesh>(assembly), "a.stl");
    check(wrong.loadDesign(doc.dump()).ok &&
              wrong.plate.expectedMeshName == std::optional<std::string>("b.stl") &&
              !wrong.plate.sourceBodies[0].component && wrong.plate.sourceBodies[0].w == savedW &&
              wrong.hasUnresolvedGeometryBindings() && !wrong.plateInput() &&
              wrong.plate.mesh && wrong.plate.mesh->positions.size() == 324,
          "component: legacy document leaves mappings explicitly unresolved against a different live mesh");
    doc["plate"]["meshName"] = "a.stl";
    AppState same;
    same.importPlateMesh(std::make_shared<TriangleMesh>(assembly), "a.stl");
    check(same.loadDesign(doc.dump()).ok && !same.plate.sourceBodies[0].component &&
              same.hasUnresolvedGeometryBindings() && !same.plateInput() &&
              same.plate.mesh && same.plate.mesh->positions.size() == 324,
          "component: matching legacy filename alone cannot certify a body mapping");
  }
  {  // D-E14-18: tagging the ONLY visible component leaves no plate geometry although a mesh is
     // loaded. That is named, never reported as "no mesh"; releasing it never hides the last plate.
    AppState lone;
    SourceBodySpec die;
    die.id = "die"; die.power = 10;
    lone.plate.sourceBodies = {die};
    lone.importPlateMesh(std::make_shared<TriangleMesh>(testBox(0, 0, 0, .02, .02, .002)),
                         "lone.stl");
    check(lone.emptyPlateImportReason().empty() && AppState{}.emptyPlateImportReason().empty(),
          "component: no reason while a plate exists, or when nothing was imported");
    tagSourceBodyComponent(lone, 0, 0);
    check(lone.plate.rawImport && !lone.plate.mesh && !lone.plateInput() &&
              lone.emptyPlateImportReason().find("hidden or tagged as a source body") !=
                  std::string::npos,
          "component: tagging every visible component names the empty plate");
    tagSourceBodyComponent(lone, 0, std::nullopt);
    check(lone.plate.meshImport.hiddenBodies.empty() && lone.plate.mesh &&
              lone.plate.mesh->positions.size() == 108 && lone.emptyPlateImportReason().empty(),
          "component: releasing the last plate geometry returns it instead of hiding it");
  }
}

// E18 2B.1 (spec 2B acceptance test 6(a)): ports are plate-local (bbox minimum subtracted), so a
// centred import, whose mesh minimum is negative in x and y, must still feed the channel in a
// Uniform solve. Before the frame fix the voxel path read the ports against the raw mesh minimum:
// the inlet band landed mid-channel, the outlet band fell off the grid, and the couple returned
// CHANNEL_PORT_UNMATCHED and the uniform-h fallback.
cryo::LiquidPropTable centredImportLiquidTable() {
  // The singlephase_unit_test fixture: constant cp, so no CoolProp is needed.
  cryo::LiquidPropTable t;
  t.fluid = "Water";
  t.pressure = 1e5;
  t.Tsat = 372.76;
  for (int i = 0; i < 8; ++i) {
    const double Ti = 290.0 + 70.0 * i / 7.0;
    t.T.push_back(Ti);
    t.h.push_back(4180.0 * (Ti - 290.0));
    t.rho.push_back(1000.0 - 0.5 * (Ti - 290.0));
    t.mu.push_back(1e-3);
    t.k.push_back(0.6);
    t.cp.push_back(4180.0);
  }
  return t;
}

void centredImportPortsResolve() {
  AppState s;
  s.loadPlateDesignPreset("waterblock");
  s.importPlateMesh(std::make_shared<const TriangleMesh>(cryo::plate::generateWaterblockMesh(
                        0.06, 0.02, 0.008, 0.005, 0.002, 0.058, 0.002, 0.006)),
                    "waterblock.stl");
  MeshImportSettings next = s.plate.meshImport;
  next.center = true;
  s.setMeshImport(next);
  check(s.plate.meshBounds.has_value(), "centred import: bounds computed");
  if (!s.plate.meshBounds) return;
  const auto& b = *s.plate.meshBounds;
  check(b[0][0] < 0 && b[0][1] < 0 && b[0][2] == 0, "centred import: mesh minimum is negative in x and y");
  const auto ports = cryo::app::proposePorts(b[0], b[1]);
  check(ports.has_value(), "centred import: auto-propose yields ports");
  if (!ports) return;
  s.plate.channels.inlet = ports->inlet;
  s.plate.channels.outlet = ports->outlet;
  s.plate.voxelSize = 0.0005;
  // New designs default to Adaptive; this case pins the Uniform (voxel) path explicitly.
  s.plate.discretization = DiscretizationSpec{1, DiscretizationMode::Uniform, std::nullopt};
  s.markPlateInputChanged();
  const std::optional<PlateSimInput> in = s.plateInput();
  check(in.has_value() && in->channels.has_value(), "centred import: plateInput carries channels");
  if (!in || !in->channels) return;

  // The spec's form: resolveChannelPorts on voxelize(plateInput()->mesh, 0.5 mm).
  const cryo::plate::VoxelizeOutcome vox = cryo::plate::voxelize(in->mesh, 0.0005);
  check(vox.ok, "centred import: waterblock voxelizes at 0.5 mm");
  if (!vox.ok) return;
  const cryo::plate::ResolveChannelPortsResult resolved = cryo::plate::resolveChannelPorts(
      vox.grid, in->channels->inlet, in->channels->outlet, cryo::plate::meshBounds(in->mesh).min);
  bool critical = false;
  for (const SimWarning& w : resolved.ports.warnings)
    if (w.severity == WarningSeverity::Critical) critical = true;
  check(resolved.ports.fedChannelIds == std::vector<int32_t>{0} && !critical,
        "centred import: resolveChannelPorts feeds channel 0 with no critical warning");

  const cryo::PlateSimResult r =
      cryo::plate::simulatePlate(*in, std::nullopt, nullptr, {}, centredImportLiquidTable());
  bool portWarning = false;
  std::string codes;
  for (const SimWarning& w : r.warnings) {
    codes += w.code + " ";
    if (w.code.rfind("CHANNEL_PORT_", 0) == 0 || w.code == "CHANNEL_NONE_FED") portWarning = true;
  }
  check(r.ok && !portWarning && r.channels.has_value(),
        "centred import: Uniform solve feeds the channel (no CHANNEL_PORT_* fallback)", codes);
}

// E18 2B.2 (spec 2B acceptance test 6(b)): ports are plate-local, so when tagging or hiding a
// component moves the plate's bbox minimum, carryPlateItemsWithDatum (carryPortsWithDatum before
// E18 2A.7, [F] amendment C2) shifts them by the same amount and
// each keeps its world position: port + plate bbox minimum is unchanged.
std::array<double, 3> portAnchor(const std::optional<PortRegion>& port) {
  if (!port) return {std::nan(""), std::nan(""), std::nan("")};
  if (const auto* box = std::get_if<PortBox>(&*port)) return box->min;
  return std::get<PortSphere>(*port).center;
}

std::array<double, 3> plateSolveMin(const AppState& s) {
  const std::optional<PlateSimInput> in = s.plateInput();
  if (!in || in->mesh.positions.empty()) return {std::nan(""), std::nan(""), std::nan("")};
  return cryo::plate::meshBounds(in->mesh).min;
}

bool worldUnchanged(const std::array<double, 3>& before, const std::array<double, 3>& min,
                    const std::array<double, 3>& port, double tol) {
  for (std::size_t a = 0; a < 3; ++a)
    if (!(std::abs(min[a] + port[a] - before[a]) <= tol)) return false;
  return true;
}

void portsFollowTheDatum() {
  AppState s;
  SourceBodySpec die;
  die.id = "die"; die.power = 50;
  s.plate.sourceBodies = {die};
  // Component 0 is the 60 x 40 x 8 mm plate, component 1 a die below it that also overhangs the
  // plate's -x and -y sides (so tagging it moves the minimum on all three axes), component 2 a
  // bracket beside the plate's -x side (hidden from the Geometry card below).
  s.importPlateMesh(std::make_shared<TriangleMesh>(concatTwo(
                        concatTwo(testBox(0, 0, 0, .06, .04, .008),
                                  testBox(-.005, -.004, -.002, .015, .012, 0)),
                        testBox(-.012, .01, .001, -.002, .03, .006))),
                    "plate-die-bracket.stl");
  check(s.plate.bodies.size() == 3, "ports datum: three components imported", std::to_string(s.plate.bodies.size()));
  if (s.plate.bodies.size() != 3) return;
  s.plate.channels.enabled = true;
  s.plate.channels.inlet = PortRegion{PortBox{{0.002, 0.015, 0.002}, {0.006, 0.025, 0.006}}};
  s.plate.channels.outlet = PortRegion{PortSphere{{0.055, 0.02, 0.004}, 0.002}};
  const PortRegion outletBefore = *s.plate.channels.outlet;
  s.markPlateInputChanged();
  const std::array<double, 3> min0 = plateSolveMin(s);
  check(min0[0] == static_cast<double>(-.012f) && min0[1] == static_cast<double>(-.004f) &&
            min0[2] == static_cast<double>(-.002f),
        "ports datum: untagged, the plate minimum is the die's and bracket's corner");
  std::array<double, 3> inletWorld{}, outletWorld{};
  for (std::size_t a = 0; a < 3; ++a) {
    inletWorld[a] = min0[a] + portAnchor(s.plate.channels.inlet)[a];
    outletWorld[a] = min0[a] + portAnchor(s.plate.channels.outlet)[a];
  }
  const double inletWidth = std::get<PortBox>(*s.plate.channels.inlet).max[0] -
                            std::get<PortBox>(*s.plate.channels.inlet).min[0];

  // Tag the die: it leaves the plate, whose minimum rises 2 mm in z and moves +4 mm in y; x stays
  // at the bracket's -12 mm.
  s.markDocumentSaved();
  tagSourceBodyComponent(s, 0, 1);
  const std::array<double, 3> min1 = plateSolveMin(s);
  check(min1[0] == min0[0] && min1[1] == 0.0 && min1[2] == 0.0,
        "ports datum: tagging the die moves the plate minimum in y and z");
  check(worldUnchanged(inletWorld, min1, portAnchor(s.plate.channels.inlet), 1e-12) &&
            worldUnchanged(outletWorld, min1, portAnchor(s.plate.channels.outlet), 1e-12),
        "ports datum (6b): tagging the die leaves port + plate bbox minimum unchanged to 1e-12 m");
  check(std::abs(std::get<PortBox>(*s.plate.channels.inlet).max[0] -
                 std::get<PortBox>(*s.plate.channels.inlet).min[0] - inletWidth) < 1e-15 &&
            std::get<PortSphere>(*s.plate.channels.outlet).radius == 0.002,
        "ports datum: a carry moves a port and never resizes it");
  check(s.documentDirty(), "ports datum: a carried port is a saved-value change (document dirty)");
  {
    // Isolate the port: a saved state whose only change is a carried port (the hidden list that
    // would move the datum is passed but never stored) still reads dirty.
    // The ports are put back afterwards, so the walk below starts from the same state.
    // E18 2A.7: the one carry (carryPlateItemsWithDatum) moves the loads too, so everything but
    // the channels is put back right after it, and the memo it wrote is restored as well.
    const auto savedChannels = s.plate.channels;
    const PlateLabState savedPlate = s.plate;
    const PlateDatumCarryMemo savedMemo = s.plateDatumCarry;
    s.markDocumentSaved();
    const auto inletBefore = portAnchor(s.plate.channels.inlet);
    carryPlateItemsWithDatum(s, s.plate.sourceBodies, std::vector<int>{2});
    {
      PlateChannelsUI carried = s.plate.channels;
      s.plate = savedPlate;
      s.plate.channels = std::move(carried);
      s.plateDatumCarry = savedMemo;
    }
    check(portAnchor(s.plate.channels.inlet) != inletBefore && s.plate.meshImport.hiddenBodies.empty() &&
              s.documentDirty(),
          "ports datum: a carried port alone makes the document dirty");
    s.plate.channels = savedChannels;
    check(!s.documentDirty(), "ports datum: putting the ports back returns to the saved document");
  }

  // Hide the bracket from the Geometry card: the minimum moves +12 mm in x, the ports follow.
  MeshImportSettings hide = s.plate.meshImport;
  hide.hiddenBodies = {2};
  s.setMeshImport(hide);
  const std::array<double, 3> min2 = plateSolveMin(s);
  check(min2[0] == 0.0 && min2[1] == 0.0 && min2[2] == 0.0,
        "ports datum: hiding the bracket moves the plate minimum in x");
  check(worldUnchanged(inletWorld, min2, portAnchor(s.plate.channels.inlet), 1e-12) &&
            worldUnchanged(outletWorld, min2, portAnchor(s.plate.channels.outlet), 1e-12),
        "ports datum: hiding a component keeps every port's world position to 1e-12 m");

  // Show it, release the die: back to the first datum, so the ports return to their first values.
  hide.hiddenBodies.clear();
  s.setMeshImport(hide);
  tagSourceBodyComponent(s, 0, std::nullopt);  // the analytic box hides the die
  hide = s.plate.meshImport;
  check(hide.hiddenBodies == std::vector<int>{1}, "ports datum: releasing the die hides it");
  hide.hiddenBodies.clear();
  s.setMeshImport(hide);
  const std::array<double, 3> min3 = plateSolveMin(s);
  check(min3 == min0 && worldUnchanged(inletWorld, min3, portAnchor(s.plate.channels.inlet), 1e-12) &&
            worldUnchanged(outletWorld, min3, portAnchor(s.plate.channels.outlet), 1e-12),
        "ports datum: the round trip returns the datum and every port's world position");
  const PortSphere& outletAfter = std::get<PortSphere>(*s.plate.channels.outlet);
  const PortSphere& outletFirst = std::get<PortSphere>(outletBefore);
  check(std::abs(outletAfter.center[0] - outletFirst.center[0]) < 1e-15 &&
            std::abs(outletAfter.center[1] - outletFirst.center[1]) < 1e-15 &&
            std::abs(outletAfter.center[2] - outletFirst.center[2]) < 1e-15,
        "ports datum: the round trip returns the plate-local values");

  // A centred import re-centres on every hide; the datum is measured on one component array, so
  // only the plate-relative shift moves the ports (the plate component is the fixed reference).
  MeshImportSettings centred = s.plate.meshImport;
  centred.center = true;
  const std::array<double, 3> portBeforeCentre = portAnchor(s.plate.channels.inlet);
  s.setMeshImport(centred);
  check(portAnchor(s.plate.channels.inlet) == portBeforeCentre,
        "ports datum: a centre toggle moves no port (a rigid shift)");
  auto plateComponentMin = [&]() { return cryo::plate::meshBounds(s.plate.bodies[0]).min; };
  std::array<double, 3> relBefore{};
  const std::array<double, 3> minC = plateSolveMin(s);
  for (std::size_t a = 0; a < 3; ++a)
    relBefore[a] = minC[a] + portAnchor(s.plate.channels.inlet)[a] - plateComponentMin()[a];
  centred.hiddenBodies = {2};
  s.setMeshImport(centred);
  const std::array<double, 3> minD = plateSolveMin(s);
  bool relKept = true;
  for (std::size_t a = 0; a < 3; ++a)
    relKept = relKept && std::abs(minD[a] + portAnchor(s.plate.channels.inlet)[a] -
                                  plateComponentMin()[a] - relBefore[a]) < 1e-9;
  check(minD[0] != minC[0] && relKept,
        "ports datum: on a centred import a hide keeps the port fixed to the plate (f32 re-centre)");
}

// E18 2A.7 (frame-and-ports F1-2B-01, [F] ruling 44): one hide moves no authored item relative to
// the plate. The reviewer's case: a 40 x 20 x 10 mm plate at x 0..40 mm and a fitting beside it at
// x -15..-1 mm. Hiding the fitting moves the plate's bbox minimum +15 mm in x; before 2A.7 the
// ports followed and the loads, the IHS block and the analytic bodies did not, so the die moved
// 15 mm on the plate (world x 15..25 -> 30..40 mm) next to the outlet.
bool sameOptionalPort(const std::optional<PortRegion>& a, const std::optional<PortRegion>& b) {
  if (a.has_value() != b.has_value()) return false;
  if (!a) return true;
  if (a->index() != b->index()) return false;
  if (const auto* x = std::get_if<PortBox>(&*a)) {
    const PortBox& y = std::get<PortBox>(*b);
    return x->min == y.min && x->max == y.max;
  }
  const PortSphere& x = std::get<PortSphere>(*a);
  const PortSphere& y = std::get<PortSphere>(*b);
  return x.center == y.center && x.radius == y.radius;
}

void datumCarriesEveryPlateItem() {
  AppState s;
  s.importPlateMesh(std::make_shared<TriangleMesh>(concatTwo(
                        testBox(0, 0, 0, .04, .02, .01), testBox(-.015, .005, .002, -.001, .015, .008))),
                    "plate-fitting.stl");
  check(s.plate.bodies.size() == 2, "hide carry: two components imported");
  if (s.plate.bodies.size() != 2) return;
  const int fitting = cryo::plate::meshBounds(s.plate.bodies[0]).min[0] < -0.01 ? 0 : 1;
  const auto rect = [](double x, double y, double w, double d, std::optional<LoadFaceDir> face,
                       const std::string& label) {
    HeatSourceRect r{x, y, w, d, 10, label};
    r.face = face;
    return r;
  };
  // Plate-local values while the fitting is shown (the minimum is the fitting's x, -15 mm).
  s.plate.channels.enabled = true;
  s.plate.channels.inlet = PortRegion{PortBox{{0.017, 0.008, 0.003}, {0.020, 0.012, 0.007}}};
  s.plate.channels.outlet = PortRegion{PortSphere{{0.052, 0.01, 0.005}, 0.0015}};
  s.plate.channels.bathSeal = PortRegion{PortBox{{0.02, 0.002, 0.0}, {0.04, 0.018, 0.01}}};
  s.plate.load.sources = {
      rect(0.030, 0.005, 0.010, 0.010, LoadFaceDir::PosZ, "die"),     // world x 15..25 mm
      rect(0.020, 0.002, 0.005, 0.005, std::nullopt, "base"),         // the shipped -z default
      rect(0.025, 0.002, 0.004, 0.003, LoadFaceDir::PosY, "side +y"),  // along x, up z
      rect(0.004, 0.002, 0.004, 0.003, LoadFaceDir::PosX, "side +x"),  // along y, up z
      rect(0.002, 0.007, 0.004, 0.004, LoadFaceDir::NegZ, "on fitting")};  // world x -13..-9 mm
  s.plate.ihsBlock = cryo::IhsBlockSpec{0.020, 0.004, 0.010, 0.010, 1};
  SourceBodySpec chip;
  chip.id = "chip";
  chip.x = 0.022; chip.y = 0.006; chip.w = 0.006; chip.d = 0.006; chip.h = 0.002; chip.power = 20;
  s.plate.sourceBodies = {chip};
  s.plate.jet = PlateJetUI{};
  s.plate.jet->target = cryo::FloodedJetTarget{0.018, 0.004, 0.010, 0.010};
  s.markPlateInputChanged();
  const PlateLabState first = s.plate;
  const std::array<double, 3> min0 = plateSolveMin(s);
  check(min0[0] == static_cast<double>(-.015f) && min0[1] == 0.0 && min0[2] == 0.0,
        "hide carry: shown, the plate minimum is the fitting's x");

  // World x of every x-carried coordinate (rect, footprint or port min corner), for comparison.
  const auto worldX = [](const PlateLabState& p, double minX) {
    std::vector<double> xs;
    for (const HeatSourceRect& r : p.load.sources)
      if (r.face != LoadFaceDir::PosX) xs.push_back(minX + r.x);
    xs.push_back(minX + p.ihsBlock->x);
    xs.push_back(minX + p.sourceBodies[0].x);
    xs.push_back(minX + p.jet->target.x);
    xs.push_back(minX + portAnchor(p.channels.inlet)[0]);
    xs.push_back(minX + portAnchor(p.channels.outlet)[0]);
    xs.push_back(minX + portAnchor(p.channels.bathSeal)[0]);
    return xs;
  };
  const std::vector<double> world0 = worldX(s.plate, min0[0]);

  const uint64_t rev0 = s.plateInputRevision;
  MeshImportSettings hide = s.plate.meshImport;
  hide.hiddenBodies = {fitting};
  s.setMeshImport(hide);
  const std::array<double, 3> min1 = plateSolveMin(s);
  check(min1[0] == 0.0 && min1[1] == 0.0 && min1[2] == 0.0,
        "hide carry: hiding the fitting moves the plate minimum +15 mm in x");
  check(s.plateInputRevision == rev0 + 1, "hide carry: the hide advances plateInputRevision once");
  const std::vector<double> world1 = worldX(s.plate, min1[0]);
  bool kept = world1.size() == world0.size();
  for (std::size_t i = 0; kept && i < world0.size(); ++i)
    kept = std::abs(world1[i] - world0[i]) <= 1e-12;
  check(kept, "hide carry: every load, the IHS block, the analytic body, the jet target, both "
              "ports and the bath seal keep their world x to 1e-12 m");
  const HeatSourceRect* die = nullptr;
  for (const HeatSourceRect& r : s.plate.load.sources)
    if (r.label == std::optional<std::string>("die")) die = &r;
  check(die && std::abs(die->x - (0.030 - static_cast<double>(.015f))) <= 1e-15 &&
            std::abs(die->x - portAnchor(s.plate.channels.inlet)[0] - (0.030 - 0.017)) <= 1e-15,
        "hide carry: the die stays 15 mm into the plate body and 13 mm from the inlet",
        die ? std::to_string(die->x) : "none");
  // Only x moved: every y and z (and every size and power) has its first bits.
  bool yzKept = s.plate.load.sources.size() == first.load.sources.size();
  for (std::size_t i = 0; yzKept && i < first.load.sources.size(); ++i) {
    const HeatSourceRect& a = first.load.sources[i];
    const HeatSourceRect& b = s.plate.load.sources[i];
    const bool alongY = a.face == LoadFaceDir::PosX;  // a +x face's x runs along world y
    yzKept = b.y == a.y && b.w == a.w && b.d == a.d && b.power == a.power &&
             (alongY ? b.x == a.x : true);
  }
  check(yzKept && s.plate.ihsBlock->y == first.ihsBlock->y &&
            s.plate.sourceBodies[0].y == chip.y && s.plate.sourceBodies[0].h == chip.h &&
            s.plate.jet->target.y == first.jet->target.y &&
            portAnchor(s.plate.channels.inlet)[1] == portAnchor(first.channels.inlet)[1] &&
            portAnchor(s.plate.channels.inlet)[2] == portAnchor(first.channels.inlet)[2],
        "hide carry: y, z, sizes and power are untouched (the shift is in x only)");
  // An item that leaves the plate keeps its world position: the load on the fitting is now at
  // plate-local x -13 mm (off the plate's -x edge), not clamped, moved or deleted.
  const HeatSourceRect& onFitting = s.plate.load.sources[4];
  check(onFitting.label == std::optional<std::string>("on fitting") && onFitting.x < 0 &&
            std::abs(onFitting.x - (0.002 - static_cast<double>(.015f))) <= 1e-15 &&
            s.plate.load.sources.size() == first.load.sources.size(),
        "hide carry: a load on the hidden component keeps its world position, off the plate",
        std::to_string(onFitting.x));

  // Show the fitting again: every item returns to its first plate-local values exactly.
  hide.hiddenBodies.clear();
  s.setMeshImport(hide);
  bool exact = true;
  for (std::size_t i = 0; i < first.load.sources.size(); ++i) {
    const HeatSourceRect& a = first.load.sources[i];
    const HeatSourceRect& b = s.plate.load.sources[i];
    exact = exact && a.x == b.x && a.y == b.y && a.w == b.w && a.d == b.d;
  }
  exact = exact && s.plate.ihsBlock->x == first.ihsBlock->x && s.plate.ihsBlock->y == first.ihsBlock->y &&
          s.plate.sourceBodies[0].x == chip.x && s.plate.sourceBodies[0].y == chip.y &&
          s.plate.jet->target.x == first.jet->target.x && s.plate.jet->target.y == first.jet->target.y &&
          sameOptionalPort(s.plate.channels.inlet, first.channels.inlet) &&
          sameOptionalPort(s.plate.channels.outlet, first.channels.outlet) &&
          sameOptionalPort(s.plate.channels.bathSeal, first.channels.bathSeal);
  check(exact, "hide carry: showing the fitting again returns every item to its first values "
               "exactly");
  check(plateSolveMin(s) == min0, "hide carry: and the datum is the first one");
}

// E18 2A.7 ([F] amendment A6): the reverse of a datum carry is exact, by the anchored base. A plain
// carry x' = x - s is not undone by x' + s (on this rig 0.007 came back as 0.0069999999999999993
// and 0.0015 as 0.0014999999999999996), and one changed last digit changes the run fingerprint and
// the saved bytes. Every comparison here is of bits.
std::uint64_t bitsOf(double v) { return std::bit_cast<std::uint64_t>(v); }

void pushPortBits(std::vector<std::uint64_t>& out, const std::optional<PortRegion>& port) {
  if (!port) return;
  if (const auto* box = std::get_if<PortBox>(&*port)) {
    for (std::size_t a = 0; a < 3; ++a) {
      out.push_back(bitsOf(box->min[a]));
      out.push_back(bitsOf(box->max[a]));
    }
    return;
  }
  const PortSphere& sphere = std::get<PortSphere>(*port);
  for (std::size_t a = 0; a < 3; ++a) out.push_back(bitsOf(sphere.center[a]));
  out.push_back(bitsOf(sphere.radius));
}

/// The bits of every coordinate (and size) of every item kind a datum carry moves.
std::vector<std::uint64_t> carryBits(const PlateLabState& p) {
  std::vector<std::uint64_t> out;
  pushPortBits(out, p.channels.inlet);
  pushPortBits(out, p.channels.outlet);
  pushPortBits(out, p.channels.bathSeal);
  for (const HeatSourceRect& r : p.load.sources)
    for (double v : {r.x, r.y, r.w, r.d}) out.push_back(bitsOf(v));
  if (p.ihsBlock)
    for (double v : {p.ihsBlock->x, p.ihsBlock->y, p.ihsBlock->w, p.ihsBlock->d}) out.push_back(bitsOf(v));
  for (const SourceBodySpec& b : p.sourceBodies)
    for (double v : {b.x, b.y, b.w, b.d, b.h}) out.push_back(bitsOf(v));
  if (p.jet)
    for (double v : {p.jet->target.x, p.jet->target.y, p.jet->target.w, p.jet->target.d})
      out.push_back(bitsOf(v));
  return out;
}

/// The reviewer's rig: a 40 x 20 x 10 mm plate at the origin and a fitting beside it at x -15..-1
/// mm (y 5..15, z 2..8). With `bracket`, a third component at x 10..30, y -12..-2, z 2..8 mm
/// beside the plate's -y side, so a hide can move the datum in y as well. Returns the component
/// indices {fitting, bracket} (bracket -1 without one).
std::array<int, 2> carryRig(AppState& s, bool bracket) {
  TriangleMesh mesh = concatTwo(testBox(0, 0, 0, .04, .02, .01), testBox(-.015, .005, .002, -.001, .015, .008));
  if (bracket) mesh = concatTwo(mesh, testBox(.01, -.012, .002, .03, -.002, .008));
  s.importPlateMesh(std::make_shared<TriangleMesh>(mesh), "plate-fitting.stl");
  std::array<int, 2> index{-1, -1};
  for (std::size_t i = 0; i < s.plate.bodies.size(); ++i) {
    const auto b = cryo::plate::meshBounds(s.plate.bodies[i]);
    if (b.min[0] < -0.01) index[0] = static_cast<int>(i);
    if (b.min[1] < -0.001) index[1] = static_cast<int>(i);
  }
  return index;
}

/// Every carried item kind at plate-local x (and y) = v: both ports (a box and a sphere), the bath
/// seal, a top, a bottom and two side loads (+y runs along world x, +x along world y), the IHS
/// block, an analytic body and the jet target. The items are added in the same count every time.
void placeCarryItems(AppState& s, double v) {
  const auto rect = [](double x, double y, double w, double d, std::optional<LoadFaceDir> face,
                       const std::string& label) {
    HeatSourceRect r{x, y, w, d, 10, label};
    r.face = face;
    return r;
  };
  s.plate.channels.enabled = true;
  s.plate.channels.inlet = PortRegion{PortBox{{v, v, 0.003}, {v + 0.003, v + 0.004, 0.007}}};
  s.plate.channels.outlet = PortRegion{PortSphere{{v, v, 0.005}, 0.0015}};
  s.plate.channels.bathSeal = PortRegion{PortBox{{v, v, 0.0}, {0.04, 0.018, 0.01}}};
  s.plate.load.sources = {rect(v, v, 0.010, 0.010, LoadFaceDir::PosZ, "top"),
                          rect(v, v, 0.005, 0.005, LoadFaceDir::NegZ, "bottom"),
                          rect(v, 0.002, 0.004, 0.003, LoadFaceDir::PosY, "side +y"),
                          rect(v, 0.002, 0.004, 0.003, LoadFaceDir::PosX, "side +x")};
  s.plate.ihsBlock = cryo::IhsBlockSpec{v, v, 0.010, 0.010, 1};
  SourceBodySpec chip;
  chip.id = "chip";
  chip.x = v; chip.y = v; chip.w = 0.006; chip.d = 0.006; chip.h = 0.002; chip.power = 20;
  s.plate.sourceBodies = {chip};
  s.plate.jet = PlateJetUI{};
  s.plate.jet->target = cryo::FloodedJetTarget{v, v, 0.010, 0.010};
  s.markPlateInputChanged();
}

void setHidden(AppState& s, std::vector<int> hidden) {
  MeshImportSettings next = s.plate.meshImport;
  next.hiddenBodies = std::move(hidden);
  s.setMeshImport(next);
}

void datumCarryIsExact() {
  // (1) Hide then show with off-plate values that plain arithmetic does not return.
  for (const double v : {0.007, 0.0015}) {
    const std::string tag = "carry exact (hide, show, x = " + std::to_string(v) + "): ";
    AppState s;
    const auto [fitting, unused] = carryRig(s, false);
    check(fitting >= 0 && s.plate.bodies.size() == 2, tag + "two components imported");
    if (fitting < 0) return;
    placeCarryItems(s, v);
    const std::vector<std::uint64_t> first = carryBits(s.plate);
    const double shown = plateSolveMin(s)[0];
    setHidden(s, {fitting});
    const double hiddenMin = plateSolveMin(s)[0];
    const double shift = hiddenMin - shown;
    check(bitsOf((v - shift) + shift) != bitsOf(v),
          tag + "precondition: plain arithmetic does not return v");
    check(carryBits(s.plate) != first && bitsOf(s.plate.load.sources[0].x) == bitsOf(v - shift),
          tag + "the hide carries every item, the first carry as plain arithmetic gives it");
    setHidden(s, {});
    check(carryBits(s.plate) == first,
          tag + "the show returns every coordinate of every item kind to its first bits");
  }
  // (2) Show then hide on a design authored with the fitting hidden, with on-plate values. For
  // x = 0.005, 0.009 and 0.013 mm-scale metres plain arithmetic gives a different last digit:
  // (x + 0.015f) - 0.015f is 0.005000000000000001, 0.009000000000000001 and 0.012999999999999998.
  for (const double v : {0.005, 0.009, 0.013}) {
    const std::string tag = "carry exact (authored hidden, show, hide, x = " + std::to_string(v) + "): ";
    AppState s;
    const auto [fitting, unused] = carryRig(s, false);
    if (fitting < 0) return;
    setHidden(s, {fitting});
    placeCarryItems(s, v);  // authored while hidden
    const std::vector<std::uint64_t> first = carryBits(s.plate);
    const double hiddenMin = plateSolveMin(s)[0];
    setHidden(s, {});
    const double shift = plateSolveMin(s)[0] - hiddenMin;
    check(bitsOf((v - shift) + shift) != bitsOf(v),
          tag + "precondition: plain arithmetic does not return v");
    setHidden(s, {fitting});
    check(carryBits(s.plate) == first, tag + "the hide returns every coordinate to its first bits");
    // A4: a design saved while hidden and opened again has no memo; a show anchors at the opened
    // values, which are the authored ones, so show then hide is exact from the reopened design.
    AppState reopened;
    check(reopened.loadDesign(s.serializeDesign()).ok && reopened.plateDatumCarry.entries.empty() &&
              reopened.plate.meshImport.hiddenBodies == std::vector<int>{fitting} &&
              carryBits(reopened.plate) == first,
          tag + "saved hidden and reopened: the authored values, and no memo");
    setHidden(reopened, {});
    setHidden(reopened, {fitting});
    check(carryBits(reopened.plate) == first, tag + "reopened: a show and a hide are exact");
  }
  // (3) Hide A, hide B, show A, show B returns the first bits (the datum moves in x, then y).
  {
    AppState s;
    const auto [fitting, bracket] = carryRig(s, true);
    check(fitting >= 0 && bracket >= 0 && s.plate.bodies.size() == 3, "carry exact (A, B): three components");
    if (fitting < 0 || bracket < 0) return;
    placeCarryItems(s, 0.0015);
    const std::vector<std::uint64_t> first = carryBits(s.plate);
    const std::array<double, 3> min0 = plateSolveMin(s);
    setHidden(s, {fitting});
    setHidden(s, {fitting, bracket});
    const std::array<double, 3> min2 = plateSolveMin(s);
    check(min2[0] != min0[0] && min2[1] != min0[1], "carry exact (A, B): both hides move the datum");
    setHidden(s, {bracket});
    check(carryBits(s.plate) != first, "carry exact (A, B): with B hidden the items are carried in y");
    setHidden(s, {});
    check(carryBits(s.plate) == first, "carry exact (A, B): hide A, hide B, show A, show B returns the first bits");
  }
  // (4) Hide, edit one coordinate of one load, show: the edited load keeps its world position and
  // every other coordinate returns to its first bits.
  {
    AppState s;
    const auto [fitting, unused] = carryRig(s, false);
    if (fitting < 0) return;
    placeCarryItems(s, 0.007);
    const PlateLabState first = s.plate;
    const double shown = plateSolveMin(s)[0];
    setHidden(s, {fitting});
    const double hiddenMin = plateSolveMin(s)[0];
    const double edited = 0.021;
    s.plate.load.sources[0].x = edited;  // the panel's edit of the top load's x
    s.markPlateInputChanged();
    setHidden(s, {});
    PlateLabState expected = first;
    expected.load.sources[0].x = edited - (shown - hiddenMin);
    check(carryBits(s.plate) == carryBits(expected),
          "carry exact (edit): the edited x is anchored again at its edited value; every other "
          "coordinate returns to its first bits");
    check(std::abs((shown + s.plate.load.sources[0].x) - (hiddenMin + edited)) <= 1e-15,
          "carry exact (edit): the edited load keeps its world position");
  }
  // (5) Undo: the hide is one undo step; undo returns the state before it, and a following hide
  // and show is still exact (the memo is not in the history; the restored values are ones the
  // memo has seen at that datum, so the next carry finds their anchors).
  {
    AppState s;
    const auto [fitting, unused] = carryRig(s, false);
    if (fitting < 0) return;
    placeCarryItems(s, 0.007);
    const std::vector<std::uint64_t> first = carryBits(s.plate);
    const std::array<double, 3> min0 = plateSolveMin(s);
    s.beginPlateEdit();
    setHidden(s, {fitting});
    check(s.commitPlateEdit(), "carry exact (undo): the hide is one undo step");
    check(carryBits(s.plate) != first, "carry exact (undo): the hide carried the items");
    check(s.undoPlateEdit() && s.plate.meshImport.hiddenBodies.empty() && plateSolveMin(s) == min0 &&
              carryBits(s.plate) == first,
          "carry exact (undo): undo returns the state before the hide");
    setHidden(s, {fitting});
    setHidden(s, {});
    check(carryBits(s.plate) == first, "carry exact (undo): a hide and a show after the undo are exact");
    // Redo restores the carried values the memo of that hide wrote; a show from there is exact too.
    s.beginPlateEdit();
    setHidden(s, {fitting});
    check(s.commitPlateEdit() && s.undoPlateEdit() && s.redoPlateEdit() &&
              s.plate.meshImport.hiddenBodies == std::vector<int>{fitting},
          "carry exact (undo): undo then redo returns to the hidden state");
    setHidden(s, {});
    check(carryBits(s.plate) == first, "carry exact (undo): a show after the redo is exact");
  }
  // [F] amendment 2 (rule A2'): an undo or a redo restores the plate's values through the history
  // and leaves the memo as it was. Each sequence below is driven through the real undo path, one
  // undo step per hide, show and edit. (5b) failed at d8d81c7 (rule A2): the show after the undo
  // found the memo's end datum at the shown datum, anchored again at the carried value and gave
  // 0.0069999999999999993 for 0.007. Its fingerprint half is in run_fingerprint_test.cpp.
  const auto step = [](AppState& s, const auto& edit) {
    s.beginPlateEdit();
    edit();
    return s.commitPlateEdit();
  };
  // (5b) Hide, show, undo the show, show: the first bits.
  for (const double v : {0.007, 0.0015}) {
    const std::string tag = "carry exact (5b: hide, show, undo, show, x = " + std::to_string(v) + "): ";
    AppState s;
    const auto [fitting, unused] = carryRig(s, false);
    if (fitting < 0) return;
    placeCarryItems(s, v);
    const std::vector<std::uint64_t> first = carryBits(s.plate);
    check(step(s, [&] { setHidden(s, {fitting}); }) && step(s, [&] { setHidden(s, {}); }) &&
              carryBits(s.plate) == first,
          tag + "the hide and the show are undo steps, the show exact");
    check(s.undoPlateEdit() && s.plate.meshImport.hiddenBodies == std::vector<int>{fitting} &&
              carryBits(s.plate) != first,
          tag + "undo of the show returns the hidden state");
    check(step(s, [&] { setHidden(s, {}); }) && carryBits(s.plate) == first,
          tag + "the show after the undo returns every coordinate to its first bits");
    check(bitsOf(s.plate.load.sources[0].x) == bitsOf(v), tag + "the top load's x is v bit for bit");
  }
  // (5c) Hide, edit one coordinate of one load, show, undo, undo, show: the first bits. The edit's
  // undo returns the coordinate to the carried value its first anchor gives at the hidden datum;
  // under rule A2 the show anchored it again there and it came back one last digit off.
  {
    const std::string tag = "carry exact (5c: hide, edit, show, undo, undo, show): ";
    AppState s;
    const auto [fitting, unused] = carryRig(s, false);
    if (fitting < 0) return;
    placeCarryItems(s, 0.007);
    const std::vector<std::uint64_t> first = carryBits(s.plate);
    check(step(s, [&] { setHidden(s, {fitting}); }), tag + "the hide is an undo step");
    const std::vector<std::uint64_t> hidden = carryBits(s.plate);
    check(step(s, [&] {
            s.plate.load.sources[0].x = 0.021;  // the panel's edit of the top load's x
            s.markPlateInputChanged();
          }),
          tag + "the edit is an undo step");
    check(step(s, [&] { setHidden(s, {}); }) && carryBits(s.plate) != first,
          tag + "the show carries the edited x from its edited value");
    check(s.undoPlateEdit() && s.undoPlateEdit() && carryBits(s.plate) == hidden &&
              s.plate.meshImport.hiddenBodies == std::vector<int>{fitting},
          tag + "two undos return the hidden state before the edit");
    check(step(s, [&] { setHidden(s, {}); }) && carryBits(s.plate) == first,
          tag + "the show returns every coordinate to its first bits");
  }
  // (5d) Hide, show, undo, redo: the first bits (the redo restores the show's values), and a
  // further hide and show stays exact.
  for (const double v : {0.007, 0.0015}) {
    const std::string tag = "carry exact (5d: hide, show, undo, redo, x = " + std::to_string(v) + "): ";
    AppState s;
    const auto [fitting, unused] = carryRig(s, false);
    if (fitting < 0) return;
    placeCarryItems(s, v);
    const std::vector<std::uint64_t> first = carryBits(s.plate);
    check(step(s, [&] { setHidden(s, {fitting}); }) && step(s, [&] { setHidden(s, {}); }),
          tag + "the hide and the show are undo steps");
    check(s.undoPlateEdit() && s.redoPlateEdit() && s.plate.meshImport.hiddenBodies.empty() &&
              carryBits(s.plate) == first,
          tag + "undo then redo returns every coordinate to its first bits");
    setHidden(s, {fitting});
    setHidden(s, {});
    check(carryBits(s.plate) == first, tag + "a hide and a show after the redo are exact");
  }
  // Rule A2': the lists grow only on a carry that finds no match. A hide and a show of values
  // already seen add no anchor; an edit followed by a carry adds one, to the edited coordinate only.
  {
    AppState s;
    const auto [fitting, unused] = carryRig(s, false);
    if (fitting < 0) return;
    placeCarryItems(s, 0.007);
    const auto anchorCounts = [&] {
      std::vector<std::size_t> n;
      for (const PlateDatumCarryEntry& e : s.plateDatumCarry.entries) n.push_back(e.anchors.size());
      return n;
    };
    setHidden(s, {fitting});
    const std::vector<std::size_t> once = anchorCounts();
    check(!once.empty() && std::all_of(once.begin(), once.end(), [](std::size_t n) { return n == 1; }),
          "carry anchors: the first carry makes one anchor per coordinate");
    for (int i = 0; i < 5; ++i) {
      setHidden(s, {});
      setHidden(s, {fitting});
    }
    check(anchorCounts() == once, "carry anchors: hides and shows of seen values add none");
    s.plate.load.sources[0].x = 0.021;
    s.markPlateInputChanged();
    setHidden(s, {});
    std::size_t grown = 0;
    for (std::size_t n : anchorCounts()) grown += n - 1;
    check(grown == 1, "carry anchors: an edit followed by a carry adds one anchor, to that coordinate");
  }
  // The memo is cleared where the plate is replaced as a whole.
  {
    AppState s;
    const auto [fitting, unused] = carryRig(s, false);
    if (fitting < 0) return;
    placeCarryItems(s, 0.007);
    setHidden(s, {fitting});
    check(!s.plateDatumCarry.entries.empty(), "carry memo: a carry fills the memo");
    s.importPlateMesh(std::make_shared<TriangleMesh>(testBox(0, 0, 0, .04, .02, .01)), "plate.stl");
    check(s.plateDatumCarry.entries.empty(), "carry memo: a new import clears it");
    setHidden(s, {});
    s.plateDatumCarry.entries.push_back({});
    s.newDesign(PlateCreationPolicy::LegacyUniform);
    check(s.plateDatumCarry.entries.empty(), "carry memo: a new design clears it");
    s.plateDatumCarry.entries.push_back({});
    s.createColdPlate(cryo::plate::ColdPlatePattern::Parallel);
    check(s.plateDatumCarry.entries.empty(), "carry memo: the generator taking over clears it");
  }
}

// E18 2B.2 (spec 2B acceptance test 6(c)): a load-face change rotates the plate, so setMeshImport
// clears both ports and sets geometryImportNotice; undo restores them.
void loadFaceChangeClearsPorts() {
  AppState s;
  s.loadPlateDesignPreset("waterblock");
  s.importPlateMesh(std::make_shared<const TriangleMesh>(cryo::plate::generateWaterblockMesh(
                        0.06, 0.02, 0.008, 0.005, 0.002, 0.058, 0.002, 0.006)),
                    "waterblock.stl");
  check(s.plate.meshBounds.has_value(), "load face: waterblock imported");
  if (!s.plate.meshBounds) return;
  const auto ports = cryo::app::proposePorts((*s.plate.meshBounds)[0], (*s.plate.meshBounds)[1]);
  check(ports.has_value(), "load face: auto-propose yields ports");
  if (!ports) return;
  s.plate.channels.inlet = ports->inlet;
  s.plate.channels.outlet = ports->outlet;
  s.markPlateInputChanged();
  const std::string noticeBefore = s.plate.geometryImportNotice;
  const auto sameRegion = [](const std::optional<PortRegion>& a, const PortRegion& b) {
    return a && portAnchor(a) == portAnchor(b) && a->index() == b.index() &&
           (!std::holds_alternative<PortBox>(b) || std::get<PortBox>(*a).max == std::get<PortBox>(b).max);
  };

  // A centre toggle is a rigid shift: the ports stay, no notice.
  MeshImportSettings next = s.plate.meshImport;
  next.center = true;
  s.setMeshImport(next);
  check(sameRegion(s.plate.channels.inlet, ports->inlet) && sameRegion(s.plate.channels.outlet, ports->outlet) &&
            s.plate.geometryImportNotice == noticeBefore,
        "load face: a centre toggle leaves both ports and the notice alone");

  s.markDocumentSaved();
  s.beginPlateEdit();
  next = s.plate.meshImport;
  next.loadFace = LoadFace::PosZ;
  s.setMeshImport(next);
  check(s.commitPlateEdit(), "load face: the change is one undo step");
  check(!s.plate.channels.inlet && !s.plate.channels.outlet && !s.plate.geometryImportNotice.empty() &&
            s.plate.geometryImportNotice != noticeBefore,
        "load face (6c): both ports cleared, geometryImportNotice set", s.plate.geometryImportNotice);
  check(s.documentDirty(), "load face: cleared ports are a saved-value change (document dirty)");

  check(s.undoPlateEdit(), "load face: undo applies");
  check(s.plate.meshImport.loadFace == LoadFace::NegZ && sameRegion(s.plate.channels.inlet, ports->inlet) &&
            sameRegion(s.plate.channels.outlet, ports->outlet) && s.plate.geometryImportNotice == noticeBefore,
        "load face (6c): undo restores the load face, both ports and the notice");
  check(!s.documentDirty(), "load face: undo returns to the saved document");

  // With no ports set a load-face change has nothing to clear and adds no notice.
  s.plate.channels.inlet.reset();
  s.plate.channels.outlet.reset();
  next = s.plate.meshImport;
  next.loadFace = LoadFace::PosX;
  s.setMeshImport(next);
  check(s.plate.geometryImportNotice == noticeBefore, "load face: no ports, no notice");

  // Review follow-up: a FRESH import over a design with ports (the GUI and headless import paths
  // then apply the -y load-face default through setMeshImport). The ports are cleared, but the
  // import's own notice is kept and the port sentence is appended to it, not put in its place.
  AppState fresh;
  fresh.loadPlateDesignPreset("waterblock");
  check(fresh.plate.channels.inlet.has_value() && fresh.plate.channels.outlet.has_value(),
        "load face (fresh import): the waterblock preset carries ports");
  fresh.importPlateMesh(std::make_shared<const TriangleMesh>(cryo::plate::generateWaterblockMesh(
                            0.06, 0.02, 0.008, 0.005, 0.002, 0.058, 0.002, 0.006)),
                        "fresh-import.stl");
  const std::string importNotice = fresh.plate.geometryImportNotice;
  check(!importNotice.empty() && fresh.plate.meshImport.loadFace == LoadFace::NegZ,
        "load face (fresh import): importPlateMesh sets its notice and the identity load face", importNotice);
  MeshImportSettings defaultFace = fresh.plate.meshImport;
  defaultFace.loadFace = LoadFace::NegY;
  fresh.setMeshImport(defaultFace);
  const std::string& after = fresh.plate.geometryImportNotice;
  check(!fresh.plate.channels.inlet && !fresh.plate.channels.outlet,
        "load face (fresh import): the -y default clears the ports");
  check(after.size() > importNotice.size() && after.compare(0, importNotice.size(), importNotice) == 0 &&
            after.find("ports were cleared") != std::string::npos &&
            after.find("rotated") == std::string::npos,
        "load face (fresh import): the import notice is kept and a neutral port sentence appended", after);

  // Review round 2: the notice outlives the clear, so re-placing the ports and changing the load
  // face again clears them again but must not repeat the sentence.
  const std::string sentence =
      "The load face changed, so the inlet and outlet ports were cleared; place them again.";
  const auto occurrences = [&sentence](const std::string& text) {
    std::size_t n = 0;
    for (std::size_t at = text.find(sentence); at != std::string::npos; at = text.find(sentence, at + 1)) ++n;
    return n;
  };
  check(occurrences(fresh.plate.geometryImportNotice) == 1,
        "load face (fresh import): the port sentence appears once after the first clear",
        fresh.plate.geometryImportNotice);
  check(fresh.plate.meshBounds.has_value(), "load face (repeat): the rotated import has bounds");
  if (fresh.plate.meshBounds) {
    const auto again = cryo::app::proposePorts((*fresh.plate.meshBounds)[0], (*fresh.plate.meshBounds)[1]);
    check(again.has_value(), "load face (repeat): auto-propose yields ports again");
    if (again) {
      fresh.plate.channels.inlet = again->inlet;
      fresh.plate.channels.outlet = again->outlet;
      fresh.markPlateInputChanged();
      const std::string noticeBeforeRepeat = fresh.plate.geometryImportNotice;
      MeshImportSettings repeatFace = fresh.plate.meshImport;
      repeatFace.loadFace = LoadFace::PosX;
      fresh.setMeshImport(repeatFace);
      check(!fresh.plate.channels.inlet && !fresh.plate.channels.outlet,
            "load face (repeat): a second load-face change clears the re-placed ports");
      check(occurrences(fresh.plate.geometryImportNotice) == 1 &&
                fresh.plate.geometryImportNotice == noticeBeforeRepeat,
            "load face (repeat): the port sentence appears exactly once", fresh.plate.geometryImportNotice);
    }
  }

  // Without a live import nothing rotates now (the settings apply at the next import): ports stay.
  AppState bare;
  bare.plate.channels.inlet = ports->inlet;
  bare.plate.channels.outlet = ports->outlet;
  MeshImportSettings bareNext = bare.plate.meshImport;
  bareNext.loadFace = LoadFace::PosY;
  bare.setMeshImport(bareNext);
  check(sameRegion(bare.plate.channels.inlet, ports->inlet) && bare.plate.geometryImportNotice.empty(),
        "load face: without a live import the ports stay");
}

// E14 (D-E14-7 / D-E14-13): the side-face z datum is the PLATE's bottom bbox plane, so tagging or
// releasing a component that hangs below the plate moves it. Every side-face rect is carried with
// it (each load keeps its world z); ±z rects take z from the column walk and never move.
void componentDatumCarriesSideLoads() {
  AppState st;
  SourceBodySpec die;
  die.id = "die"; die.power = 50;
  st.plate.sourceBodies = {die};
  HeatSourceRect side{0.01, 0.003, 0.02, 0.002, 20, std::string("side")};
  side.face = LoadFaceDir::PosX;
  HeatSourceRect top{0.01, 0.01, 0.01, 0.01, 10, std::string("top")};
  top.face = LoadFaceDir::PosZ;
  st.plate.load.sources = {side, top};
  // Component 0 is the 60 x 60 x 8 mm plate, component 1 the 2 mm die flush beneath it.
  st.importPlateMesh(std::make_shared<TriangleMesh>(concatTwo(testBox(0, 0, 0, .06, .06, .008),
                                                              testBox(.02, .02, -.002, .04, .04, 0))),
                     "die.stl");
  const double mergedBottom = (*st.plate.meshBounds)[0][2];
  const double worldZ = mergedBottom + st.plate.load.sources[0].y;
  check(mergedBottom == static_cast<double>(static_cast<float>(-.002)),
        "datum: before tagging, the plate datum is the die's underside");
  const auto rev = st.plateInputRevision;
  tagSourceBodyComponent(st, 0, 1);
  check((*st.plate.meshBounds)[0][2] == 0.0 &&
            (*st.plate.meshBounds)[0][2] + st.plate.load.sources[0].y == worldZ &&
            st.plate.load.sources[0].y == 0.003 + mergedBottom,
        "datum: tagging the die lifts the datum and carries the +x load down by the same 2 mm");
  check(st.plate.load.sources[1].y == 0.01 && st.plate.load.sources[0].x == 0.01 &&
            st.plateInputRevision == rev + 1,
        "datum: the +z load and every x/y stay put; still exactly one invalidation");
  // Analytic box hides the die, so the plate datum does not move and neither does the load.
  tagSourceBodyComponent(st, 0, std::nullopt);
  check((*st.plate.meshBounds)[0][2] == 0.0 && st.plate.load.sources[0].y == 0.003 + mergedBottom,
        "datum: replacing the die by its box leaves the datum and the load where they are");
  // Re-bind, then REMOVE the body: the die is visible, untagged plate again and the datum drops
  // back to its underside, so the load is carried back up to its original world z.
  tagSourceBodyComponent(st, 0, 1);
  applySourceBodies(st, {});
  check((*st.plate.meshBounds)[0][2] == mergedBottom &&
            std::abs((*st.plate.meshBounds)[0][2] + st.plate.load.sources[0].y - worldZ) < 1e-15 &&
            std::abs(st.plate.load.sources[0].y - 0.003) < 1e-15,
        "datum: removing a tagged body restores the merged datum and the load's original z");
  // The Geometry card's own hide toggle (setMeshImport) moves the same datum, so it carries the
  // loads too: the die is plate material again here, and hiding it lifts the datum by 2 mm.
  MeshImportSettings hideDie = st.plate.meshImport;
  hideDie.hiddenBodies = {1};
  st.setMeshImport(hideDie);
  check((*st.plate.meshBounds)[0][2] == 0.0 &&
            std::abs(st.plate.load.sources[0].y - (0.003 + mergedBottom)) < 1e-15 &&
            std::abs((*st.plate.meshBounds)[0][2] + st.plate.load.sources[0].y - worldZ) < 1e-15,
        "datum: hiding the die from the Geometry card carries the +x load down by the same 2 mm");
  check(st.plate.load.sources[1].y == 0.01 && st.plate.load.sources[0].x == 0.01,
        "datum: the Geometry card hide leaves the +z load and every x/y put");
  hideDie.hiddenBodies.clear();
  st.setMeshImport(hideDie);
  check((*st.plate.meshBounds)[0][2] == mergedBottom &&
            std::abs(st.plate.load.sources[0].y - 0.003) < 1e-15,
        "datum: showing it again restores the datum and the load's original z");
  // The Geometry card can hide EVERY component. With no plate geometry left the datum is the
  // assembly floor on that side of the change, so a hide/show round trip THROUGH the empty plate
  // leaves the load where it was; it used to drift by the 2 mm datum difference.
  for (const std::vector<int>& hidden :
       std::vector<std::vector<int>>{{1}, {1, 0}, {0}, std::vector<int>{}}) {
    hideDie.hiddenBodies = hidden;
    st.setMeshImport(hideDie);
    if (hidden.size() == 2)
      check(!st.plate.mesh && std::abs(st.plate.load.sources[0].y - 0.003) < 1e-15,
            "datum: hiding every component keeps the +x load at its floor-relative z");
  }
  check(std::abs(st.plate.load.sources[0].y - 0.003) < 1e-15 && st.plate.load.sources[1].y == 0.01 &&
            st.plate.load.sources[0].x == 0.01 && (*st.plate.meshBounds)[0][2] == mergedBottom,
        "datum: hide/show through an empty plate returns the +x load to its original z");
  // A settings change that hides nothing new (loadFace only) is no datum move.
  const double yBefore = st.plate.load.sources[0].y;
  hideDie.loadFace = LoadFace::PosZ;
  st.setMeshImport(hideDie);
  check(st.plate.load.sources[0].y == yBefore,
        "datum: a loadFace-only settings change carries nothing");
  // No live import: nothing to measure, nothing moves.
  AppState bare;
  bare.plate.sourceBodies = {die};
  bare.plate.load.sources = {side};
  tagSourceBodyComponent(bare, 0, 1);
  check(bare.plate.load.sources[0].y == 0.003 && bare.plate.sourceBodies[0].component == 1,
        "datum: without an import the tag is stored verbatim and no load moves");
}

// E14/M1 (D-E14-3/4, acceptance (ix)): the `regions` read/write/patch triple. Regions live
// INSIDE a sourceBodies entry, so they inherit the D-E13-9 all-or-nothing rule one level down:
// one malformed region leaves the WHOLE sourceBodies array absent while the design otherwise
// loads. The patch path needs no change of its own — `patch.member(desired, "sourceBodies")`
// already replaces the array wholesale (plate_document_patch.cpp), which is asserted here by
// round-tripping through a loaded backing document rather than a fresh store.
void heatRegionRoundTrips() {
  const auto bodyWith = [](std::vector<HeatRegionSpec> regions) {
    SourceBodySpec b;
    b.id = "gpu-1";
    b.x = 0.032;
    b.y = 0.015;
    b.w = 0.016;
    b.d = 0.03;
    b.h = 0.002;
    b.power = 100.0;
    b.regions = std::move(regions);
    return b;
  };
  const auto reg = [](const char* id, double x, double y, double z, double w, double d, double h,
                      double power) {
    HeatRegionSpec g;
    g.id = id;
    g.x = x;
    g.y = y;
    g.z = z;
    g.w = w;
    g.d = d;
    g.h = h;
    g.power = power;
    return g;
  };

  {  // A body with NO regions emits no `regions` key — every pre-E14 design is byte-identical.
    AppState s;
    s.plate.sourceBodies = {bodyWith({})};
    const std::string saved = s.serializeDesign();
    check(saved.find("\"regions\"") == std::string::npos,
          "regions: a region-less body emits NO regions key");
    AppState re;
    check(re.loadDesign(saved).ok && re.plate.sourceBodies.size() == 1 &&
              re.plate.sourceBodies[0].regions.empty(),
          "regions: a region-less body reloads with an empty vector");
    check(re.serializeDesign() == saved, "regions: byte-idempotent without regions");
  }
  {  // A two-region block round-trips with exactly those bytes, in the struct's key order,
     // at the slot AFTER `material`.
    AppState s;
    s.plate.sourceBodies = {bodyWith({reg("hot", 0.004, 0.0075, 0.0, 0.008, 0.015, 0.001, 70.0),
                                      reg("rest", 0.0, 0.0, 0.001, 0.016, 0.03, 0.001, 25.0)})};
    s.plate.sourceBodies[0].material = PlateMaterial{"silicon", 150.0};
    const std::string saved = s.serializeDesign();
    const nlohmann::ordered_json doc = nlohmann::ordered_json::parse(saved);
    const nlohmann::ordered_json& body = doc.at("plate").at("sourceBodies").at(0);
    std::vector<std::string> bodyKeys;
    for (auto it = body.begin(); it != body.end(); ++it) bodyKeys.push_back(it.key());
    check(bodyKeys == std::vector<std::string>{"id", "x", "y", "w", "d", "h", "power", "material",
                                               "regions"},
          "regions: the block is emitted after `material` (the struct's declaration order)");
    std::vector<std::string> regionKeys;
    for (auto it = body.at("regions").at(0).begin(); it != body.at("regions").at(0).end(); ++it)
      regionKeys.push_back(it.key());
    check(regionKeys == std::vector<std::string>{"id", "x", "y", "z", "w", "d", "h", "power"},
          "regions: per-entry key order is id/x/y/z/w/d/h/power");
    check(body.at("regions").size() == 2 && body.at("regions").at(0).at("id") == "hot" &&
              body.at("regions").at(0).at("power") == 70.0 &&
              body.at("regions").at(1).at("z") == 0.001 &&
              body.at("regions").at(1).at("power") == 25.0,
          "regions: both entries persist verbatim in SI, input order preserved");

    AppState re;
    check(re.loadDesign(saved).ok, "regions: reload ok");
    check(re.plate.sourceBodies.size() == 1 && re.plate.sourceBodies[0].regions.size() == 2 &&
              re.plate.sourceBodies[0].regions[0].id == "hot" &&
              re.plate.sourceBodies[0].regions[0].power == 70.0 &&
              re.plate.sourceBodies[0].regions[0].w == 0.008 &&
              re.plate.sourceBodies[0].regions[1].id == "rest" &&
              re.plate.sourceBodies[0].regions[1].z == 0.001,
          "regions: the whole block adopts on load");
    check(re.serializeDesign() == saved, "regions: serialize is byte-idempotent through a reload");
    // The DOCUMENT-PRESERVING path (a loaded backing doc, then a re-save) must agree with the
    // fresh build: the OrderedPatch replaces `sourceBodies` wholesale, regions and all.
    re.plate.sourceBodies[0].regions[0].power = 55.0;
    const nlohmann::ordered_json patched =
        nlohmann::ordered_json::parse(re.serializeDesign());
    check(patched.at("plate").at("sourceBodies").at(0).at("regions").at(0).at("power") == 55.0 &&
              patched.at("plate").at("sourceBodies").at(0).at("regions").size() == 2,
          "regions: a patched re-save carries the edited region through the document path");
    // ... and the derived engine input carries them (the plateInput seam). plateInput() needs a
    // mesh, so this runs on a preset-seeded store rather than the bare document above.
    AppState seam;
    seam.loadPlateDesignPreset("waterblock");
    seam.plate.sourceBodies = re.plate.sourceBodies;
    const std::optional<PlateSimInput> in = seam.plateInput();
    check(in.has_value() && in->sourceBodies.size() == 1 &&
              in->sourceBodies[0].regions.size() == 2 &&
              in->sourceBodies[0].regions[0].power == 55.0 &&
              in->sourceBodies[0].regions[1].z == 0.001,
          "regions: plateInput() carries the regions onto the engine input");
  }
  {  // ONE malformed region ⇒ the WHOLE sourceBodies array is absent, the design still loads.
    AppState good;
    good.plate.sourceBodies = {bodyWith({reg("hot", 0.004, 0.0075, 0.0, 0.008, 0.015, 0.002, 70.0)})};
    good.plate.voxelSize = 0.0005;
    nlohmann::ordered_json doc = nlohmann::ordered_json::parse(good.serializeDesign());
    doc["plate"]["sourceBodies"][0]["regions"][0]["power"] = "seventy";  // wrong type
    AppState re;
    check(re.loadDesign(doc.dump(2)).ok, "regions: a design with one malformed region still loads");
    check(re.plate.sourceBodies.empty(),
          "regions: one malformed region drops the WHOLE sourceBodies array (D-E13-9 rule)");
    check(re.plate.voxelSize == 0.0005,
          "regions: the rest of the plate section still adopts");
    // An EMPTY region id is malformed too — the body-id rule, one level down (M6's
    // normalizeRegionIds exists precisely to keep the authoring surface out of this trap).
    nlohmann::ordered_json doc2 = nlohmann::ordered_json::parse(good.serializeDesign());
    doc2["plate"]["sourceBodies"][0]["regions"][0]["id"] = "";
    AppState re2;
    check(re2.loadDesign(doc2.dump(2)).ok && re2.plate.sourceBodies.empty(),
          "regions: an empty region id drops the whole array");
    // A non-array `regions` is malformed as well.
    nlohmann::ordered_json doc3 = nlohmann::ordered_json::parse(good.serializeDesign());
    doc3["plate"]["sourceBodies"][0]["regions"] = 7;
    AppState re3;
    check(re3.loadDesign(doc3.dump(2)).ok && re3.plate.sourceBodies.empty(),
          "regions: a non-array `regions` drops the whole array");
  }
  {  // Load-authoritative both ways + preset apply clears (the ihsBlock discipline).
    AppState s;
    s.plate.sourceBodies = {bodyWith({reg("hot", 0.004, 0.0075, 0.0, 0.008, 0.015, 0.002, 70.0)})};
    const std::string noBodies = AppState{}.serializeDesign();
    check(s.loadDesign(noBodies).ok, "regions: load a body-less design over a region-bearing state");
    check(s.plate.sourceBodies.empty(),
          "regions: loadDesign without the key clears the stale block");

    AppState t;
    t.plate.sourceBodies = {bodyWith({reg("hot", 0.004, 0.0075, 0.0, 0.008, 0.015, 0.002, 70.0)})};
    t.loadPlateDesignPreset("waterblock");
    check(t.plate.sourceBodies.empty(), "regions: preset apply clears bodies and their regions");
    check(t.serializeDesign().find("\"regions\"") == std::string::npos,
          "regions: serialization is clean after the preset");
  }
}

// E15/M0 (D-E15-4, acceptance (viii)): the `channels.fluid` object. A channels block without it
// serializes byte-identically (absent ⇒ no key); an INCOMP spec round-trips with exactly
// {kind, name, massFraction} after inletTemperature; a custom block with T0, four values and four
// slopes round-trips; a malformed object ⇒ absent with the channels block otherwise loading; the
// effective single-phase spec names the fluid; a preset clears it.
void coolantFluidRoundTrips() {
  // effectiveChannelSpec needs the port pair (the E1 rule); the sample-plate boxes.
  const cryo::PortRegion kIn{cryo::PortBox{{0.0015, 0, 0}, {0.004, 0.06, 0.008}}};
  const cryo::PortRegion kOut{cryo::PortBox{{0.056, 0, 0}, {0.0585, 0.06, 0.008}}};
  // Absent ⇒ no key.
  {
    AppState src;
    src.plate.channels.enabled = true;
    src.plate.channels.phase = ChannelPhase::SinglePhase;
    const std::string json = src.serializeDesign();
    check(json.find("\"fluid\"") == std::string::npos, "fluid: absent emits no key", json);
  }
  // INCOMP MEG-30 %: exactly those bytes after inletTemperature.
  {
    AppState src;
    src.plate.channels.enabled = true;
    src.plate.channels.phase = ChannelPhase::SinglePhase;
    src.plate.channels.inlet = kIn;
    src.plate.channels.outlet = kOut;
    src.plate.channels.inletTemperature = 263.15;
    cryo::CoolantFluidSpec meg;
    meg.kind = cryo::CoolantFluidKind::Incomp;
    meg.name = "MEG";
    meg.massFraction = 0.3;
    src.plate.channels.fluid = meg;
    const std::string json = src.serializeDesign();
    const std::string want =
        "\"inletTemperature\": 263.15,\n      \"fluid\": {\n        \"kind\": \"incomp\",\n"
        "        \"name\": \"MEG\",\n        \"massFraction\": 0.3\n      }";
    check(json.find(want) != std::string::npos,
          "fluid: MEG-30% emits exactly {kind,name,massFraction} after inletTemperature", json);
    AppState re;
    check(re.loadDesign(json).ok, "fluid: MEG design reloads");
    check(re.plate.channels.fluid == std::optional<cryo::CoolantFluidSpec>(meg),
          "fluid: MEG round-trips ==");
    const std::optional<cryo::ChannelFlowSpec> spec = re.effectiveChannelSpec();
    check(spec.has_value() && spec->refrigerant == "INCOMP::MEG-30%",
          "fluid: the effective single-phase spec names INCOMP::MEG-30%");
    AppState again;
    check(again.loadDesign(json).ok && again.serializeDesign() == json,
          "fluid: a second open -> save is byte-identical");
  }
  // Custom: T0, four values, four slopes (+ freezeT + label) round-trip.
  {
    AppState src;
    src.plate.channels.enabled = true;
    src.plate.channels.inlet = kIn;
    src.plate.channels.outlet = kOut;
    src.plate.channels.phase = ChannelPhase::SinglePhase;
    cryo::CoolantFluidSpec c;
    c.kind = cryo::CoolantFluidKind::Custom;
    c.name = "custom";
    c.T0 = 293.15;
    c.rho0 = 1050;
    c.rhoSlope = -0.6;
    c.cp0 = 3600;
    c.cpSlope = 4.5;
    c.k0 = 0.42;
    c.kSlope = 0.0005;
    c.mu0 = 0.004;
    c.muLogSlope = 0.03;
    c.freezeT = 255;
    c.label = "shop brine";
    src.plate.channels.fluid = c;
    const std::string json = src.serializeDesign();
    check(json.find("\"muLogSlope\": 0.03") != std::string::npos, "fluid: custom slopes emitted", json);
    AppState re;
    check(re.loadDesign(json).ok, "fluid: custom design reloads");
    check(re.plate.channels.fluid == std::optional<cryo::CoolantFluidSpec>(c),
          "fluid: custom round-trips ==");
    const std::optional<cryo::ChannelFlowSpec> spec = re.effectiveChannelSpec();
    check(spec.has_value() && spec->refrigerant == "shop brine",
          "fluid: custom spec is named by its label");
    // Malformed (a custom block missing cp0) ⇒ absent, the channels block otherwise loads.
    std::string doctored = json;
    const std::string needle = "\"cp0\": 3600";
    doctored.replace(doctored.find(needle), needle.size(), "\"cpX\": 3600");
    AppState bad;
    check(bad.loadDesign(doctored).ok, "fluid: malformed fluid still reloads the design");
    check(!bad.plate.channels.fluid.has_value(), "fluid: malformed => absent");
    check(bad.plate.channels.phase == ChannelPhase::SinglePhase && bad.plate.channels.enabled,
          "fluid: the channels block otherwise loads");
    const std::optional<cryo::ChannelFlowSpec> wspec = bad.effectiveChannelSpec();
    check(wspec.has_value() && wspec->refrigerant == "Water", "fluid: absent => Water verbatim");
  }
  // An unknown kind ⇒ absent.
  {
    AppState src;
    src.plate.channels.enabled = true;
    src.plate.channels.phase = ChannelPhase::SinglePhase;
    cryo::CoolantFluidSpec ipa;
    ipa.kind = cryo::CoolantFluidKind::Library;
    ipa.name = "IPA";
    src.plate.channels.fluid = ipa;
    std::string json = src.serializeDesign();
    const std::string needle = "\"kind\": \"library\"";
    json.replace(json.find(needle), needle.size(), "\"kind\": \"plasma\"");
    AppState re;
    check(re.loadDesign(json).ok && !re.plate.channels.fluid.has_value(),
          "fluid: unknown kind => absent");
  }
  // Presets clear (D-E15-11): loading the waterblock preset drops an authored fluid.
  {
    AppState s;
    cryo::CoolantFluidSpec ipa;
    ipa.kind = cryo::CoolantFluidKind::Library;
    ipa.name = "IPA";
    s.plate.channels.fluid = ipa;
    s.loadPlateDesignPreset("waterblock");
    check(!s.plate.channels.fluid.has_value(), "fluid: a plate preset clears the authored coolant");
    check(s.plate.channels.phase == ChannelPhase::SinglePhase,
          "fluid: the waterblock preset is single-phase");
  }
}


void discretizationRoundTrips() {
  AppState state;
  state.loadPlateDesignPreset("waterblock");
  const std::string legacy = state.serializeDesign();
  check(!nlohmann::json::parse(legacy)["plate"].contains("discretization"),
        "E16: legacy serialization has no discretization key");
  check(state.plateInput() && !state.plateInput()->discretization,
        "E16: absent-mode input stays legacy uniform");
  const double manualSize = state.plate.voxelSize;
  DiscretizationSpec adaptive;
  adaptive.mode = DiscretizationMode::Adaptive;
  adaptive.adaptive = AdaptiveDiscretizationPolicy{};
  state.beginPlateEdit();
  state.plate.discretization = adaptive;
  state.markPlateInputChanged();
  check(state.commitPlateEdit(), "E16: changing method is an undoable physical edit");
  check(state.plateInput() && state.plateInput()->discretization &&
            state.plateInput()->discretization->mode == DiscretizationMode::Adaptive,
        "E16: app input carries adaptive without substituting uniform");
  check(state.undoPlateEdit() && !state.plate.discretization && state.plate.voxelSize == manualSize,
        "E16: undo restores absent policy and manual voxel size");
  check(state.redoPlateEdit() && state.plate.discretization &&
            state.plate.discretization->mode == DiscretizationMode::Adaptive,
        "E16: redo restores adaptive policy");
  auto document = nlohmann::json::parse(state.serializeDesign());
  check(document["plate"]["discretization"]["adaptive"] == nlohmann::json({
      {"minCellSize", 0.00025}, {"maxCellSize", 0.004}, {"maxCells", 600000},
      {"maxRefinementPasses", 4}, {"temperatureTolerance", 0.2}}),
      "E16: defaults persist explicitly in SI");
  document["plate"]["discretization"]["extension"] = {{"future", 17}};
  document["plate"]["discretization"]["adaptive"]["vendorBudget"] = 123;
  document["plate"]["unknownSibling"] = "retained";
  AppState reopened;
  check(reopened.loadDesign(document.dump()).ok && reopened.plate.discretization &&
            reopened.plate.discretization->adaptive->temperatureTolerance == 0.2 &&
            reopened.plate.voxelSize == manualSize,
        "E16: adaptive save/reopen retains manual resolution");
  reopened.plate.discretization->adaptive->temperatureTolerance = 0.1;
  auto patched = nlohmann::json::parse(reopened.serializeDesign());
  check(patched["plate"]["discretization"]["extension"]["future"] == 17 &&
            patched["plate"]["discretization"]["adaptive"]["vendorBudget"] == 123 &&
            patched["plate"]["unknownSibling"] == "retained" &&
            patched["plate"]["discretization"]["adaptive"]["temperatureTolerance"] == 0.1,
        "E16: owned edits preserve foreign policy and plate siblings");
  {
    // E17 1D.8: markingFraction through the document patch. A design without the key saves
    // byte-identically and never gains it; a design with it keeps it across reopen and other
    // policy edits; removing it in the model erases it from the saved bytes.
    AppState marking;
    check(marking.loadDesign(patched.dump()).ok, "E17 1D.8: the marking fixture opens");
    const auto without = marking.serializeDesign();
    check(without.find("markingFraction") == std::string::npos,
          "E17 1D.8: a design without markingFraction does not gain it on save");
    marking.plate.discretization->adaptive->temperatureTolerance = 0.3;
    (void)marking.serializeDesign();
    marking.plate.discretization->adaptive->temperatureTolerance = 0.1;
    check(marking.serializeDesign() == without,
          "E17 1D.8: a design without markingFraction saves byte-identically after a policy edit and its undoing");
    marking.plate.discretization->adaptive->markingFraction = 0.5;
    const auto withText = marking.serializeDesign();
    const auto withJson = nlohmann::ordered_json::parse(withText);
    const auto& savedPolicy = withJson["plate"]["discretization"]["adaptive"];
    check(savedPolicy.contains("markingFraction") && savedPolicy["markingFraction"] == 0.5 &&
              savedPolicy["vendorBudget"] == 123,
          "E17 1D.8: markingFraction is saved beside foreign policy members");
    AppState markedOpen;
    check(markedOpen.loadDesign(withText).ok && markedOpen.plate.discretization->adaptive->markingFraction == 0.5 &&
              markedOpen.serializeDesign() == withText,
          "E17 1D.8: a design with markingFraction keeps it across reopen, byte-identically");
    markedOpen.plate.discretization->adaptive->maxCells = 12345;
    check(nlohmann::json::parse(markedOpen.serializeDesign())["plate"]["discretization"]["adaptive"]["markingFraction"] == 0.5,
          "E17 1D.8: an edit of another policy member keeps markingFraction");
    markedOpen.plate.discretization->adaptive->maxCells = 600000;
    markedOpen.plate.discretization->adaptive->markingFraction.reset();
    const auto erased = markedOpen.serializeDesign();
    check(erased.find("markingFraction") == std::string::npos && erased == without,
          "E17 1D.8: removing markingFraction in the model erases it from the saved bytes");
  }
  reopened.plate.discretization->mode = DiscretizationMode::Uniform;
  const auto uniformText = reopened.serializeDesign();
  check(reopened.loadDesign(uniformText).ok && reopened.plate.discretization &&
            reopened.plate.discretization->mode == DiscretizationMode::Uniform &&
            reopened.plate.discretization->adaptive && reopened.plate.voxelSize == manualSize,
        "E16: explicit uniform retains inactive policy and manual resolution");
  check(reopened.loadDesign(legacy).ok && !reopened.plate.discretization,
        "E16: legacy open authoritatively clears a previous adaptive policy");
  DesignFile df;
  check(df.open(document.dump()).ok, "E16: core opens adaptive design");
  auto lowered = cryo::plate::lowerDesign(df);
  check(lowered.ok && lowered.input.discretization &&
            lowered.input.discretization->mode == DiscretizationMode::Adaptive &&
            lowered.input.voxelSize == manualSize && lowered.input.mesh.positions == state.plate.mesh->positions,
        "E16: standalone lowering shares app policy, manual resolution and embedded mesh", lowered.error);
  const auto validPolicy = document["plate"]["discretization"];
  std::vector<nlohmann::json> malformed = {nullptr, 7, "adaptive", nlohmann::json::array(),
      nlohmann::json::object(), {{"version", 2}, {"mode", "uniform"}},
      {{"version", 4294967297ULL}, {"mode", "uniform"}},
      {{"version", 1.5}, {"mode", "uniform"}}, {{"version", 1}, {"mode", "future"}},
      {{"version", 1}, {"mode", "adaptive"}},
      {{"version", 1}, {"mode", "uniform"}, {"adaptive", nullptr}}};
  auto bad = validPolicy;
  for (const char* key : {"minCellSize", "maxCellSize", "maxCells", "maxRefinementPasses", "temperatureTolerance"}) {
    bad = validPolicy; bad["adaptive"].erase(key); malformed.push_back(bad);
    bad = validPolicy; bad["adaptive"][key] = 0; malformed.push_back(bad);
    bad = validPolicy; bad["adaptive"][key] = -1; malformed.push_back(bad);
    bad = validPolicy; bad["adaptive"][key] = "1"; malformed.push_back(bad);
  }
  bad = validPolicy; bad["adaptive"]["maxCells"] = 1.5; malformed.push_back(bad);
  bad = validPolicy; bad["adaptive"]["maxCells"] = 18446744073709551615ULL; malformed.push_back(bad);
  bad = validPolicy; bad["adaptive"]["maxRefinementPasses"] = 4.1; malformed.push_back(bad);
  bad = validPolicy; bad["adaptive"]["minCellSize"] = 0.005; malformed.push_back(bad);
  for (const auto& policy : malformed) {
    auto invalid = document;
    invalid["plate"]["discretization"] = policy;
    DesignFile refused;
    const auto result = refused.open(invalid.dump());
    check(!result.ok && result.error.find("E16_DISCRETIZATION_INVALID") != std::string::npos,
          "E16: malformed/future policy refuses core open", policy.dump());
    const auto previous = state.serializeDesign();
    check(!state.loadDesign(invalid.dump()).ok && state.serializeDesign() == previous,
          "E16: invalid document open is atomic", policy.dump());
    df.mutableDocument()["plate"]["discretization"] = policy;
    const auto refusedLower = cryo::plate::lowerDesign(df);
    check(!refusedLower.ok && refusedLower.error.find("E16_DISCRETIZATION_INVALID") != std::string::npos,
          "E16: lowering refuses policy patched after open", policy.dump());
  }
  DiscretizationSpec invalidTyped = adaptive;
  invalidTyped.adaptive->minCellSize = std::numeric_limits<double>::quiet_NaN();
  check(validateDiscretization(invalidTyped).has_value(), "E16: typed nonfinite policy refuses validation");
  state.plate.discretization = adaptive;
  state.loadPlateDesignPreset("waterblock");
  check(!state.plate.discretization &&
        !nlohmann::json::parse(state.serializeDesign())["plate"].contains("discretization"),
        "E16: preset adoption clears an old adaptive policy to legacy Uniform");
}

void run() {
  {
    AppState legacy;
    check(!legacy.plate.discretization && !PlateLabState{}.discretization,
          "creation API leaves implicit compatibility and snapshot defaults Uniform/absent");
    const auto legacyBytes=legacy.serializeDesign();
    AppState fresh(PlateCreationPolicy::NativeQualifiedDefaults);
    const auto authored=nlohmann::json::parse(fresh.serializeDesign());
    check(authored["plate"]["discretization"]==nlohmann::json({{"version",1},{"mode","adaptive"},
        {"adaptive",{{"minCellSize",.00025},{"maxCellSize",.004},{"maxCells",600000},
                     {"maxRefinementPasses",4},{"temperatureTolerance",.2}}}}),
          "explicit native creation authors complete SI Adaptive policy on the first save");
    AppState reopened;check(reopened.loadDesign(fresh.serializeDesign()).ok &&
        reopened.plate.discretization && reopened.plate.discretization->mode==DiscretizationMode::Adaptive &&
        reopened.plate.discretization->adaptive->minCellSize==.00025,
        "explicit native new-project policy survives save/reopen");
    check(fresh.loadDesign(legacyBytes).ok && !fresh.plate.discretization &&
        fresh.serializeDesign()==legacyBytes && !fresh.plate.creationMethodNotice,
        "legacy open clears authored creation default and preserves absent serialization bytes");
    for(const auto* id:{"ln2-pot","dry-ice-pot","novec-immersion",
                        "water-vacuum-bath"}) {
      AppState preset;preset.plate.voxelSize=.003;
      preset.loadPlateDesignPreset(id,PlateCreationPolicy::NativeQualifiedDefaults);
      // E17 1D.8 ([F] ruling 51): the four bath templates author a 0.125 mm minimum cell, 5 passes
      // and markingFraction 0.5. The Waterblock is Uniform since E17 1D.9 and the 404a since
      // E17 1D.11 (both checked below).
      const std::string preset_id(id);
      const bool bath=preset_id=="ln2-pot" || preset_id=="dry-ice-pot" || preset_id=="novec-immersion" ||
          preset_id=="water-vacuum-bath";
      check(preset.plate.discretization && preset.plate.discretization->mode==DiscretizationMode::Adaptive &&
            preset.plate.discretization->adaptive && preset.plate.discretization->adaptive->minCellSize==
              (bath?.000125:.00025) &&
            preset.plate.discretization->adaptive->maxRefinementPasses==(bath?5:4) &&
            preset.plate.discretization->adaptive->markingFraction==(bath?std::optional<double>(.5):std::nullopt) &&
            // E17 ruling 55: the creation sets the fresh voxel size, whatever size was retained.
            preset.plate.voxelSize==AppState{}.plate.voxelSize && !preset.plate.result &&
            !preset.plate.creationMethodNotice,
            "qualified new preset authors Adaptive without using retained Uniform voxel classification",id);
      nlohmann::json policy={{"minCellSize",bath?.000125:.00025},{"maxCellSize",.004},
          {"maxCells",600000},{"maxRefinementPasses",bath?5:4},{"temperatureTolerance",.2}};
      if(bath)policy["markingFraction"]=.5;
      check(nlohmann::json::parse(preset.serializeDesign())["plate"]["discretization"]==
                nlohmann::json({{"version",1},{"mode","adaptive"},{"adaptive",policy}}),
            "the template's authored discretization JSON is exact (markingFraction only on the four bath templates)",id);
    }
    {
      // E17 1D.9 ([F] ruling 52; owner decision of 2026-11-24): the Waterblock template is created
      // Uniform at 0.25 mm with no adaptive policy, whatever voxel size the state held before, and
      // its notice states the measured accuracy and that a Uniform run has no Resolution check.
      AppState preset;preset.plate.voxelSize=.003;
      preset.loadPlateDesignPreset("waterblock",PlateCreationPolicy::NativeQualifiedDefaults);
      const std::string notice=preset.plate.creationMethodNotice.value_or("");
      check(preset.plate.discretization && preset.plate.discretization->mode==DiscretizationMode::Uniform &&
            !preset.plate.discretization->adaptive && preset.plate.voxelSize==.00025 && !preset.plate.result,
            "the Waterblock template is created Uniform at 0.25 mm and its one cavity classifies",
            std::to_string(preset.plate.voxelSize));
      check(notice.find("Uniform/manual at 0.25 mm")!=std::string::npos &&
            notice.find("about 0.2 K below a run at half the voxel size (0.125 mm)")!=std::string::npos &&
            notice.find("not the limit either")!=std::string::npos &&
            notice.find("A Uniform run has no Resolution check")!=std::string::npos &&
            notice.find("Adaptive did not reach its 0.2 K target on this plate within the default budgets")!=
              std::string::npos,
            "the Waterblock notice states the voxel size, the measured accuracy, the absent check and Adaptive's miss",
            notice);
      const auto plateJson=nlohmann::json::parse(preset.serializeDesign())["plate"];
      check(plateJson["discretization"]==nlohmann::json({{"version",1},{"mode","uniform"}}) &&
            plateJson["voxelSize"]==.00025,
            "the Waterblock template's authored discretization JSON is exact (Uniform, no adaptive policy)",
            plateJson["discretization"].dump());
      // E19 no-cap (2026-12-11): the template authors no cell cap (its 1,200,000 solid-cell cap of
      // E17 1D.9 was removed with the default caps). A design created from it with a solid-cell cap
      // the user sets round-trips with that cap: saved (the key), read back, compared clean by the
      // document key, and an edit of it is undone.
      check(!preset.plate.maxSolidCells && !preset.plate.maxTotalCells &&
            !plateJson.contains("maxSolidCells") && !plateJson.contains("maxTotalCells"),
            "the Waterblock template authors no cell cap",
            plateJson.value("maxSolidCells",nlohmann::json()).dump());
      {
        const auto bare=preset.plateInput();
        check(bare && !bare->maxSolidCells && !bare->maxTotalCells,
              "the Waterblock template's solver input carries no cell cap");
      }
      preset.beginPlateEdit();
      preset.plate.maxSolidCells=1'200'000;
      preset.markPlateInputChanged();
      check(preset.commitPlateEdit(),"setting a solid-cell cap on the Waterblock design is a plate edit");
      const auto input=preset.plateInput();
      check(input && input->maxSolidCells==std::optional<int64_t>(1'200'000) && !input->maxTotalCells,
            "the Waterblock design's solver input carries the solid-cell cap the user set");
      const std::string bytes=preset.serializeDesign();
      AppState reopened;
      check(reopened.loadDesign(bytes).ok && reopened.plate.maxSolidCells==std::optional<int64_t>(1'200'000) &&
            !reopened.plate.maxTotalCells && reopened.serializeDesign()==bytes && !reopened.documentDirty() &&
            reopened.plate.voxelSize==.00025,
            "a Waterblock design round-trips with the solid-cell cap the user set");
      reopened.beginPlateEdit();
      reopened.plate.maxSolidCells.reset();
      reopened.markPlateInputChanged();
      check(reopened.commitPlateEdit() && reopened.documentDirty(),
            "removing the design's solid-cell cap is a plate edit that reads modified");
      check(reopened.undoPlateEdit() && reopened.plate.maxSolidCells==std::optional<int64_t>(1'200'000) &&
            !reopened.documentDirty() && reopened.serializeDesign()==bytes,
            "undo restores the design's solid-cell cap and reads clean");
      // Any other template authors no cell cap (E17 1D.9, third part: whatever the state held).
      AppState other;other.loadPlateDesignPreset("ln2-pot",PlateCreationPolicy::NativeQualifiedDefaults);
      check(!other.plate.maxSolidCells && !other.plate.maxTotalCells,
            "a non-Waterblock template as created authors no cell cap");
      // E17 1D.9 (third part; ruling 55): a template creation after the Waterblock is one undo step,
      // and undoing it restores the Waterblock's voxel size and solid-cell cap (E19 no-cap: a cap
      // the test sets, since the template authors none).
      for(const bool coldPlate:{false,true}) {
        AppState s{PlateCreationPolicy::NativeQualifiedDefaults};
        s.loadPlateDesignPreset("waterblock",PlateCreationPolicy::NativeQualifiedDefaults);
        s.plate.maxSolidCells=1'200'000;
        s.markPlateInputChanged();
        const std::string waterblockBytes=s.serializeDesign();
        s.beginPlateEdit();
        if(coldPlate) s.createColdPlate(cryo::plate::ColdPlatePattern::Parallel);
        else s.loadPlateDesignPreset("tec-cold-plate",PlateCreationPolicy::NativeQualifiedDefaults);
        const std::string what=coldPlate?"a new parallel cold plate":"the TEC cold plate template";
        check(s.commitPlateEdit() && s.plate.voxelSize==(coldPlate?.0005:AppState{}.plate.voxelSize) &&
              !s.plate.maxSolidCells && !s.plate.maxTotalCells,
              what+" created after the Waterblock authors its own voxel size and no cell cap");
        check(s.undoPlateEdit() && !s.canUndo() && s.plate.voxelSize==.00025 &&
              s.plate.maxSolidCells==std::optional<int64_t>(1'200'000) && !s.plate.maxTotalCells &&
              s.serializeDesign()==waterblockBytes,
              "one undo of "+what+" restores the Waterblock's voxel size and solid-cell cap");
        check(s.redoPlateEdit() && s.plate.voxelSize==(coldPlate?.0005:AppState{}.plate.voxelSize) &&
              !s.plate.maxSolidCells && !s.plate.maxTotalCells,
              "redo of "+what+" authors its own discretization again");
      }
      // LegacyUniform mirrors the frozen web store: a preset keeps the state's voxel size and caps.
      AppState legacy;legacy.plate.voxelSize=.0007;legacy.plate.maxSolidCells=900'000;legacy.plate.maxTotalCells=2'000'000;
      legacy.loadPlateDesignPreset("ln2-pot",PlateCreationPolicy::LegacyUniform);
      check(legacy.plate.voxelSize==.0007 && legacy.plate.maxSolidCells==std::optional<int64_t>(900'000) &&
            legacy.plate.maxTotalCells==std::optional<int64_t>(2'000'000),
            "a LegacyUniform preset load keeps the state's voxel size and cell caps");
    }
    {
      // E17 1D.11 ([F] ruling 61 (a); owner decision of 2026-12-08, relayed): the 404a pool template
      // is created Uniform at 0.25 mm with no adaptive policy, whatever voxel size the state held,
      // and its notice states the measured accuracy and that a Uniform run has no Resolution check.
      // E19 no-cap (2026-12-11): the template authors no cell cap (its 2,000,000 solid-cell cap of
      // E17 1D.11 was removed with the default caps); it has 1,484,800 solid voxels at 0.25 mm in a
      // 240 x 240 x 32 = 1,843,200-cell box.
      AppState preset;preset.plate.voxelSize=.003;
      preset.loadPlateDesignPreset("thermetery-2hp-404a-14900k",PlateCreationPolicy::NativeQualifiedDefaults);
      const std::string notice=preset.plate.creationMethodNotice.value_or("");
      check(preset.plate.discretization && preset.plate.discretization->mode==DiscretizationMode::Uniform &&
            !preset.plate.discretization->adaptive && preset.plate.voxelSize==.00025 && !preset.plate.result,
            "the 404a template is created Uniform at 0.25 mm",std::to_string(preset.plate.voxelSize));
      check(notice.find("Uniform/manual at 0.25 mm")!=std::string::npos &&
            notice.find("Against a refinement series from 1 mm to 0.125 mm")!=std::string::npos &&
            notice.find("source mean was measured about 0.03 K above the estimated limit")!=std::string::npos &&
            notice.find("hottest cell about 0.2 K below it")!=std::string::npos &&
            notice.find("A Uniform run has no Resolution check, so no resolution warning appears and the result carries no evidence of its own accuracy.")!=
              std::string::npos &&
            notice.find("Adaptive did not reach its 0.2 K target on this plate within the default budgets.")!=
              std::string::npos,
            "the 404a notice states the voxel size, the measured accuracy, the absent check and Adaptive's miss",
            notice);
      const auto plateJson=nlohmann::json::parse(preset.serializeDesign())["plate"];
      check(plateJson["discretization"]==nlohmann::json({{"version",1},{"mode","uniform"}}) &&
            plateJson["voxelSize"]==.00025,
            "the 404a template's authored discretization JSON is exact (Uniform, no adaptive policy)",
            plateJson["discretization"].dump());
      check(!preset.plate.maxSolidCells && !preset.plate.maxTotalCells &&
            !plateJson.contains("maxSolidCells") && !plateJson.contains("maxTotalCells"),
            "the 404a template authors no cell cap",
            plateJson.value("maxSolidCells",nlohmann::json()).dump());
      {
        const auto bare=preset.plateInput();
        check(bare && !bare->maxSolidCells && !bare->maxTotalCells,
              "the 404a template's solver input carries no cell cap");
      }
      preset.beginPlateEdit();
      preset.plate.maxSolidCells=2'000'000;
      preset.markPlateInputChanged();
      check(preset.commitPlateEdit(),"setting a solid-cell cap on the 404a design is a plate edit");
      const auto input=preset.plateInput();
      check(input && input->maxSolidCells==std::optional<int64_t>(2'000'000) && !input->maxTotalCells,
            "the 404a design's solver input carries the solid-cell cap the user set");
      const std::string bytes=preset.serializeDesign();
      AppState reopened;
      check(reopened.loadDesign(bytes).ok && reopened.plate.maxSolidCells==std::optional<int64_t>(2'000'000) &&
            !reopened.plate.maxTotalCells && reopened.serializeDesign()==bytes && !reopened.documentDirty() &&
            reopened.plate.voxelSize==.00025,
            "a 404a design round-trips with the solid-cell cap the user set");
      reopened.beginPlateEdit();
      reopened.plate.maxSolidCells.reset();
      reopened.markPlateInputChanged();
      check(reopened.commitPlateEdit() && reopened.documentDirty(),
            "removing the 404a design's solid-cell cap is a plate edit that reads modified");
      check(reopened.undoPlateEdit() && reopened.plate.maxSolidCells==std::optional<int64_t>(2'000'000) &&
            !reopened.documentDirty() && reopened.serializeDesign()==bytes,
            "undo restores the 404a design's solid-cell cap and reads clean");
    }
    for(const auto* id:{"tec-cold-plate","thermetery-2hp-404a-14900k-jet","sco2-block"}) {
      AppState preset;preset.loadPlateDesignPreset(id,PlateCreationPolicy::NativeQualifiedDefaults);
      check(preset.plate.discretization && preset.plate.discretization->mode==DiscretizationMode::Uniform &&
            !preset.plate.discretization->adaptive && preset.plate.creationMethodNotice &&
            !preset.plate.creationMethodNotice->empty(),
            "unsupported new preset explicitly authors Uniform and discloses engine scope",id);
      const auto before=preset.serializeDesign();const auto notice=preset.plate.creationMethodNotice;
      preset.loadPlateDesignPreset("missing",PlateCreationPolicy::NativeQualifiedDefaults);
      check(preset.serializeDesign()==before && preset.plate.creationMethodNotice==notice,
            "unknown native preset is a complete no-op including mode and scope notice");
    }
    // E17 1D.9: the Waterblock template is Uniform; a Waterblock design that carries its own
    // Adaptive policy (the former template policy, minimum cell 0.5 mm) keeps it on reopen.
    AppState balanced;balanced.loadPlateDesignPreset("waterblock",PlateCreationPolicy::NativeQualifiedDefaults);
    AdaptiveDiscretizationPolicy formerTemplatePolicy;formerTemplatePolicy.minCellSize=.0005;
    balanced.plate.discretization=DiscretizationSpec{1,DiscretizationMode::Adaptive,formerTemplatePolicy};
    const auto balancedFile=balanced.serializeDesign();AppState balancedOpen;
    check(balancedOpen.loadDesign(balancedFile).ok&&balancedOpen.plate.discretization->adaptive->minCellSize==.0005,
          "a waterblock design's explicit Balanced policy survives reopen");
    balanced.plate.discretization->adaptive->minCellSize=.00025;
    const auto detailedFile=balanced.serializeDesign();
    check(balanced.loadDesign(detailedFile).ok&&balanced.plate.discretization->adaptive->minCellSize==.00025,
          "explicit loaded Detailed waterblock policy is never replaced by template default");
    AppState sc;sc.loadPlateDesignPreset("sco2-block");const auto explicitSc=sc.plateInput();
    check(explicitSc&&!cryo::plate::adaptivePlateCapabilityIssue(*explicitSc),
          "supercritical template creation restriction does not globally refuse qualified explicit Adaptive mode");
    AppState reference;reference.loadPlateDesignPreset("waterblock");
    check(!reference.plate.discretization &&
          !nlohmann::json::parse(reference.serializeDesign())["plate"].contains("discretization"),
          "default preset API keeps implicit Uniform reference paths unchanged");
    AppState recovery(PlateCreationPolicy::NativeQualifiedDefaults);recovery.plate.voxelSize=.0017;
    recovery.plate.discretization->adaptive->maxCells=12345;recovery.markPlateInputChanged();
    recovery.beginPlateEdit();recovery.plate.discretization->mode=DiscretizationMode::Uniform;
    recovery.markPlateInputChanged();check(recovery.commitPlateEdit(),"native creation Uniform recovery is one edit");
    check(recovery.undoPlateEdit() && recovery.plate.discretization->mode==DiscretizationMode::Adaptive &&
          recovery.plate.discretization->adaptive->maxCells==12345 && recovery.plate.voxelSize==.0017,
          "undo recovery restores requested Adaptive policy without losing manual size");
    check(recovery.redoPlateEdit() && recovery.plate.discretization->mode==DiscretizationMode::Uniform &&
          recovery.plate.discretization->adaptive->maxCells==12345,
          "redo recovery retains inactive Adaptive policy");
    AppState manualReopened;check(manualReopened.loadDesign(recovery.serializeDesign()).ok &&
        manualReopened.plate.discretization->mode==DiscretizationMode::Uniform &&
        manualReopened.plate.discretization->adaptive->maxCells==12345 && manualReopened.plate.voxelSize==.0017,
        "explicit Uniform recovery and inactive policy survive reopen");
  }

  {
    AppState state;HeatSourceRect load;load.label="scene load";load.x=.001;load.y=.002;
    load.w=.003;load.d=.004;load.power=5;load.face=LoadFaceDir::PosX;
    state.plate.load.sources={load};
    state.beginPlateEdit();
    // The viewport keeps all intermediate pointer motion in its draft, then applies once.
    auto moved=state.plate.load.sources;moved[0].x=.00123456789;moved[0].y=.00234567891;
    applyLoadSources(state,moved);check(state.commitPlateEdit(),"CAD drag publishes one undo transaction");
    check(state.undoPlateEdit() && state.plate.load.sources[0].x==load.x && !state.canUndoPlateEdit(),
          "one undo restores the whole mouse drag");
    check(state.redoPlateEdit() && state.plate.load.sources[0].x==moved[0].x,
          "redo restores exact continuous drag coordinates");
    state.beginPlateEdit();auto precise=state.plate.load.sources;precise[0].w=.000123456789;
    precise[0].d=.000234567891;precise[0].power=7.123456789;applyLoadSources(state,precise);
    check(state.commitPlateEdit(),"CAD context dimensions and wattage apply as one edit");
    const auto saved=nlohmann::json::parse(state.serializeDesign());AppState reopened;
    check(reopened.loadDesign(saved.dump()).ok && reopened.plate.load.sources[0].w==precise[0].w &&
          reopened.plate.load.sources[0].d==precise[0].d && reopened.plate.load.sources[0].power==precise[0].power &&
          reopened.plate.load.sources[0].face==LoadFaceDir::PosX,
          "CAD precise dimensions/power preserve axis face and survive save/reopen");
    state.beginPlateEdit();applyLoadSources(state,{});check(state.commitPlateEdit(),"CAD delete is undoable");
    check(state.undoPlateEdit() && state.plate.load.sources.size()==1 && state.plate.load.sources[0].w==precise[0].w,
          "undo delete restores exact source dimensions and wattage");
    SourceBodySpec body;body.id="scene body";body.w=.02;body.d=.02;body.h=.004;body.power=20;
    body.regions={{"scene region",.001,.002,.0003,.003,.004,.001,7}};
    state.plate.sourceBodies={body};state.markPlateInputChanged();state.beginPlateEdit();
    auto regions=body.regions;regions[0].x=.00123456789;regions[0].y=.00234567891;regions[0].z=.000345678912;
    regions[0].w=.003123456789;regions[0].d=.004234567891;regions[0].h=.001345678912;regions[0].power=9.123456789;
    applyHeatRegions(state,0,regions);check(state.commitPlateEdit(),"CAD volume context is one precise edit");
    AppState volumeReopened;check(volumeReopened.loadDesign(state.serializeDesign()).ok &&
        volumeReopened.plate.sourceBodies[0].regions[0].x==regions[0].x &&
        volumeReopened.plate.sourceBodies[0].regions[0].y==regions[0].y &&
        volumeReopened.plate.sourceBodies[0].regions[0].z==regions[0].z &&
        volumeReopened.plate.sourceBodies[0].regions[0].w==regions[0].w &&
        volumeReopened.plate.sourceBodies[0].regions[0].d==regions[0].d &&
        volumeReopened.plate.sourceBodies[0].regions[0].h==regions[0].h &&
        volumeReopened.plate.sourceBodies[0].regions[0].power==regions[0].power,
        "all three volume offsets, dimensions and wattage persist exactly");
    state.beginPlateEdit();applyHeatRegions(state,0,{});check(state.commitPlateEdit(),"CAD volume Delete records an edit");
    check(state.undoPlateEdit() && state.plate.sourceBodies[0].regions.size()==1 &&
        state.plate.sourceBodies[0].regions[0].power==regions[0].power,
        "undo volume Delete restores complete body-scoped region");

  }

  const fs::path designsDir = validationRoot() / "designs";
  check(fs::exists(designsDir), "validation/designs exists", designsDir.string());

  stalenessMatrix();
  onConnectReplacement();
  setEdgeLineBranches();
  addPartAndCounter();
  applyPlateToLoopBranches();
  applyPlateToLoopFloodedPool();
  effectiveTcoolantAndLoad();
  effectiveChannelSpecBranches();
  runCyclePhases();
  engineCoordinatorAdmission();
  runPlatePhases();
  beginRunPlateFloodedAssembly();
  beginRunPlateChargeInverseAssembly();
  beginRunPlateCoupledRouting();
  constRunInputsEqualTheRequest(designsDir);  // E18 2E.2, spec 2E test 3
  loadDesignFixtures(designsDir);
  ambientPlausibility();
  loadDesignRejects();
  serializeNewDesignRoundTrips();
  v5SchemaRoundTrips();
  commandedChargeRoundTrips();
  ihsBlockRoundTrips();
  loadSourceFaceRoundTrips();
  unknownPlateKeysSurviveKnownEdits();
  bathUiKeysRoundTrip();
  bathLoopEmitAndCoercion();
  supercriticalPhaseRoundTrips();
  coolantFluidRoundTrips();  // E15/M0
  discretizationRoundTrips();
  meshImportDerivation();
  workshopSectionCoupling(designsDir);
  plateLoopPersistence();
  plateLoopInletAndBlocker();
  plateLoopRunPhases();
  applyPlateLoopToLoopBranches();
  secondaryLoopFromCycleBlockerAndRequest();  // E15/M3
  secondaryLoopIssuesEqualRunGate();          // E18 2F.1, spec 2F test 1
  chillerLoopToggleIsOneUndoStep();           // E18 2F.2, spec 2F test 3 (toggle cases)
  applySecondaryLoopToEvaporatorBranches();   // E15/M3
  evaporatorApplyIsOneUndoStep();             // E18 2F.6, spec 2F test 3 (Apply case)
  heatRegionRoundTrips();
  componentBodyRoundTrips();
  componentDatumCarriesSideLoads();
  centredImportPortsResolve();  // E18 2B.1, spec 2B test 6(a)
  portsFollowTheDatum();        // E18 2B.2, spec 2B test 6(b)
  datumCarriesEveryPlateItem();  // E18 2A.7, F1-2B-01 (ruling 44)
  datumCarryIsExact();  // E18 2A.7, [F] amendment A6 (1) to (5)
  loadFaceChangeClearsPorts();  // E18 2B.2, spec 2B test 6(c)
  {
    AppState s;s.engineReady({});
    s.setPlateMesh(std::make_shared<TriangleMesh>(), std::string("publication-test"));
    const auto first=s.beginRunPlate();
    auto completed=std::make_shared<PlateSimResult>();completed->ok=true;
    check(first && s.finishRunPlate(first->token,completed),"E16 accepted completion publishes");
    check(s.plateResultCurrent() && s.plate.lastCompletedResult==completed,
          "E16 successful publication records revision and immutable last-completed owner");
    s.markPlateInputChanged();
    check(!s.plateResultCurrent() && !s.applyPlateToLoop().ok && s.plate.lastCompletedResult==completed,
          "E16 edits invalidate Apply while retaining completed physics");
    const auto cancelled=s.beginRunPlate();
    check(cancelled && s.cancelRunPlate(cancelled->token),"E16 current generation cancels publication");
    const auto replacement=s.beginRunPlate();
    check(replacement && !s.finishRunPlate(cancelled->token,completed) && s.plate.running,
          "E16 cancelled completion cannot release or overwrite a newer job");
    check(!s.cancelRunPlate(cancelled->token),"E16 old cancellation cannot affect replacement");
    auto next=std::make_shared<PlateSimResult>();next->ok=true;
    check(s.finishRunPlate(replacement->token,next) && s.plate.lastCompletedResult==next,
          "E16 replacement publishes its own revision");
    const auto failed=s.beginRunPlate();s.failRunPlate(failed->token,"injected failure");
    check(s.plate.lastCompletedResult==next && !s.plateResultCurrent(),
          "E16 failure does not replace last completed immutable field");
    const auto obsolete=s.beginRunPlate();s.markPlateInputChanged();
    check(!s.finishRunPlate(obsolete->token,completed) && s.plate.lastCompletedResult==next,
          "E16 stale inputs cannot replace last completed field");
    DiscretizationSpec policy;policy.mode=DiscretizationMode::Adaptive;policy.adaptive=AdaptiveDiscretizationPolicy{};
    s.plate.discretization=policy;s.markPlateInputChanged();
    const auto prepare=s.beginPreparePlate();
    PlatePreparationReport report;report.physicalRevision=std::to_string(s.plateInputRevision);
    report.completion=PlateSolveCompletion::Completed;report.mesh=PlateMeshStatistics{8,8,{},{},{20}};
    const auto beforePrepare=s.plate.result;
    check(prepare && s.plate.preparing && s.finishPreparePlate(prepare->token,report) &&
          s.plate.result==beforePrepare && s.plate.lastCompletedResult==next && !s.plateResultCurrent() &&
          s.plate.preparationReport->mesh->estimatedDofs==20,
          "E16 preparation reports geometry without replacing or validating thermal results");
    const auto stalePrepare=s.beginPreparePlate();s.markPlateInputChanged();
    check(stalePrepare && !s.finishPreparePlate(stalePrepare->token,report) && !s.plate.running &&
          s.plate.preparationInputRevision!=s.plateInputRevision,
          "E16 stale preparation cannot become a current report");
    check(s.loadDesign(s.serializeDesign()).ok && !s.plate.lastCompletedResult &&
          !s.plate.resultInputRevision,"E16 new document load clears prior publication ownership");
  }
}

}  // namespace


int main() {
  try {
    run();
  } catch (const std::exception& e) {
    fail("app_state_test threw", e.what());
  }
  return exitCode();
}
