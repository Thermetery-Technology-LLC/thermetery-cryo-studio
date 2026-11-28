#include "ui/platelab/port_placement_model.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>
#include <variant>

#include "cryo/app/app_state.hpp"
#include "cryo/plate/channels/label.hpp"  // resolveChannelPorts (2B.5 Uniform check)
#include "cryo/plate/stl.hpp"             // meshBounds: the couples' meshMin
#include "cryo/plate/simulate.hpp"        // channelPortLayers (E18 2A.7)
#include "cryo/plate/voxelize.hpp"        // voxelGridEstimate, BodyPlacement
#include "ui/platelab/placement_preview.hpp"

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
  auto& port = end == PortEnd::Inlet ? st.plate.channels.inlet : st.plate.channels.outlet;
  // [F] ruling 24: re-picking the stored box changes nothing, so it marks and advances nothing.
  if (port) {
    if (const auto* stored = std::get_if<cryo::PortBox>(&*port);
        stored && stored->min == box.min && stored->max == box.max)
      return;
  }
  st.markUserEdit(portEditLabel(end));
  port = box;
  st.markPlateInputChanged();
}

std::optional<PortSelectionHit> pickPlatePort(const std::optional<cryo::PortRegion>& inlet,
    const std::optional<cryo::PortRegion>& outlet, const Vec3& boundsMin,
    const CursorRay& ray, std::optional<double> nearestSurface, bool selectThroughSurfaces,
    double surfaceTolerance) {
  std::optional<PortSelectionHit> best;
  for (const auto end : {PortEnd::Inlet, PortEnd::Outlet}) {
    const auto& port = end == PortEnd::Inlet ? inlet : outlet;
    if (!port) continue;
    const auto [lo, hi] = portExtent(*port);
    // Slab intersection in plate-local space, using the same bounds as the wireframe.
    double entry = 0.0;
    double exit = std::numeric_limits<double>::infinity();
    for (int axis = 0; axis < 3 && entry <= exit; ++axis) {
      const double origin = ray.origin[axis] - boundsMin[axis];
      const double direction = ray.dir[axis];
      if (!std::isfinite(origin) || !std::isfinite(direction) || !std::isfinite(lo[axis]) ||
          !std::isfinite(hi[axis]) || lo[axis] > hi[axis]) { exit = -1; break; }
      if (direction == 0) {
        if (origin < lo[axis] || origin > hi[axis]) exit = -1;
        continue;
      }
      const double first = (lo[axis] - origin) / direction;
      const double second = (hi[axis] - origin) / direction;
      entry = std::max(entry, std::min(first, second));
      exit = std::min(exit, std::max(first, second));
    }
    if (entry > exit || !std::isfinite(exit) || (best && entry >= best->distance)) continue;
    if (!selectThroughSurfaces && nearestSurface && entry > *nearestSurface + surfaceTolerance) continue;
    best = PortSelectionHit{end, entry};
  }
  return best;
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

// ---- E18 2B.5: the port check ---------------------------------------------------------------

PortCheck checkPorts(const PlacementPreview& preview, const cryo::TriangleMesh& plateMesh,
                     const cryo::PortRegion& inlet, const cryo::PortRegion& outlet) {
  PortCheck out;
  out.ran = true;
  out.previewNote = placementPreviewNote(&preview);
  const auto& grid = preview.grid;
  const auto bounds = cryo::plate::meshBounds(plateMesh);
  // E18 2A.7 (F1-2B-03): the layers come from the engine's own rule (channelPortLayers, which
  // simulatePlate calls for every channel couple). This file supplies only the preview's inputs
  // to it: whether a body was placed (the preview's placements, as the prep's bodiesActive), and
  // the plate-only grid's layer count, which the preview does not keep (it holds the augmented
  // grid), taken from voxelGridEstimate, the function voxelize derives its nz with.
  const bool bodiesActive =
      std::any_of(preview.placements.begin(), preview.placements.end(), [](const auto& p) {
        return p.status == cryo::plate::BodyPlacement::Placed;
      });
  const auto plateOnly = cryo::plate::voxelGridEstimate(
      {bounds.max[0] - bounds.min[0], bounds.max[1] - bounds.min[1],
       bounds.max[2] - bounds.min[2]},
      grid.dx);
  const cryo::plate::ChannelPortLayers layers =
      cryo::plate::channelPortLayers(bodiesActive, preview.addedLayers, plateOnly.nz);
  const auto resolved = cryo::plate::resolveChannelPorts(grid, inlet, outlet, bounds.min,
                                                         layers.addedLayers, layers.plateTopLayer);
  out.fedChannels = resolved.ports.fedChannelIds.size();
  out.warnings = resolved.ports.warnings;
  const bool critical = std::any_of(out.warnings.begin(), out.warnings.end(), [](const auto& w) {
    return w.severity == cryo::WarningSeverity::Critical;
  });
  out.feeds = out.fedChannels > 0 && !critical;
  out.status = portCheckStatus(out.fedChannels, out.warnings);
  return out;
}

std::string portCheckStatus(std::size_t fedChannels, const std::vector<cryo::SimWarning>& warnings) {
  const auto join = [&](bool criticalOnly) {
    std::string text;
    for (const auto& w : warnings) {
      if ((w.severity == cryo::WarningSeverity::Critical) != criticalOnly) continue;
      if (!text.empty()) text += ' ';
      text += w.message;
    }
    return text;
  };
  if (std::string critical = join(true); !critical.empty()) return critical;
  std::string status = fedChannels == 0 ? std::string("No channel is fed by both port regions.")
                       : fedChannels == 1
                           ? std::string("1 channel fed")
                           : std::to_string(fedChannels) + " channels fed";
  if (std::string rest = join(false); !rest.empty()) {
    if (status.back() != '.') status += '.';
    status += ' ' + rest;
  }
  return status;
}

bool uniformPortCheckWanted(bool channelsEnabled, cryo::WettedMode wettedMode,
                            cryo::DiscretizationMode method,
                            const std::optional<cryo::PortRegion>& inlet,
                            const std::optional<cryo::PortRegion>& outlet) {
  return portToolsOffered(channelsEnabled, wettedMode) &&
         method == cryo::DiscretizationMode::Uniform && inlet.has_value() && outlet.has_value();
}

namespace {
bool samePortValue(const std::optional<cryo::PortRegion>& a,
                   const std::optional<cryo::PortRegion>& b) {
  if (a.has_value() != b.has_value()) return false;
  if (!a) return true;
  if (a->index() != b->index()) return false;
  if (const auto* x = std::get_if<cryo::PortBox>(&*a)) {
    const auto& y = std::get<cryo::PortBox>(*b);
    return x->min == y.min && x->max == y.max;
  }
  const auto& x = std::get<cryo::PortSphere>(*a);
  const auto& y = std::get<cryo::PortSphere>(*b);
  return x.center == y.center && x.radius == y.radius;
}
bool sameNonGridKey(const PortCheckKey& key, const std::optional<cryo::PortRegion>& inlet,
                    const std::optional<cryo::PortRegion>& outlet, cryo::WettedMode wettedMode,
                    bool enabled, cryo::DiscretizationMode method) {
  return samePortValue(key.inlet, inlet) && samePortValue(key.outlet, outlet) &&
         key.wettedMode == wettedMode && key.enabled == enabled && key.method == method;
}
}  // namespace

const PortCheck& refreshPortCheck(PortCheckCache& cache,
    const std::shared_ptr<const PlacementPreview>& preview, const cryo::TriangleMesh* plateMesh,
    const std::optional<cryo::PortRegion>& inlet, const std::optional<cryo::PortRegion>& outlet,
    cryo::WettedMode wettedMode, bool channelsEnabled, cryo::DiscretizationMode method) {
  const bool wanted = uniformPortCheckWanted(channelsEnabled, wettedMode, method, inlet, outlet) &&
                      plateMesh != nullptr && preview != nullptr;
  const PlacementPreview* gridPtr = wanted ? preview.get() : nullptr;
  if (cache.key && sameNonGridKey(*cache.key, inlet, outlet, wettedMode, channelsEnabled, method) &&
      cache.key->gridPtr == gridPtr &&
      (gridPtr == nullptr || cache.key->grid.lock() == preview))
    return cache.check;
  PortCheckKey key;
  if (wanted) key.grid = preview;
  key.gridPtr = gridPtr;
  key.inlet = inlet;
  key.outlet = outlet;
  key.wettedMode = wettedMode;
  key.enabled = channelsEnabled;
  key.method = method;
  cache.key = std::move(key);
  cache.check = {};
  if (!wanted) return cache.check;
  if (!preview->ok) {
    cache.check.status = "Port check unavailable: " + preview->error;
    cache.check.previewNote = placementPreviewNote(preview.get());
    return cache.check;
  }
  cache.check = checkPorts(*preview, *plateMesh, *inlet, *outlet);
  ++cache.runs;
  return cache.check;
}

const PortCheck* currentPortCheck(const PortCheckCache& cache,
    const std::optional<cryo::PortRegion>& inlet, const std::optional<cryo::PortRegion>& outlet,
    cryo::WettedMode wettedMode, bool channelsEnabled, cryo::DiscretizationMode method) {
  if (!cache.key || cache.key->gridPtr == nullptr ||
      !sameNonGridKey(*cache.key, inlet, outlet, wettedMode, channelsEnabled, method))
    return nullptr;
  return &cache.check;
}

std::string adaptivePortStatus(const std::optional<cryo::app::PlatePreparationReport>& report,
                               bool current, bool portsChecked) {
  using cryo::app::PlateSolveCompletion;
  // No channel flow: Prepare skips the port check, so no report is a port verdict (2B.5 review).
  if (!portsChecked) return "Prepare / check Adaptive checks the ports once the channel flow is set.";
  if (!report || !current) return "Prepare / check Adaptive checks the ports.";
  switch (report->completion) {
    case PlateSolveCompletion::Completed:
      return "Prepare / check Adaptive: both ports feed the channels.";
    case PlateSolveCompletion::Cancelled:
      return "Prepare / check Adaptive was cancelled before the port check.";
    case PlateSolveCompletion::Failed:
      if (report->mesh) {
        // The geometry prepared; preparePlateReport appends the port verdict last.
        for (auto it = report->diagnostics.rbegin(); it != report->diagnostics.rend(); ++it)
          if (it->severity == cryo::WarningSeverity::Critical) return it->message;
      }
      return "Prepare / check Adaptive refused before the port check; review its diagnostics.";
    case PlateSolveCompletion::NotStarted:
    case PlateSolveCompletion::InProgress:
      break;
  }
  return "Prepare / check Adaptive checks the ports.";
}

}  // namespace cryostudio::ui
