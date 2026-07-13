// ============================================================================================
// result_presentation_test.cpp — case-for-case port of src/ui/resultPresentation.test.ts.
// ============================================================================================
#include <cmath>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "cryo/app/result_presentation.hpp"
#include "golden.hpp"

using cryo::LoopResult;
using cryo::SimWarning;
using cryo::SystemResult;
using cryo::WarningSeverity;
using cryo::app::ResultTone;
using cryo::app::closureTone;
using cryo::app::collectDisplayWarnings;
using cryo::app::dischargeTone;
using cryo::app::stageLabels;
using cryo::app::totalCompressorPower;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

SimWarning warning(std::string code, WarningSeverity severity, std::string message) {
  return SimWarning{std::move(code), severity, std::move(message)};
}

LoopResult makeLoop(const std::string& id, std::vector<SimWarning> warnings = {},
                    double Wcomp = 300) {
  LoopResult loop;
  loop.loopId = id;
  loop.refrigerant = "R290";
  loop.Pe = 5e5;
  loop.Pc = 12e5;
  loop.Te = 250;
  loop.Tc = 310;
  loop.massFlow = 0.02;
  loop.Qevap = 1000;
  loop.Qcond = 1300;
  loop.Wcomp = Wcomp;
  loop.COP = 3.3;
  loop.pressureRatio = 2.4;
  loop.dischargeT = 500;
  loop.suctionSuperheat = 5;
  loop.subcooling = 2;
  loop.warnings = std::move(warnings);
  return loop;
}

SystemResult makeResult(std::vector<LoopResult> loops, std::vector<SimWarning> warnings = {}) {
  SystemResult result;
  result.ok = true;
  result.loops = std::move(loops);
  result.netCapacity = 1000;
  result.systemCOP = 3.3;
  result.iterations = 10;
  result.residual = 1e-8;
  result.warnings = std::move(warnings);
  return result;
}

}  // namespace

int main() {
  check(stageLabels(makeResult({makeLoop("a")})) == std::vector<std::string>{"Loop"},
        "single label");
  check(stageLabels(makeResult({makeLoop("a"), makeLoop("b")})) ==
            (std::vector<std::string>{"Low stage", "High stage"}),
        "cascade labels");
  check(stageLabels(makeResult({makeLoop("a"), makeLoop("b"), makeLoop("c")})) ==
            (std::vector<std::string>{"Loop 1", "Loop 2", "Loop 3"}),
        "defensive multi-loop labels");

  const SimWarning loopWarning =
      warning("CAPTUBE_APPROX", WarningSeverity::Info, "Capillary approximation");

  // Generated loop aggregate is removed; true system warnings and provenance remain.
  {
    const SimWarning systemWarning =
        warning("LOOSE_CONVERGENCE", WarningSeverity::Warning, "Approximate result");
    const SimWarning aggregate =
        warning("CAPTUBE_APPROX", WarningSeverity::Info, "Loop 'L': Capillary approximation");
    const SimWarning ambient = warning("FROST_RISK", WarningSeverity::Warning,
                                       "Loop 'L': exposed surface is below dew point");
    const auto displayed = collectDisplayWarnings(
        makeResult({makeLoop("L", {loopWarning})}, {systemWarning, aggregate, ambient}));
    check(displayed.size() == 3, "warning deaggregation: three logical warnings");
    if (displayed.size() == 3) {
      check(displayed[0].warning.code == "LOOSE_CONVERGENCE" &&
                displayed[0].source == "System",
            "warning deaggregation: system warning first");
      check(displayed[1].warning.code == "FROST_RISK" && displayed[1].source == "System",
            "warning deaggregation: ambient warning remains system");
      check(displayed[2].warning.message == "Capillary approximation" &&
                displayed[2].source == "Loop (R290)",
            "warning deaggregation: loop original is source tagged");
    }
  }

  // Exact multiset behavior preserves duplicate loop warnings.
  {
    const SimWarning aggregate =
        warning("CAPTUBE_APPROX", WarningSeverity::Info, "Loop 'L': Capillary approximation");
    const auto displayed = collectDisplayWarnings(makeResult(
        {makeLoop("L", {loopWarning, loopWarning})}, {aggregate, aggregate}));
    check(displayed.size() == 2, "warning multiset: two loop duplicates remain");
    for (const auto& tagged : displayed) {
      check(tagged.source == "Loop (R290)", "warning multiset: source is loop");
    }
  }

  // Same code/severity with a different message is a distinct system warning.
  {
    const SimWarning variant = warning("CAPTUBE_APPROX", WarningSeverity::Info,
                                       "System-level capillary advisory");
    const SimWarning aggregate =
        warning("CAPTUBE_APPROX", WarningSeverity::Info, "Loop 'L': Capillary approximation");
    const auto displayed = collectDisplayWarnings(
        makeResult({makeLoop("L", {loopWarning})}, {variant, aggregate}));
    check(!displayed.empty() && displayed[0].warning.message == variant.message &&
              displayed[0].source == "System",
          "warning deaggregation: exact message matching");
  }

  // Discharge tone comes only from the engine-owned warning severity.
  check(dischargeTone(makeLoop("L")) == ResultTone::Default,
        "hot numeric temperature without warning stays default");
  check(dischargeTone(makeLoop(
            "L", {warning("HIGH_DISCHARGE_TEMP", WarningSeverity::Warning, "hot")})) ==
            ResultTone::Warning,
        "warning discharge tone");
  check(dischargeTone(makeLoop(
            "L", {warning("HIGH_DISCHARGE_TEMP", WarningSeverity::Warning, "hot"),
                  warning("HIGH_DISCHARGE_TEMP", WarningSeverity::Critical, "very hot")})) ==
            ResultTone::Critical,
        "highest duplicate discharge tone");

  // Compressor total is fail-closed.
  check(totalCompressorPower(makeResult({makeLoop("a", {}, 300), makeLoop("b", {}, 400)})) ==
            700,
        "compressor total finite sum");
  check(std::isnan(totalCompressorPower(makeResult(
            {makeLoop("a"), makeLoop("b", {}, std::numeric_limits<double>::quiet_NaN())}))),
        "compressor total NaN term");
  check(std::isnan(totalCompressorPower(makeResult(
            {makeLoop("a", {}, std::numeric_limits<double>::max()),
             makeLoop("b", {}, std::numeric_limits<double>::max())}))),
        "compressor total overflow");

  // Closure display policy boundaries.
  check(closureTone(std::numeric_limits<double>::quiet_NaN()) == ResultTone::Muted,
        "closure NaN muted");
  check(closureTone(-0.5) == ResultTone::Ok, "closure -0.5 ok");
  check(closureTone(0.500001) == ResultTone::Warning, "closure above 0.5 warning");
  check(closureTone(-2) == ResultTone::Warning, "closure -2 warning");
  check(closureTone(2.000001) == ResultTone::Critical, "closure above 2 critical");

  return exitCode();
}
