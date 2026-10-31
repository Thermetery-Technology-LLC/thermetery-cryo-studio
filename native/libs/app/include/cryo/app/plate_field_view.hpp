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
  // Piecewise computed samples, NOT a continuous reconstructed temperature field.
  // Any later display interpolation is presentation only and adds no solved accuracy.
  PlateSectionRaster section(const PlatePhysicalSection&, size_t maxSamples = 1'048'576,
                            const std::function<bool()>& cancelled = {}) const;
  // Flux reconstruction and junction observables are deliberately unavailable here.
  // Consumers must not infer them by differencing the display raster.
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

} // namespace cryo::app
