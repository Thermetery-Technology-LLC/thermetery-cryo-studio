// ============================================================================================
// cycle_result_analysis_test.cpp — case-for-case port of resultAnalysis.test.ts.
// ============================================================================================
#include <cmath>
#include <limits>
#include <string>

#include "cryo/cycle/resultAnalysis.hpp"
#include "cycle_test_util.hpp"

namespace {

cryo::StatePoint point(const std::string& id, double h) {
  cryo::StatePoint p;
  p.id = id;
  p.label = id;
  p.P = 1e5;
  p.T = 300;
  p.h = h;
  p.rho = 1;
  return p;
}

cryo::LoopResult loop() {
  cryo::LoopResult out;
  out.loopId = "L";
  out.refrigerant = "R134a";
  out.Pe = 2e5;
  out.Pc = 10e5;
  out.Te = 270;
  out.Tc = 315;
  out.massFlow = 1;
  out.Qevap = 150;
  out.Qcond = 200;
  out.Wcomp = 60;
  out.COP = 2.5;
  out.pressureRatio = 5;
  out.dischargeT = 350;
  out.suctionSuperheat = 5;
  out.subcooling = 3;
  out.statePoints = {point("1", 400), point("2", 450), point("4", 250)};
  return out;
}

}  // namespace

int main() {
  using cryo::cycle::analyzeLoopEnergy;

  // Reconstructs the no-suction-heat first-law balance.
  {
    const auto out = analyzeLoopEnergy(loop());
    cyctest::check(out.available, "no heat: analysis available");
    cyctest::exact(out.gasWork, 50, "no heat: gas work");
    cyctest::exact(out.suctionHeatGain, 0, "no heat: suction heat");
    cyctest::exact(out.accountedInput, 200, "no heat: accounted input");
    cyctest::exact(out.closurePct, 0, "no heat: closure");
  }

  // Accounts explicitly for suction-line heat gain.
  {
    cryo::LoopResult input = loop();
    input.Qcond = 250;
    input.statePoints = {point("1", 450), point("2", 500), point("4", 250)};
    const auto out = analyzeLoopEnergy(input);
    cyctest::exact(out.gasWork, 50, "heat gain: gas work");
    cyctest::exact(out.suctionHeatGain, 50, "heat gain: suction heat");
    cyctest::exact(out.accountedInput, 250, "heat gain: accounted input");
    cyctest::exact(out.closurePct, 0, "heat gain: closure");
  }

  // Missing evidence never manufactures a green closure.
  {
    cryo::LoopResult input = loop();
    input.statePoints = {point("1", 400), point("2", 450)};
    const auto out = analyzeLoopEnergy(input);
    cyctest::check(!out.available, "missing h4: unavailable");
    cyctest::check(std::isnan(out.gasWork), "missing h4: gas work NaN");
    cyctest::check(std::isnan(out.suctionHeatGain), "missing h4: suction heat NaN");
    cyctest::check(std::isnan(out.accountedInput), "missing h4: accounted input NaN");
    cyctest::check(std::isnan(out.closurePct), "missing h4: closure NaN");
  }

  // Derived terms remain available at zero Qcond, while closure is unavailable.
  {
    cryo::LoopResult input = loop();
    input.Qcond = 0;
    const auto out = analyzeLoopEnergy(input);
    cyctest::check(out.available, "zero Qcond: terms available");
    cyctest::exact(out.gasWork, 50, "zero Qcond: gas work");
    cyctest::check(std::isnan(out.closurePct), "zero Qcond: closure NaN");
  }

  // Non-finite input and derived overflow fail closed.
  {
    cryo::LoopResult input = loop();
    input.massFlow = std::numeric_limits<double>::quiet_NaN();
    cyctest::check(!analyzeLoopEnergy(input).available, "NaN mass flow: unavailable");

    input = loop();
    input.massFlow = std::numeric_limits<double>::max();
    input.statePoints = {point("1", -std::numeric_limits<double>::max()),
                         point("2", std::numeric_limits<double>::max()), point("4", 0)};
    cyctest::check(!analyzeLoopEnergy(input).available, "derived overflow: unavailable");
  }

  return cyctest::summary("cycle_result_analysis_test");
}
