#include "ui/platelab/port_placement_model.hpp"

#include <algorithm>
#include <cmath>
#include <utility>
#include <variant>

#include "cryo/app/app_state.hpp"

namespace cryostudio::ui {
namespace {
using Vec3 = std::array<double, 3>;

// Box corners of a port region, plate-local. A sphere gives its bounding cube.
std::pair<Vec3, Vec3> portExtent(const cryo::PortRegion& port) {
  if (const auto* box = std::get_if<cryo::PortBox>(&port)) return {box->min, box->max};
  const auto& sphere = std::get<cryo::PortSphere>(port);
  Vec3 lo{}, hi{};
  for (int a = 0; a < 3; ++a) {
    lo[a] = sphere.center[a] - sphere.radius;
    hi[a] = sphere.center[a] + sphere.radius;
  }
  return {lo, hi};
}
}  // namespace

std::optional<PortEnd> portEndForTool(PlacementTool tool) {
  if (tool == PlacementTool::Inlet) return PortEnd::Inlet;
  if (tool == PlacementTool::Outlet) return PortEnd::Outlet;
  return std::nullopt;
}

const char* portEndName(PortEnd end) { return end == PortEnd::Inlet ? "inlet" : "outlet"; }

const char* portEditLabel(PortEnd end) {
  return end == PortEnd::Inlet ? "Place inlet" : "Place outlet";
}

bool portToolsOffered(bool channelsEnabled, cryo::WettedMode wettedMode) {
  return channelsEnabled && wettedMode == cryo::WettedMode::InternalChannels;
}

bool portRegionsOverlap(const cryo::PortBox& box, const cryo::PortRegion& other) {
  if (const auto* b = std::get_if<cryo::PortBox>(&other)) {
    for (int a = 0; a < 3; ++a)
      if (!(box.min[a] < b->max[a] && b->min[a] < box.max[a])) return false;
    return true;
  }
  // Sphere: the closest point of the box to the centre lies strictly inside the sphere.
  const auto& sphere = std::get<cryo::PortSphere>(other);
  double distance2 = 0;
  for (int a = 0; a < 3; ++a) {
    const double nearest = std::clamp(sphere.center[a], box.min[a], box.max[a]);
    const double d = sphere.center[a] - nearest;
    distance2 += d * d;
  }
  return distance2 < sphere.radius * sphere.radius;
}

std::optional<std::string> portClickRefusal(PortEnd end, const CadRayHit& hit,
    const Pick3dOwner& owner, std::optional<std::size_t> ihsSurface,
    const cryo::app::PortPickResult* probe, const std::optional<cryo::PortRegion>& otherPort) {
  if (!hit.hit || hit.dir < 0 || hit.dir > 5) return std::string("Choose an axis-aligned plate face.");
  if (owner.kind == PickOwnerKind::SourceBody)
    return std::string("Ports go on the plate, not on a source body. Pick a plate face.");
  if (ihsSurface && hit.surface == *ihsSurface)
    return std::string("Ports go on the plate, not on the IHS slab. Pick a plate face.");
  if (probe) {
    if (probe->refusal != cryo::app::PortPickRefusal::None || !probe->box)
      return probe->reason.empty()
                 ? std::string(cryo::app::portPickRefusalText(cryo::app::PortPickRefusal::InvalidPick))
                 : probe->reason;
    if (otherPort && portRegionsOverlap(*probe->box, *otherPort)) {
      const PortEnd other = end == PortEnd::Inlet ? PortEnd::Outlet : PortEnd::Inlet;
      return std::string("This ") + portEndName(end) + " would overlap the " + portEndName(other) +
             ". Pick a point away from it.";
    }
  }
  return std::nullopt;
}

PortCommit portCommit(const RegionEditorState& editor, const CadRayHit& start,
    const CadRayHit& end, const Pick3dOwner& endOwner, bool releasedOverViewport,
    const cryo::TriangleMesh* plateMesh,
    const std::optional<std::array<std::array<double, 3>, 2>>& bounds,
    std::optional<std::size_t> ihsSurface, const std::optional<cryo::PortRegion>& inlet,
    const std::optional<cryo::PortRegion>& outlet, bool canPlacePort) {
  PortCommit out;
  const auto portEnd = portEndForTool(editor.tool);
  if (!portEnd) return out;
  out.end = *portEnd;
  const auto gesture = placementGesture(start, end, editor.dragOwner, endOwner,
                                        editor.widthMm, editor.heightMm, editor.dragMoved);
  if (!releasedOverViewport || !gesture.valid) {
    out.message = "Placement cancelled: keep the drag on the same face.";
    return out;
  }
  // Both ends of the gesture pass the press-time gate (a drag cannot end on the IHS slab).
  for (const auto& [hit, owner] : {std::pair{start, editor.dragOwner}, std::pair{end, endOwner}}) {
    if (auto why = portClickRefusal(out.end, hit, owner, ihsSurface)) {
      out.message = std::move(*why);
      return out;
    }
  }
  if (!plateMesh || !bounds) {
    out.message = "Load a plate mesh before placing ports.";
    return out;
  }
  out.probe = cryo::app::portBoxFromFacePick(*plateMesh, *bounds,
      static_cast<cryo::LoadFaceDir>(start.dir), gesture.point, gesture.widthMm * 0.001,
      gesture.heightMm * 0.001);
  const auto& other = out.end == PortEnd::Inlet ? outlet : inlet;
  if (auto why = portClickRefusal(out.end, end, endOwner, ihsSurface, &out.probe, other)) {
    out.message = std::move(*why);
    return out;
  }
  if (!canPlacePort) return {};  // no store to write to: claim nothing was placed
  out.place = true;
  out.box = *out.probe.box;
  out.message = std::string(out.end == PortEnd::Inlet ? "Inlet" : "Outlet") +
                " placed. Prepare or run to check that it feeds a channel.";
  return out;
}

void applyPortPlacement(cryo::app::AppState& st, PortEnd end, const cryo::PortBox& box) {
  st.markUserEdit(portEditLabel(end));
  (end == PortEnd::Inlet ? st.plate.channels.inlet : st.plate.channels.outlet) = box;
  st.markPlateInputChanged();
}

std::array<PortEdge, 12> portWireframeEdges(const cryo::PortRegion& port, const Vec3& boundsMin) {
  auto [lo, hi] = portExtent(port);
  for (int a = 0; a < 3; ++a) {
    lo[a] += boundsMin[a];
    hi[a] += boundsMin[a];
  }
  std::array<PortEdge, 12> edges{};
  std::size_t n = 0;
  for (int axis = 0; axis < 3; ++axis) {
    const int u = axis == 0 ? 1 : 0;
    const int v = axis == 2 ? 1 : 2;
    for (int corner = 0; corner < 4; ++corner) {
      Vec3 a{}, b{};
      a[u] = b[u] = (corner & 1) ? hi[u] : lo[u];
      a[v] = b[v] = (corner & 2) ? hi[v] : lo[v];
      a[axis] = lo[axis];
      b[axis] = hi[axis];
      edges[n++] = {a, b};
    }
  }
  return edges;
}

}  // namespace cryostudio::ui
