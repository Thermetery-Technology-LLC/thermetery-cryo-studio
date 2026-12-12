// ============================================================================================
// cryo/plate/channels/label.hpp — void sealing, connected-component labeling, port resolution
// (1:1 port of src/engine/plate/channels/label.ts).
//
// Verbatim-carry (module golden bit-exact — integer arrays): classifyVoidsSealed (seal mask,
// seed scan order); labelComponents (first-encounter component ids, iterative stack);
// resolvePorts (leak detection incl. the 6-adjacent case, mouth assignment smallest-adjacent-id,
// sphere snap 3×r with strict-less linear-index tie-break, warning codes/severities).
// ============================================================================================
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

#include "cryo/plate/voxelize.hpp"  // VoxelGrid
#include "cryo/types.hpp"           // PortRegion, SimWarning

namespace cryo::plate {

/// True when world point (x,y,z) lies inside the port region (box: inclusive; sphere: |·|≤r).
bool pointInRegion(const cryo::PortRegion& r, double x, double y, double z);

/// classifyVoids with the inlet/outlet regions sealing the exterior flood fill (void cells
/// inside a port region are never traversed by the outside fill). Result length nx·ny·nz:
/// CELL_SOLID=0, VOID_OUTSIDE=1, VOID_INTERNAL=2 (mirrors conduction faces.hpp constants).
/// E14/M4: `plateTopLayer` (see resolvePorts) bounds the SEAL to layers below it, so a port
/// region reaching above the plate never seals the room air a component grid adds there; that
/// air floods as VOID_OUTSIDE exactly like the out-of-grid space of the component-free grid.
/// Absent (and at plateTopLayer >= nz) the classification is the shipped one, byte for byte.
/// `cancelled` (E19 run window, P9): as for cryo::conduction::classifyVoids, polled on the
/// calling thread once per k-layer of the seal-mask loop and of the seed loop and once per
/// 65,536 pops of the flood fill; true throws cryo::conduction::SolveCancelled. Empty, or never
/// true: the same bytes as without it.
std::vector<uint8_t> classifyVoidsSealed(const VoxelGrid& grid, const cryo::PortRegion& inlet,
                                         const cryo::PortRegion& outlet,
                                         std::optional<int64_t> plateTopLayer = std::nullopt,
                                         const std::function<bool()>& cancelled = {});

struct LabelComponentsResult {
  /// Per cell: component id (≥0) for VOID_INTERNAL cells, −1 otherwise. Length nx·ny·nz.
  std::vector<int32_t> compId;
  /// Number of components (ids 0..count−1).
  int32_t count{0};
};

/// Label VOID_INTERNAL cells into 6-connected components (first-encounter ids in linear scan).
LabelComponentsResult labelComponents(const VoxelGrid& grid, const std::vector<uint8_t>& cls);

struct ResolvePortsResult {
  /// Component ids fed by BOTH regions, ascending.
  std::vector<int32_t> fedChannelIds;
  /// Parallel to fedChannelIds: ascending inlet-mouth linear indices per channel.
  std::vector<std::vector<int32_t>> inletCells;
  /// Parallel to fedChannelIds: ascending outlet-mouth linear indices per channel.
  std::vector<std::vector<int32_t>> outletCells;
  std::vector<cryo::SimWarning> warnings;
};

/// Resolve inlet/outlet regions onto the labeled components (mouth assignment, sphere snap,
/// leak detection). All deterministic (ascending scan order / linear-index tie-breaks).
///
/// E14/M0 (D-E13-21, FOURTH breakage — not in the recorded three): `baseLayers` is the
/// body-augment layer count, the same D-E8γ-1 datum `collectBoundaryFaces` takes. Hanging a
/// source body under the plate extends the grid DOWNWARD, so the layers below the plate's bottom
/// bbox plane become VOID_OUTSIDE room air — and a port box authored flush with the plate bottom
/// (every shipped sample port has `min.z == 0`) is then 6-ADJACENT to that room air, tripping
/// CHANNEL_PORT_LEAK on a perfectly sealed plate. Those layers are below the plate by
/// construction and can never carry refrigerant, so the leak scan skips `k < baseLayers`.
/// baseLayers = 0 (every caller that places no body) ⇒ byte-identically the shipped scan.
/// E14/M4: plateTopLayer is the first layer ABOVE the original plate in the augmented grid.
/// Air introduced above an upper component is excluded symmetrically: neither a leaking cell
/// nor the region cell beside it may lie at or above it (in the component-free grid neither
/// exists). The orchestrators pass it whenever bodies are placed, where it equals nz unless a
/// component added rows above; absent preserves the legacy upper boundary (IHS, no bodies).
ResolvePortsResult resolvePorts(const VoxelGrid& grid, const std::vector<uint8_t>& cls,
                                const std::vector<int32_t>& compId, int32_t count,
                                const cryo::PortRegion& inlet, const cryo::PortRegion& outlet,
                                int64_t baseLayers = 0,
                                std::optional<int64_t> plateTopLayer = std::nullopt);

/// The three port-resolution results, from one call (E18 2B.1).
struct ResolveChannelPortsResult {
  /// classifyVoidsSealed output (CELL_SOLID / VOID_OUTSIDE / VOID_INTERNAL per cell).
  std::vector<uint8_t> cls;
  /// labelComponents output over `cls`.
  LabelComponentsResult labeled;
  /// resolvePorts output (fed channels, mouths, warnings).
  ResolvePortsResult ports;
};

/// E18 2B.1 (spec 2B "Coordinate frame"): the one place a solver path resolves channel ports.
/// Ports are PLATE-LOCAL: stored relative to the plate mesh's bounding-box minimum. The voxel grid
/// is in the mesh frame, and its origin is NOT that minimum once a body or IHS augment adds layers,
/// so the caller passes `meshMin` = meshBounds(plate mesh).min, never grid.origin. Each region is
/// shifted into the mesh frame (a box's min and max, a sphere's centre, by meshMin; the radius is
/// unchanged), then classifyVoidsSealed, labelComponents and resolvePorts run on it exactly as
/// before. `addedLayers` and `plateTopLayer` are passed through (resolvePorts' baseLayers, and the
/// seal and leak-scan upper bound). A mesh whose minimum is (0,0,0) gives byte-identical results
/// to the unshifted trio, because adding 0.0 leaves every coordinate unchanged.
ResolveChannelPortsResult resolveChannelPorts(const VoxelGrid& grid, const cryo::PortRegion& inlet,
                                              const cryo::PortRegion& outlet,
                                              const std::array<double, 3>& meshMin,
                                              int64_t addedLayers = 0,
                                              std::optional<int64_t> plateTopLayer = std::nullopt);

}  // namespace cryo::plate
