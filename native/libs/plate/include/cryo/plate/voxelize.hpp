// ============================================================================================
// cryo/plate/voxelize.hpp — surface-mesh voxelizer (1:1 port of src/engine/plate/voxelize.ts).
//
// Signed-winding ray-crossing rasterizer over a uniform grid. Verbatim-carry (module golden
// gates bit-exact on the integer grid + solidCount): MAX_TOTAL_CELLS 2.5M / MAX_SOLID_CELLS
// 600k caps, gridDim ceil-with-epsilon, JITTERS list + JITTER_Y_FACTOR 0.7548776662466927,
// signed-winding crossing intervals, zEps collapse.
//
// The POST-voxelization geometry (classifyVoids / collectBoundaryFaces / findLoadedCells) is
// NOT here — it is reused from cryo_conduction (faces.cpp), already golden-gated against this
// same module's fixtures. This module owns only mesh → VoxelGrid.
// ============================================================================================
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "cryo/types.hpp"  // VoxelGridInfo, TriangleMesh, SimWarning

namespace cryo::plate {

inline constexpr int64_t MAX_TOTAL_CELLS = 2'500'000;
inline constexpr int64_t MAX_SOLID_CELLS = 600'000;

struct VoxelGridEstimate {
  int64_t nx{0};
  int64_t ny{0};
  int64_t nz{0};
  int64_t total{0};
};

/// Exact grid shape used by voxelize, exposed so presentation never duplicates its epsilon rule.
VoxelGridEstimate voxelGridEstimate(const std::array<double, 3>& extents, double voxelSize);

/// VoxelGrid extends VoxelGridInfo (nx,ny,nz,dx,origin) with the occupancy mask.
struct VoxelGrid : cryo::VoxelGridInfo {
  /// 1 = solid, 0 = void; length nx·ny·nz, x-fastest (i + nx*(j + ny*k)).
  std::vector<uint8_t> solid;
};

/// Tagged result: ok ⇒ {grid, solidCount}; !ok ⇒ {error}. warnings always present.
struct VoxelizeOutcome {
  bool ok{false};
  VoxelGrid grid;                       ///< Valid iff ok.
  int64_t solidCount{0};                ///< Valid iff ok.
  std::string error;                    ///< Set iff !ok (mirrors the TS `error` string).
  std::vector<cryo::SimWarning> warnings;
};

/// Voxelize a triangle soup at the given uniform edge length (m). Enforces the cell caps
/// (over-cap ⇒ ok=false with the same error text the TS emits).
VoxelizeOutcome voxelize(const cryo::TriangleMesh& mesh, double voxelSize);

}  // namespace cryo::plate
