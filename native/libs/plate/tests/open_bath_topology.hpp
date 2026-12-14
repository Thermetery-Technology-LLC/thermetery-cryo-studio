#pragma once

#include "cryo/plate/adaptive_plate.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <map>
#include <numeric>
#include <set>
#include <vector>

namespace cryo::plate::revb {

// Work on the actual partition, including coarse/fine faces. A 3D flood alone
// cannot detect merged posts or an obstructed lane beneath the pin tips.
inline bool topology(const AdaptivePlatePreparation& prep) {
  if (!prep.ok() || !prep.partition) return false;
  const auto& mesh = *prep.partition;
  const auto count = mesh.cells.size();
  if (count != prep.solid.size() || count != prep.exteriorVoid.size()) return false;
  const auto atMidHeight = [](const auto& box) {
    return box.min[2] <= .022 && .022 < box.max[2];
  };
  std::vector<size_t> parent(count);
  std::iota(parent.begin(), parent.end(), size_t{0});
  const auto root = [&](size_t i) {
    while (parent[i] != i) {
      parent[i] = parent[parent[i]];
      i = parent[i];
    }
    return i;
  };
  for (const auto& face : mesh.faces) {
    if (face.b < 0 || face.axis == 2 || !atMidHeight(face.bounds)) continue;
    const size_t a = face.a, b = static_cast<size_t>(face.b);
    if (a >= count || b >= count) return false;
    if (prep.solid[a] == prep.solid[b] && prep.exteriorVoid[a] == prep.exteriorVoid[b])
      parent[root(a)] = root(b);
  }

  struct Component {
    double x0{1}, y0{1}, x1{-1}, y1{-1}, innerRadius{1}, outerRadius{0};
  };
  std::map<size_t, Component> copper;
  std::set<size_t> liquid;
  double outside = 1;
  for (size_t i = 0; i < count; ++i) {
    const auto& box = mesh.cells[i].bounds;
    if (!atMidHeight(box)) continue;
    const auto& lo = box.min;
    const auto& hi = box.max;
    const double r = std::hypot(std::max({lo[0], -hi[0], 0.}), std::max({lo[1], -hi[1], 0.}));
    if (prep.solid[i]) {
      auto& c = copper[root(i)];
      c.x0 = std::min(c.x0, lo[0]);
      c.y0 = std::min(c.y0, lo[1]);
      c.x1 = std::max(c.x1, hi[0]);
      c.y1 = std::max(c.y1, hi[1]);
      c.innerRadius = std::min(c.innerRadius, r);
      c.outerRadius = std::max(c.outerRadius, std::hypot(std::max(-lo[0], hi[0]), std::max(-lo[1], hi[1])));
    } else if (prep.exteriorVoid[i]) {
      outside = std::min(outside, r);
    } else {
      liquid.insert(root(i));
    }
  }

  // Rev B has 25 pin sites per quadrant. Require one separate copper
  // component per site and open space between their bounding rectangles.
  std::set<std::pair<int, int>> sites;
  for (int x = 3; x <= 23; x += 4)
    for (int y = 3; y <= 23; y += 4)
      if (x + y <= 30 && x + y > 6)
        for (int sx : {-1, 1})
          for (int sy : {-1, 1}) sites.emplace(sx * x, sy * y);

  size_t walls = 0, pins = 0;
  double laneHalfWidth = 1, maxExtent = 0, pinRadius = 0, wallRadius = 1;
  for (const auto& item : copper) {
    const auto& c = item.second;
    if (c.outerRadius > .030) {
      ++walls;
      wallRadius = std::min(wallRadius, c.innerRadius);
      continue;
    }
    ++pins;
    const auto site = std::find_if(sites.begin(), sites.end(), [&](const auto& xy) {
      const double x = .001 * xy.first, y = .001 * xy.second;
      return c.x0 < x && x < c.x1 && c.y0 < y && y < c.y1;
    });
    if (site == sites.end()) continue;
    const double x = .001 * site->first, y = .001 * site->second;
    maxExtent = std::max({maxExtent, x - c.x0, c.x1 - x, y - c.y0, c.y1 - y});
    laneHalfWidth = std::min({laneHalfWidth, std::max(c.x0, -c.x1), std::max(c.y0, -c.y1)});
    pinRadius = std::max(pinRadius, c.outerRadius);
    sites.erase(site);
  }
  // Lower bounds common to all four radial lanes, all 4 mm pitch gaps
  // and the continuous annulus outside the furthest pin corner.
  const double gap = .004 - 2 * maxExtent;
  const double clearance = std::min(wallRadius, outside) - pinRadius;
  std::cout << "midplaneZ=0.022 pins=" << pins << " missingSites=" << sites.size()
            << " walls=" << walls << " liquidRegions=" << liquid.size()
            << " laneWidthMinM=" << 2 * laneHalfWidth << " pinGapMinM=" << gap
            << " clearanceMinM=" << clearance << '\n';
  return walls == 1 && pins == 100 && sites.empty() && liquid.size() == 1 &&
         laneHalfWidth > 0 && gap > 0 && clearance > 0;
}

}  // namespace cryo::plate::revb
