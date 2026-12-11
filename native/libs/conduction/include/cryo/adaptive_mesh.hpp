#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace cryo::conduction::adaptive {

struct Box {
  std::array<double, 3> min{};
  std::array<double, 3> max{};
};

// A request is attached to physical space, never an ephemeral cell index.
struct RefinementRegion {
  std::string entityId;
  Box bounds;
  double maxCellSize{0};  // m; measured on the longest cell edge
};

struct MeshPolicy {
  Box domain;
  double maxCellSize{0};
  // Finest allowed requested target. Dyadic refinement rounds a target downward;
  // realized longest edges may be smaller. Report realized sizes separately.
  double minCellSize{0};
  int64_t maxCells{600000};
  std::vector<RefinementRegion> regions;
  // Deterministic geometry adapter callback; absent leaves the box-only policy.
  std::function<std::optional<double>(const Box&)> refinementTarget{};
};

struct Cell {
  Box bounds;
  uint32_t level{0};
  std::array<uint32_t, 3> coordinate{};  // dyadic index at this level
  double volume{0};
};

// Each physical interior patch appears ONCE; positive direction from a to b.
// Coarse/fine interfaces have several patches. Boundary faces have b == -1.
struct Face {
  uint32_t a{0};
  int64_t b{-1};
  uint8_t axis{0};
  int8_t direction{1};
  double area{0};
  std::array<double, 3> center{};
  Box bounds; // rectangle; equal min/max on axis
};

struct Mesh {
  Box domain;
  std::vector<Cell> cells;  // fixed depth-first x-fastest child order
  std::vector<Face> faces;
  std::string fingerprint; // versioned identity, not an authorization for geometry binding
  bool completeDomain{true}; // false for a validated solid subset, with cavity boundaries
};

enum class BuildStatus { Complete, Invalid, BudgetExceeded, Cancelled, AllocationFailed };
struct MeshBuild {
  BuildStatus status{BuildStatus::Invalid};
  Mesh mesh;
  std::string message;
  std::string entityId;
  bool ok() const { return status == BuildStatus::Complete; }
};

// Geometry-independent partition primitive. It does NOT classify STL interiors, detect
// subcell geometry or certify topology. Those require the plate geometry adapter/gate.
// Balances face neighbours to at most one level difference. Budget/cancel failure returns
// no publishable mesh. Cancellation is execution control and cannot change a completed mesh.
MeshBuild buildMesh(const MeshPolicy& policy, const std::function<bool()>& cancelled = {});

// buildMesh's own split test: whether a leaf at tree `level` of `domain` is split for a target
// (m, longest edge). It is decided exactly on the logical dyadic edge, with the endpoints'
// rounding and a fixed arithmetic roundoff allowed for (E17 P2), never on a subtraction of
// reconstructed faces, and it depends on the domain, the level and the target only, not on the
// leaf's position. buildMesh asks it of every leaf; the Adaptive plate's request loop
// (libs/plate adaptive_plate.cpp) calls it for a request whose target is the floor, so the two
// agree by construction on whether that request refines anything (E17 1D.12, ruling 63).
bool exceedsTarget(const Box& domain, uint32_t level, double target);

// Retains active cells and exposes solid/void interfaces as physical boundary patches.
// The source must be a complete box partition from buildMesh; no uniform raster is created.
MeshBuild extractActiveMesh(const Mesh& partition, const std::vector<uint8_t>& active,
                           const std::function<bool()>& cancelled = {});

}  // namespace cryo::conduction::adaptive
