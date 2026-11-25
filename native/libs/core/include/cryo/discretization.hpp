#pragma once
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>

namespace cryo {
// Persisted SI policy. Absence means legacy uniform/manual execution.
enum class DiscretizationMode { Uniform, Adaptive };
struct AdaptiveDiscretizationPolicy {
  double minCellSize{0.00025};  // m
  double maxCellSize{0.004};    // m
  int64_t maxCells{600000};
  int64_t maxRefinementPasses{4};
  double temperatureTolerance{0.2};  // K
  // E17 1D.8 (ruling 51): a cell is marked for refinement when its indicator
  // exceeds markingFraction*temperatureTolerance; levels are still assessed
  // against temperatureTolerance. Absent means 1 (today's behaviour) and is
  // never written, so a design without it keeps its bytes and fingerprints.
  std::optional<double> markingFraction{};
};
struct DiscretizationSpec {
  int version{1};
  DiscretizationMode mode{DiscretizationMode::Uniform};
  std::optional<AdaptiveDiscretizationPolicy> adaptive;
};
// Shared across document loading, lowering and execution; never repair invalid input to Uniform.
inline std::optional<std::string> validateDiscretization(const DiscretizationSpec& spec) {
  if (spec.version != 1) return "Unsupported discretization version (this build accepts 1).";
  if (spec.mode != DiscretizationMode::Uniform && spec.mode != DiscretizationMode::Adaptive)
    return "Unknown discretization mode.";
  if (spec.mode == DiscretizationMode::Adaptive && !spec.adaptive)
    return "Adaptive discretization requires an explicit adaptive policy.";
  if (spec.adaptive) {
    const auto& p = *spec.adaptive;
    if (!std::isfinite(p.minCellSize) || p.minCellSize <= 0 ||
        !std::isfinite(p.maxCellSize) || p.maxCellSize < p.minCellSize)
      return "Adaptive cell sizes must be positive finite metres with minCellSize <= maxCellSize.";
    constexpr int64_t maxSafeInteger = 9007199254740991LL;
    if (p.maxCells <= 0 || p.maxRefinementPasses <= 0 ||
        p.maxCells > maxSafeInteger || p.maxRefinementPasses > maxSafeInteger)
      return "Adaptive maxCells and maxRefinementPasses must be positive safe integers.";
    if (!std::isfinite(p.temperatureTolerance) || p.temperatureTolerance <= 0)
      return "Adaptive temperatureTolerance must be positive finite kelvin.";
    if (p.markingFraction &&
        (!std::isfinite(*p.markingFraction) || *p.markingFraction <= 0 || *p.markingFraction > 1))
      return "Adaptive markingFraction must be a finite number above 0 and at most 1.";
  }
  return std::nullopt;
}
}  // namespace cryo
