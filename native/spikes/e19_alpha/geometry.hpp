// ============================================================================================
// geometry.hpp - the three alpha cases on the generated cold plates (plan 2.2, 2.3).
//
// buildCase: generateColdPlate -> voxelize (explicit caps) -> resolveChannelPorts -> fluid
// numbering (ascending grid index over fed components) -> collectBoundaryFaces -> port faces
// (end-cap rule, D-E19-9) -> the Robin order of the wetted faces -> wallFace.
//
// Directions everywhere: d = 0..5 is -x, +x, -y, +y, -z, +z; opposite(d) = d ^ 1.
// ============================================================================================
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace e19a {

enum class CaseKind { Parallel, Serpentine, Bore };

struct CaseSpec {
  CaseKind kind;
  int cpm;  ///< cells per mm; dx = 1e-3 / cpm
};

/// "par", "serp", "bore" (throws on anything else).
CaseKind parseCaseKind(const std::string& s);
const char* caseName(CaseKind k);

inline int opposite(int d) { return d ^ 1; }

struct PortFace {
  int32_t fluid;  ///< fluid index of the cell inside the bore
  int8_t dir;     ///< outward normal of the face seen from that fluid cell, 0..5
};

/// What the end-cap rule (plan 2.3) found for one band (inlet or outlet) of one bore.
struct PortInfo {
  int dOpen{-1};           ///< direction from the band into the rest of the bore
  double alignment{0};     ///< count[dOpen] / sum_d count[d]
  int faceDir{-1};         ///< opposite(dOpen): outward normal of the port faces
  int64_t planeIndex{0};   ///< face coordinate along the axis, in cells from the grid origin
  int64_t bandCells{0};
  int64_t capLayerCells{0};  ///< band cells in the layer adjacent to the cap
  std::array<int64_t, 6> faceBox{};  ///< port-face cells: i, j, k minimum, then i, j, k maximum
};

struct Geometry {
  CaseKind kind;
  int cpm;
  int64_t nx, ny, nz;
  double dx;
  std::array<double, 3> origin{};
  std::vector<uint8_t> solid;                                  // voxelizer mask, 1 = solid
  std::shared_ptr<const std::vector<uint8_t>> solidFrozen;     // freezeMask copy for a3
  std::shared_ptr<const std::vector<int32_t>> fid;             // grid -> fluid or -1
  std::vector<int64_t> cellOf;                                 // fluid -> grid, ascending
  std::vector<int32_t> bore;                                   // fluid -> bore
  int nBores{0};
  std::vector<std::vector<PortFace>> inflow, outflow;          // per bore
  std::vector<PortInfo> inletInfo, outletInfo;                 // per bore
  std::vector<int64_t> wettedSolid;                            // Robin order (2.2 step 6)
  std::vector<int32_t> wettedFluid;
  std::vector<int8_t> wettedDir;                               // the solid's outward normal
  std::vector<uint8_t> wettedIsCap;
  std::vector<int64_t> wettedCbfIndex;                         // Robin index -> collectBoundaryFaces index
  std::vector<int32_t> wallFace;                               // 6 per fluid cell, wetted index or -1
  std::vector<uint8_t> cls;                                    // classifyVoidsSealed output

  int64_t totalCells() const { return nx * ny * nz; }
  int64_t fluidCells() const { return static_cast<int64_t>(cellOf.size()); }
  /// Grid neighbour of grid cell idx in direction d, or -1 outside the grid.
  int64_t gridNeighbour(int64_t idx, int d) const;
  /// Fluid neighbour of fluid cell P in direction d, or -1.
  int32_t fluidNeighbour(int32_t P, int d) const;
  void ijk(int64_t idx, int64_t& i, int64_t& j, int64_t& k) const {
    i = idx % nx;
    j = (idx / nx) % ny;
    k = idx / (nx * ny);
  }
};

/// Build the case; throws std::runtime_error with a message on any failure of plan 2.2 / 2.3
/// (the prototype of CFD_PORT_UNRESOLVED and friends).
Geometry buildCase(const CaseSpec& spec);

/// The counts of plan 2.2 (interior faces counted from fid, independent of mac.cpp).
struct GeometryCounts {
  int64_t solidCells{0}, fluidCells{0};
  std::array<int64_t, 3> interiorFaces{};
  int64_t wettedFaces{0}, capWettedFaces{0}, wallFaceSet{0};
  std::vector<int64_t> fluidPerBore, inflowFaces, outflowFaces;
  bool robinIsCbfOrder{false};   ///< Robin order equals the collectBoundaryFaces order
  bool robinGroupedByBore{false};  ///< bore index non-decreasing along the Robin order
};
GeometryCounts countGeometry(const Geometry& g);

/// The JSON of the geometry mode (schema e19-alpha-geometry-1): counts, ports, Robin order.
std::string geometryJson(const Geometry& g);

}  // namespace e19a
