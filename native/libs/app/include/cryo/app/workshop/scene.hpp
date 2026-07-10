// ============================================================================================
// cryo/app/workshop/scene.hpp — buildSceneList → DisplayList: THE DETERMINISM SEAM (N8.0 [F]
// contract; lane U1a implements src/workshop/scene.cpp).
//
// The web has NO buildSceneList — React assembles the render list. This native-side
// invention is therefore pinned to the web's React ordering (inventory §4 authoring note):
//
//   1. PARTS: appStore nodes ARRAY ORDER; nodes without a seeded transform are SKIPPED
//      (PartsLayer renders null until syncToGraph seeds); per part, primitives in JSX child
//      order (partPrimitives order). Selection emissive + live tint resolved here.
//   2. TUBES: edges ARRAY ORDER; per edge with a resolvable route, the swept tube mesh (+
//      violation overlay arcs when present, after the base sweep, in arc order), then —
//      selected tube only — its waypoint handle spheres in waypoint index order.
//   3. PORT NUBS: nodes array order × portAnchors(kind) order (PortNubs map order).
//   4. Bench plane + grid are RENDERER-ONLY chrome and NOT part of the DisplayList (the
//      dump surface excludes them; the renderer draws them from constants).
//
// BOTH consumers — the Vulkan renderer (V1) and --dump-workshop (gate infra) — walk this ONE
// list; any divergence between what renders and what dumps is a contract violation. The
// scene-determinism ctest builds the list twice from identical state and byte-compares the
// serialized form.
//
// Colors resolve through materials constants (inventory §6): tube base --accent-2 #b08d57;
// selection emissive intensity 0.6 (parts) / 0.5 (tubes, TubeMesh-local); violation overlay
// --danger #ff5c5c (the CSS :root var — NOT the materials headless fallback #e5484d;
// gate-review correction); waypoint active #53d7f0 / idle #f2b134; port nub out #7ad17a / in
// #d17a7a / pending #53d7f0; stale mix 0.5 toward gray (0.35, 0.35, 0.4). Flow animation is
// renderer-transient (never in the DisplayList — dumps are static by construction).
//
// TubeMesh tessellation constants (TubeMesh.tsx, consumed by the tube DrawItem builder):
// RADIAL_SEGMENTS 12; tubularSegments = clamp(ceil(len/max(od, 1e-6))·2, 16, 400); waypoint
// sphere [od·1.6, 16, 12]; port nub sphere [0.012, 14, 10]; violation sweep radius
// od/2·1.12, segs clamp(arcCount·8, 16, 400).
// ============================================================================================
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "cryo/app/graph_types.hpp"
#include "cryo/app/vec_math.hpp"
#include "cryo/app/workshop/primitives.hpp"
#include "cryo/app/workshop/workshop_live.hpp"
#include "cryo/app/workshop_state.hpp"

namespace cryo::app::workshop {

/// One draw of one mesh. Transforms are kept DOUBLE here; the renderer converts to f32 at
/// the instance-buffer write (doctrine), and the dump serializer emits doubles.
struct DrawItem {
  enum class Kind : uint8_t { PartPrimitive, Tube, ViolationArc, WaypointHandle, PortNub };
  Kind kind{Kind::PartPrimitive};
  /// Owning graph id (node id for parts/nubs, edge id for tubes/handles/arcs).
  std::string id;
  /// Sub-index (primitive index / waypoint index / arc index / anchor index; 0 for tubes).
  int sub{0};
  MeshBuffers mesh;
  Mat4 transform;
  /// Linear RGBA, resolved (tint/selection/stale already applied).
  std::array<double, 4> rgba{1, 1, 1, 1};
};

struct DisplayList {
  std::vector<DrawItem> items;
};

/// Inputs beyond the stores: the live binding is optional (no solve ⇒ base colors).
struct SceneInputs {
  const std::vector<PartNode>* nodes{nullptr};
  const std::vector<PartEdge>* edges{nullptr};
  const WorkshopState* workshop{nullptr};
  /// Selected node id (appStore.selectedNodeId mirror), empty = none.
  std::string selectedNodeId;
  bool stale{false};
  /// Live-physics binding for tube temperature paint (workshop_live). null ⇒ no solve: base
  /// colors everywhere (the web's neutral-tube / authored-part-color state). Tube paint is
  /// the web's MATERIAL SWAP mirrored (danger > gradient > copper, exactly one shows):
  /// collided ⇒ danger rgba, no gradient colors; live ⇒ per-vertex GRADIENT tStart→tEnd via
  /// MeshBuffers.colors (linear tempToRGB over the loop range; Gate N8's PrintWindow review
  /// lists "tube gradients") with WHITE instance rgba so vertexColor × rgba is the pure
  /// gradient; else the copper base rgba. Flow animation is renderer-transient and NEVER in
  /// the DisplayList (dumps are static).
  const LiveBinding* live{nullptr};
  /// Pre-resolved per-node tints (workshop_live resolvePartTints — the caller runs the
  /// join; buildSceneList consumes DATA only, no cross-module calls). null/absent node ⇒
  /// authored base color. Tint applies to Tint-source primitives via tempToRGB(tintK,
  /// range); stale ⇒ mix 0.5 toward gray (0.35, 0.35, 0.4).
  const OrderedRecord<PartTintInfo>* partTints{nullptr};
};

DisplayList buildSceneList(const SceneInputs& in);

}  // namespace cryo::app::workshop
