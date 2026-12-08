#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "cryo/discretization.hpp"

namespace cryo {

// Native physical result representation; this contains solved leaves, never a
// display raster pretending to be a uniform solution. Positions use world SI.
struct AdaptivePlateCell {
  std::array<double, 3> min{};
  std::array<double, 3> max{};
  double temperature{0};
  std::optional<std::array<double, 3>> heatFlux; // W/m^2, engine reconstruction
  bool excluded{false};
  std::string bodyId; // empty = plate
};

enum class AdaptivePatchKind { Adiabatic, Coolant, Ambient, Source, Contact };
struct AdaptivePlatePatch {
  uint32_t a{0};
  int64_t b{-1};
  uint8_t axis{0};
  int8_t direction{1};
  std::array<double, 3> min{};
  std::array<double, 3> max{};
  double area{0};
  double traceA{0};
  double traceB{0};
  double heatRateA{0}; // W outward from a, independently evaluated
  double heatRateB{0};
  AdaptivePatchKind kind{AdaptivePatchKind::Adiabatic};
  std::string entityId;
  int32_t channel{-1};
  int32_t bin{-1};
  // HMM rectangle area above remains geometric. Curved coolant adapters may
  // supply a separately reconstructed CAD exchange measure for Robin/flux use.
  std::optional<double> exchangeArea{};
};

enum class AdaptiveResolutionState { NotChecked, TargetMet, BudgetExhausted, Unresolved, Cancelled };
struct AdaptiveResolutionLevel {
  uint32_t pass{0};
  uint64_t cells{0};
  uint64_t dofs{0};
  double Tmax{0};
  double TbaseAvg{0};
  double Qout{0};
  std::optional<double> temperatureChange;
  std::string meshFingerprint;
  double maxIndicator{0}; // K, flux-gradient activity, not a certified error bound
  // The refinement requests stored once this level is marked, counted over this and every
  // earlier level (a box requested again counts once). Not the number of marked cells: a marked
  // cell that the mesher would not split makes no request and is not counted (E17 1D.12).
  uint64_t markedCells{0};
  std::string topologyIdentity;
  double wettedArea{0};
  std::vector<std::pair<std::string,double>> temperatures; // stable physical observable ID, K
};

// Deterministic run-content identity; the app's sequence token separately identifies an
// execution instance. Present only on real transient frames, never steady/display samples.
struct AdaptiveTransientFrameIdentity {
  std::string runFingerprint;
  int64_t stepIndex{0};
  double timeS{0};
};

struct AdaptivePlateField {
  int version{1};
  // 0.1.1 (E17 P1 + P2): curved-section convexity tolerance and crossing
  // orientation; geometry, curved sections and mesh refinement no longer use
  // long double, so acceptance and published values match on every platform.
  // 0.1.2 (E17 1D.8): the resolution trend test's tie band is 1% of the
  // target, and the policy's optional markingFraction can mark below it, so
  // the same inputs can get a different verdict.
  // 0.1.3 (E17 1D.12, ruling 63): a marked cell that the mesher would not
  // split makes no refinement request, and a run that has built its floor
  // level ends with its resolution assessment where it ended on the request
  // budget; levels[].markedCells falls where such requests were stored.
  std::string algorithmVersion{"adaptive-hmm-0.1.3"};
  std::string executionBackend{"cpu"}; // actual adaptive operator, independent of a legacy backend request
  std::optional<std::string> executionDevice;
  std::optional<std::string> executionFallbackReason;
  std::array<double, 3> domainMin{};
  std::array<double, 3> domainMax{};
  std::string meshFingerprint;
  std::string physicalFingerprint;
  AdaptiveDiscretizationPolicy requestedPolicy;
  double minCellSize{0};
  double maxCellSize{0};
  uint64_t dofs{0};
  AdaptiveResolutionState resolution{AdaptiveResolutionState::NotChecked};
  std::string resolutionReason;
  std::vector<AdaptiveResolutionLevel> levels;
  std::vector<AdaptivePlateCell> cells;
  std::vector<AdaptivePlatePatch> patches;
  std::optional<AdaptiveTransientFrameIdentity> transientFrame;
};
}  // namespace cryo
