#include "json_adapters.hpp"

#include <cmath>
#include <limits>
#include <stdexcept>

namespace cryo {
namespace {
void require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}
double positiveScalar(const nlohmann::json& j, const char* key) {
  require(j.contains(key) && j.at(key).is_number(), "Adaptive policy requires all SI numeric fields.");
  const double value = j.at(key).get<double>();
  require(std::isfinite(value) && value > 0, "Adaptive SI values must be positive and finite.");
  return value;
}
int64_t positiveInteger(const nlohmann::json& j, const char* key) {
  require(j.contains(key) && j.at(key).is_number(), "Adaptive budgets must be positive integers.");
  const auto& raw = j.at(key);
  if (raw.is_number_unsigned()) {
    const auto value = raw.get<uint64_t>();
    require(value > 0 && value <= 9007199254740991ULL,
            "Adaptive budget exceeds supported positive integer range.");
    return static_cast<int64_t>(value);
  }
  if (raw.is_number_integer()) {
    const auto value = raw.get<int64_t>();
    require(value > 0 && value <= 9007199254740991LL, "Adaptive budgets must be positive safe integers.");
    return value;
  }
  const double value = raw.get<double>();
  // The shared persisted schema uses the exact integer range representable by JavaScript.
  require(std::isfinite(value) && value > 0 && std::trunc(value) == value &&
              value <= 9007199254740991.0,
          "Adaptive budget exceeds supported positive integer range.");
  return static_cast<int64_t>(value);
}
}  // namespace

void to_json(nlohmann::json& j, const DiscretizationSpec& v) {
  if (const auto error = validateDiscretization(v)) throw std::runtime_error(*error);
  j = {{"version", v.version},
       {"mode", v.mode == DiscretizationMode::Adaptive ? "adaptive" : "uniform"}};
  if (v.adaptive) {
    const auto& p = *v.adaptive;
    j["adaptive"] = {{"minCellSize", p.minCellSize}, {"maxCellSize", p.maxCellSize},
                     {"maxCells", p.maxCells}, {"maxRefinementPasses", p.maxRefinementPasses},
                     {"temperatureTolerance", p.temperatureTolerance}};
    if (p.markingFraction) j["adaptive"]["markingFraction"] = *p.markingFraction;
  }
}

void from_json(const nlohmann::json& j, DiscretizationSpec& v) {
  require(j.is_object(), "plate.discretization must be an object.");
  require(j.contains("version") && j.at("version").is_number() && j.at("version") == 1,
          "Unsupported discretization version (this build accepts 1).");
  require(j.contains("mode") && j.at("mode").is_string(), "Discretization mode must be a string.");
  const auto mode = j.at("mode").get<std::string>();
  require(mode == "uniform" || mode == "adaptive", "Unknown discretization mode.");
  DiscretizationSpec result;
  result.mode = mode == "adaptive" ? DiscretizationMode::Adaptive : DiscretizationMode::Uniform;
  if (j.contains("adaptive")) {
    const auto& raw = j.at("adaptive");
    require(raw.is_object(), "Discretization adaptive policy must be an object.");
    AdaptiveDiscretizationPolicy policy;
    policy.minCellSize = positiveScalar(raw, "minCellSize");
    policy.maxCellSize = positiveScalar(raw, "maxCellSize");
    policy.maxCells = positiveInteger(raw, "maxCells");
    policy.maxRefinementPasses = positiveInteger(raw, "maxRefinementPasses");
    policy.temperatureTolerance = positiveScalar(raw, "temperatureTolerance");
    if (raw.contains("markingFraction")) {
      require(raw.at("markingFraction").is_number(), "Adaptive markingFraction must be a number.");
      policy.markingFraction = raw.at("markingFraction").get<double>();
    }
    result.adaptive = policy;
  }
  if (const auto error = validateDiscretization(result)) throw std::runtime_error(*error);
  v = result;
}
}  // namespace cryo
