// ============================================================================================
// coupled_internal.hpp — src-PRIVATE shared internals of the coupled module (E9/β, D-E9β-6).
//
// PURE CODE MOTION out of coupled.cpp's anonymous namespace (the simulate_prep.hpp idiom): the
// mirrored feasibility policy (cycleFeasible incl. the v0.6 LOOSE hardening, anyPcPinned), the
// imposed-load spec override, the stage-1 capacity/turndown searches, and the reference
// resolution now live here so transient_pool.cpp (the NATIVE-ONLY quasi-static pool surface)
// reuses them without forking the mirrored arithmetic. The moved bodies are textually identical
// to the pre-β coupled.cpp code — the coupled goldens are the byte proof; any behavioral edit
// here is a bug. NOT a public header: the web twin (src/engine/coupled/index.ts) keeps these as
// module-internal functions, and publishing them would invite callers onto a mirrored surface.
// ============================================================================================
#pragma once

#include <cmath>
#include <cstddef>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <variant>

#include "cryo/cycle/cycle.hpp"      // solveSystem
#include "cryo/plate/solve_for.hpp"  // kSolveForPowerCapW
#include "cryo/props.hpp"            // PropsAPI
#include "cryo/types.hpp"            // SystemSpec, SystemResult

namespace cryo::coupled::detail {

// --- coupled feasibility policy (D-V5-3), mirror of index.ts -------------------------------------
inline constexpr std::size_t kColdLoopIndex = 0;    // adopted D-V5-7: the flooded evaporator rides loops[0].
inline constexpr double kPcCeilingFraction = 0.95;  // loopModel.ts:474 — the condensing-pressure bound.
inline constexpr double kPinTol = 1e-4;             // Pc-pin tolerance (cross-engine determinism guard).
inline constexpr double kSatTableLoFactor = 0.4;    // prepareFloodedRun RANGE: [0.4·Pe, 1.6·Pe], 128, 'eos'.
inline constexpr double kSatTableHiFactor = 1.6;
inline constexpr int kSatTableKnots = 128;
/// Stage-1 (cycle-only) bisection tolerance FLOOR, W (D-V6-1: the feasibility boundary is < 0.1 W
/// sharp, so 0.5 W is already at the physical resolution of the model). It is the sole tolerance for
/// the turndown floor (a small number — a few watts on the reference rigs — where an absolute 0.5 W is
/// already ~20 % relative, and a relative rule would resolve it far past any physical meaning).
inline constexpr double kStage1AbsW = 0.5;
/// Stage-1 CAPACITY bisection tolerance, RELATIVE to the ceiling (v0.7): width ≤ max(0.5 W, 5e-4·hi).
/// WHY relative: the capacity ceiling spans three decades across the reference rigs (≈329 W cascade,
/// ≈4799 W loop-generous single-stage), so a fixed 0.5 W spends log2(hi/0.5) bisections — 13 on the
/// cascade, 14 on the single-stage — to resolve a number reported to 0.1 W and consumed as a search
/// bound. 0.05 % of the ceiling is ≈0.16 W at 329 W and ≈2.4 W at 4799 W: still far finer than the
/// ≈1 W band the coupled tests assert, and it saves ~3–4 cycle solves per stage-1 run. Deterministic:
/// a fixed constant times the current bracket top — no adaptivity, no history.
inline constexpr double kStage1CapacityRel = 5e-4;

inline bool hasCode(const cryo::SystemResult& cyc, const char* code) {
  for (const cryo::SimWarning& w : cyc.warnings)
    if (w.code == code) return true;
  return false;
}

// anyPcPinned is the AUTHORITATIVE monotone boundary: any loop with Pc ≥ 0.95·Pcrit·(1 − PIN_TOL).
inline bool anyPcPinned(const cryo::SystemResult& cyc, cryo::PropsAPI& props) {
  for (const cryo::LoopResult& loop : cyc.loops)
    if (loop.Pc >= kPcCeilingFraction * props.Pcrit(loop.refrigerant) * (1 - kPinTol)) return true;
  return false;
}

// Raw `ok` is the least monotone signal (a backstop only); NEAR_CRITICAL_COND is deliberately NOT a
// gate (it is a soft 0.9·Pcrit precursor). D-V6-1 LOOSE hardening (adopted for DETERMINISM): also
// reject LOOSE_CONVERGENCE — a barely-converged solve (residual just under OK_RESIDUAL 1e-3) at a
// NO_CONVERGENCE capacity boundary is a CoolProp-guess-state knife-edge that makes the serialized
// loop.capacity non-reproducible; requiring residual < SOLVE_TOL puts the boundary on the sharp
// residual cliff (a true, state-insensitive Newton root). Mirror of index.ts.
inline bool cycleFeasible(const cryo::SystemResult& cyc, cryo::PropsAPI& props) {
  return cyc.ok && !hasCode(cyc, "LOOSE_CONVERGENCE") && !hasCode(cyc, "CASCADE_DT_INVERTED") &&
         !anyPcPinned(cyc, props);
}

// Build the overridden cycle spec: loops[kColdLoopIndex].evaporator = {imposedLoad, Qtotal, flooded}.
inline cryo::SystemSpec withImposedLoad(const cryo::SystemSpec& cycleSpec, double Qtotal) {
  cryo::SystemSpec spec2 = cycleSpec;
  if (kColdLoopIndex < spec2.loops.size()) {
    cryo::EvaporatorImposedLoad ev;
    ev.Q = Qtotal;
    ev.flooded = true;
    spec2.loops[kColdLoopIndex].evaporator = ev;
  }
  return spec2;
}

// Q_ref + the reference solve (D-V5.1-1; MAJOR-1 v0.5.1 review — SURVIVES v0.6 for reference
// resolution only), mirror of resolveReference (index.ts). imposedLoad: Q_ref = the imposed Q (exact,
// no solve). thermal / UA: solve as-given once and read loops[0].Qevap as Q_ref (feasible by
// construction); that solve's cold loop is the reference pool (returned so SeedPoolCache reuses it).
struct ReferenceCtx {
  double Qref{0};
  std::optional<cryo::SystemResult> referenceSolve;
};
inline ReferenceCtx resolveReference(const cryo::SystemSpec& cycleSpec, cryo::PropsAPI& props) {
  if (kColdLoopIndex < cycleSpec.loops.size()) {
    const std::optional<cryo::EvaporatorSpec>& evOpt = cycleSpec.loops[kColdLoopIndex].evaporator;
    if (evOpt.has_value()) {
      if (const auto* imp = std::get_if<cryo::EvaporatorImposedLoad>(&*evOpt))
        if (std::isfinite(imp->Q)) return {imp->Q, std::nullopt};
    }
  }
  cryo::SystemResult referenceSolve = cryo::cycle::solveSystem(cycleSpec, props);  // as-given
  double Qref = 0;
  if (kColdLoopIndex < referenceSolve.loops.size() &&
      std::isfinite(referenceSolve.loops[kColdLoopIndex].Qevap))
    Qref = referenceSolve.loops[kColdLoopIndex].Qevap;
  return {Qref, std::move(referenceSolve)};
}

// Stage-1 loop capacity ceiling x (D-V6-1). Seed feasible; bracket UPWARD to the pin; bisect on the
// BOOLEAN cycleFeasible predicate to a width of max(kStage1AbsW, kStage1CapacityRel·hi) (v0.7 —
// relative, floored at the old absolute). bounded false ⇒ feasible even at the search cap (not
// reported).
struct LoopCap {
  double x;
  bool bounded;
  bool cancelled{false};
};

inline bool cancellationRequested(const std::function<bool()>& shouldCancel) {
  return shouldCancel && shouldCancel();
}

/// Cancellation-aware stage-1 capacity search. The predicate is polled before and after every
/// potentially expensive cycle probe, so cancellation latency is bounded by one in-flight solve.
/// The two-argument overload below preserves the steady coupled solver's original behavior.
inline LoopCap loopCapacity(const std::function<bool(double)>& cycFeasibleAt, double Qref,
                            const std::function<bool()>& shouldCancel) {
  if (cancellationRequested(shouldCancel)) return {Qref, false, true};
  double lo = Qref;  // feasible (precondition)
  double hi = std::min(Qref * 2, cryo::plate::kSolveForPowerCapW);
  bool hiFeas = cycFeasibleAt(hi);
  if (cancellationRequested(shouldCancel)) return {lo, false, true};
  while (hiFeas && hi < cryo::plate::kSolveForPowerCapW) {
    if (cancellationRequested(shouldCancel)) return {lo, false, true};
    lo = hi;
    hi = std::min(hi * 2, cryo::plate::kSolveForPowerCapW);
    hiFeas = cycFeasibleAt(hi);
    if (cancellationRequested(shouldCancel)) return {lo, false, true};
  }
  if (hiFeas) return {cryo::plate::kSolveForPowerCapW, false};
  // v0.7 item 2: RELATIVE exit — width ≤ max(kStage1AbsW, kStage1CapacityRel·hi), i.e. 0.05 % of the
  // current bracket top, floored at the pre-v0.7 absolute 0.5 W. The ceiling spans three decades across
  // rigs, so a fixed 0.5 W over-resolves a high ceiling by ~4 bisections for no physical gain (see the
  // constant's doc). Same predicate, same bracket, same feasible-side landing — only the exit width.
  while (hi - lo > std::max(kStage1AbsW, kStage1CapacityRel * hi)) {
    if (cancellationRequested(shouldCancel)) return {lo, false, true};
    const double mid = 0.5 * (lo + hi);
    if (cycFeasibleAt(mid))
      lo = mid;
    else
      hi = mid;
    if (cancellationRequested(shouldCancel)) return {lo, false, true};
  }
  return {lo, true};  // lo = feasible side
}

inline LoopCap loopCapacity(const std::function<bool(double)>& cycFeasibleAt, double Qref) {
  return loopCapacity(cycFeasibleAt, Qref, std::function<bool()>{});
}

// Stage-1 turndown floor (D-V6-1) — the lower edge of the feasible cycle interval. Symmetric downward
// expansion by halving, then bisection. Returns the feasible side (a safe upper estimate).
//
// Keeps the ABSOLUTE kStage1AbsW exit (v0.7 made only the CAPACITY tolerance relative): the floor is a
// small number — single-digit watts on the reference rigs, and the downward expansion itself stops at
// kStage1AbsW — so 0.5 W is already ~20 % of it and a relative rule would both resolve it far past any
// physical meaning and interact with that expansion guard.
struct TurndownFloor {
  double x;
  bool cancelled{false};
};

/// Cancellation-aware stage-1 turndown search; see loopCapacity's cancellation contract.
inline TurndownFloor turndownFloorOf(const std::function<bool(double)>& cycFeasibleAt, double Qref,
                                     const std::function<bool()>& shouldCancel) {
  if (cancellationRequested(shouldCancel)) return {Qref, true};
  double hi = Qref;  // feasible (precondition)
  double lo = Qref * 0.5;
  bool loFeas = cycFeasibleAt(lo);
  if (cancellationRequested(shouldCancel)) return {hi, true};
  while (loFeas && lo > kStage1AbsW) {
    if (cancellationRequested(shouldCancel)) return {hi, true};
    hi = lo;
    lo = lo * 0.5;
    loFeas = cycFeasibleAt(lo);
    if (cancellationRequested(shouldCancel)) return {hi, true};
  }
  if (loFeas) return {lo, false};
  while (hi - lo > kStage1AbsW) {
    if (cancellationRequested(shouldCancel)) return {hi, true};
    const double mid = 0.5 * (lo + hi);
    if (cycFeasibleAt(mid))
      hi = mid;
    else
      lo = mid;
    if (cancellationRequested(shouldCancel)) return {hi, true};
  }
  return {hi, false};  // hi = feasible side = the floor
}

inline double turndownFloorOf(const std::function<bool(double)>& cycFeasibleAt, double Qref) {
  return turndownFloorOf(cycFeasibleAt, Qref, std::function<bool()>{}).x;
}

}  // namespace cryo::coupled::detail
