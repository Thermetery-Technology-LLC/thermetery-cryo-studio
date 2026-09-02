// ============================================================================================
// cryo/coupled/transient_pool.hpp — E9/β quasi-static cycle evaluation for the dynamic-pool
// transient march (D-E9β-6). NATIVE-ONLY capability surface (the Vulkan-backend new-files
// precedent — no web twin exists or is planned; the web has no transient orchestration). It
// REUSES the mirrored coupled internals (cycleFeasible incl. the v0.6 LOOSE hardening,
// withImposedLoad, the stage-1 capacity/turndown searches) via the src-private
// coupled_internal.hpp — pure code motion, byte-proven by the coupled goldens.
//
// The two entry points feed cryo::plate::PoolDynamics:
//  - evaluateTransientLoopCapacity: the stage-1 x + turndown floor, evaluated ONCE at march
//    start on the STRICT feasibility predicate (the capacity honesty anchor).
//  - evalCyclePumpAtPoolPressure: Q_evap(P_pool) — the imposed cold-loop load whose solved
//    cycle sits at suction Pe(Q) = P_pool (Pe is monotone increasing in Q). Bracketed
//    bisection, warm-started, inversion tolerance |Pe − P_pool| ≤ 1e-3·P_pool (the RELAXED
//    mid-march tolerance). Determinism discipline (the v0.6 LOOSE knife-edge lesson): every
//    Pe the inversion READS comes from a solve passing the STRICT predicate; an infeasible
//    probe reads as Pe = +∞ (monotone). No DECISION boundary sits on the relaxed inversion —
//    the only regime decision (capacity-exceeded) compares against the stage-1 x. The domain
//    is clamped to [turndownFloor, capacity]: outside it the draw saturates at the boundary
//    operating point (below the floor the real machine short-cycles — recorded β
//    approximation).
// ============================================================================================
#pragma once

#include <functional>
#include <string>

#include "cryo/props.hpp"  // PropsAPI
#include "cryo/types.hpp"  // SystemSpec

namespace cryo::coupled {

struct TransientLoopCapacity {
  bool ok{false};
  bool cancelled{false};    ///< cooperative setup cancellation; error remains empty
  std::string error;        ///< set iff !ok && !cancelled (e.g. reference does not converge)
  double QrefW{0};          ///< the resolved reference load
  double capacityW{0};      ///< stage-1 x (strict predicate); the search cap when !bounded
  bool bounded{false};      ///< false ⇒ feasible even at the search cap
  double turndownFloorW{0};
};

using TransientCancelPredicate = std::function<bool()>;
using TransientSetupPhaseCallback = std::function<void(const char*)>;

/// Stage-1 capacity + turndown floor for the transient march (D-E9β-6). One deterministic
/// evaluation per march; the march compares each macro window's pool duty against capacityW.
/// `shouldCancel` is polled between cycle solves; cancellation returns `cancelled=true`,
/// `ok=false`, and an empty error. `onPhase` receives indeterminate-progress setup notes.
TransientLoopCapacity evaluateTransientLoopCapacity(const cryo::SystemSpec& cycleSpec,
                                                    cryo::PropsAPI& props,
                                                    const TransientCancelPredicate& shouldCancel = {},
                                                    const TransientSetupPhaseCallback& onPhase = {});

struct TransientCycleDraw {
  bool ok{false};
  double QevapW{0};    ///< heat the loop absorbs at the accepted operating point, W
  double mdotKgS{0};   ///< cold-loop mass flow there (feeds the Zivi x_char), kg/s
  double PeSolvedPa{0};        ///< the accepted operating point's suction pressure
  bool clampedAtCapacity{false};  ///< P_pool sits above Pe(capacity) — draw saturated at x
  bool clampedAtFloor{false};     ///< P_pool sits below Pe(floor) — draw saturated at the floor
};

/// Invert Pe(Q) = poolPressurePa on [turndownFloorW, capacityW] (see the header note).
/// `warmStartQW` seeds the bracket (the previous macro window's accepted Q); pass 0/NaN for a
/// mid-domain start. ok=false ⇒ no feasible operating point could be read anywhere in the
/// domain (the march treats the window as Q_pump = 0).
TransientCycleDraw evalCyclePumpAtPoolPressure(const cryo::SystemSpec& cycleSpec,
                                               cryo::PropsAPI& props, double poolPressurePa,
                                               double warmStartQW, double turndownFloorW,
                                               double capacityW);

}  // namespace cryo::coupled
