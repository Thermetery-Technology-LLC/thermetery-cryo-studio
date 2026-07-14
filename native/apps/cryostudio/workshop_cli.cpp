// ============================================================================================
// workshop_cli.cpp — headless workshop CLI modes (N8 Wave-3 [F] gate infra; contract in
// workshop_cli.hpp). Four families:
//   autoRouteAll     — the settle pass every mode (and --auto-route --run-cycle) shares:
//                      syncToGraph → syncRoutesToEngine → synchronous writeback flush.
//   --dump-workshop  — scene-JSON byte-golden artifact on the --dump-graph-layout model
//                      (ordered_json, dump(2)+"\n", binary write, --check-workshop gate).
//                      Meshes are pinned by FNV-1a-64 hashes over their f32/u32 buffer bytes
//                      (full buffers would be MB-scale; the hash pins tessellation bytes
//                      exactly). No solve runs in dump mode ⇒ live/partTints null ⇒ base
//                      colors — the dump pins geometry/order/route determinism, not paint.
//   --ws-image       — surfaceless GPU render → BMP (double-run tripwire artifact only,
//                      never committed; exit 125 when no Vulkan device — gpu:: skip model).
//   --ws-e2e-dump    — the pinned SELF-VERIFYING gesture script through the REAL interaction
//                      machine (move part → insert waypoint → drag it → gauge change →
//                      delete tube → reconnect), then serializeDesign → the committed
//                      fixture validation/designs/native-workshop-edited.design.json. Every
//                      step asserts its expected state change and fails LOUDLY — the script
//                      is a determinism gate, so a silent partial run must never dump.
// ============================================================================================
#include "workshop_cli.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "json_adapters.hpp"  // cryo_core: to_json(SystemSpec) (ADL; canonical JSON)

#include "cryo/app/app_state.hpp"
#include "cryo/app/compile.hpp"
#include "cryo/app/tubes/portPose.hpp"
#include "cryo/app/tubes/resolveRoute.hpp"
#include "cryo/app/tubes/routeSync.hpp"
#include "cryo/app/tubes/writeback.hpp"
#include "cryo/app/vec_math.hpp"
#include "cryo/app/workshop/camera.hpp"
#include "cryo/app/workshop/interaction.hpp"
#include "cryo/app/workshop/parts.hpp"
#include "cryo/app/workshop/scene.hpp"
#include "cryo/app/workshop_state.hpp"
#include "workshop_renderer.hpp"

namespace cryostudio::workshop {

namespace {

using cryo::app::AppState;
using cryo::app::Mat4;
using cryo::app::Vec3;
using ojson = nlohmann::ordered_json;
namespace ws = cryo::app::workshop;
namespace tubes = cryo::app::tubes;

// Dump viewport (the --dump-graph-layout 1280×720 convention).
constexpr int kDumpW = 1280;
constexpr int kDumpH = 720;

// --------------------------------------------------------------------------------------------
// FNV-1a 64 over raw bytes → 16 lowercase hex digits (the mesh-buffer pin).
// --------------------------------------------------------------------------------------------

std::string fnv1a64Hex(const void* data, std::size_t bytes) {
  const auto* p = static_cast<const unsigned char*>(data);
  uint64_t h = 14695981039346656037ULL;
  for (std::size_t i = 0; i < bytes; i++) {
    h ^= static_cast<uint64_t>(p[i]);
    h *= 1099511628211ULL;
  }
  char buf[17];
  std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
  return std::string(buf);
}

/// Rounds to the nearest 1e-5 (scene coordinates/normals are O(1) — meters or unit vectors),
/// computed in double then narrowed, so the quantization step itself doesn't reintroduce
/// float-rounding noise ahead of the round().
float quantize1e5(float v) {
  return static_cast<float>(std::round(static_cast<double>(v) * 1e5) / 1e5);
}

/// FNV-1a-64 over a QUANTIZED copy of a float buffer, not the raw bytes. Trig-tessellated mesh
/// vertices (procedural primitives, tube/arc curves — see primitives.cpp's std::sin/std::cos)
/// are computed via platform libm, which can legitimately differ from the compiler used to
/// generate the committed golden by a few float32 ULPs (~1.2e-7 relative) — this codebase's own
/// "libm-ulp doctrine" (see routeNear below) already accepts that class of divergence elsewhere
/// with a numeric tolerance; a raw byte hash can't express a tolerance, so quantize-then-hash is
/// the hash-domain equivalent. 1e-5 is ~2 orders of magnitude looser than the expected ULP noise
/// and ~2-3 orders tighter than any geometry change that would matter (wrong radius/scale/topology
/// differs by centimeters, not hundredths of a millimeter), so it stays a real regression tripwire.
std::string fnv1a64HexQuantized(const float* data, std::size_t count) {
  std::vector<float> q(count);
  for (std::size_t i = 0; i < count; i++) q[i] = quantize1e5(data[i]);
  return fnv1a64Hex(q.data(), q.size() * sizeof(float));
}

// --------------------------------------------------------------------------------------------
// Settle helpers
// --------------------------------------------------------------------------------------------

/// One full settle pass over an AppState: seed/prune the workshop store against the graph,
/// regenerate auto-routes, and flush the derived LineSpecs into edge.line synchronously.
void settleWorkshop(AppState& app) {
  cryo::app::syncToGraph(app.workshop, app.nodes, app.edges);
  std::unique_ptr<tubes::RouteWriteback> wb = tubes::createRouteWriteback(
      [&app](const std::string& id, const std::optional<cryo::LineSpec>& line) {
        app.setEdgeLine(id, line);
      });
  tubes::RouteSyncArgs args;
  args.edges = &app.edges;
  args.routes = &app.workshop.routes;
  args.nodes = &app.nodes;
  args.transforms = &app.workshop.transforms;
  args.setRoute = [&app](const std::string& id, const cryo::app::TubeRoute& r) {
    cryo::app::setRoute(app.workshop, id, r);
  };
  args.writeback = wb.get();
  args.nowMs = 0;
  args.setCollisions = [&app](std::vector<cryo::app::TubeCollision> next) {
    cryo::app::setCollisions(app.workshop, std::move(next));
  };
  tubes::syncRoutesToEngine(args);
  wb->flushAll();
}

// --------------------------------------------------------------------------------------------
// --dump-workshop
// --------------------------------------------------------------------------------------------

ojson vec3ToJson(const Vec3& v) { return ojson::array({v.x, v.y, v.z}); }

ojson dumpScene(AppState& app, const std::string& presetName, const ws::WorkshopCamera& cam) {
  ws::SceneInputs in;
  in.nodes = &app.nodes;
  in.edges = &app.edges;
  in.workshop = &app.workshop;
  in.selectedNodeId = app.selectedNodeId.value_or("");
  in.stale = false;
  const ws::DisplayList list = ws::buildSceneList(in);

  ojson doc;
  ojson camDoc;
  camDoc["preset"] = presetName;
  camDoc["position"] = vec3ToJson(cam.position);
  camDoc["target"] = vec3ToJson(cam.target);
  camDoc["fov"] = ws::kCameraFovDeg;
  camDoc["near"] = ws::kCameraNear;
  camDoc["far"] = ws::kCameraFar;
  doc["camera"] = std::move(camDoc);
  doc["viewport"] = ojson{{"w", kDumpW}, {"h", kDumpH}};

  ojson items = ojson::array();
  for (const ws::DrawItem& item : list.items) {
    ojson it;
    switch (item.kind) {
      case ws::DrawItem::Kind::PartPrimitive: it["kind"] = "partPrimitive"; break;
      case ws::DrawItem::Kind::Tube: it["kind"] = "tube"; break;
      case ws::DrawItem::Kind::ViolationArc: it["kind"] = "violationArc"; break;
      case ws::DrawItem::Kind::WaypointHandle: it["kind"] = "waypointHandle"; break;
      case ws::DrawItem::Kind::PortNub: it["kind"] = "portNub"; break;
    }
    it["id"] = item.id;
    it["sub"] = item.sub;
    ojson transform = ojson::array();
    for (double e : item.transform.elements) transform.push_back(e);
    it["transform"] = std::move(transform);
    it["rgba"] = ojson::array({item.rgba[0], item.rgba[1], item.rgba[2], item.rgba[3]});
    ojson mesh;
    mesh["vertexCount"] = item.mesh.positions.size() / 3;
    mesh["indexCount"] = item.mesh.indices.size();
    // positions/normals/colors: quantized hash (see fnv1a64HexQuantized) — these come from
    // trig-tessellated geometry and are expected to carry a few ULPs of legitimate cross-compiler
    // libm noise. indices are pure integer topology (no FP involved) and stay exact-hashed: any
    // divergence there is a real structural difference, never noise.
    mesh["positionsHash"] =
        fnv1a64HexQuantized(item.mesh.positions.data(), item.mesh.positions.size());
    mesh["normalsHash"] = fnv1a64HexQuantized(item.mesh.normals.data(), item.mesh.normals.size());
    mesh["indicesHash"] =
        fnv1a64Hex(item.mesh.indices.data(), item.mesh.indices.size() * sizeof(uint32_t));
    if (!item.mesh.colors.empty()) {
      mesh["colorsHash"] = fnv1a64HexQuantized(item.mesh.colors.data(), item.mesh.colors.size());
    }
    it["mesh"] = std::move(mesh);
    items.push_back(std::move(it));
  }
  doc["items"] = std::move(items);

  // The workshop section EXACTLY as serializeDesign emits it (reuses the graph_io emitter
  // through the real save path — the dump and the design file cannot drift).
  {
    const ojson design = ojson::parse(app.serializeDesign());
    doc["workshop"] = design.contains("workshop") ? design["workshop"] : ojson::object();
  }

  ojson collisions = ojson::array();
  for (const cryo::app::TubeCollision& c : app.workshop.collisions) {
    collisions.push_back(ojson{{"edgeId", c.edgeId},
                               {"kind", cryo::app::toString(c.kind)},
                               {"otherId", c.otherId}});
  }
  doc["collisions"] = std::move(collisions);
  return doc;
}

bool writeBinaryFile(const std::string& path, const std::string& bytes) {
  std::ofstream out(path, std::ios::binary);
  out << bytes;
  return static_cast<bool>(out);
}

// 24-bit uncompressed BMP (BGR, bottom-up, 4-byte row padding). This GPU artifact writer stays
// local because its metadata intentionally differs from legacy_plate_cli's CPU artifact writer;
// the double-run byte compare pins this format against accidental drift.
bool writeBmpLocal(const std::string& path, int w, int h,
                   const std::vector<std::array<uint8_t, 4>>& rgba) {
  if (w <= 0 || h <= 0 ||
      rgba.size() != static_cast<std::size_t>(w) * static_cast<std::size_t>(h)) {
    return false;
  }
  const int rowBytes = w * 3;
  const int pad = (4 - (rowBytes % 4)) % 4;
  const uint32_t imageSize = static_cast<uint32_t>((rowBytes + pad) * h);
  const uint32_t fileSize = 54 + imageSize;
  std::ofstream out(path, std::ios::binary);
  if (!out) return false;
  unsigned char header[54] = {};
  header[0] = 'B';
  header[1] = 'M';
  std::memcpy(header + 2, &fileSize, 4);
  const uint32_t dataOffset = 54;
  std::memcpy(header + 10, &dataOffset, 4);
  const uint32_t dibSize = 40;
  std::memcpy(header + 14, &dibSize, 4);
  std::memcpy(header + 18, &w, 4);
  std::memcpy(header + 22, &h, 4);
  const uint16_t planes = 1, bpp = 24;
  std::memcpy(header + 26, &planes, 2);
  std::memcpy(header + 28, &bpp, 2);
  std::memcpy(header + 34, &imageSize, 4);
  out.write(reinterpret_cast<const char*>(header), sizeof(header));
  const char padBytes[3] = {};
  for (int y = h - 1; y >= 0; y--) {
    for (int x = 0; x < w; x++) {
      const auto& px = rgba[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) +
                            static_cast<std::size_t>(x)];
      const char bgr[3] = {static_cast<char>(px[2]), static_cast<char>(px[1]),
                           static_cast<char>(px[0])};
      out.write(bgr, 3);
    }
    out.write(padBytes, pad);
  }
  return static_cast<bool>(out);
}

// --------------------------------------------------------------------------------------------
// --ws-e2e-dump: the pinned gesture script (self-verifying, deterministic)
// --------------------------------------------------------------------------------------------

/// Loud assertion for the gesture script: prints and returns false so the caller exits 1.
bool e2eCheck(bool ok, const char* what) {
  if (!ok) std::fprintf(stderr, "ws-e2e: FAILED — %s\n", what);
  return ok;
}

/// Project a world point to pointer NDC (x right, y UP — the pick/interaction convention).
std::array<double, 2> toNdc(const ws::WorkshopCamera& cam, double aspect, const Vec3& world) {
  Mat4 pv;
  pv.multiplyMatrices(ws::projectionMatrix(cam, aspect), ws::viewMatrix(cam));
  const Vec3 ndc = cryo::app::applyMatrix4(world, pv);
  return {ndc.x, ndc.y};
}

struct E2eDriver {
  AppState& app;
  ws::InteractionState& istate;
  ws::WorkshopCamera& cam;  ///< the LIVE camera (the script orbits it mid-gesture)
  ws::InteractionContext ctx;
  double aspect{static_cast<double>(kDumpW) / kDumpH};
  double nowMs{0};

  std::array<double, 2> ndc(const Vec3& world) const { return toNdc(cam, aspect, world); }

  void pointer(ws::PointerEvent::Type type, const std::array<double, 2>& ndc) {
    ws::PointerEvent ev;
    ev.type = type;
    ev.ndcX = ndc[0];
    ev.ndcY = ndc[1];
    ctx.nowMs = nowMs;
    ws::handlePointer(istate, ctx, ev);
    nowMs += 16;  // deterministic frame cadence
  }
  void key(ws::KeyEvent::Key k) {
    ws::KeyEvent ev;
    ev.key = k;
    ctx.nowMs = nowMs;
    ws::handleKey(istate, ctx, ev);
    nowMs += 16;
  }
  void click(const std::array<double, 2>& ndc) {
    pointer(ws::PointerEvent::Type::Down, ndc);
    pointer(ws::PointerEvent::Type::Up, ndc);
  }
  void drag(const std::array<double, 2>& from, const std::array<double, 2>& to) {
    pointer(ws::PointerEvent::Type::Down, from);
    // Two moves: one past the click threshold, one to the target (web pointermove stream).
    pointer(ws::PointerEvent::Type::Move,
            {(from[0] + to[0]) / 2, (from[1] + to[1]) / 2});
    pointer(ws::PointerEvent::Type::Move, to);
    pointer(ws::PointerEvent::Type::Up, to);
  }
};

int runE2e(AppState& app, const std::string& outPath) {
  // The script drives demo1's bench: nodes/edges in store order. All coordinates are
  // COMPUTED from state (never hardcoded pixels), so the script is layout-independent and
  // deterministic; nowMs advances on a fixed 16 ms cadence.
  settleWorkshop(app);
  if (!e2eCheck(app.nodes.size() >= 4 && app.edges.size() >= 4, "demo graph loaded")) return 1;

  ws::WorkshopCamera cam;  // default preset pose; the script orbits it mid-gesture
  ws::InteractionState istate;
  std::unique_ptr<tubes::RouteWriteback> wb = tubes::createRouteWriteback(
      [&app](const std::string& id, const std::optional<cryo::LineSpec>& line) {
        app.setEdgeLine(id, line);
      });
  E2eDriver d{app, istate, cam, {}, static_cast<double>(kDumpW) / kDumpH, 0};
  d.ctx.app = &app;
  d.ctx.workshop = &app.workshop;
  d.ctx.camera = &cam;
  d.ctx.writeback = wb.get();
  d.ctx.aspect = d.aspect;

  // --- step 1: select + move a part (the first node) ------------------------------------------
  const std::string partId = app.nodes[0].id;
  const cryo::app::PartKind partKind = cryo::app::kindOf(app.nodes[0].data);
  {
    const cryo::app::PartTransform* seeded = app.workshop.transforms.find(partId);
    if (!e2eCheck(seeded != nullptr, "part seeded")) return 1;
    // Copy BY VALUE: setTransform upserts in place, so a pointer would alias the post-drag
    // entry and the moved-check would compare an object against itself.
    const cryo::app::PartTransform before = *seeded;
    const ws::PartFootprint& fp = ws::partFootprint(partKind);
    const Vec3 bodyPoint(before.position[0], before.position[1] + fp.height / 2,
                         before.position[2]);
    d.click(d.ndc(bodyPoint));  // select (pointer-down select)
    if (!e2eCheck(app.selectedNodeId.has_value() && *app.selectedNodeId == partId,
                  "step1: part selected")) {
      return 1;
    }
    // Drag the selected part's body to a deterministic free bench spot.
    const Vec3 target(0.9, 0.0, 0.9);
    d.drag(d.ndc(bodyPoint), d.ndc(target));
    const cryo::app::PartTransform* t1 = app.workshop.transforms.find(partId);
    if (!e2eCheck(t1 != nullptr && (t1->position[0] != before.position[0] ||
                                    t1->position[2] != before.position[2]),
                  "step1: part transform committed")) {
      return 1;
    }
    settleWorkshop(app);  // the view's routeSync effect after a commit
  }

  // --- step 2: double-click a tube → waypoint inserted + selected -----------------------------
  const std::string tubeAId = app.edges[0].id;
  {
    const cryo::app::TubeRoute* route = app.workshop.routes.find(tubeAId);
    if (!e2eCheck(route != nullptr, "tube A routed")) return 1;
    const auto resolved =
        tubes::resolveRoute(app.edges[0], *route, app.nodes, app.workshop.transforms);
    if (!e2eCheck(resolved.has_value(), "tube A resolvable")) return 1;
    const std::vector<Vec3> pts = resolved->geometry.curve.getPointsPath(32);
    const Vec3 mid = pts[pts.size() / 2];
    const std::size_t before = route->waypoints.size();
    d.pointer(ws::PointerEvent::Type::DoubleClick, d.ndc(mid));
    const cryo::app::TubeRoute* after = app.workshop.routes.find(tubeAId);
    if (!e2eCheck(after != nullptr && after->waypoints.size() == before + 1 &&
                      !after->autoRouted,
                  "step2: waypoint inserted, route frozen manual")) {
      return 1;
    }
    if (!e2eCheck(app.workshop.selected.has_value() &&
                      app.workshop.selected->kind ==
                          cryo::app::WorkshopSelection::Kind::Waypoint,
                  "step2: waypoint selected")) {
      return 1;
    }
  }

  // --- step 3: drag the selected waypoint ------------------------------------------------------
  {
    const int wpIndex = app.workshop.selected->waypointIndex.value_or(-1);
    const cryo::app::TubeRoute* route = app.workshop.routes.find(tubeAId);
    if (!e2eCheck(route != nullptr && wpIndex >= 0 &&
                      wpIndex < static_cast<int>(route->waypoints.size()),
                  "step3: waypoint index valid")) {
      return 1;
    }
    const auto wp = route->waypoints[static_cast<std::size_t>(wpIndex)];
    const Vec3 wpPos(wp[0], wp[1], wp[2]);
    const Vec3 target(wp[0] + 0.08, wp[1], wp[2] + 0.05);
    d.drag(d.ndc(wpPos), d.ndc(target));
    const cryo::app::TubeRoute* after = app.workshop.routes.find(tubeAId);
    if (!e2eCheck(after != nullptr &&
                      wpIndex < static_cast<int>(after->waypoints.size()),
                  "step3: route present after drag")) {
      return 1;
    }
    const auto moved = after->waypoints[static_cast<std::size_t>(wpIndex)];
    if (!e2eCheck(moved[0] != wp[0] || moved[2] != wp[2], "step3: waypoint drag committed")) {
      return 1;
    }
  }

  // --- step 4: gauge change on tube A (the TubeInspector onGauge path) ------------------------
  {
    const cryo::app::TubeRoute* route = app.workshop.routes.find(tubeAId);
    cryo::app::TubeRoute next = *route;
    next.gaugeId = "1/2";
    cryo::app::setRoute(app.workshop, tubeAId, next);
    const auto resolved = tubes::resolveRoute(*app.edges.data(), next, app.nodes,
                                              app.workshop.transforms);
    if (!e2eCheck(resolved.has_value(), "step4: gauge re-resolve")) return 1;
    wb->schedule(tubeAId, resolved->geometry, resolved->gauge, d.nowMs);
  }

  // --- step 5: select + delete tube B, then reconnect its ports -------------------------------
  const std::string tubeBId = app.edges[1].id;
  const std::string srcId = app.edges[1].source;
  const std::string srcHandle = app.edges[1].sourceHandle.value_or("out");
  const std::string tgtId = app.edges[1].target;
  const std::string tgtHandle = app.edges[1].targetHandle.value_or("in");
  {
    const cryo::app::TubeRoute* route = app.workshop.routes.find(tubeBId);
    const auto resolved =
        tubes::resolveRoute(app.edges[1], *route, app.nodes, app.workshop.transforms);
    if (!e2eCheck(resolved.has_value(), "step5: tube B resolvable")) return 1;
    const std::vector<Vec3> pts = resolved->geometry.curve.getPointsPath(32);
    d.click(d.ndc(pts[pts.size() / 2]));
    if (!e2eCheck(app.workshop.selected.has_value() &&
                      app.workshop.selected->kind == cryo::app::WorkshopSelection::Kind::Tube &&
                      app.workshop.selected->id == tubeBId,
                  "step5: tube B selected")) {
      return 1;
    }
    const std::size_t edgesBefore = app.edges.size();
    d.key(ws::KeyEvent::Key::Delete);
    if (!e2eCheck(app.edges.size() == edgesBefore - 1, "step5: tube B deleted")) return 1;
    settleWorkshop(app);  // prune the orphan route (the view's graph subscription)

    // Reconnect: click the source OUT nub, then the target IN nub (connect gesture).
    const cryo::app::PartNode* src = nullptr;
    const cryo::app::PartNode* tgt = nullptr;
    for (const auto& n : app.nodes) {
      if (n.id == srcId) src = &n;
      if (n.id == tgtId) tgt = &n;
    }
    if (!e2eCheck(src != nullptr && tgt != nullptr, "step5: endpoints present")) return 1;
    const auto srcPose = tubes::portWorldPose(cryo::app::kindOf(src->data), srcHandle,
                                              *app.workshop.transforms.find(srcId));
    const auto tgtPose = tubes::portWorldPose(cryo::app::kindOf(tgt->data), tgtHandle,
                                              *app.workshop.transforms.find(tgtId));
    if (!e2eCheck(srcPose.has_value() && tgtPose.has_value(), "step5: port poses")) return 1;
    d.click(d.ndc(srcPose->position));
    if (!e2eCheck(istate.pending.has_value() && istate.pending->nodeId == srcId,
                  "step5: output port latched")) {
      return 1;
    }
    // The IN nub sits on the part face AWAY from the default camera (its own body occludes
    // it — the pick honestly hits the part first). Orbit half a turn, exactly like a real
    // user, then click it; the latch survives camera motion (web parity: pending is
    // selection state, not pointer state). Also exercises applyOrbit in the e2e.
    {
      ws::OrbitDelta half;
      half.azimuth = 3.141592653589793238462643383279502884;
      ws::applyOrbit(cam, half);
    }
    d.click(d.ndc(tgtPose->position));
    if (!e2eCheck(app.edges.size() == edgesBefore, "step5: reconnected")) return 1;
    settleWorkshop(app);  // seed + auto-route the fresh edge
  }

  // --- final settle + save ---------------------------------------------------------------------
  wb->flushAll();
  settleWorkshop(app);
  const std::string design = app.serializeDesign();
  if (!writeBinaryFile(outPath, design)) {
    std::fprintf(stderr, "ws-e2e: write failed: %s\n", outPath.c_str());
    return 1;
  }
  std::printf("ws-e2e: wrote %s (%zu bytes, %zu nodes, %zu edges)\n", outPath.c_str(),
              design.size(), app.nodes.size(), app.edges.size());
  return 0;
}

}  // namespace

// --------------------------------------------------------------------------------------------
// Public entry points
// --------------------------------------------------------------------------------------------

int autoRouteAll(cryo::app::AppState& app) {
  settleWorkshop(app);
  return 0;
}

namespace {

/// Tolerance compare for --check-route-spec: rel 1e-12 with abs floor 1e-15 (libm-ulp
/// scale — the route math is identical IEEE arithmetic both sides except libm calls).
bool routeNear(double a, double b) {
  const double tol = std::max(1e-15, 1e-12 * std::abs(b));
  return std::abs(a - b) <= tol;
}

/// Gate one LineSpec (compiled, as json via the adapters) against the case's line json.
bool gateLine(const nlohmann::json& got, const nlohmann::json& want, const std::string& where,
              int& failures) {
  auto fail = [&](const std::string& what) {
    std::fprintf(stderr, "check-route-spec: %s: %s (got %s want %s)\n", where.c_str(),
                 what.c_str(), got.dump().c_str(), want.dump().c_str());
    failures++;
    return false;
  };
  for (const char* key : {"length", "innerDiameter", "totalBendAngle"}) {
    if (got.contains(key) != want.contains(key)) return fail(std::string(key) + " presence");
    if (got.contains(key) &&
        !routeNear(got[key].get<double>(), want[key].get<double>())) {
      return fail(std::string(key) + " tolerance");
    }
  }
  if (got.value("bendCount", 0.0) != want.value("bendCount", 0.0)) return fail("bendCount");
  if (got.contains("heatGain") || want.contains("heatGain")) return fail("heatGain present");
  const bool gs = got.contains("segments"), ws_ = want.contains("segments");
  if (gs != ws_) return fail("segments presence");
  if (gs) {
    const auto& a = got["segments"];
    const auto& b = want["segments"];
    if (a.size() != b.size()) return fail("segment count");
    for (std::size_t i = 0; i < a.size(); i++) {
      for (const char* key : {"length", "innerDiameter", "totalBendAngle"}) {
        if (a[i].contains(key) != b[i].contains(key) ||
            (a[i].contains(key) &&
             !routeNear(a[i][key].get<double>(), b[i][key].get<double>()))) {
          return fail("segment " + std::to_string(i) + " " + key);
        }
      }
      if (a[i].value("bendCount", 0.0) != b[i].value("bendCount", 0.0)) {
        return fail("segment " + std::to_string(i) + " bendCount");
      }
    }
  }
  return true;
}

/// Diagnostic ONLY — never changes the --check-workshop MATCH/MISMATCH verdict (that stays a
/// strict byte-exact compare, deliberately, since mesh buffers are pinned by FNV-1a-64 hash and
/// a hash has no notion of "near"; loosening the verdict itself could mask a real regression).
/// Depth-first structural walk, first divergence wins, so a MISMATCH is actionable instead of a
/// bare verdict — e.g. distinguishing a `mesh.positionsHash` divergence (tessellation-value
/// noise, incl. possible cross-compiler libm ULP drift in trig-based tube/primitive curves —
/// see routeNear above) from a plain `transform`/`rgba` value drift (which WOULD be visible as
/// literal numbers here, not hashed).
bool describeFirstJsonDiff(const ojson& got, const ojson& want, const std::string& path,
                           std::string& out) {
  // nlohmann's value_t distinguishes number_integer/number_unsigned/number_float even though
  // they're all semantically "number" (e.g. a literal 1280 parses as number_unsigned, while the
  // same value assigned from a C++ int lands as number_integer) — compare numerically first so
  // that doesn't read as a spurious type mismatch ahead of the real diff.
  if (got.is_number() && want.is_number()) {
    if (got.get<double>() != want.get<double>()) {
      out = path + ": got " + got.dump() + " want " + want.dump();
      return true;
    }
    return false;
  }
  if (got.type() != want.type()) {
    out = path + ": type differs (got " + std::string(got.type_name()) + ", want " +
          std::string(want.type_name()) + ")";
    return true;
  }
  if (got.is_object()) {
    for (auto it = want.begin(); it != want.end(); ++it) {
      if (!got.contains(it.key())) {
        out = path + "." + it.key() + ": missing in dump";
        return true;
      }
    }
    for (auto it = got.begin(); it != got.end(); ++it) {
      if (!want.contains(it.key())) {
        out = path + "." + it.key() + ": unexpected in dump (not in golden)";
        return true;
      }
      if (describeFirstJsonDiff(it.value(), want.at(it.key()), path + "." + it.key(), out)) {
        return true;
      }
    }
    return false;
  }
  if (got.is_array()) {
    if (got.size() != want.size()) {
      out = path + ": array size differs (got " + std::to_string(got.size()) + ", want " +
            std::to_string(want.size()) + ")";
      return true;
    }
    for (std::size_t i = 0; i < got.size(); i++) {
      if (describeFirstJsonDiff(got[i], want[i], path + "[" + std::to_string(i) + "]", out)) {
        return true;
      }
    }
    return false;
  }
  if (got != want) {
    out = path + ": got " + got.dump() + " want " + want.dump();
    return true;
  }
  return false;
}

}  // namespace

int checkRouteSpec(cryo::app::AppState& app, const std::string& casePath) {
  nlohmann::json caseDoc;
  try {
    std::ifstream cf(casePath, std::ios::binary);
    if (!cf) {
      std::fprintf(stderr, "check-route-spec: cannot open '%s'\n", casePath.c_str());
      return 1;
    }
    cf >> caseDoc;
  } catch (const std::exception& e) {
    std::fprintf(stderr, "check-route-spec: parse error: %s\n", e.what());
    return 1;
  }
  const cryo::app::CompileOutput compiled = cryo::app::compileGraph(app.nodes, app.edges);
  if (!compiled.spec.has_value()) {
    std::fprintf(stderr, "check-route-spec: graph does not compile (%zu errors)\n",
                 compiled.errors.size());
    return 1;
  }
  const nlohmann::json got = *compiled.spec;  // ADL to_json(SystemSpec)
  const nlohmann::json& want = caseDoc.at("input");
  const auto& gotLoops = got.at("loops");
  const auto& wantLoops = want.at("loops");
  if (gotLoops.size() != wantLoops.size()) {
    std::fprintf(stderr, "check-route-spec: loop count %zu != %zu\n", gotLoops.size(),
                 wantLoops.size());
    return 1;
  }
  int failures = 0;
  int gated = 0;
  for (std::size_t li = 0; li < gotLoops.size(); li++) {
    const bool gl = gotLoops[li].contains("lines"), wl = wantLoops[li].contains("lines");
    if (gl != wl) {
      std::fprintf(stderr, "check-route-spec: loop %zu lines presence mismatch\n", li);
      failures++;
      continue;
    }
    if (!gl) continue;
    for (const char* role : {"suction", "discharge", "liquid", "twoPhase"}) {
      const bool gr = gotLoops[li]["lines"].contains(role);
      const bool wr = wantLoops[li]["lines"].contains(role);
      if (gr != wr) {
        std::fprintf(stderr, "check-route-spec: loop %zu %s presence mismatch\n", li, role);
        failures++;
        continue;
      }
      if (!gr) continue;
      gated++;
      gateLine(gotLoops[li]["lines"][role], wantLoops[li]["lines"][role],
               "loop " + std::to_string(li) + " " + role, failures);
    }
  }
  std::printf("check-route-spec: %d line(s) gated, %d failure(s) = %s\n", gated, failures,
              failures == 0 ? "PASS" : "FAIL");
  return failures == 0 ? 0 : 1;
}

int runWorkshopCli(cryo::app::AppState& app, const WorkshopCliOptions& opts) {
  // --ws-e2e-dump is its own mode (it mutates the design; never compose with dumps).
  if (!opts.wsE2eDump.empty()) return runE2e(app, opts.wsE2eDump);

  const ws::WorkshopCamera* cam = ws::cameraPreset(opts.wsCamera);
  if (cam == nullptr) {
    std::fprintf(stderr, "workshop: unknown --ws-camera preset '%s' (default|top)\n",
                 opts.wsCamera.c_str());
    return 1;
  }

  // Settle first: dumps pin the POST-ROUTE state (auto-routes regenerated, line specs
  // written) so the artifact is deterministic and matches what --auto-route produces.
  settleWorkshop(app);

  if (!opts.dumpWorkshop.empty()) {
    const ojson doc = dumpScene(app, opts.wsCamera, *cam);
    const std::string dumped = doc.dump(2) + "\n";
    if (!writeBinaryFile(opts.dumpWorkshop, dumped)) {
      std::fprintf(stderr, "dump-workshop: write failed: %s\n", opts.dumpWorkshop.c_str());
      return 1;
    }
    std::printf("dump-workshop: wrote %s (%zu items)\n", opts.dumpWorkshop.c_str(),
                doc["items"].size());
    if (!opts.checkWorkshop.empty()) {
      std::ifstream gf(opts.checkWorkshop, std::ios::binary);
      std::stringstream gs;
      gs << gf.rdbuf();
      if (!gf) {
        std::fprintf(stderr, "dump-workshop: golden unreadable: %s\n",
                     opts.checkWorkshop.c_str());
        return 1;
      }
      const bool match = gs.str() == dumped;
      std::printf("dump-workshop: golden gate (%s) = %s\n", opts.checkWorkshop.c_str(),
                  match ? "MATCH" : "MISMATCH");
      if (!match) {
        // Diagnostic only (see describeFirstJsonDiff) — the verdict above is unaffected.
        try {
          const ojson want = ojson::parse(gs.str());
          std::string diff;
          if (describeFirstJsonDiff(doc, want, "$", diff)) {
            std::fprintf(stderr, "dump-workshop: first diff: %s\n", diff.c_str());
          } else {
            std::fprintf(stderr,
                          "dump-workshop: parsed docs are structurally identical "
                          "(byte diff is formatting-only, e.g. trailing whitespace)\n");
          }
        } catch (const std::exception& e) {
          std::fprintf(stderr, "dump-workshop: golden parse failed for diagnostics: %s\n",
                       e.what());
        }
      }
      return match ? 0 : 1;
    }
    if (opts.wsImage.empty()) return 0;
  }

  if (!opts.wsImage.empty()) {
    // The GPU BMP is a DOUBLE-RUN byte-compare tripwire built in: two fully fresh
    // surfaceless renderers (fresh device/targets each — the gpu smoke's stronger
    // end-to-end form), pixel-compared in-process; the file is a review artifact only,
    // never committed (cross-driver variance).
    ws::SceneInputs in;
    in.nodes = &app.nodes;
    in.edges = &app.edges;
    in.workshop = &app.workshop;
    in.selectedNodeId = app.selectedNodeId.value_or("");
    const ws::DisplayList list = ws::buildSceneList(in);
    std::vector<std::array<uint8_t, 4>> runs[2];
    int w = 0, h = 0;
    for (int r = 0; r < 2; r++) {
      std::string err;
      std::unique_ptr<WorkshopRenderer> renderer = WorkshopRenderer::createSurfaceless(err);
      if (renderer == nullptr) {
        std::fprintf(stderr, "ws-image: no surfaceless renderer (%s) — SKIP\n", err.c_str());
        return 125;  // gpu:: skip model (no Vulkan device on this box)
      }
      if (!renderer->resize(kDumpW, kDumpH, err) || !renderer->render(list, *cam, err)) {
        std::fprintf(stderr, "ws-image: render failed: %s\n", err.c_str());
        return 1;
      }
      if (!renderer->readback(runs[r], w, h, err)) {
        std::fprintf(stderr, "ws-image: readback failed: %s\n", err.c_str());
        return 1;
      }
    }
    if (runs[0] != runs[1]) {
      std::fprintf(stderr, "ws-image: DOUBLE-RUN MISMATCH — nondeterministic render\n");
      return 1;
    }
    if (!writeBmpLocal(opts.wsImage, w, h, runs[0])) {
      std::fprintf(stderr, "ws-image: BMP write failed: %s\n", opts.wsImage.c_str());
      return 1;
    }
    std::printf("ws-image: wrote %s (%dx%d, %zu items; double-run identical)\n",
                opts.wsImage.c_str(), w, h, list.items.size());
    return 0;
  }

  std::fprintf(stderr, "workshop: no headless mode requested\n");
  return 1;
}

}  // namespace cryostudio::workshop
