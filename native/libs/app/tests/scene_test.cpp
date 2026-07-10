// ============================================================================================
// scene_test.cpp — buildSceneList determinism seam (U1a): the pinned DisplayList order for a
// 2-node + 1-edge graph, the skip-unseeded rule, build-twice byte-equality of a serialized
// dump, tube gradient colors present iff live, collision danger override, selection brighten
// (recorded native deviation), stale tint mix, waypoint handles, violation arcs, port nub
// colors.
// ============================================================================================
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include "cryo/app/graph_types.hpp"
#include "cryo/app/workshop/primitives.hpp"
#include "cryo/app/workshop/scene.hpp"
#include "cryo/app/workshop/temp_scale.hpp"
#include "cryo/app/workshop/workshop_live.hpp"
#include "cryo/app/workshop_state.hpp"
#include "golden.hpp"

using namespace cryo::app;
using namespace cryo::app::workshop;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

PartNode makeNode(const std::string& id, PartKind kind) {
  PartNode n;
  n.id = id;
  n.data = defaultPartData(kind);
  return n;
}

PartTransform at(double x, double y, double z, double rotationY = 0) {
  PartTransform t;
  t.position = {x, y, z};
  t.rotationY = rotationY;
  return t;
}

/// Stable byte dump of a DisplayList (the scene-determinism surface — any stable encoding
/// works per the contract; this one covers every DrawItem field bit-for-bit).
std::string serialize(const DisplayList& list) {
  std::string out;
  const auto raw = [&out](const void* p, std::size_t n) {
    out.append(static_cast<const char*>(p), n);
  };
  const std::size_t count = list.items.size();
  raw(&count, sizeof(count));
  for (const DrawItem& item : list.items) {
    out.push_back(static_cast<char>(item.kind));
    out.append(item.id);
    out.push_back('\0');
    raw(&item.sub, sizeof(item.sub));
    const auto vec = [&](const auto& v) {
      const std::size_t n = v.size();
      raw(&n, sizeof(n));
      if (n > 0) raw(v.data(), n * sizeof(v[0]));
    };
    vec(item.mesh.positions);
    vec(item.mesh.normals);
    vec(item.mesh.indices);
    vec(item.mesh.colors);
    raw(item.transform.elements.data(), 16 * sizeof(double));
    raw(item.rgba.data(), 4 * sizeof(double));
  }
  return out;
}

bool rgbaIs(const std::array<double, 4>& rgba, uint32_t hex) {
  return rgba[0] == static_cast<double>((hex >> 16) & 0xffu) / 255.0 &&
         rgba[1] == static_cast<double>((hex >> 8) & 0xffu) / 255.0 &&
         rgba[2] == static_cast<double>(hex & 0xffu) / 255.0 && rgba[3] == 1.0;
}

std::array<double, 4> brightened(uint32_t hex) {
  std::array<double, 4> rgba{static_cast<double>((hex >> 16) & 0xffu) / 255.0,
                             static_cast<double>((hex >> 8) & 0xffu) / 255.0,
                             static_cast<double>(hex & 0xffu) / 255.0, 1.0};
  rgba[0] += 0.25 * (1.0 - rgba[0]);
  rgba[1] += 0.25 * (1.0 - rgba[1]);
  rgba[2] += 0.25 * (1.0 - rgba[2]);
  return rgba;
}

}  // namespace

int main() {
  // ---- fixture: compressor + condenser + one auto tube ---------------------------------------
  std::vector<PartNode> nodes;
  nodes.push_back(makeNode("c1", PartKind::Compressor));
  nodes.push_back(makeNode("d1", PartKind::Condenser));
  PartEdge edge;
  edge.id = "e1";
  edge.source = "c1";
  edge.target = "d1";
  std::vector<PartEdge> edges{edge};

  WorkshopState ws;
  ws.transforms.upsert("c1", at(-0.5, 0, 0));
  ws.transforms.upsert("d1", at(0.5, 0, 0));
  TubeRoute route;
  route.gaugeId = "3/8";
  route.autoRouted = true;
  ws.routes.upsert("e1", route);

  SceneInputs in;
  in.nodes = &nodes;
  in.edges = &edges;
  in.workshop = &ws;

  const std::size_t compressorPrims = partPrimitives(PartKind::Compressor).size();  // 3
  const std::size_t condenserPrims = partPrimitives(PartKind::Condenser).size();    // 10

  // ---- order pins: kind/id/sub sequence -------------------------------------------------------
  {
    const DisplayList list = buildSceneList(in);
    const std::size_t expected = compressorPrims + condenserPrims + 1 /*tube*/ + 4 /*nubs*/;
    check(list.items.size() == expected, "item count for 2 nodes + 1 edge",
          std::to_string(list.items.size()));
    if (list.items.size() == expected) {
      std::size_t i = 0;
      bool partsOk = true;
      for (std::size_t p = 0; p < compressorPrims; p++, i++) {
        partsOk = partsOk && list.items[i].kind == DrawItem::Kind::PartPrimitive &&
                  list.items[i].id == "c1" && list.items[i].sub == static_cast<int>(p);
      }
      for (std::size_t p = 0; p < condenserPrims; p++, i++) {
        partsOk = partsOk && list.items[i].kind == DrawItem::Kind::PartPrimitive &&
                  list.items[i].id == "d1" && list.items[i].sub == static_cast<int>(p);
      }
      check(partsOk, "parts in nodes order x partPrimitives child order");
      check(list.items[i].kind == DrawItem::Kind::Tube && list.items[i].id == "e1" &&
                list.items[i].sub == 0,
            "tube after all parts");
      check(!list.items[i].mesh.positions.empty() && !list.items[i].mesh.indices.empty(),
            "tube sweep has geometry");
      check(list.items[i].mesh.colors.empty(), "no live binding => no gradient colors");
      check(rgbaIs(list.items[i].rgba, 0xb08d57), "tube base color --accent-2 #b08d57");
      i++;
      // Port nubs: nodes order x portAnchors order (anchor tables are [in, out]).
      bool nubsOk = list.items[i].kind == DrawItem::Kind::PortNub &&
                    list.items[i].id == "c1" && list.items[i].sub == 0 &&
                    rgbaIs(list.items[i].rgba, 0xd17a7a);
      nubsOk = nubsOk && list.items[i + 1].kind == DrawItem::Kind::PortNub &&
               list.items[i + 1].id == "c1" && list.items[i + 1].sub == 1 &&
               rgbaIs(list.items[i + 1].rgba, 0x7ad17a);
      nubsOk = nubsOk && list.items[i + 2].id == "d1" && list.items[i + 2].sub == 0;
      nubsOk = nubsOk && list.items[i + 3].id == "d1" && list.items[i + 3].sub == 1;
      check(nubsOk, "port nubs last, nodes order x anchor order, in #d17a7a / out #7ad17a");
    }
  }

  // ---- skip-unseeded: a node without a transform contributes nothing -------------------------
  {
    WorkshopState ws2;
    ws2.transforms.upsert("c1", at(-0.5, 0, 0));  // d1 un-seeded
    ws2.routes.upsert("e1", route);
    SceneInputs in2 = in;
    in2.workshop = &ws2;
    const DisplayList list = buildSceneList(in2);
    // c1 primitives + c1 nubs only: the tube is unresolvable (no d1 transform) and d1's
    // primitives/nubs are skipped.
    check(list.items.size() == compressorPrims + 2, "un-seeded node skipped everywhere",
          std::to_string(list.items.size()));
    for (const DrawItem& item : list.items) {
      check(item.id == "c1", "only the seeded node contributes");
    }
  }

  // ---- determinism: build twice => byte-equal serialized dump --------------------------------
  {
    const std::string a = serialize(buildSceneList(in));
    const std::string b = serialize(buildSceneList(in));
    check(!a.empty() && a == b, "buildSceneList is byte-deterministic");
  }

  // ---- tube gradient colors present iff live --------------------------------------------------
  {
    LiveBinding live;
    SegmentLive seg;
    seg.loopId = "c1";
    seg.segment = SegmentRole::Discharge;
    seg.tStart = 280;
    seg.tEnd = 285;
    seg.tPoint = 282.5;
    seg.pressure = 12e5;
    seg.massFlow = 0.02;
    live.segments.upsert("e1", seg);
    live.ranges.upsert("c1", LoopTempRange{250, 350});
    SceneInputs inLive = in;
    inLive.live = &live;
    const DisplayList list = buildSceneList(inLive);
    const DrawItem* tube = nullptr;
    for (const DrawItem& item : list.items) {
      if (item.kind == DrawItem::Kind::Tube) tube = &item;
    }
    check(tube != nullptr, "tube present with live binding");
    if (tube != nullptr) {
      check(tube->mesh.colors.size() == tube->mesh.positions.size(),
            "gradient colors cover every vertex");
      const RGB first = tempToRGB(280, 250, 350);
      const RGB last = tempToRGB(285, 250, 350);
      check(tube->mesh.colors.size() >= 3 &&
                tube->mesh.colors[0] == static_cast<float>(first[0]) &&
                tube->mesh.colors[1] == static_cast<float>(first[1]) &&
                tube->mesh.colors[2] == static_cast<float>(first[2]),
            "first ring painted tempToRGB(tStart)");
      const std::size_t n = tube->mesh.colors.size();
      check(n >= 3 && tube->mesh.colors[n - 3] == static_cast<float>(last[0]) &&
                tube->mesh.colors[n - 2] == static_cast<float>(last[1]) &&
                tube->mesh.colors[n - 1] == static_cast<float>(last[2]),
            "last ring painted tempToRGB(tEnd)");
      // Material-swap mirror (gate adjudication): a live tube renders the PURE gradient —
      // white instance rgba, vertexColor × white (web swaps copper out for the temp paint).
      check(tube->rgba[0] == 1.0 && tube->rgba[1] == 1.0 && tube->rgba[2] == 1.0 &&
                tube->rgba[3] == 1.0,
            "live tube instance rgba is white (pure gradient, web material swap)");
    }
    // Stale: every gradient texel mixes 0.5 toward gray (0.35, 0.35, 0.4).
    SceneInputs inStale = inLive;
    inStale.stale = true;
    const DisplayList staleList = buildSceneList(inStale);
    const DrawItem* staleTube = nullptr;
    for (const DrawItem& item : staleList.items) {
      if (item.kind == DrawItem::Kind::Tube) staleTube = &item;
    }
    if (staleTube != nullptr && staleTube->mesh.colors.size() >= 3) {
      const RGB first = tempToRGB(280, 250, 350);
      const double mixed = first[0] + (0.35 - first[0]) * 0.5;
      check(staleTube->mesh.colors[0] == static_cast<float>(mixed),
            "stale mixes the gradient toward gray");
    }
  }

  // ---- collided tube overrides to the danger paint --------------------------------------------
  {
    WorkshopState wsC = ws;
    wsC.collisions.push_back({"e1", TubeCollision::Kind::Tube, "e9"});
    SceneInputs inC = in;
    inC.workshop = &wsC;
    const DisplayList list = buildSceneList(inC);
    for (const DrawItem& item : list.items) {
      if (item.kind == DrawItem::Kind::Tube) {
        check(rgbaIs(item.rgba, 0xff5c5c), "collided tube painted --danger #ff5c5c");
      }
    }
    // danger > gradient (web material-swap order): a collided LIVE tube shows pure danger —
    // no gradient colors emitted (gate adjudication).
    LiveBinding liveC;
    SegmentLive segC;
    segC.loopId = "c1";
    segC.segment = SegmentRole::Discharge;
    segC.tStart = 280;
    segC.tEnd = 285;
    liveC.segments.upsert("e1", segC);
    liveC.ranges.upsert("c1", LoopTempRange{250, 350});
    SceneInputs inCL = inC;
    inCL.live = &liveC;
    const DisplayList listCL = buildSceneList(inCL);
    for (const DrawItem& item : listCL.items) {
      if (item.kind == DrawItem::Kind::Tube) {
        check(item.mesh.colors.empty(), "collided live tube emits no gradient colors");
        check(rgbaIs(item.rgba, 0xff5c5c), "collided live tube stays pure danger");
      }
    }
  }

  // ---- selection brighten (recorded native deviation) + part tints + stale mix ----------------
  {
    SceneInputs inSel = in;
    inSel.selectedNodeId = "c1";
    const DisplayList list = buildSceneList(inSel);
    // Compressor foot (sub 0) is Base --border 0x24344a; brightened 0.25 toward white.
    const std::array<double, 4> expect = brightened(0x24344a);
    check(list.items[0].kind == DrawItem::Kind::PartPrimitive && list.items[0].sub == 0 &&
              list.items[0].rgba == expect,
          "selected part primitives brighten 0.25 toward white");
    // The unselected condenser keeps its table color (core sub 0 = --panel-2 0x182230).
    check(list.items[compressorPrims].id == "d1" &&
              rgbaIs(list.items[compressorPrims].rgba, 0x182230),
          "unselected part keeps the authored color");

    // Tint: compressor body (sub 1) is a Tint-source primitive; a resolved tint paints it
    // through tempToRGB; stale mixes 0.5 toward gray; the Base foot never tints.
    OrderedRecord<PartTintInfo> tints;
    tints.upsert("c1", PartTintInfo{300.0, LoopTempRange{250, 350}});
    SceneInputs inTint = in;
    inTint.partTints = &tints;
    const DisplayList tinted = buildSceneList(inTint);
    const RGB rgb = tempToRGB(300, 250, 350);
    check(tinted.items[1].sub == 1 && tinted.items[1].rgba[0] == rgb[0] &&
              tinted.items[1].rgba[1] == rgb[1] && tinted.items[1].rgba[2] == rgb[2],
          "tint-source primitive painted tempToRGB(tintK, range)");
    check(rgbaIs(tinted.items[0].rgba, 0x24344a), "base-source primitive ignores the tint");

    SceneInputs inTintStale = inTint;
    inTintStale.stale = true;
    const DisplayList staleTint = buildSceneList(inTintStale);
    check(staleTint.items[1].rgba[0] == rgb[0] + (0.35 - rgb[0]) * 0.5 &&
              staleTint.items[1].rgba[1] == rgb[1] + (0.35 - rgb[1]) * 0.5 &&
              staleTint.items[1].rgba[2] == rgb[2] + (0.4 - rgb[2]) * 0.5,
          "stale tint mixes 0.5 toward gray (0.35, 0.35, 0.4)");
  }

  // ---- selected tube: brighten + waypoint handles in index order ------------------------------
  {
    WorkshopState wsSel = ws;
    TubeRoute manual = route;
    manual.autoRouted = false;
    manual.waypoints.push_back({-0.1, 0.3, 0.0});
    manual.waypoints.push_back({0.1, 0.3, 0.0});
    wsSel.routes.upsert("e1", manual);
    wsSel.selected = WorkshopSelection{WorkshopSelection::Kind::Waypoint, "e1", 1};
    SceneInputs inSel = in;
    inSel.workshop = &wsSel;
    const DisplayList list = buildSceneList(inSel);
    // Find the tube, then expect exactly the two handle items right behind it.
    std::size_t ti = list.items.size();
    for (std::size_t i = 0; i < list.items.size(); i++) {
      if (list.items[i].kind == DrawItem::Kind::Tube) ti = i;
    }
    check(ti + 2 < list.items.size(), "tube found with room for handles");
    if (ti + 2 < list.items.size()) {
      check(list.items[ti].rgba == brightened(0xb08d57), "selected tube brightens");
      const DrawItem& h0 = list.items[ti + 1];
      const DrawItem& h1 = list.items[ti + 2];
      check(h0.kind == DrawItem::Kind::WaypointHandle && h0.id == "e1" && h0.sub == 0 &&
                rgbaIs(h0.rgba, 0xf2b134),
            "idle waypoint handle #f2b134 at index order");
      check(h1.kind == DrawItem::Kind::WaypointHandle && h1.id == "e1" && h1.sub == 1 &&
                rgbaIs(h1.rgba, 0x53d7f0),
            "active waypoint handle #53d7f0");
      check(h0.transform.elements[12] == -0.1 && h0.transform.elements[13] == 0.3,
            "handle transform is the waypoint translation");
      check(!h0.mesh.positions.empty(), "handle sphere tessellated");
    }
  }

  // ---- violation overlay arcs: after the base sweep, danger paint -----------------------------
  {
    WorkshopState wsV = ws;
    TubeRoute tight = route;
    tight.autoRouted = false;
    // Two waypoints 7 mm apart force the fillet clamp (min bend radius 33 mm) — a not-ok
    // bend with a positive clamped radius emits an overlay arc.
    tight.waypoints.push_back({0.0, 0.3, 0.0});
    tight.waypoints.push_back({0.005, 0.3, 0.005});
    wsV.routes.upsert("e1", tight);
    SceneInputs inV = in;
    inV.workshop = &wsV;
    const DisplayList list = buildSceneList(inV);
    bool sawTube = false;
    std::size_t arcCount = 0;
    int lastArcSub = -1;
    bool arcsAfterTube = true;
    for (const DrawItem& item : list.items) {
      if (item.kind == DrawItem::Kind::Tube) sawTube = true;
      if (item.kind == DrawItem::Kind::ViolationArc) {
        if (!sawTube) arcsAfterTube = false;
        check(item.id == "e1" && rgbaIs(item.rgba, 0xff5c5c) && !item.mesh.positions.empty(),
              "violation arc: edge id, danger paint, swept geometry");
        check(item.sub == lastArcSub + 1, "violation arcs in emission order");
        lastArcSub = item.sub;
        arcCount++;
      }
    }
    check(sawTube && arcCount >= 1 && arcsAfterTube,
          "clamped bends emit overlay arcs after the base sweep",
          std::to_string(arcCount));
  }

  return exitCode();
}
