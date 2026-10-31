#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "cryo/types.hpp"

namespace cryo::app {

// This is a read-only physical-field contract. No grid indices escape to consumers.
// All positions are world metres and temperatures are kelvin.
enum class PlateFieldMethod { Uniform, Adaptive };
struct PlateFieldIdentity {
  PlateFieldMethod method{PlateFieldMethod::Uniform};
  std::string physicalRevision;
  std::string topology;
  std::string field;
  std::string run;
  std::optional<std::string> station;
  std::optional<uint64_t> frame;
  bool operator==(const PlateFieldIdentity&) const = default;
};

enum class PlateFieldValidity { Valid, Outside, Void, Excluded, Unavailable };
// Select the one-sided value on a cell/contact face, independently on each axis.
// Positive uses [min,max); Negative uses (min,max]. No epsilon moves a probe.
enum class PlateProbeSide { Positive, Negative };
struct PlatePhysicalProbe {
  std::array<double, 3> position{};
  std::array<PlateProbeSide, 3> side{}; // default: Positive
};
struct PlateFieldSample {
  PlateFieldValidity validity{PlateFieldValidity::Unavailable};
  std::optional<double> temperature;
  // Engine reconstruction only; never differentiated from a display raster.
  std::optional<std::array<double, 3>> heatFlux{};
  std::optional<std::string> bodyId{};
};

struct PlatePhysicalPatchObservation {
  std::array<double, 3> min{}, max{};
  uint8_t axis{0};
  int8_t direction{1};
  double area{0};
  double traceA{0}, traceB{0};
  double heatRateA{0}, heatRateB{0};
  cryo::AdaptivePatchKind kind{cryo::AdaptivePatchKind::Adiabatic};
  std::string entityId;
  std::optional<double> exchangeArea{}; // physical coolant exchange area, if engine supplied
};

// Pixel centres sample origin + u*spanU + v*spanV (u,v in (0,1)).
// These vectors describe a physical rectangle, independent of any solved mesh.
struct PlatePhysicalSection {
  std::array<double, 3> origin{};
  std::array<double, 3> spanU{};
  std::array<double, 3> spanV{};
  size_t width{0};
  size_t height{0};
  std::array<PlateProbeSide, 3> side{};
};
enum class PlateRasterStatus { Complete, InvalidRequest, BudgetExceeded, Cancelled, AllocationFailed };
struct PlateSectionRaster {
  PlateRasterStatus status{PlateRasterStatus::InvalidRequest};
  PlateFieldIdentity identity;
  PlatePhysicalSection section;
  // Row-major, U fastest. Empty unless complete; cancellation never publishes a partial raster.
  std::vector<PlateFieldSample> samples;
};

class PlateFieldView {
 public:
  virtual ~PlateFieldView() = default;
  virtual const PlateFieldIdentity& identity() const noexcept = 0;
  virtual PlateFieldSample probe(const PlatePhysicalProbe&) const = 0;
  virtual const std::vector<PlatePhysicalPatchObservation>& patches() const {
    static const std::vector<PlatePhysicalPatchObservation> none;
    return none;
  }
  // Piecewise computed samples, NOT a continuous reconstructed temperature field.
  // Any later display interpolation is presentation only and adds no solved accuracy.
  PlateSectionRaster section(const PlatePhysicalSection&, size_t maxSamples = 1'048'576,
                            const std::function<bool()>& cancelled = {}) const;
  // Flux/patch observables are populated only when supplied by the engine.
  // Consumers must not infer unavailable quantities by differencing the display raster.
};

enum class UniformFieldError { None, MissingResult, IncompleteResult, InvalidGrid, InvalidStorage,
                               InvalidIdentity };
struct UniformFieldViewBuild {
  std::shared_ptr<const PlateFieldView> view;
  UniformFieldError error{UniformFieldError::None};
};
// The caller transfers a published immutable result (no remaining mutable aliases).
// Excluded is an optional full-grid 0/1 mask, copied/moved into the adapter, with
// precedence over solid/void. A solid with nonfinite T probes as Unavailable.
// Identity is supplied by the publication owner, never inferred from labels or fingerprints.
UniformFieldViewBuild makeUniformPlateFieldView(
    std::shared_ptr<const cryo::PlateSimResult> result, PlateFieldIdentity identity,
    std::vector<uint8_t> excluded = {});

enum class AdaptiveFieldError { None, MissingResult, IncompleteResult, MissingField,
                                InvalidGeometry, InvalidStorage, InvalidIdentity, AllocationFailed };
struct AdaptiveFieldViewBuild {
  std::shared_ptr<const PlateFieldView> view;
  AdaptiveFieldError error{AdaptiveFieldError::None};
};
// Same immutable-publication ownership rule as the uniform adapter. Sparse gaps are Void.
// At an exact contact patch, one-sided probes return engine traceA/traceB, preserving jumps.
AdaptiveFieldViewBuild makeAdaptivePlateFieldView(
    std::shared_ptr<const cryo::PlateSimResult> result, PlateFieldIdentity identity);

} // namespace cryo::app
