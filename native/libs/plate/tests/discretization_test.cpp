#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "cryo/plate/transient.hpp"
#include "design_file.hpp"
#include "json_adapters.hpp"

namespace {
int failures = 0;
void check(bool ok, const char* message) {
  if (!ok) { std::fprintf(stderr, "FAIL: %s\n", message); ++failures; }
}
cryo::DiscretizationSpec adaptive() {
  cryo::DiscretizationSpec spec;
  spec.mode = cryo::DiscretizationMode::Adaptive;
  spec.adaptive = cryo::AdaptiveDiscretizationPolicy{};
  return spec;
}
void refused(const cryo::PlateSimResult& result, const char* code) {
  check(!result.ok && result.warnings.size() == 1 && result.warnings[0].code == code &&
        result.warnings[0].severity == cryo::WarningSeverity::Critical,
        "discretization refusal is explicit, terminal and structured");
  check(result.T.empty() && result.solid.empty() && result.error.has_value() &&
        std::isnan(result.Tmax), "refusal never fabricates uniform temperatures or a mesh");
}
}
int main() {
  cryo::PlateSimInput input;
  input.discretization = adaptive();
  // Deliberately invalid mesh/boundaries: method refusal must precede geometry/property work.
  int progressCalls = 0;
  const auto progress = [&](std::optional<double>, const std::string&) { ++progressCalls; };
  refused(cryo::plate::simulatePlate(input, std::nullopt, nullptr, progress), "E16_ADAPTIVE_UNAVAILABLE");
  check(progressCalls == 0, "adaptive refuses before uniform progress/voxelization");
  input.solveFor = cryo::SolveForSpec{};
  refused(cryo::plate::simulatePlate(input, std::nullopt), "E16_ADAPTIVE_UNAVAILABLE");
  input.channels = cryo::ChannelFlowSpec{};
  refused(cryo::plate::simulatePlate(input, std::nullopt), "E16_ADAPTIVE_UNAVAILABLE");
  input.wettedMode = cryo::WettedMode::FloodedPool;
  refused(cryo::plate::simulatePlate(input, std::nullopt), "E16_ADAPTIVE_UNAVAILABLE");
  input.wettedMode = cryo::WettedMode::Bath;
  refused(cryo::plate::simulatePlate(input, std::nullopt), "E16_ADAPTIVE_UNAVAILABLE");
  input.discretization->adaptive->temperatureTolerance = std::numeric_limits<double>::infinity();
  refused(cryo::plate::simulatePlate(input, std::nullopt), "E16_DISCRETIZATION_INVALID");
  input.discretization = adaptive(); input.discretization->version = 2;
  refused(cryo::plate::simulatePlate(input, std::nullopt), "E16_DISCRETIZATION_INVALID");
  input.discretization = adaptive(); input.discretization->adaptive.reset();
  refused(cryo::plate::simulatePlate(input, std::nullopt), "E16_DISCRETIZATION_INVALID");
  input.discretization = adaptive();
  cryo::plate::TransientInput transient;
  transient.plate = input;
  const auto march = cryo::plate::runTransient(transient, cryo::plate::TransientSpec{});
  refused(march.lastStep, "E16_ADAPTIVE_UNAVAILABLE");
  check(!march.ok && march.warnings.size() == 1 && march.warnings[0].code == "E16_ADAPTIVE_UNAVAILABLE",
        "transient refuses adaptive before schedule, channels or pool preparation");

  // Explicit Uniform must execute exactly the legacy arithmetic for a real, loaded solid.
  cryo::PlateSimInput solid;
  solid.mesh = cryo::plate::makeBoxMesh({0,0,0}, {.008,.008,.004});
  solid.voxelSize = .001;
  solid.material = {"Copper", 390};
  solid.hCoolant = 2000; solid.Tcoolant = 280;
  solid.wettedMode = cryo::WettedMode::AllExceptBase;
  cryo::HeatSourceRect load;
  load.x = .002; load.y = .002; load.w = .004; load.d = .004; load.power = 10;
  solid.load.sources.push_back(load);
  const auto legacy = cryo::plate::simulatePlate(solid, std::nullopt);
  solid.discretization = cryo::DiscretizationSpec{};
  solid.discretization->adaptive = cryo::AdaptiveDiscretizationPolicy{};
  const auto uniform = cryo::plate::simulatePlate(solid, std::nullopt);
  check(legacy.ok && uniform.ok, "legacy and explicit Uniform both solve");
  check(legacy.T.size() == uniform.T.size() && !legacy.T.empty() &&
        std::memcmp(legacy.T.data(), uniform.T.data(), legacy.T.size() * sizeof(float)) == 0 &&
        legacy.Tmax == uniform.Tmax && legacy.Rjc == uniform.Rjc &&
        legacy.iterations == uniform.iterations && legacy.residual == uniform.residual,
        "explicit Uniform and inactive adaptive policy preserve legacy arithmetic byte-for-byte");

  // JSON number spelling carries no physical meaning: integral-valued doubles are accepted.
  const nlohmann::json numeric = {{"version", 1.0}, {"mode", "adaptive"},
      {"adaptive", {{"minCellSize", .00025}, {"maxCellSize", .004}, {"maxCells", 600000.0},
                    {"maxRefinementPasses", 4.0}, {"temperatureTolerance", .2}}}};
  const auto parsed = numeric.get<cryo::DiscretizationSpec>();
  check(parsed.adaptive && parsed.adaptive->maxCells == 600000 &&
        parsed.adaptive->maxRefinementPasses == 4, "integral JSON double budgets/version are accepted");
  return failures ? 1 : 0;
}
