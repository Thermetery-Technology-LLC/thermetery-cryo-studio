// ============================================================================================
// transient_pool.cpp — E9/β quasi-static cycle evaluation (see cryo/coupled/transient_pool.hpp).
// NATIVE-ONLY; reuses the mirrored coupled internals verbatim (coupled_internal.hpp).
// Deterministic by construction: fixed expansion factors, fixed tolerances, no clocks/random
// (coupled::determinism_guard scans this file).
// ============================================================================================
#include "cryo/coupled/transient_pool.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

#include "coupled_internal.hpp"
#include "cryo/cycle/cycle.hpp"

namespace cryo::coupled {

namespace {

constexpr double kInvRelTol = 1e-3;   // |Pe(Q) − P_pool| ≤ 1e-3·P_pool (relaxed, D-E9β-6)
constexpr double kBracketGrow = 1.5;  // deterministic bracket expansion factor
constexpr double kInf = std::numeric_limits<double>::infinity();

struct Probe {
  double Q{0};
  double Pe{kInf};  ///< +∞ ⇒ no STRICT operating point at this Q
  cryo::SystemResult sys;
  bool feasible{false};
};

Probe probeAt(const cryo::SystemSpec& cycleSpec, cryo::PropsAPI& props, double Q) {
  Probe p;
  p.Q = Q;
  p.sys = cryo::cycle::solveSystem(detail::withImposedLoad(cycleSpec, Q), props);
  if (detail::cycleFeasible(p.sys, props) && detail::kColdLoopIndex < p.sys.loops.size() &&
      std::isfinite(p.sys.loops[detail::kColdLoopIndex].Pe)) {
    p.Pe = p.sys.loops[detail::kColdLoopIndex].Pe;
    p.feasible = true;
  }
  return p;
}

TransientCycleDraw acceptDraw(const Probe& p, bool atCapacity, bool atFloor) {
  TransientCycleDraw d;
  d.ok = p.feasible;
  if (!p.feasible) return d;
  const cryo::LoopResult& cold = p.sys.loops[detail::kColdLoopIndex];
  d.QevapW = std::isfinite(cold.Qevap) ? cold.Qevap : p.Q;
  d.mdotKgS = std::isfinite(cold.massFlow) ? cold.massFlow : 0.0;
  d.PeSolvedPa = p.Pe;
  d.clampedAtCapacity = atCapacity;
  d.clampedAtFloor = atFloor;
  return d;
}

}  // namespace

TransientLoopCapacity evaluateTransientLoopCapacity(const cryo::SystemSpec& cycleSpec,
                                                    cryo::PropsAPI& props,
                                                    const TransientCancelPredicate& shouldCancel,
                                                    const TransientSetupPhaseCallback& onPhase) {
  TransientLoopCapacity out;
  const auto cancelled = [&]() { return shouldCancel && shouldCancel(); };
  const auto phase = [&](const char* note) {
    if (onPhase) onPhase(note);
  };
  if (cancelled()) {
    out.cancelled = true;
    return out;
  }
  phase("checking cycle reference...");
  const detail::ReferenceCtx ref = detail::resolveReference(cycleSpec, props);
  if (cancelled()) {
    out.cancelled = true;
    return out;
  }
  out.QrefW = ref.Qref;
  const std::function<bool(double)> cycFeasibleAt = [&](double Qtotal) -> bool {
    return detail::cycleFeasible(
        cryo::cycle::solveSystem(detail::withImposedLoad(cycleSpec, Qtotal), props), props);
  };
  if (!(std::isfinite(ref.Qref) && ref.Qref > 0)) {
    out.error = "the attached cycle does not converge at its reference load";
    return out;
  }
  const bool referenceFeasible = cycFeasibleAt(ref.Qref);
  if (cancelled()) {
    out.cancelled = true;
    return out;
  }
  if (!referenceFeasible) {
    out.error = "the attached cycle does not converge at its reference load";
    return out;
  }
  phase("finding loop capacity...");
  const detail::LoopCap cap = detail::loopCapacity(cycFeasibleAt, ref.Qref, shouldCancel);
  if (cap.cancelled || cancelled()) {
    out.cancelled = true;
    return out;
  }
  out.capacityW = cap.x;
  out.bounded = cap.bounded;
  phase("finding loop turndown floor...");
  const detail::TurndownFloor floor =
      detail::turndownFloorOf(cycFeasibleAt, ref.Qref, shouldCancel);
  if (floor.cancelled || cancelled()) {
    out.cancelled = true;
    return out;
  }
  out.turndownFloorW = floor.x;
  out.ok = true;
  return out;
}

TransientCycleDraw evalCyclePumpAtPoolPressure(const cryo::SystemSpec& cycleSpec,
                                               cryo::PropsAPI& props, double poolPressurePa,
                                               double warmStartQW, double turndownFloorW,
                                               double capacityW) {
  TransientCycleDraw fail;
  if (!(poolPressurePa > 0) || !std::isfinite(poolPressurePa)) return fail;
  const double loQ = std::max(std::isfinite(turndownFloorW) ? turndownFloorW : 1.0, 1.0);
  const double hiQ = std::max(std::isfinite(capacityW) ? capacityW : loQ, loQ);

  double Q0 = warmStartQW;
  if (!(Q0 > 0) || !std::isfinite(Q0)) Q0 = 0.5 * (loQ + hiQ);
  Q0 = std::min(std::max(Q0, loQ), hiQ);

  // Domain-edge probes are resolved lazily; the warm probe usually brackets in a step or two.
  Probe pw = probeAt(cycleSpec, props, Q0);

  // Establish [pl, ph] with Pe(pl) ≤ P ≤ Pe(ph) inside [loQ, hiQ]. An infeasible probe reads
  // Pe = +∞ (monotone: it pushes the search DOWN, exactly like a too-high suction).
  Probe pl = pw;
  Probe ph = pw;
  if (pw.Pe < poolPressurePa) {
    // Need more load. Expand up toward the capacity.
    while (ph.Q < hiQ && ph.Pe < poolPressurePa) {
      pl = ph;
      const double q = std::min(std::max(ph.Q * kBracketGrow, ph.Q + detail::kStage1AbsW), hiQ);
      ph = probeAt(cycleSpec, props, q);
    }
    if (ph.Pe < poolPressurePa) {
      // Even the capacity operating point sits below the pool pressure: the loop pumps its
      // ceiling draw (the D-E9β-6 domain clamp).
      return acceptDraw(ph.feasible ? ph : pl, /*atCapacity=*/true, /*atFloor=*/false);
    }
  } else {
    // Too much load (or infeasible). Shrink down toward the floor.
    while (pl.Q > loQ && !(pl.Pe <= poolPressurePa)) {
      ph = pl;
      const double q = std::max(std::min(pl.Q / kBracketGrow, pl.Q - detail::kStage1AbsW), loQ);
      pl = probeAt(cycleSpec, props, q);
    }
    if (!(pl.Pe <= poolPressurePa)) {
      // The pool sits below even the floor operating point: the draw saturates at the floor
      // (the real machine would short-cycle — recorded β approximation).
      return acceptDraw(pl.feasible ? pl : ph, /*atCapacity=*/false, /*atFloor=*/true);
    }
  }

  // Bisection on the monotone Pe(Q). Track the best feasible probe by |Pe − P|.
  Probe best = pl.feasible ? pl : ph;
  const auto consider = [&](const Probe& p) {
    if (!p.feasible) return;
    if (!best.feasible ||
        std::abs(p.Pe - poolPressurePa) < std::abs(best.Pe - poolPressurePa))
      best = p;
  };
  consider(ph);
  while (ph.Q - pl.Q > detail::kStage1AbsW &&
         std::abs(best.Pe - poolPressurePa) > kInvRelTol * poolPressurePa) {
    const double mid = 0.5 * (pl.Q + ph.Q);
    Probe pm = probeAt(cycleSpec, props, mid);
    consider(pm);
    if (pm.Pe <= poolPressurePa) pl = pm;
    else ph = pm;
  }
  if (!best.feasible) return fail;
  return acceptDraw(best, false, false);
}

}  // namespace cryo::coupled
