#pragma once

#include "cryo/adaptive_mesh.hpp"
#include "cryo/discretization.hpp"
#include "cryo/types.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace cryo::plate {

enum class GeometryStatus { Complete, Invalid, Unresolved, BudgetExceeded, Cancelled, AllocationFailed };
enum class GeometryDiagnosticCode {
  InvalidPolicy, InvalidTriangle, OpenOrNonmanifold, InconsistentOrientation,
  SelfIntersection, UnsupportedComplexity, MeshBudget, AmbiguousClassification,
  MultipleSurfaceSheets, EnclosedSubcellSurface, LostTopology, EmptySolid,
  BodyBoundsOverlap, UnresolvedContact
};
struct GeometryDiagnostic {
  GeometryDiagnosticCode code{GeometryDiagnosticCode::InvalidTriangle};
  std::string message;
  std::vector<size_t> triangles;
  std::optional<conduction::adaptive::Box> region;
  std::string solidId;
};
struct GeometryPreparationLimits {
  size_t maxTriangles{200000};
  size_t maxSolids{256};
  size_t maxPhysicalRegions{8192};
  size_t maxTriangleQueries{20000000};
  size_t maxTopologyFaces{1000000};
  size_t maxTopologyEdges{4000000}; // deterministic edge visits, including repeated incidence
};
struct GeometryPreparation {
  GeometryStatus status{GeometryStatus::Invalid};
  // Full balanced box partition plus whole-cell centre classification. This is
  // NOT a cut-cell representation or arbitrary CAD topology certificate.
  conduction::adaptive::Mesh partition;
  conduction::adaptive::Box cadBounds;
  std::vector<uint8_t> solid;
  // 0 is void; positive owner values index ownerIds at owner-1. Bodies remain
  // separately validated even when physical contact surfaces coincide.
  std::vector<uint32_t> owner;
  std::vector<std::string> ownerIds;
  // Full-partition face-sized. Solid/void faces carry the nearest owner-specific
  // oriented CAD normal; contacts and void/void faces are absent. This supports
  // modeled exchangeArea=Agrid*abs(normal[axis]) without changing HMM geometry.
  std::vector<std::optional<std::array<double,3>>> boundaryNormal;
  std::vector<GeometryDiagnostic> diagnostics;
  size_t solidCells{0};
  size_t surfaceCells{0};
  size_t surfaceComponents{0};
  size_t solidComponents{0};
  size_t enclosedVoidComponents{0};
  size_t triangleQueries{0};
  size_t normalizedTriangles{0}; // exact surface-preserving T-junction subdivision
  std::vector<int64_t> ownerEulerCharacteristic; // CAD/whole-cell boundary invariant, not an isotopy certificate
  bool ok() const { return status==GeometryStatus::Complete; }
};
struct GeometrySolid {
  std::string id;
  TriangleMesh mesh;
};

// Exact-coordinate welding of the supplied f32 triangle soup; no automatic CAD
// repair or toleranced vertex merging. Existing vertices exactly on triangle
// edges are inserted into both tessellations without moving the physical surface.
// Original triangle diagnostic IDs are preserved through this normalization.
// Requires closed oriented two-manifold
// edge/vertex fans. Nonadjacent intersecting triangles and ambiguous ray casts
// refuse. Surface targets force local minimum requested resolution; disconnected
// in-cell sheets / enclosed subcell shells refuse instead of disappearing.
// Negative-oriented shells represent cavities; globally inverted input refuses.
// BVH triangle/cell SAT queries drive local surface refinement directly. Physical
// region requests and query counts are bounded; large-CAD scalability is unqualified.
// DomainPadding: a cubic dyadic box surrounds the CAD union. Its origin is the
// first solid's bbox-min plus integer minimum-target steps and its span a power
// of two times that target. Padding is void; no authored geometry is moved.
// Failure/cancellation does not publish a partial partition or occupancy mask.
GeometryPreparation prepareAdaptiveGeometry(
    const TriangleMesh&, const AdaptiveDiscretizationPolicy&,
    const std::vector<conduction::adaptive::RefinementRegion>& physicalRegions = {},
    const std::function<bool()>& cancelled = {},
    GeometryPreparationLimits limits = {});

// First multi-body qualification subset: body AABBs must have disjoint interiors;
// plane/edge touching is allowed. Positive AABB overlap is conservatively refused,
// not diagnosed as proven physical interference. Interlocking/concave assemblies
// need later geometric qualification. Cross-owner whole-cell adjacency must lie
// on an actual shared AABB contact plane; a missing thin gap cannot become contact.
GeometryPreparation prepareAdaptiveGeometry(
    const std::vector<GeometrySolid>&, const AdaptiveDiscretizationPolicy&,
    const std::vector<conduction::adaptive::RefinementRegion>& physicalRegions = {},
    const std::function<bool()>& cancelled = {},
    GeometryPreparationLimits limits = {});

} // namespace cryo::plate
