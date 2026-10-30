// ============================================================================================
// cycle_sink.cpp — E15/M3 (D-E15-7(c)/10): withThermalEvaporator + the memoised production
// cycle-sink evaluator. See cryo/coupled/cycle_sink.hpp.
//
// Determinism: pure functions of (spec, args, property values); the two memos (makeCachedProps
// beneath, the exact-key (T_ret, C) map here) are result-invisible by the RunCache argument in
// coupled.cpp — a hit returns the SystemResult a recompute would produce bit for bit. No
// rand/chrono/threads (coupled::determinism_guard globs this TU).
// ============================================================================================
#include "cryo/coupled/cycle_sink.hpp"

#include <cmath>
#include <map>
#include <memory>
#include <utility>
#include <variant>

#include "coupled_internal.hpp"  // detail::kColdLoopIndex (textually untouched; read-only)
#include "cryo/cycle/cycle.hpp"  // solveSystem
#include "props_cache.hpp"       // makeCachedProps (libs/props/src — internal header)

namespace cryo::coupled {

bool cycleHasThermalEvaporator(const cryo::SystemSpec& cycleSpec) {
  if (detail::kColdLoopIndex >= cycleSpec.loops.size()) return false;
  const std::optional<cryo::EvaporatorSpec>& ev = cycleSpec.loops[detail::kColdLoopIndex].evaporator;
  return ev.has_value() && std::holds_alternative<cryo::EvaporatorThermal>(*ev);
}

cryo::SystemSpec withThermalEvaporator(const cryo::SystemSpec& cycleSpec, double mediumInletT,
                                       double mediumFlowCapacity) {
  cryo::SystemSpec spec2 = cycleSpec;
  if (cycleHasThermalEvaporator(spec2)) {
    cryo::EvaporatorThermal ev =
        std::get<cryo::EvaporatorThermal>(*spec2.loops[detail::kColdLoopIndex].evaporator);
    ev.mediumInletT = mediumInletT;
    ev.mediumFlowCapacity = mediumFlowCapacity;
    spec2.loops[detail::kColdLoopIndex].evaporator = ev;
  }
  return spec2;
}

namespace {

CycleSinkEval readColdLoop(const cryo::SystemResult& cyc) {
  CycleSinkEval e;
  e.ok = cyc.ok && detail::kColdLoopIndex < cyc.loops.size();
  if (!e.ok) {
    e.error = cyc.error.value_or(cyc.ok ? "the cycle result carries no cold loop" : "cycle did not solve");
    return e;
  }
  const cryo::LoopResult& loop = cyc.loops[detail::kColdLoopIndex];
  e.Te = loop.Te;
  e.Qevap = loop.Qevap;
  e.Qcond = loop.Qcond;
  e.Wcomp = loop.Wcomp;
  e.COP = loop.COP;
  e.massFlow = loop.massFlow;
  if (!(std::isfinite(e.Te) && std::isfinite(e.Qevap))) {
    e.ok = false;
    e.error = "the cycle solved to a non-finite evaporator state";
  }
  return e;
}

/// Shared state of one production evaluator: the props memo and the exact-key solve memo.
struct CycleSinkState {
  cryo::SystemSpec cycleSpec;
  std::unique_ptr<cryo::PropsAPI> props;  ///< makeCachedProps over the caller's backend
  std::map<std::pair<double, double>, CycleSinkEval> memo;
};

}  // namespace

CycleSinkEvaluator makeCycleSinkEvaluator(const cryo::SystemSpec& cycleSpec, cryo::PropsAPI& props) {
  auto state = std::make_shared<CycleSinkState>();
  state->cycleSpec = cycleSpec;
  state->props = cryo::makeCachedProps(props);
  return [state](double mediumInletT, double mediumFlowCapacity) -> CycleSinkEval {
    // Non-finite keys bypass the memo (NaN poisons ordered containers; no legitimate revisit
    // carries one) — the RunCache rule. On a moving iterate an exact-key hit is rare (the
    // closure revisits a (T_ret, C) pair only when a step lands exactly where it was); the memo
    // is byte-neutral and exists for callers that re-probe the same medium state — the M4 pump
    // curve's fixed-40 bisection reuses ONE evaluator across its probes.
    const bool memoable = std::isfinite(mediumInletT) && std::isfinite(mediumFlowCapacity);
    if (memoable) {
      const auto it = state->memo.find({mediumInletT, mediumFlowCapacity});
      if (it != state->memo.end()) return it->second;
    }
    const cryo::SystemResult cyc = cryo::cycle::solveSystem(
        withThermalEvaporator(state->cycleSpec, mediumInletT, mediumFlowCapacity), *state->props);
    CycleSinkEval e = readColdLoop(cyc);
    if (memoable) state->memo.emplace(std::make_pair(mediumInletT, mediumFlowCapacity), e);
    return e;
  };
}

std::optional<double> evaporatingTemperatureAtLoad(const cryo::SystemSpec& cycleSpec, double Q,
                                                   cryo::PropsAPI& props) {
  if (!(std::isfinite(Q) && Q > 0)) return std::nullopt;
  if (detail::kColdLoopIndex >= cycleSpec.loops.size()) return std::nullopt;
  // NOT detail::withImposedLoad: that override pins the suction to saturated vapor (`flooded =
  // true`, the coupled pool's exit), while the thermal evaporator the closure will solve keeps
  // the loop's own expansion / superheat — the estimate must be the same machine at the load
  // (review finding 2), so only the evaporator MODE changes here.
  cryo::SystemSpec spec2 = cycleSpec;
  cryo::EvaporatorImposedLoad ev;
  ev.Q = Q;
  spec2.loops[detail::kColdLoopIndex].evaporator = ev;
  std::unique_ptr<cryo::PropsAPI> memo = cryo::makeCachedProps(props);
  const cryo::SystemResult cyc = cryo::cycle::solveSystem(spec2, *memo);
  if (!cyc.ok || detail::kColdLoopIndex >= cyc.loops.size()) return std::nullopt;
  const double te = cyc.loops[detail::kColdLoopIndex].Te;
  if (!std::isfinite(te)) return std::nullopt;
  return te;
}

}  // namespace cryo::coupled
