// ============================================================================================
// cryo/app/workshop/pick.hpp — CPU picking contract (N8.0 [F]; lane U1a implements
// src/workshop/pick.cpp).
//
// The web picks through R3F pointer events over three-mesh-bvh raycasts; the native port
// does EXPLICIT CPU ray tests (contract decision, inventory §5) — no BVH needed at bench
// entity counts. Ray = unproject(mouse NDC) via vec_math (inverse view × inverse projection,
// three.js Raycaster.setFromCamera semantics).
//
// Hit targets + priority. three.js returns the NEAREST intersection along the ray across
// all raycastable meshes; the web's per-mesh handlers then stopPropagation. Native pins:
// nearest-t wins ACROSS ALL TARGETS; exact ties (degenerate/coincident) break by priority
// WaypointHandle > PortNub > Tube > Part (interactivity-first, matches the web's practical
// behavior where the small spheres render over the tube/part surfaces they touch).
//
// Geometry proxies (pinned):
//   - parts: rotation-hulled OBB — exact box in part-local frame (footprint centered at the
//     transform origin, +y up so the box spans [0, h] like the seated meshes… U1a MUST
//     verify each part's local y-extent against its primitives table; compressor foot sits
//     at y = 0, condenser core is CENTERED — the proxy is per-kind {yMin, yMax} from the
//     primitive table's bounds, computed once);
//   - tubes: capsule sweep over the SAMPLED centerline (same sampleCount rule as routeSync),
//     radius od/2;
//   - waypoint handles: spheres, radius od·1.6 (selected tube only — idle tubes expose no
//     handles, web parity);
//   - port nubs: spheres, radius 0.012.
// ============================================================================================
#pragma once

#include <optional>
#include <string>

#include "cryo/app/vec_math.hpp"
#include "cryo/app/workshop/camera.hpp"
#include "cryo/app/workshop/scene.hpp"

namespace cryo::app::workshop {

struct Ray {
  Vec3 origin;
  Vec3 direction;  ///< unit
};

/// three.js Raycaster.setFromCamera parity: NDC mouse (x, y ∈ [−1, 1], y UP) → world ray.
Ray rayFromCamera(const WorkshopCamera& cam, double aspect, double ndcX, double ndcY);

struct PickResult {
  enum class Kind : uint8_t { Part, Tube, Waypoint, PortNub };
  Kind kind{Kind::Part};
  std::string id;       ///< node id (Part/PortNub) or edge id (Tube/Waypoint)
  std::string portId;   ///< PortNub only
  int waypointIndex{-1};///< Waypoint only
  double t{0};          ///< ray parameter of the hit
  Vec3 point;           ///< world hit point (double-click insertion needs it)
};

struct PickInputs {
  const std::vector<PartNode>* nodes{nullptr};
  const std::vector<PartEdge>* edges{nullptr};
  const WorkshopState* workshop{nullptr};
};

/// Nearest hit along the ray, nullopt on miss (⇒ the click-miss deselect rule).
std::optional<PickResult> pickScene(const PickInputs& in, const Ray& ray);

}  // namespace cryo::app::workshop
