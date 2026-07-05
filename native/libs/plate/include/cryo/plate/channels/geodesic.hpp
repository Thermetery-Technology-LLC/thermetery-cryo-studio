// ============================================================================================
// cryo/plate/channels/geodesic.hpp — channel geodesic parameterization
// (1:1 port of src/engine/plate/channels/geodesic.ts).
//
// Chamfer-distance Dijkstra from the inlet mouth over a channel's void cells, binned along the
// geodesic. Verbatim-carry (module golden bit-exact — sOfCell doubles bit-equal, ints equal):
// DistHeap lexicographic (dist, lin) total order; chamfer weights 1 / √2 / √3; nBins =
// clamp(⌈L/dx⌉ − ε, 10, 200) with ceil-guard epsilon; smooth3 endpoint rule; A floor dx²;
// fillZeroPerimeter fwd/back; one-face Dh fallback; MEDIAN-based branched test.
// ============================================================================================
#pragma once

#include <cstdint>
#include <vector>

namespace cryo::plate {

struct ChannelGeodesicInput {
  int64_t nx{0};
  int64_t ny{0};
  int64_t nz{0};
  double dx{0.0};
  /// Linear indices (i + nx*(j + ny*k)) of this channel's void cells.
  std::vector<int32_t> cells;
  /// Mouth cells at the inlet (Dijkstra sources), subset of cells.
  std::vector<int32_t> inletCells;
  /// Mouth cells at the outlet.
  std::vector<int32_t> outletCells;
  /// Wetted faces owned by this channel: solid cell + its void neighbor (parallel arrays).
  std::vector<int32_t> faceSolidCell;
  std::vector<int32_t> faceVoidCell;
};

struct ChannelBins {
  int64_t nBins{0};
  double ds{0.0};
  /// L = max s over outletCells, m.
  double L{0.0};
  /// Per cells[] order, geodesic distance m.
  std::vector<double> sOfCell;
  /// Per cells[] order.
  std::vector<int16_t> binOfCell;
  /// Per face arrays' order (bin of the void neighbor).
  std::vector<int16_t> binOfFace;
  /// Per bin, SI.
  std::vector<double> A;
  std::vector<double> Pw;
  std::vector<double> Dh;
  double volume{0.0};
  double avgDh{0.0};
  bool branched{false};
};

ChannelBins channelGeodesic(const ChannelGeodesicInput& input);

}  // namespace cryo::plate
