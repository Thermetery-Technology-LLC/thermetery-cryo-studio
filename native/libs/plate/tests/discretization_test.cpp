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
  check(!cryo::plate::plateDiscretizationRefusal(input),
        "valid Adaptive passes the shared schema guard to physical preparation");
  // Deliberately invalid material/mesh: an enabled Adaptive request reaches its
  // own validation and never silently invokes the manual voxel implementation.
  refused(cryo::plate::simulatePlate(input, std::nullopt), "E16_PREPARATION_INVALID");
  input.discretization->adaptive->temperatureTolerance = std::numeric_limits<double>::infinity();
  refused(cryo::plate::simulatePlate(input, std::nullopt), "E16_DISCRETIZATION_INVALID");
  input.discretization = adaptive(); input.discretization->version = 2;
  refused(cryo::plate::simulatePlate(input, std::nullopt), "E16_DISCRETIZATION_INVALID");
  input.discretization = adaptive(); input.discretization->adaptive.reset();
  refused(cryo::plate::simulatePlate(input, std::nullopt), "E16_DISCRETIZATION_INVALID");
  input.discretization = adaptive();
  input.channels = cryo::ChannelFlowSpec{};
  cryo::plate::TransientInput transient;
  transient.plate = input;
  const auto march = cryo::plate::runTransient(transient, cryo::plate::TransientSpec{});
  refused(march.lastStep, "TRANSIENT_UNSUPPORTED_MODE");
  check(!march.ok && march.warnings.size() == 1 && march.warnings[0].code == "TRANSIENT_UNSUPPORTED_MODE",
        "adaptive transient preserves the explicit channel capability refusal");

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

  // E17 1D.8: the optional markingFraction. Absent stays absent (read nullopt, written never),
  // present round-trips exactly, and anything outside (0, 1] or non-numeric is refused.
  check(!parsed.adaptive->markingFraction, "a policy without markingFraction reads it as absent");
  const nlohmann::json written = parsed;
  check(!written.at("adaptive").contains("markingFraction") && written.at("adaptive").size() == 5,
        "a policy without markingFraction never gains the key on write");
  check(written.dump() ==
            R"({"adaptive":{"maxCellSize":0.004,"maxCells":600000,"maxRefinementPasses":4,"minCellSize":0.00025,"temperatureTolerance":0.2},"mode":"adaptive","version":1})",
        "a policy without markingFraction writes the bytes it wrote before");
  auto marked = numeric;
  marked["adaptive"]["markingFraction"] = .5;
  const auto withFraction = marked.get<cryo::DiscretizationSpec>();
  check(withFraction.adaptive && withFraction.adaptive->markingFraction &&
        *withFraction.adaptive->markingFraction == .5, "markingFraction is read when present");
  const nlohmann::json rewritten = withFraction;
  check(rewritten.at("adaptive").contains("markingFraction") &&
            rewritten.at("adaptive").at("markingFraction").get<double>() == .5,
        "markingFraction is written when present");
  check(rewritten.get<cryo::DiscretizationSpec>().adaptive->markingFraction == .5,
        "markingFraction round-trips");
  marked["adaptive"]["markingFraction"] = 1;
  check(marked.get<cryo::DiscretizationSpec>().adaptive->markingFraction == 1.0,
        "markingFraction 1 (the upper bound) is accepted");
  for (const nlohmann::json& bad : {nlohmann::json(0), nlohmann::json(-.5), nlohmann::json(1.0000001),
                                    nlohmann::json(2), nlohmann::json("0.5"), nlohmann::json(nullptr)}) {
    marked["adaptive"]["markingFraction"] = bad;
    bool threw = false;
    try { (void)marked.get<cryo::DiscretizationSpec>(); } catch (const std::exception&) { threw = true; }
    check(threw, "a markingFraction outside (0, 1] or not a number is refused on read");
  }
  for (const double bad : {0.0, -.1, 1.5, std::numeric_limits<double>::infinity(),
                           std::numeric_limits<double>::quiet_NaN()}) {
    auto spec = adaptive();
    spec.adaptive->markingFraction = bad;
    const auto error = cryo::validateDiscretization(spec);
    check(error && *error == "Adaptive markingFraction must be a finite number above 0 and at most 1.",
          "validateDiscretization refuses a markingFraction outside (0, 1]");
    bool threw = false;
    try { nlohmann::json j = spec; (void)j; } catch (const std::exception&) { threw = true; }
    check(threw, "an invalid markingFraction is never written");
    input.discretization = spec;
    input.channels.reset();
    refused(cryo::plate::simulatePlate(input, std::nullopt), "E16_DISCRETIZATION_INVALID");
  }
  for (const double good : {1e-6, .5, 1.0}) {
    auto spec = adaptive();
    spec.adaptive->markingFraction = good;
    check(!cryo::validateDiscretization(spec), "a markingFraction in (0, 1] is valid");
  }
  return failures ? 1 : 0;
}
