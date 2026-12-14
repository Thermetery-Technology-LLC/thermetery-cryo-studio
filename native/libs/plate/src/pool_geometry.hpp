#pragma once

#include "cryo/plate/adaptive_plate.hpp"
#include <algorithm>

namespace cryo::plate::pool_geometry {

inline double exchangeArea(const AdaptivePlatePreparation& prep, size_t face) {
  return prep.geometryField->patches[face].exchangeArea.value_or(prep.diffusion.mesh->faces[face].area);
}

inline double wetFraction(double bottom, double top, double level, bool inclusive) {
  if (bottom == top) return inclusive ? bottom <= level : bottom < level;
  return std::clamp((level - bottom) / (top - bottom), 0.0, 1.0);
}

inline double wetFraction(const conduction::adaptive::Face& face, double level) {
  if (face.axis == 2) return wetFraction(face.center[2], face.center[2], level, true);
  return wetFraction(face.bounds.min[2], face.bounds.max[2], level, true);
}

inline std::vector<double> levels(const AdaptivePlatePreparation& p) {
  std::vector<double> nodes;
  for (size_t c = 0; c < p.solid.size(); ++c) if (!p.solid[c] && !p.exteriorVoid[c]) {
    const auto& b = p.partition->cells[c].bounds;
    nodes.push_back(b.min[2]);
    nodes.push_back(b.max[2]);
  }
  std::sort(nodes.begin(), nodes.end());
  nodes.erase(std::unique(nodes.begin(), nodes.end()), nodes.end());
  return nodes;
}

// Exact piecewise-linear volume below a world elevation on sealed physical void cells.
inline double volumeBelow(const AdaptivePlatePreparation& p, double level) {
  double volume = 0;
  for (size_t c = 0; c < p.solid.size(); ++c) if (!p.solid[c] && !p.exteriorVoid[c]) {
    const auto& b = p.partition->cells[c].bounds;
    volume += (b.max[0]-b.min[0]) * (b.max[1]-b.min[1]) * std::clamp(level-b.min[2], 0., b.max[2]-b.min[2]);
  }
  return volume;
}

// The steady solve queries only the levels it needs. A trajectory reuses cached volumes.
template<class VolumeAtNode>
double levelFor(const std::vector<double>& nodes, double target, VolumeAtNode volume) {
  double before = 0;
  for (size_t i = 1; i < nodes.size(); ++i) {
    const double after = volume(i);
    if (target <= after && after > before)
      return nodes[i-1] + (nodes[i] - nodes[i-1]) * (target - before) / (after - before);
    before = after;
  }
  return nodes.back();
}

}  // namespace cryo::plate::pool_geometry
