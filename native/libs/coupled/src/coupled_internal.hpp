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
inline constexpr double kStage1AbsW = 0.5;          // D-V6-1: stage-1 capacity + turndown-floor bisection tol.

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
// BOOLEAN cycleFeasible predicate. bounded false ⇒ feasible even at the search cap (not reported).
struct LoopCap {
  double x;
  bool bounded;
};
inline LoopCap loopCapacity(const std::function<bool(double)>& cycFeasibleAt, double Qref) {
  double lo = Qref;  // feasible (precondition)
  double hi = std::min(Qref * 2, cryo::plate::kSolveForPowerCapW);
  bool hiFeas = cycFeasibleAt(hi);
  while (hiFeas && hi < cryo::plate::kSolveForPowerCapW) {
    lo = hi;
    hi = std::min(hi * 2, cryo::plate::kSolveForPowerCapW);
    hiFeas = cycFeasibleAt(hi);
  }
  if (hiFeas) return {cryo::plate::kSolveForPowerCapW, false};
  while (hi - lo > kStage1AbsW) {
    const double mid = 0.5 * (lo + hi);
    if (cycFeasibleAt(mid))
      lo = mid;
    else
      hi = mid;
  }
  return {lo, true};  // lo = feasible side
}

// Stage-1 turndown floor (D-V6-1) — the lower edge of the feasible cycle interval. Symmetric downward
// expansion by halving, then bisection. Returns the feasible side (a safe upper estimate).
inline double turndownFloorOf(const std::function<bool(double)>& cycFeasibleAt, double Qref) {
  double hi = Qref;  // feasible (precondition)
  double lo = Qref * 0.5;
  bool loFeas = cycFeasibleAt(lo);
  while (loFeas && lo > kStage1AbsW) {
    hi = lo;
    lo = lo * 0.5;
    loFeas = cycFeasibleAt(lo);
  }
  if (loFeas) return lo;
  while (hi - lo > kStage1AbsW) {
    const double mid = 0.5 * (lo + hi);
    if (cycFeasibleAt(mid))
      hi = mid;
    else
      lo = mid;
  }
  return hi;  // hi = feasible side = the floor
}

}  // namespace cryo::coupled::detail
