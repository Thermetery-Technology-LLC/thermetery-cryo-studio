#include "ui/platelab/plate_frame_selection.hpp"

#include <algorithm>
#include <cmath>

#include "cryo/plate/adaptive_plate.hpp"
#include "cryo/plate/stl.hpp"
#include "ui/platelab/port_placement_model.hpp"

namespace cryostudio::ui {
namespace {
using Point = std::array<double, 3>;

bool validBounds(const OrbitBounds& bounds, bool needsVolume) {
  for (std::size_t axis = 0; axis < 3; ++axis) {
    const double lo = bounds[0][axis], hi = bounds[1][axis];
    if (!std::isfinite(lo) || !std::isfinite(hi) || (needsVolume ? hi <= lo : hi < lo))
      return false;
  }
  return true;
}

std::optional<OrbitBounds> componentBounds(const PlateViewportGeometry& geometry,
    std::size_t index, PlateFrameSelectionCache& cache) {
  if (!geometry.bodies || index >= geometry.bodies->size()) return std::nullopt;
  if (geometry.hiddenBodies && std::ranges::find(*geometry.hiddenBodies, static_cast<int>(index))
      != geometry.hiddenBodies->end()) return std::nullopt;
  const auto& mesh = (*geometry.bodies)[index];
  if (cache.component == &mesh && cache.revision == geometry.inputRevision &&
      !cache.assembly.owner_before(geometry.rawImportOwner) &&
      !geometry.rawImportOwner.owner_before(cache.assembly)) return cache.componentBounds;
  cache.assembly = geometry.rawImportOwner;
  cache.component = &mesh;
  cache.revision = geometry.inputRevision;
  cache.componentBounds.reset();
  if (mesh.positions.empty() || mesh.positions.size() % 9 != 0 ||
      !std::ranges::all_of(mesh.positions, [](float v) { return std::isfinite(v); }))
    return std::nullopt;
  const auto bounds = cryo::plate::meshBounds(mesh);
  cache.componentBounds = OrbitBounds{bounds.min, bounds.max};
  return cache.componentBounds;
}

std::optional<OrbitBounds> sourceBodyBounds(const cryo::SourceBodySpec& body,
    const PlateViewportGeometry& geometry, PlateFrameSelectionCache& cache) {
  if (body.component) {
    if (*body.component < 0) return std::nullopt;
    return componentBounds(geometry, static_cast<std::size_t>(*body.component), cache);
  }
  const auto& origin = (*geometry.bounds)[0];
  const Point lo{origin[0] + body.x, origin[1] + body.y, origin[2] - body.h};
  const OrbitBounds bounds{lo, Point{lo[0] + body.w, lo[1] + body.d, origin[2]}};
  return validBounds(bounds, true) ? std::optional{bounds} : std::nullopt;
}

std::optional<OrbitBounds> realizedBounds(const ViewportEditSelection& selection,
    const PlateViewportGeometry& geometry, const std::vector<PlacementQuad>& quads,
    PlateFrameSelectionCache& cache) {
  if (cache.quadSelection == selection && cache.quadRevision == geometry.inputRevision &&
      cache.quads == quads.data() && cache.quadCount == quads.size() &&
      !cache.quadMesh.owner_before(geometry.meshOwner) &&
      !geometry.meshOwner.owner_before(cache.quadMesh)) return cache.quadBounds;
  cache.quadSelection = selection;
  cache.quadRevision = geometry.inputRevision;
  cache.quadMesh = geometry.meshOwner;
  cache.quads = quads.data();
  cache.quadCount = quads.size();
  cache.quadBounds.reset();
  for (const auto& quad : quads) {
    if (!viewportEditMatches(selection, quad)) continue;
    for (const auto& point : quad.points) {
      if (!cache.quadBounds) cache.quadBounds = OrbitBounds{point, point};
      for (std::size_t axis = 0; axis < 3; ++axis) {
        if (!std::isfinite(point[axis])) {
          cache.quadBounds.reset();
          return std::nullopt;
        }
        (*cache.quadBounds)[0][axis] = std::min((*cache.quadBounds)[0][axis], point[axis]);
        (*cache.quadBounds)[1][axis] = std::max((*cache.quadBounds)[1][axis], point[axis]);
      }
    }
  }
  return cache.quadBounds;
}
}  // namespace

std::optional<OrbitBounds> plateFrameSelectionBounds(const PlateViewportState& state,
    const PlateViewportGeometry& geometry, PlateFrameSelectionCache& cache,
    const std::vector<PlacementQuad>* currentQuads) {
  if (!geometry.bounds || !validBounds(*geometry.bounds, false) || geometry.station || geometry.frame)
    return std::nullopt;
  if (state.selectedPort) {
    const auto& port = *state.selectedPort == PortEnd::Inlet ? geometry.inlet : geometry.outlet;
    if (!port) return std::nullopt;
    auto bounds = portExtent(*port);
    for (auto& corner : bounds) {
      for (std::size_t axis = 0; axis < 3; ++axis) corner[axis] += (*geometry.bounds)[0][axis];
    }
    return validBounds(bounds, true) ? std::optional{bounds} : std::nullopt;
  }
  static const std::vector<cryo::HeatSourceRect> noSources;
  static const std::vector<cryo::SourceBodySpec> noBodies;
  const auto& sources = geometry.sourceRects ? *geometry.sourceRects : noSources;
  const auto& bodies = geometry.sourceBodies ? *geometry.sourceBodies : noBodies;
  if (state.directEdit.selected) {
    const auto& selected = *state.directEdit.selected;
    if (!viewportEditContextMatches(state.directEdit, sources, bodies,
        state.directEdit.revision, geometry.inputRevision)) return std::nullopt;
    // A recessed face can occupy several skyline levels. The drawn quads already carry
    // the realized world-space extent and omit regions that missed the component outline.
    if (currentQuads) return realizedBounds(selected, geometry, *currentQuads, cache);
    if (!selected.region) {
      const auto attachment = cryo::plate::describePlateSourceAttachment(sources[selected.index],
          (*geometry.bounds)[0], (*geometry.bounds)[1], geometry.ihs);
      if (!attachment) return std::nullopt;
      const OrbitBounds bounds{attachment->min, attachment->max};
      return validBounds(bounds, false) ? std::optional{bounds} : std::nullopt;
    }
    const auto& body = bodies[selected.bodyIndex];
    const auto bodyBox = sourceBodyBounds(body, geometry, cache);
    if (!bodyBox) return std::nullopt;
    const auto& region = body.regions[selected.index];
    const double top = (*bodyBox)[1][2] - region.z;
    const Point lo{(*bodyBox)[0][0] + region.x, (*bodyBox)[0][1] + region.y, top - region.h};
    const OrbitBounds bounds{lo, Point{lo[0] + region.w, lo[1] + region.d, top}};
    return validBounds(bounds, true) ? std::optional{bounds} : std::nullopt;
  }
  if (state.selectedBodyId) {
    const auto body = std::ranges::find(bodies, *state.selectedBodyId, &cryo::SourceBodySpec::id);
    return body != bodies.end() ? sourceBodyBounds(*body, geometry, cache) : std::nullopt;
  }
  if (geometry.selectedComponent) return componentBounds(geometry, *geometry.selectedComponent, cache);
  return std::nullopt;
}

}  // namespace cryostudio::ui
