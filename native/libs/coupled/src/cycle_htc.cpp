#include "cycle_htc.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <utility>

#include "coupled_internal.hpp"
#include "cryo/plate/simulate.hpp"
#include "cryo/plate/thin_features.hpp"
#include "props_cache.hpp"

namespace cryo::coupled::detail {
namespace {
PlateSimResult refusal(const char* code, WarningSeverity severity, const std::string& message) {
  PlateSimResult result;
  result.error = message;
  result.Tmax = result.TbaseAvg = result.Rjc = result.residual = std::numeric_limits<double>::quiet_NaN();
  result.warnings.push_back({code, severity, message});
  return result;
}
}  // namespace

PlateSimResult solveCycleHtcPower(const CoupledPlateArgs& args, PropsAPI& rawProps,
                                  conduction::ConductionBackend* backend, const ProgressFn& progress,
                                  const std::function<bool()>& cancelled) {
  const auto& input = args.input;
  const auto& target = *input.solveFor;
  const auto noEstimate = [](const std::string& reason) {
    return refusal("SOLVEFOR_NOT_CONVERGED", WarningSeverity::Warning, reason);
  };
  // With one heat sink, no ambient exchange and no heat pumps, steady cold-side duty
  // equals the sum of source powers. Other compositions require their own load balance.
  if (input.channels || input.flooded || input.bath || args.commandedChargeKg ||
      !input.sourceBodies.empty() || input.hAmbient.value_or(0) != 0 ||
      std::any_of(input.load.sources.begin(), input.load.sources.end(),
                  [](const auto& source) { return source.tec.has_value(); })) {
    return noEstimate("The cycle-backed HTC search requires direct plate loads and an adiabatic exterior.");
  }
  auto spec = args.cycleSpec;
  if (spec.loops.empty() || !spec.loops.front().evaporator ||
      !std::holds_alternative<EvaporatorImposedLoad>(*spec.loops.front().evaporator)) {
    return noEstimate("The cold stage needs an imposed-load evaporator for the cycle-backed HTC search.");
  }
  // Retain the authored evaporator and superheat configuration. The flooded-pool search
  // deliberately replaces the evaporator with a saturated-vapour outlet; this plate does not.
  auto& evaporator = std::get<EvaporatorImposedLoad>(*spec.loops.front().evaporator);
  const double reference = evaporator.Q;
  if (!(std::isfinite(reference) && reference > 0 && reference <= plate::kSolveForPowerCapW))
    return noEstimate("The cycle-backed search needs a positive reference duty within the power search range.");

  std::optional<std::size_t> designated;
  double otherPower = 0;
  for (std::size_t i = 0; i < input.load.sources.size(); ++i) {
    const auto& source = input.load.sources[i];
    if (!std::isfinite(source.power) || source.power < 0)
      return noEstimate("All source powers must be finite and nonnegative.");
    if (source.label && *source.label == target.label) {
      if (designated) return refusal("SOLVEFOR_BAD_SOURCE", WarningSeverity::Critical,
                                    "The designated die label matches multiple sources.");
      designated = i;
    } else {
      otherPower += source.power;
    }
  }
  if (!designated || !std::isfinite(target.maxJunctionTemp))
    return refusal("SOLVEFOR_BAD_SOURCE", WarningSeverity::Critical,
                   "The search needs one designated die and a finite junction limit.");
  const auto face = input.load.sources[*designated].face.value_or(LoadFaceDir::NegZ);
  if (input.ihsBlock && face < LoadFaceDir::NegZ &&
      (!input.discretization || input.discretization->mode == DiscretizationMode::Uniform))
    return refusal("LOAD_FACE_UNSUPPORTED", WarningSeverity::Critical,
                   "The side-face junction cannot be measured on an IHS-augmented grid.");

  auto props = makeCachedProps(rawProps);
  std::map<double, SystemResult> cycles;
  const auto cycleAt = [&](double duty) -> const SystemResult& {
    const auto found = cycles.find(duty);
    if (found != cycles.end()) return found->second;
    evaporator.Q = duty;
    return cycles.emplace(duty, cycle::solveSystem(spec, *props)).first->second;
  };
  const auto feasible = [&](double duty) {
    const auto& cycle = cycleAt(duty);
    return !cycle.loops.empty() && cycleFeasible(cycle, *props) &&
           std::isfinite(cycle.residual) && std::isfinite(cycle.loops.front().Te) &&
           std::isfinite(cycle.loops.front().Pe);
  };
  if (progress) progress(std::nullopt, "finding the refrigeration cycle's operating range");
  if (cancellationRequested(cancelled) || !feasible(reference))
    return noEstimate("The cold stage did not establish a feasible reference operating point.");
  const auto capacity = loopCapacity(feasible, reference, cancelled);
  const auto floor = turndownFloorOf(feasible, reference, cancelled);
  if (capacity.cancelled || floor.cancelled) return noEstimate("Cycle-backed search cancelled.");
  if (otherPower > capacity.x)
    return refusal("LOOP_CAPACITY_EXCEEDED", WarningSeverity::Critical,
                   "The other plate loads already exceed the operating range of the refrigeration cycle.");

  int plateSolves = 0;
  plate::ThinFeatureMeasurementCache geometry;
  const auto probe = [&](double power) {
    const double duty = power + otherPower;
    if (cancellationRequested(cancelled) || !feasible(duty))
      return noEstimate("The cycle did not converge at the trial plate duty.");
    const auto& cycle = cycleAt(duty);
    const auto& cold = cycle.loops.front();
    auto candidate = plate::withDesignatedPower(input, *designated, power);
    candidate.solveFor.reset();
    candidate.Tcoolant = cold.Te;
    ++plateSolves;
    auto result = plate::simulatePlate(candidate, std::nullopt, backend, progress, std::nullopt,
                                       std::nullopt, cancelled, &geometry);
    if (!result.ok) return result;
    if (!std::isfinite(result.totalPower) ||
        std::abs(result.totalPower - duty) > 1e-8 * std::max(1.0, duty))
      return noEstimate("The landed plate source powers do not match the duty applied to the cold stage.");
    const auto junction = plate::measureJunction(result, input.load.sources[*designated]);
    if (!std::isfinite(junction)) return noEstimate("The designated die has no finite junction temperature.");

    SolveForLoopReadout loop;
    loop.poolTemp = cold.Te;
    loop.poolPressure = cold.Pe;
    loop.cycleConverged = true;
    loop.cycleResidual = cycle.residual;
    if (capacity.bounded) loop.capacity = capacity.x;
    loop.turndownFloor = floor.x;
    SolveForResult search;
    search.label = target.label;
    search.method = "bisection";
    search.allowablePower = power;
    search.achievedJunctionTemp = junction;
    search.loop = loop;
    result.solveForResult = std::move(search);
    result.warnings.insert(result.warnings.end(), cycle.warnings.begin(), cycle.warnings.end());
    return result;
  };
  double hi = capacity.x - otherPower;
  auto ceiling = probe(hi);
  if (!ceiling.ok) return ceiling;
  if (*ceiling.solveForResult->achievedJunctionTemp <= target.maxJunctionTemp) {
    if (!capacity.bounded)
      return noEstimate("The search reached its power ceiling before finding a cycle or junction limit.");
    auto& search = *ceiling.solveForResult;
    search.bindingConstraint = "loop";
    search.solves = plateSolves;
    search.converged = true;
    ceiling.warnings.push_back({"SOLVEFOR_LOOP_LIMITED", WarningSeverity::Warning,
                                "The refrigeration cycle reached its modelled capacity at the total plate duty."});
    return ceiling;
  }

  double lo = std::max(0.0, floor.x - otherPower);
  auto accepted = probe(lo);
  if (!accepted.ok) return accepted;
  if (*accepted.solveForResult->achievedJunctionTemp > target.maxJunctionTemp)
    return refusal("SOLVEFOR_LIMIT_UNREACHABLE", WarningSeverity::Warning,
                   "The designated die exceeds its junction limit even at the lowest feasible cycle duty.");
  while (hi - lo > std::max(plate::kSolveForIntervalAbsW, plate::kSolveForIntervalRel * hi)) {
    const double mid = (lo + hi) / 2;
    auto trial = probe(mid);
    if (!trial.ok) return trial;
    if (*trial.solveForResult->achievedJunctionTemp <= target.maxJunctionTemp) {
      lo = mid;
      accepted = std::move(trial);
    } else {
      hi = mid;
    }
  }
  accepted.solveForResult->bindingConstraint = "junction";
  accepted.solveForResult->solves = plateSolves;
  accepted.solveForResult->converged = true;
  return accepted;
}
}  // namespace cryo::coupled::detail
