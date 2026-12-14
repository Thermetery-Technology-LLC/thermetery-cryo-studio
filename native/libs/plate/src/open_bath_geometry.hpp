#pragma once
#include "cryo/plate/adaptive_plate.hpp"

namespace cryo::plate {

// Independent of the lifetime of the prepared mesh. All elevations and depths in m.
struct OpenBathGeometry {
  std::string error;
  double floorZ{}, rimZ{}, capacityM3{};
  size_t regions{}, voidCells{};
  bool ok() const { return error.empty() && regions == 1 && capacityM3 > 0 && !nodes.empty(); }
  double volumeAt(double depthM) const;
  double depthAt(double volumeM3) const;
  double areaAt(double depthM, bool includeCoplanar = false) const;

 private:
  struct Patch { double bottom, top, area; };
  std::vector<Patch> walls;
  std::vector<double> nodes, volumes;
  friend OpenBathGeometry openBathGeometry(const AdaptivePlatePreparation&);
};

OpenBathGeometry openBathGeometry(const AdaptivePlatePreparation& prep);

}  // namespace cryo::plate
