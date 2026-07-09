// ============================================================================================
// workshop_cli.hpp — headless workshop CLI modes (N8.0 [F] contract; the Wave-3 gate-infra
// lane implements workshop_cli.cpp; the N8.0 stub errors loudly so the flags parse today).
//
// Flag surface (parsed in main.cpp Options; dispatched before window creation like the other
// headless families):
//   --dump-workshop <out.json>   Scene-JSON dump per camera preset — THE N8 byte-golden
//                                artifact, on the --dump-graph-layout model verbatim:
//                                nlohmann::ordered_json, dump(2) + "\n", binary write,
//                                exit 1 on any failure. Content contract: document {
//                                "camera": {preset, position, target, fov, near, far},
//                                "viewport": {w 1280, h 720}, then the DisplayList in scene
//                                order — per item {kind, id, sub, transform (16 doubles,
//                                column-major), rgba, mesh: {vertexCount, indexCount,
//                                positionsHash, normalsHash, indicesHash, colorsHash when
//                                colors are present}} with FNV-1a 64 hex hashes over the
//                                f32/u32 buffer bytes (full buffers would be MB-scale; the
//                                hashes pin tessellation bytes exactly) — plus "workshop":
//                                {transforms, routes} as serialized and "collisions" list.
//                                Iteration order = store/scene order; the dump runs
//                                syncToGraph + a full routeSync pass (writeback flushed
//                                synchronously) FIRST so auto-routes and line specs are
//                                settled deterministically.
//   --check-workshop <exp.json>  Byte-gate the dump against a committed golden (MATCH /
//                                MISMATCH + exit code, --check-layout model).
//   --ws-camera <preset>         Camera preset for dump/image: "default" | "top" (pinned in
//                                cryo/app/workshop/camera.hpp). Unknown ⇒ loud exit 1.
//   --ws-image <out.bmp>         Offscreen GPU render → BMP via WorkshopRenderer readback
//                                (SURFACELESS device path). Double-run byte-compare tripwire
//                                only — never committed (cross-driver variance).
//   --auto-route                 Mutate the loaded AppState: syncToGraph + syncRoutesToEngine
//                                + synchronous writeback flush (edge.line specs settled).
//                                COMPOSES with --run-cycle (the workshop_route_cycle gate:
//                                native --auto-route --run-cycle vs web expected under
//                                CYCLE_NATIVE_GATES incl. lineDrops) and with
//                                --save-roundtrip-style dumps.
//   --ws-e2e-dump <out.json>     Run the pinned HARDCODED gesture script through the REAL
//                                interaction machine (move part → insert waypoint → drag →
//                                gauge change → delete tube → reconnect), then write the
//                                design via serializeDesign → the committed fixture
//                                validation/designs/native-workshop-edited.design.json
//                                (web vitest re-opens it — the cross-side E2E).
//   --ws-demo                    WINDOWED staging (PrintWindow review): load, switch to the
//                                Workshop view, seed the bench (parity with --demo-run).
//                                Parsed here, staged in main()'s windowed section.
// ============================================================================================
#pragma once

#include <string>

namespace cryo::app {
class AppState;
}

namespace cryostudio::workshop {

struct WorkshopCliOptions {
  std::string dumpWorkshop;   ///< --dump-workshop <out.json>
  std::string checkWorkshop;  ///< --check-workshop <expected.json>
  std::string wsImage;        ///< --ws-image <out.bmp>
  std::string wsCamera{"default"};  ///< --ws-camera <preset>
  bool autoRoute{false};      ///< --auto-route
  std::string wsE2eDump;      ///< --ws-e2e-dump <out.design.json>
  bool wsDemo{false};         ///< --ws-demo (windowed staging; not a headless mode)
  std::string checkRouteSpec; ///< --check-route-spec <case.json> (inside --run-cycle)

  /// True when any HEADLESS workshop mode was requested (dump/image/e2e — main dispatches).
  bool anyHeadless() const {
    return !dumpWorkshop.empty() || !wsImage.empty() || !wsE2eDump.empty();
  }
};

/// Settle the workshop state for headless runs: syncToGraph + full routeSync + synchronous
/// writeback flush (auto-routes regenerated, edge.line specs written). Returns 0 or a loud
/// nonzero exit code. Also the --auto-route hook inside the --run-cycle block.
int autoRouteAll(cryo::app::AppState& app);

/// --check-route-spec <case.json> (the workshop_route_cycle gate's spec-side comparator):
/// compile the (post---auto-route) graph and gate each loop's LoopLines against the golden
/// case's embedded `input` spec. [F]-pinned thresholds: length/innerDiameter/totalBendAngle
/// rel 1e-12 (abs floor 1e-15 — libm-ulp scale, ~1e3 tighter than the solver's lineDrops
/// 0.1% gate); bendCount and segment COUNT exact; per-segment fields under the same
/// tolerances; heatGain must be ABSENT on both sides (the router never derives it). Prints
/// PASS/FAIL per field; returns 0/1.
int checkRouteSpec(cryo::app::AppState& app, const std::string& casePath);

/// Run the requested headless workshop mode(s) on an already-loaded AppState; returns the
/// process exit code (0 success / MATCH, 1 failure / MISMATCH).
int runWorkshopCli(cryo::app::AppState& app, const WorkshopCliOptions& opts);

}  // namespace cryostudio::workshop
