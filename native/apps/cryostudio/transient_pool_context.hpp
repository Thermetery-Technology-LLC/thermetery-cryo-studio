// ============================================================================================
// transient_pool_context.hpp — E9/β (D-E9β-2/6): the SHARED dynamic-pool run-context builder.
//
// ONE definition used by the headless CLI (--run-transient) AND the SolverThread worker (the
// windowed shell's Run), so the two seams cannot drift (the lowerTransientSpec discipline):
//  - a WIDER pool SatTable ([0.4·Pe, min(6·Pe, 0.9·Pcrit)], 128 knots, EOS): the pool CLIMBS
//    under overload and the engine refuses POOL_RANGE rather than extrapolate, so the caller
//    spans the excursion (replaces the prep's [0.4, 1.6]·Pe seed table when it builds);
//  - the stage-1 capacity + turndown floor (evaluated once) and the Pe(Q)-inversion cycle
//    hook, IFF a compiled cycle spec is supplied (absent ⇒ sealed vessel; the engine badges
//    TRANSIENT_POOL_NO_CYCLE).
// `props` must outlive the returned dynamics (the hook captures it). CRYO_HAVE_COOLPROP only —
// a CoolProp-less build cannot run pool rigs at all (the prep guard already refuses).
// ============================================================================================
#pragma once

#ifdef CRYO_HAVE_COOLPROP

#include <functional>
#include <optional>
#include <string>

#include "cryo/plate/transient.hpp"  // PoolDynamics
#include "cryo/props.hpp"            // PropsAPI
#include "cryo/types.hpp"            // PlateSimInput / SystemSpec / SatTable

namespace cryostudio {

struct TransientPoolRunContext {
  std::optional<cryo::SatTable> table;  ///< engaged ⇒ replaces the prep's seed table
  cryo::plate::PoolDynamics dynamics;
  bool haveDynamics{false};             ///< true ⇒ pass &dynamics to runTransient
  std::string capacityLine;             ///< human-readable capacity summary ("" ⇒ none)
  bool cancelled{false};                ///< cooperative setup cancel; never also failed
  bool failed{false};
  std::string error;                    ///< set iff failed (capacity evaluation refused)
};

TransientPoolRunContext buildTransientPoolRunContext(
    cryo::PropsAPI& props, const cryo::PlateSimInput& plate,
    const std::optional<cryo::SystemSpec>& cycleSpec,
    const std::function<bool()>& shouldCancel = {},
    const std::function<void(const char*)>& onPhase = {});

}  // namespace cryostudio

#endif  // CRYO_HAVE_COOLPROP
