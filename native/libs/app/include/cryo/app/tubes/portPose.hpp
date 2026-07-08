// ============================================================================================
// cryo/app/tubes/portPose.hpp — 1:1 mirror of src/ui/workshop/tubes/portPose.ts (84 lines).
// N8.0 [F] contract; lane R2 implements src/tubes/portPose.cpp.
//
// A tube's endpoints are never stored: they always derive from `part transform × local
// anchor`. rotateY is pinned RIGHT-HANDED about +Y exactly as the web writes it:
//   x' = x·c + z·s,  y' = y,  z' = −x·s + z·c   (c = cos(rotationY), s = sin(rotationY))
// anchorWorldPose: position = transform.position + rotateY(anchor.pos); direction =
// normalize(rotateY(anchor.dir)). portWorldPose returns nullopt for an unknown port id
// (defensive). edgePorts resolves source `out`-side → target `in`-side, falling back to the
// plain "out"/"in" ids when the edge handles are absent (compile.ts convention, applied at
// USE time), and returns nullopt when either part/transform/port is missing.
// ============================================================================================
#pragma once

#include <optional>
#include <string>

#include "cryo/app/graph_types.hpp"
#include "cryo/app/tubes/routeMath.hpp"
#include "cryo/app/workshop/parts.hpp"
#include "cryo/app/workshop_state.hpp"

namespace cryo::app::tubes {

/// World pose of a single port anchor placed by a part transform.
PortPose anchorWorldPose(const workshop::PortAnchor& anchor, const PartTransform& t);

/// World pose of a named port on a placed part; nullopt when the kind has no such port id.
std::optional<PortPose> portWorldPose(PartKind kind, const std::string& portId,
                                      const PartTransform& t);

/// The two world poses of a tube edge (source `out`-side port → target `in`-side port).
struct EdgePorts {
  PortPose start;
  PortPose end;
};

/// Resolve an edge's endpoint poses. Native shape: nodes are scanned in the caller's vector
/// (the web's ReadonlyMap is a perf convenience; bench part counts make a scan equivalent —
/// and the scan preserves the web's "first node with this id" semantics exactly).
std::optional<EdgePorts> edgePorts(const PartEdge& edge, const std::vector<PartNode>& nodes,
                                   const OrderedRecord<PartTransform>& transforms);

}  // namespace cryo::app::tubes
