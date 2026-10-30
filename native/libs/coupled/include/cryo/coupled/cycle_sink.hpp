// ============================================================================================
// cryo/coupled/cycle_sink.hpp — E15/M3 (D-E15-7(c)/10): the Builder's thermal Evaporator as the
// secondary loop's sink.
//
// NATIVE-ONLY capability surface (the plate_loop.hpp precedent). `withThermalEvaporator` is the
// thermal SIBLING of coupled_internal.hpp's `withImposedLoad`: it overrides the cold loop's
// evaporator medium (`mediumInletT = T_ret`, `mediumFlowCapacity = C`) and keeps the part's own
// UA, so the cycle solver's shipped ε-NTU residual (`hxHeatFlow(UA, C, T_ret − T_sat,e)`,
// singleStage.cpp) IS the sink law of the evaporatorUA sink with `T_sat,e` floating as the
// cycle's unknown. `coupled.cpp` / `coupled_internal.hpp` stay textually untouched (the seven
// plate-coupled goldens are the byte proof).
//
// The closure driver (secondary_loop.cpp) never sees props: it takes a CycleSinkEvaluator — a
// pure function (T_ret, C) → the cold loop's realized {Te, Qevap, Qcond, Wcomp, COP, ṁ} — so the
// lane test injects an analytic cycle and the production door (`makeCycleSinkEvaluator`) wraps
// `solveSystem(withThermalEvaporator(cycleSpec, T_ret, C), props)` over the SAME run-scoped
// `makeCachedProps` memo runCoupledPlate uses, plus an exact-key memo on (T_ret, C) (byte-neutral:
// a memo hit returns the identical SystemResult a recompute would).
// ============================================================================================
#pragma once

#include <functional>
#include <optional>
#include <string>

#include "cryo/props.hpp"  // PropsAPI
#include "cryo/types.hpp"  // SystemSpec, SystemResult

namespace cryo::coupled {

/// True IFF the cold loop (loops[0]) carries a THERMAL evaporator (the Builder's Evaporator part).
/// A DX cold plate compiles to EvaporatorImposedLoad and is refused by the fromCycle sink
/// (SECONDARY_LOOP_NEEDS_THERMAL_EVAPORATOR).
bool cycleHasThermalEvaporator(const cryo::SystemSpec& cycleSpec);

/// The overridden cycle spec: loops[0].evaporator = {thermal, UA (kept), mediumInletT,
/// mediumFlowCapacity}. A spec whose cold loop is not thermal is returned unchanged (callers
/// refuse beforehand through cycleHasThermalEvaporator).
cryo::SystemSpec withThermalEvaporator(const cryo::SystemSpec& cycleSpec, double mediumInletT,
                                       double mediumFlowCapacity);

/// One cycle evaluation at the sink's medium state: the cold loop's realized numbers. `ok` false
/// ⇒ the cycle did not solve (the closure stops and refuses with LOOP_SINK_INCAPABLE).
struct CycleSinkEval {
  bool ok{false};
  std::string error;  ///< the cycle's own error text when !ok
  double Te{0};       ///< K, the floating evaporating (dew) temperature
  double Qevap{0};    ///< W absorbed by the cold loop = the heat the sink rejects
  double Qcond{0};    ///< W
  double Wcomp{0};    ///< W shaft
  double COP{0};
  double massFlow{0}; ///< kg/s refrigerant
};

/// (mediumInletT = T_ret, mediumFlowCapacity = C) → the evaluation. Pure in its arguments.
using CycleSinkEvaluator = std::function<CycleSinkEval(double mediumInletT, double mediumFlowCapacity)>;

/// The production evaluator over a compiled cycle spec and a live PropsAPI (the caller's — "the
/// worker owns props"; it must outlive the returned function). Wraps `props` in the run-scoped
/// makeCachedProps memo and memoizes the solve on the EXACT (T_ret, C) pair.
CycleSinkEvaluator makeCycleSinkEvaluator(const cryo::SystemSpec& cycleSpec, cryo::PropsAPI& props);

/// The evaporating temperature the cycle reaches when its cold loop is made to absorb exactly
/// `Q` watts (an imposed-load solve with the loop's OWN expansion / superheat — NOT the flooded
/// override of `withImposedLoad` — the prep's anchor estimate for the fromCycle sink's table
/// floor, D-E15-3: the chiller outlet can never sit below `T_e`, and the coupled `T_e` is set by
/// the compressor's capacity at the plate's load, not by the Builder's authored medium). nullopt
/// when the cycle does not solve at that load.
std::optional<double> evaporatingTemperatureAtLoad(const cryo::SystemSpec& cycleSpec, double Q,
                                                   cryo::PropsAPI& props);

}  // namespace cryo::coupled
