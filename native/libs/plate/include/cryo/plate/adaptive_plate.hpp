#pragma once

#include "cryo/adaptive_diffusion.hpp"
#include "cryo/types.hpp"
#include "cryo/conduction.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace cryo::plate {

struct ThinFeatureMeasurement;        // cryo/plate/thin_features.hpp (spec 2C)
class ThinFeatureMeasurementCache;    // cryo/plate/thin_features.hpp (step 2C.5b)

struct PlateSourceAttachment {
  uint8_t axis{2};
  int8_t direction{-1};
  std::array<double,3> min{},max{}; // world SI, planar authored footprint
  std::string surfaceId{"plate"}; // plate or ihs; scoped to the physical model
};
// Authored geometry only, independent of manual voxel resolution or display
// raster. Shares the execution path's exact slab-containment/face convention.
std::optional<PlateSourceAttachment> describePlateSourceAttachment(
    const HeatSourceRect&, const std::array<double,3>& plateMin,
    const std::array<double,3>& plateMax, const std::optional<IhsBlockSpec>& = {});
// Static steady-composition scope only, usable before geometry/properties and
// independent of the currently selected method. A null result is not a claim
// that geometry, resource limits or an operating point have been validated.
std::optional<std::string> adaptivePlateCapabilityIssue(const PlateSimInput&);

enum class AdaptivePreparationAction { ReviewAssignment, RepairGeometry, RefineRegion,
                                       IncreaseBudget, SelectUniform, ReviewPhysics };
struct AdaptivePreparationDiagnostic {
  std::string code;
  std::string message;
  WarningSeverity severity{WarningSeverity::Critical};
  std::optional<std::string> entityId;
  std::optional<std::string> patchId;
  std::optional<std::array<double,3>> worldLocation;
  std::vector<AdaptivePreparationAction> actions;
};

// Physical preparation shared by steady solves, coolant closures and fixed-mesh
// transient replay. No grid-shaped surrogate is allocated. Indices are runtime
// only and never persisted as authored assignments.
struct AdaptivePlatePreparation {
  PlateSimInput input;
  conduction::adaptive::DiffusionInput diffusion;
  std::shared_ptr<const AdaptivePlateField> geometryField;
  std::vector<uint32_t> owner; // active cells, 1 = plate, later entries = ownerIds
  std::vector<std::string> ownerIds;
  std::vector<std::vector<std::pair<size_t, double>>> sourcePatchAreas;
  std::vector<LoadPlacementResult> regionPlacements; // physical volume assignments; no uniform layer count
  std::vector<uint8_t> coolantFace;
  // Full void partition retained for port connectivity/physical channel geometry.
  std::shared_ptr<const conduction::adaptive::Mesh> partition;
  std::vector<uint8_t> solid;
  std::vector<size_t> activeToPartition;
  std::vector<int64_t> faceVoid; // solid boundary face -> full-partition void, -1 outside
  std::vector<uint8_t> exteriorVoid;
  std::vector<double> cellCapacity; // actual J/K; empty means missing material capacity
  double appliedPower{0};
  double wettedArea{0};
  size_t estimatedDofs{0};
  std::string topologyIdentity;
  std::vector<AdaptivePreparationDiagnostic> preparationDiagnostics;
  // Spec 2C: THIN_FEATURE_* result warnings of this preparation's partition (at most one per
  // code), set only on success. publishAdaptivePlate appends them to every published result, so
  // copies (rebinding, pool, channels, station, transient frames) carry them unchanged.
  std::vector<SimWarning> thinWarnings;
  std::optional<PlateSimResult> refusal;
  bool ok() const { return !refusal && diffusion.mesh && geometryField; }
};

// `thinFeatures` is the plate mesh's thin-feature measurement (measureThinFeatures(input.mesh)).
// Null means measure here, and only when it is used: a successful preparation classifies it
// against its own partition (thinWarnings plus Warning diagnostics with worldLocation and
// RefineRegion), and an E16_GEOMETRY_UNRESOLVED refusal about the plate's own geometry appends
// the nearest thin feature's thickness and a minimum cell size after its unchanged text. A
// refusal that names a source body or the IHS slab gets no suffix (step 2C.5b), and an earlier
// refusal never measures. simulateAdaptivePlate measures at most once per run, at the first pass
// that classifies or writes that suffix, and shares it with every later pass.
AdaptivePlatePreparation prepareAdaptivePlate(
    const PlateSimInput&, const AdaptiveDiscretizationPolicy&,
    const std::function<bool()>& cancelled = {},
    const std::vector<conduction::adaptive::RefinementRegion>& solutionRegions = {},
    std::shared_ptr<const ThinFeatureMeasurement> thinFeatures = nullptr);

PlateSimResult publishAdaptivePlate(const AdaptivePlatePreparation&,
    const conduction::adaptive::DiffusionResult&);

// `thinFeatureCache` (step 2C.5b): when given, the run's one measurement comes from it, so the
// probes of a solve-for share one measurement (simulate.cpp). Null measures within the run.
PlateSimResult simulateAdaptivePlate(const PlateSimInput&,
    const std::optional<SatTable>&,
    const std::function<void(std::optional<double>, const std::string&)>& onProgress = {},
    const std::optional<LiquidPropTable>& liquidTable = std::nullopt,
    const std::optional<SupercriticalPropTable>& scTable = std::nullopt,
    const std::function<bool()>& cancelled = {},
    conduction::ConductionBackend* backend = nullptr,
    ThinFeatureMeasurementCache* thinFeatureCache = nullptr);

} // namespace cryo::plate
