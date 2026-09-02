// ============================================================================================
// transient_pool_context.cpp — see transient_pool_context.hpp.
// ============================================================================================
#ifdef CRYO_HAVE_COOLPROP

#include "transient_pool_context.hpp"

#include <algorithm>
#include <cstdio>
#include <vector>

#include "cryo/coupled/transient_pool.hpp"  // capacity + Pe(Q) inversion (D-E9β-6)

namespace cryostudio {

TransientPoolRunContext buildTransientPoolRunContext(
    cryo::PropsAPI& props, const cryo::PlateSimInput& plate,
    const std::optional<cryo::SystemSpec>& cycleSpec,
    const std::function<bool()>& shouldCancel,
    const std::function<void(const char*)>& onPhase) {
  TransientPoolRunContext out;
  if (plate.wettedMode != cryo::WettedMode::FloodedPool || !plate.flooded.has_value())
    return out;  // the engine refuses dynamic on non-pool rigs — nothing to build here
  const auto cancelled = [&]() { return shouldCancel && shouldCancel(); };
  const auto phase = [&](const char* note) {
    if (onPhase) onPhase(note);
  };
  if (cancelled()) {
    out.cancelled = true;
    return out;
  }
  phase("building dynamic-pool property table...");
  if (cancelled()) {
    out.cancelled = true;
    return out;
  }
  const double Pe = plate.flooded->pressure;
  // 6·Pe: an OVERLOADED pool climbs until its T_sat chases the plate temperature (the duty
  // collapses as the superheat closes), which for a deep-cryo seed can be several times the
  // seed pressure — span the excursion so the honest climb-and-recover story fits inside the
  // table instead of aborting POOL_RANGE mid-overload. Still capped below the critical region.
  double hi = 6.0 * Pe;
  try {
    hi = std::min(hi, 0.9 * props.Pcrit(plate.flooded->refrigerant));
  } catch (...) {
    // keep 6·Pe — buildSatTable refuses on its own if the span is unusable
  }
  if (cancelled()) {
    out.cancelled = true;
    return out;
  }
  std::vector<cryo::SimWarning> tw;
  cryo::SatTable wide = cryo::buildSatTable(props, plate.flooded->refrigerant, 0.4 * Pe, hi, 128,
                                            tw, cryo::SatTableColumns::Eos);
  if (cancelled()) {
    out.cancelled = true;
    return out;
  }
  if (!wide.P.empty()) out.table = std::move(wide);
  if (cycleSpec.has_value()) {
    const cryo::coupled::TransientLoopCapacity cap =
        cryo::coupled::evaluateTransientLoopCapacity(*cycleSpec, props, shouldCancel, onPhase);
    if (cap.cancelled || cancelled()) {
      out.table.reset();
      out.cancelled = true;
      return out;
    }
    if (!cap.ok) {
      out.failed = true;
      out.error = "dynamic pool capacity evaluation failed — " + cap.error;
      return out;
    }
    char buf[160];
    std::snprintf(buf, sizeof(buf),
                  "dynamic pool — stage-1 capacity x = %.1f W (%s), turndown floor = %.2f W",
                  cap.capacityW, cap.bounded ? "bounded" : "unbounded", cap.turndownFloorW);
    out.capacityLine = buf;
    out.dynamics.capacityW = cap.capacityW;
    out.dynamics.turndownFloorW = cap.turndownFloorW;
    cryo::PropsAPI* p = &props;
    const cryo::SystemSpec spec = *cycleSpec;
    out.dynamics.cycleEval = [p, spec, cap](double Ppool, double warmQ) {
      const cryo::coupled::TransientCycleDraw d = cryo::coupled::evalCyclePumpAtPoolPressure(
          spec, *p, Ppool, warmQ, cap.turndownFloorW, cap.capacityW);
      cryo::plate::PoolCycleEval ev;
      ev.ok = d.ok;
      ev.QevapW = d.QevapW;
      ev.mdotKgS = d.mdotKgS;
      return ev;
    };
  }
  out.haveDynamics = true;
  return out;
}

}  // namespace cryostudio

#endif  // CRYO_HAVE_COOLPROP
