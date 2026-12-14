#include "open_bath_geometry.hpp"
#include "cryo/plate/adaptive_channels.hpp"
#include "pool_geometry.hpp"

#include <cmath>
#include <limits>
#include <new>
#include <stdexcept>

namespace cryo::plate {
namespace {
constexpr double invalid = std::numeric_limits<double>::quiet_NaN();
OpenBathGeometry refused(std::string reason) {
  OpenBathGeometry result;
  result.error = std::move(reason);
  return result;
}
}  // namespace

OpenBathGeometry openBathGeometry(const AdaptivePlatePreparation& p) try {
  if (p.refusal) return refused(p.refusal->error.value_or("Plate preparation refused."));
  if (!p.ok() || !p.partition || !p.input.bath || p.input.wettedMode != WettedMode::Bath ||
      p.input.bath->loop.value_or(BathLoop::Open) != BathLoop::Open)
    return refused("Expected an open bath with a complete physical partition.");
  const auto& faces = p.diffusion.mesh->faces;
  if (p.coolantFace.size() != faces.size() || p.faceVoid.size() != faces.size() ||
      p.geometryField->patches.size() != faces.size() || p.diffusion.boundary.size() != faces.size())
    return refused("Incomplete physical patch mapping.");

  OpenBathGeometry g;
  {
    // Never accept a stale mask after a seal, partition or assignment change.
    const auto c = classifyAdaptiveVoids(p, {p.input.bath->seal});
    if (!c.ok()) return refused(c.error);
    if (c.components.size() != 1 || c.outside != p.exteriorVoid)
      return refused("Expected a single connected reservoir matching the prepared void mask.");
    g.regions = c.components.size();
    g.voidCells = c.components.front().size();
  }

  for (size_t f = 0; f < faces.size(); ++f) {
    const auto& face = faces[f];
    const auto& patch = p.geometryField->patches[f];
    if (p.coolantFace[f] != (patch.kind == AdaptivePatchKind::Coolant))
      return refused("Inconsistent coolant assignment.");
    if (!p.coolantFace[f]) continue;
    const auto cell = static_cast<size_t>(p.faceVoid[f]);
    if (face.b >= 0 || cell >= p.solid.size() || p.solid[cell] || p.exteriorVoid[cell] ||
        p.diffusion.boundary[f].kind != conduction::adaptive::DiffusionBoundaryKind::Robin)
      return refused("Coolant patch lacks an unambiguous interior void.");
    const auto& box = p.partition->cells[cell].bounds;
    for (size_t d = 0; d < 3; ++d)
      if (box.min[d] > face.bounds.min[d] || box.max[d] < face.bounds.max[d])
        return refused("Coolant patch lies outside its assigned void face.");
    const double area = pool_geometry::exchangeArea(p, f);
    if (!patch.exchangeArea || !std::isfinite(area) || area <= 0)
      return refused("Missing or invalid projected exchange area.");
    if (face.axis == 2) g.walls.push_back({face.center[2], face.center[2], area});
    else g.walls.push_back({face.bounds.min[2], face.bounds.max[2], area});
  }
  if (g.walls.empty()) return refused("No interior coolant patches.");
  for (const auto& source : p.sourcePatchAreas)
    for (const auto& [f, area] : source)
      if (f >= faces.size() || p.coolantFace[f] || !(area > 0) || !std::isfinite(area))
        return refused("Missing source mapping or overlap with coolant.");

  g.nodes = pool_geometry::levels(p);
  if (g.nodes.size() < 2) return refused("Cavity has no depth.");
  g.floorZ = g.nodes.front();
  g.rimZ = g.nodes.back();
  for (double& z : g.nodes) {
    const double volume = pool_geometry::volumeBelow(p, z);
    if (!std::isfinite(volume) || (!g.volumes.empty() && volume <= g.volumes.back()))
      return refused("Nonmonotone cavity volume.");
    g.volumes.push_back(volume);
    z -= g.floorZ;  // Invert in relative depth, retaining sub-ulp layers near depletion.
  }
  g.capacityM3 = g.volumes.back();
  return g;
} catch (const std::bad_alloc&) {
  return refused("Open bath geometry allocation failed.");
} catch (const std::length_error&) {
  return refused("Open bath geometry allocation limit exceeded.");
}

double OpenBathGeometry::volumeAt(double depthM) const {
  if (!ok() || !(depthM >= 0 && depthM <= rimZ - floorZ)) return invalid;
  const auto upper = std::upper_bound(nodes.begin(), nodes.end(), depthM);
  if (upper == nodes.end()) return capacityM3;
  const size_t i = static_cast<size_t>(upper - nodes.begin());
  return volumes[i-1] + (volumes[i] - volumes[i-1]) * (depthM - nodes[i-1]) / (nodes[i] - nodes[i-1]);
}

double OpenBathGeometry::depthAt(double volumeM3) const {
  if (!ok() || !(volumeM3 >= 0 && volumeM3 <= capacityM3)) return invalid;
  if (volumeM3 == capacityM3) return rimZ - floorZ;
  return pool_geometry::levelFor(nodes, volumeM3, [&](size_t i) { return volumes[i]; });
}

double OpenBathGeometry::areaAt(double depthM, bool includeCoplanar) const {
  if (!ok() || !(depthM >= 0 && depthM <= rimZ - floorZ)) return invalid;
  if (depthM == 0) return 0;
  const double z = floorZ + depthM;
  double area = 0;
  for (const auto& wall : walls) {
    // Horizontal equality in the precision of the original f32 STL. Never
    // snap a partial vertical face or use the mesh spacing as a tolerance.
    const bool equal = wall.bottom == wall.top && wall.bottom > floorZ &&
                       static_cast<float>(wall.bottom) == static_cast<float>(z);
    const double bottom = wall.bottom - floorZ;
    area += wall.area * pool_geometry::wetFraction(bottom, wall.top - floorZ,
                                                    equal ? bottom : depthM, includeCoplanar);
  }
  return area;
}

}  // namespace cryo::plate
