// ============================================================================================
// resultAnalysis.cpp — 1:1 port of src/engine/cycle/resultAnalysis.ts.
// ============================================================================================
#include "cryo/cycle/resultAnalysis.hpp"

#include <cmath>

namespace cryo::cycle {

namespace {

const StatePoint* findPoint(const LoopResult& loop, const char* id) {
  for (const StatePoint& point : loop.statePoints) {
    if (point.id == id) return &point;
  }
  return nullptr;
}

}  // namespace

LoopEnergyAnalysis analyzeLoopEnergy(const LoopResult& loop) {
  const StatePoint* p1 = findPoint(loop, "1");
  const StatePoint* p2 = findPoint(loop, "2");
  const StatePoint* p4 = findPoint(loop, "4");
  if (p1 == nullptr || p2 == nullptr || p4 == nullptr || !std::isfinite(p1->h) ||
      !std::isfinite(p2->h) || !std::isfinite(p4->h) || !std::isfinite(loop.massFlow) ||
      !std::isfinite(loop.Qevap) || !std::isfinite(loop.Qcond)) {
    return {};
  }

  const double gasWork = loop.massFlow * (p2->h - p1->h);
  const double suctionHeatGain = loop.massFlow * (p1->h - p4->h) - loop.Qevap;
  const double accountedInput = loop.Qevap + gasWork + suctionHeatGain;
  if (!std::isfinite(gasWork) || !std::isfinite(suctionHeatGain) ||
      !std::isfinite(accountedInput)) {
    return {};
  }

  LoopEnergyAnalysis out;
  out.available = true;
  out.gasWork = gasWork;
  out.suctionHeatGain = suctionHeatGain;
  out.accountedInput = accountedInput;
  if (loop.Qcond != 0) {
    const double candidate = ((accountedInput - loop.Qcond) / std::abs(loop.Qcond)) * 100;
    if (std::isfinite(candidate)) out.closurePct = candidate;
  }
  return out;
}

}  // namespace cryo::cycle
