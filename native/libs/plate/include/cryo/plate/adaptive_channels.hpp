#pragma once

#include "cryo/plate/adaptive_plate.hpp"
#include "cryo/plate/channels/geodesic.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace cryo::plate {
struct AdaptiveWallSegment {
  size_t face{0}; // actual solid mesh boundary patch
  int16_t bin{0};
  double area{0}; // physical overlap with this fluid bin, m^2
};
struct AdaptiveChannelCadTriangle {
  std::array<std::array<double,3>,3> vertices;
  std::array<double,3> normal; // unit, signed inward-shell normal
  double area{0};
};
struct AdaptiveChannelGeometry {
  std::vector<size_t> partitionCells;
  conduction::adaptive::Box bounds;
  uint8_t axis{0};
  int8_t direction{1};
  ChannelBins bins;
  std::vector<double> axialEdges; // increasing physical coordinate, equal arclength bins
  std::vector<std::array<double,3>> centerline; // CAD-section centroids; no grid-metric path
  bool curved{false};
  std::vector<AdaptiveChannelCadTriangle> cadSurface;
  double cadVolume{0};
  std::vector<AdaptiveWallSegment> walls;
  std::vector<double> binWallArea;
};
enum class AdaptiveChannelStatus { Complete, Invalid, UnsupportedTopology, BudgetExceeded,
                                   Cancelled, AllocationFailed };
struct AdaptiveChannelPreparation {
  AdaptiveChannelStatus status{AdaptiveChannelStatus::Invalid};
  std::string error;
  std::vector<AdaptiveChannelGeometry> channels;
  std::vector<uint8_t> coolantFace;
  std::vector<double> exchangeArea; // CAD-normal projection measure, separate from HMM rectangle
  bool ok() const { return status==AdaptiveChannelStatus::Complete; }
};
struct AdaptiveVoidClassification {
  AdaptiveChannelStatus status{AdaptiveChannelStatus::Invalid};
  std::string error;
  std::vector<uint8_t> sealed;
  std::vector<uint8_t> outside;
  std::vector<int32_t> component;
  std::vector<std::vector<size_t>> adjacency;
  std::vector<std::vector<size_t>> components;
  bool ok() const { return status==AdaptiveChannelStatus::Complete; }
};
// Reusable for channel ports and physical bath/pool seals. Seal centres are
// clipped to the original plate bbox, so body-added room air stays exterior.
AdaptiveVoidClassification classifyAdaptiveVoids(
    const AdaptivePlatePreparation&, const std::vector<PortRegion>& seals,
    const std::function<bool()>& cancelled = {});

// Physical port seals and adaptive face-graph connectivity, no uniform raster.
// Qualification candidate: one or several closed inward CAD cavity shells, each
// a monotone duct with one convex contour at every axial triangle event interval,
// <=45-degree axial tangent and <=1.5 section-area ratio. Centreline comes from
// physical CAD sections; no grid-centre shortest-path metric is used. Other
// curved/branched/open-shell topology explicitly refuses pending qualification.
// Port coordinates are original-plate-local SI, independent of body augmentation.
AdaptiveChannelPreparation prepareAdaptiveChannels(
    const AdaptivePlatePreparation&, const std::function<bool()>& cancelled = {});

// Hold the mesh fixed through the entire split/march/wall/solid iteration. Each
// physical wall patch can span multiple fluid bins: sum hA and hATf into its one
// Robin trace and extract every bin's heat from that same solved trace. The march
// and correlation/warning implementations are the existing phase-specific ones.
// Adaptive fields carry channel/bin patch metadata; legacy full-grid channelId /
// sBin arrays remain empty instead of pretending adaptive leaves form a lattice.
PlateSimResult solveAdaptiveChannels(
    const AdaptivePlatePreparation&, const std::optional<SatTable>&,
    const std::optional<LiquidPropTable>& = std::nullopt,
    const std::optional<SupercriticalPropTable>& = std::nullopt,
    const std::function<bool()>& cancelled = {},
    const std::function<void(std::optional<double>,const std::string&)>& progress = {});
} // namespace cryo::plate
