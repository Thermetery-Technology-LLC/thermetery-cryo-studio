// ============================================================================================
// singleStage.cpp — 1:1 transliteration of src/engine/cycle/singleStage.ts.
//
// Line-locked against singleStage.ts. Unknown/residual layout, Qchar scale, the initial-guess
// construction, the mScale fixed scale, the BoundedProblem residual/project closures, presweeps=1,
// and the decoration at the best point are transliterated verbatim; `double` everywhere.
// The TS `expansion.kind` / `evap.mode` tagged-union dispatch maps to std::variant queries.
//
// v0.7 (probe-efficiency change set): an optional WARM-START `seed` may replace the cold initial
// guess and skip the mandatory pre-sweep. See cryo/cycle/seed.hpp for the contract; the
// accept-or-rerun-cold rule is implemented at the `solveBounded` call site below.
// ============================================================================================
#include "cryo/cycle/singleStage.hpp"

#include <cmath>
#include <optional>
#include <variant>
#include <vector>

#include "cryo/cycle/captube.hpp"      // capTubeMassFlow
#include "cryo/cycle/constants.hpp"    // MAX_ITERATIONS, PC_OVER_PE_MIN, Q_CHAR_FLOOR, SH_*, SOLVE_TOL
#include "cryo/cycle/hx.hpp"           // hxHeatFlow
#include "cryo/cycle/loopModel.hpp"    // evalCycleCore, capTubeConditions, pdewClamped, pressureBounds
#include "cryo/cycle/report.hpp"       // buildLoopResult, buildSystemResult, noEvalResult
#include "cryo/cycle/seed.hpp"         // stashSystemSeed
#include "cryo/cycle/solverUtils.hpp"  // clamp, clampProjectPoint, solveBounded, BoundedProblem

namespace cryo::cycle {

cryo::SystemResult solveSingleStage(const cryo::SystemSpec& spec, cryo::PropsAPI& props,
                                    const std::optional<cryo::SystemSeed>& seed) {
  const cryo::LoopSpec& loop = spec.loops[0];
  const cryo::CondenserParams& cond = *loop.condenser;  // presence validated in cycle.cpp
  const cryo::EvaporatorSpec& evap = *loop.evaporator;
  const std::string& fluid = loop.refrigerant;
  const cryo::CompressorParams& comp = loop.compressor;

  const PressureBounds bounds = pressureBounds(props, fluid);
  const cryo::ExpansionSpec& expansion = loop.expansion;
  const bool isCaptube = std::holds_alternative<cryo::ExpansionCapTube>(expansion);
  const double capD = isCaptube ? std::get<cryo::ExpansionCapTube>(expansion).diameter : 0;
  const double capL = isCaptube ? std::get<cryo::ExpansionCapTube>(expansion).length : 0;
  // Native-only suction-line HX length; absent ⇒ 0 ⇒ the π3 factor is inert.
  const double capLhx =
      isCaptube ? std::get<cryo::ExpansionCapTube>(expansion).lengthHX.value_or(0.0) : 0;
  // E4/P4 flooded cycle exit: a flooded evaporator + suction accumulator pins the compressor
  // suction state to SATURATED VAPOR (x = 1, superheat = 0) and BYPASSES the TXV superheat
  // setpoint. Feeding superheat = 0 routes evalCycleCore into its existing saturated branch
  // (superheat < SAT_EPS_K ⇒ Q = 1 props). Read ONLY from the imposedLoad evaporator's
  // `flooded == true` — absent (or false) keeps every pre-existing cycle byte-identical.
  // Cap-tube loops keep their superheat-float unknown untouched: pinning it to 0 while
  // keeping the tube/compressor mass-flow residual would overdetermine the system (3
  // residuals, 2 unknowns), and dropping that residual would silently make the tube geometry
  // inert — structurally ambiguous, so the flooded pin applies to fixed-superheat (TXV)
  // loops only (D-P4-1; mirrors singleStage.ts).
  const bool flooded =
      std::holds_alternative<cryo::EvaporatorImposedLoad>(evap) &&
      std::get<cryo::EvaporatorImposedLoad>(evap).flooded.value_or(false);
  const double fixedSH =
      flooded ? 0
      : std::holds_alternative<cryo::ExpansionTxv>(expansion)
          ? std::get<cryo::ExpansionTxv>(expansion).superheat
          : 0;

  const double lnGap = std::log(PC_OVER_PE_MIN);
  const int n = isCaptube ? 3 : 2;
  std::vector<double> lower = {std::log(bounds.lo), std::log(bounds.lo) + lnGap};
  std::vector<double> upper = {std::log(bounds.hi) - lnGap, std::log(bounds.hi)};
  std::vector<double> fdStep = {1e-4, 1e-4};
  if (isCaptube) {
    lower.push_back(SH_MIN);
    upper.push_back(SH_MAX);
    fdStep.push_back(0.02);
  }

  const bool imposed = std::holds_alternative<cryo::EvaporatorImposedLoad>(evap);
  const double Qchar =
      imposed ? std::max(Q_CHAR_FLOOR, std::fabs(std::get<cryo::EvaporatorImposedLoad>(evap).Q))
              : std::max(Q_CHAR_FLOOR, std::get<cryo::EvaporatorThermal>(evap).UA * 10);

  const auto coreAt = [&](const std::vector<double>& x) -> CycleCore {
    return evalCycleCore(props, fluid, comp, std::exp(x[0]), std::exp(x[1]),
                         isCaptube ? x[2] : fixedSH, cond.subcooling, loop.lines,
                         loop.evapDP.value_or(0), capLhx);
  };

  // --- Initial guess ---------------------------------------------------------
  const double Tcrit = props.Tcrit(fluid);
  const double Tmin = props.Tmin(fluid);
  const double Tc0 = std::min(cond.mediumInletT + 10, Tcrit - 3);
  const double Pc0 = pdewClamped(props, fluid, Tc0, bounds.lo * PC_OVER_PE_MIN, bounds.hi);
  double Te0 = !imposed ? std::get<cryo::EvaporatorThermal>(evap).mediumInletT - 10
                        : cond.mediumInletT - 40;
  Te0 = clamp(Te0, Tmin + 5, Tc0 - 5);
  const double Pe0 = pdewClamped(props, fluid, Te0, bounds.lo, Pc0 / (PC_OVER_PE_MIN + 0.03));
  std::vector<double> x0 = {std::log(Pe0), std::log(Pc0)};
  if (isCaptube) x0.push_back(5);

  // Fixed mass-flow residual scale (deterministic, from the initial guess).
  double mScale = std::max(1e-9, comp.displacement * comp.speed * 5);
  if (isCaptube) {
    try {
      mScale = std::max(1e-9, coreAt(x0).mdot);
    } catch (const cryo::PropsError&) {
    }
  }

  BoundedProblem problem;
  problem.n = n;
  problem.lower = lower;
  problem.upper = upper;
  problem.fdStep = fdStep;
  problem.residuals =
      [&](const std::vector<double>& x) -> std::optional<std::vector<double>> {
    CycleCore core;
    try {
      core = coreAt(x);
    } catch (const cryo::PropsError&) {
      return std::nullopt;
    }
    const double Qe =
        imposed ? std::get<cryo::EvaporatorImposedLoad>(evap).Q
                : hxHeatFlow(std::get<cryo::EvaporatorThermal>(evap).UA,
                             std::get<cryo::EvaporatorThermal>(evap).mediumFlowCapacity,
                             std::get<cryo::EvaporatorThermal>(evap).mediumInletT - core.TsatE);
    const double Qc =
        hxHeatFlow(cond.UA, cond.mediumFlowCapacity, core.TsatC - cond.mediumInletT);
    std::vector<double> r = {(core.Qevap - Qe) / Qchar, (core.Qcond - Qc) / Qchar};
    if (isCaptube) {
      CapTubeConditions ct;
      try {
        ct = capTubeConditions(props, fluid, core);
      } catch (const cryo::PropsError&) {
        return std::nullopt;
      }
      const double mTube =
          capTubeMassFlow(capD, capL, capLhx, ct.rho3, ct.Pin, ct.Pout, ct.subcool);
      r.push_back((mTube - core.mdot) / mScale);
    }
    return r;
  };
  problem.project = [&](std::vector<double>& x) -> void {
    if (x[1] < x[0] + lnGap) x[1] = x[0] + lnGap;
  };

  // --- solve: cold (pre-swept) by default, warm-started when a usable seed is supplied ----------
  // The COLD path is untouched — same x0, same presweeps: 1 — so an absent/unusable seed is
  // byte-identical to pre-v0.7 (the frozen non-coupled goldens). NOTE mScale above stays derived
  // from x0 in BOTH paths on purpose: it scales the cap-tube residual, so re-deriving it from the
  // seed would redefine the residual vector and make "converged below SOLVE_TOL" mean something
  // different warm than cold (the accept test below compares the two).
  const auto coldSolve = [&]() -> SolveOutcome {
    SolveOptions coldOpts;
    coldOpts.maxIterations = MAX_ITERATIONS;
    coldOpts.tol = SOLVE_TOL;
    coldOpts.presweeps = 1;
    return solveBounded(problem, x0, coldOpts);
  };
  /** The seed as an unknown vector on this problem's box, or nullopt when unusable/non-evaluable. */
  const auto seedVector = [&]() -> std::optional<std::vector<double>> {
    if (!seed.has_value() || seed->loops.empty()) return std::nullopt;
    const cryo::SystemSeedLoop& s = seed->loops[0];
    if (!std::isfinite(s.Pe) || !(s.Pe > 0) || !std::isfinite(s.Pc) || !(s.Pc > 0))
      return std::nullopt;
    std::vector<double> xs = {std::log(s.Pe), std::log(s.Pc)};
    if (isCaptube)
      xs.push_back(s.superheat.has_value() && std::isfinite(*s.superheat) ? *s.superheat : 5);
    // CLAMPED, not rejected: an out-of-range but finite/positive pair lands on the SAME box
    // solveBounded clamps its own x0 onto, so an absurd seed degrades to a box-corner start (one
    // possibly-wasted solve) rather than being refused — correctness is carried by the accept test
    // below, never by the seed's plausibility. Only non-finite/non-positive values are refused above.
    clampProjectPoint(problem, xs);
    // "Evaluable" is checked HERE, before spending a solve: a non-evaluable seed would otherwise
    // send solveBounded into its quasi-random recovery scan, which is the cold path's job.
    if (!problem.residuals(xs).has_value()) return std::nullopt;
    return xs;
  };
  const std::optional<std::vector<double>> xSeed = seedVector();
  SolveOutcome outcome;
  if (!xSeed.has_value()) {
    outcome = coldSolve();
  } else {
    // presweeps: 0 — the seed IS the shaped guess. Accept only a CLEAN convergence (norm < SOLVE_TOL,
    // i.e. `converged`); anything looser (or non-evaluable-everywhere) is discarded and the entire
    // cold path is rerun, so no verdict — NO_CONVERGENCE, LOOSE_CONVERGENCE, or the coupled
    // feasibility oracle's reading of them — is ever softened by the presence of a seed.
    SolveOptions warmOpts;
    warmOpts.maxIterations = MAX_ITERATIONS;
    warmOpts.tol = SOLVE_TOL;
    warmOpts.presweeps = 0;
    SolveOutcome warm = solveBounded(problem, *xSeed, warmOpts);
    outcome = warm.converged ? std::move(warm) : coldSolve();
  }
  if (outcome.r.empty()) return noEvalResult(outcome);

  // Decoration at the best point found (props calls hit the per-solve cache).
  const CycleCore core = coreAt(outcome.x);
  LoopBuildOpts bopts;
  bopts.isCascadeLow = false;
  bopts.isCaptube = isCaptube;
  // Warning honesty for the bypassed setpoint: NEGATIVE_SUPERHEAT_LIMIT /
  // HIGH_SUPERHEAT_LIMIT arise exclusively from the cap-tube superheat unknown pinning at
  // its [SH_MIN, SH_MAX] bounds (the two flags below, gated on isCaptube in warnings). A
  // flooded TXV loop never creates that unknown, and cap-tube loops keep it honestly live
  // (flooded is inert for them, D-P4-1) — nothing to gate.
  bopts.shPinnedLow = isCaptube && outcome.x[2] <= SH_MIN + 1e-3;
  bopts.shPinnedHigh = isCaptube && outcome.x[2] >= SH_MAX - 1e-3;
  const cryo::LoopResult loopResult = buildLoopResult(props, loop, core, bopts);

  SystemBuildArgs sargs;
  sargs.loops = {loopResult};
  sargs.outcome = outcome;
  cryo::SystemResult result = buildSystemResult(sargs);
  // v0.7: hand the SOLVED unknown vector back for the next probe to warm-start from. Post-assigned
  // into the never-serialized SystemResult.solvedSeed (seed.hpp), so the result bytes are unchanged.
  cryo::SystemSeedLoop seedLoop;
  seedLoop.Pe = std::exp(outcome.x[0]);
  seedLoop.Pc = std::exp(outcome.x[1]);
  if (isCaptube) seedLoop.superheat = outcome.x[2];
  stashSystemSeed(result, cryo::SystemSeed{{seedLoop}});
  return result;
}

}  // namespace cryo::cycle
