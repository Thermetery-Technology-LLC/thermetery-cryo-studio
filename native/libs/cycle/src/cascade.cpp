// ============================================================================================
// cascade.cpp — 1:1 transliteration of src/engine/cycle/cascade.ts.
//
// Line-locked against cascade.ts. Unknown/residual layout (4 + cap-tube tail), the coupled
// initial guess, mScaleL/H fixed scales, the residual/project closures, presweeps=2, the
// cascade-Q coupling, both loop decorations and the CASCADE_DT_INVERTED extra warning are
// transliterated verbatim; `double` everywhere; tagged-union dispatch maps to std::variant.
// ============================================================================================
#include "cryo/cycle/cascade.hpp"

#include <cmath>
#include <optional>
#include <variant>
#include <vector>

#include "cryo/cycle/captube.hpp"      // capTubeMassFlow
#include "cryo/cycle/constants.hpp"    // DEFAULT_CASCADE_SUBCOOL, MAX_ITERATIONS, PC_OVER_PE_MIN, ...
#include "cryo/cycle/hx.hpp"           // hxHeatFlow
#include "cryo/cycle/loopModel.hpp"    // evalCycleCore, capTubeConditions, pdewClamped, pressureBounds
#include "cryo/cycle/report.hpp"       // buildLoopResult, buildSystemResult, noEvalResult
#include "cryo/cycle/solverUtils.hpp"  // clamp, solveBounded, BoundedProblem

namespace cryo::cycle {

cryo::SystemResult solveCascade(const cryo::SystemSpec& spec, cryo::PropsAPI& props) {
  const cryo::LoopSpec& low = spec.loops[0];
  const cryo::LoopSpec& high = spec.loops[1];
  const double UAcasc = spec.cascadeHX->UA;  // presence validated in cycle.cpp
  const cryo::EvaporatorSpec& evapL = *low.evaporator;
  const cryo::CondenserParams& condH = *high.condenser;
  const std::string& fluidL = low.refrigerant;
  const std::string& fluidH = high.refrigerant;
  const double cascSub = low.cascadeSubcooling.value_or(DEFAULT_CASCADE_SUBCOOL);

  const PressureBounds bL = pressureBounds(props, fluidL);
  const PressureBounds bH = pressureBounds(props, fluidH);

  const cryo::ExpansionSpec& expL = low.expansion;
  const cryo::ExpansionSpec& expH = high.expansion;
  const bool capLon = std::holds_alternative<cryo::ExpansionCapTube>(expL);
  const bool capHon = std::holds_alternative<cryo::ExpansionCapTube>(expH);
  const double capLd = capLon ? std::get<cryo::ExpansionCapTube>(expL).diameter : 0;
  const double capLl = capLon ? std::get<cryo::ExpansionCapTube>(expL).length : 0;
  const double capHd = capHon ? std::get<cryo::ExpansionCapTube>(expH).diameter : 0;
  const double capHl = capHon ? std::get<cryo::ExpansionCapTube>(expH).length : 0;
  // Native-only suction-line HX lengths; absent ⇒ 0 ⇒ the π3 factor is inert.
  const double capLlhx =
      capLon ? std::get<cryo::ExpansionCapTube>(expL).lengthHX.value_or(0.0) : 0;
  const double capHlhx =
      capHon ? std::get<cryo::ExpansionCapTube>(expH).lengthHX.value_or(0.0) : 0;
  // E4/P4 flooded cycle exit (LOW loop only — the high stage's "evaporator" is the cascade HX,
  // never an imposedLoad node): flooded + accumulator pins the low-stage suction to SATURATED
  // VAPOR (x = 1, superheat = 0), bypassing the TXV setpoint; superheat = 0 routes
  // evalCycleCore into its existing saturated branch. Read ONLY from the imposedLoad
  // evaporator's `flooded == true` — absent (or false) keeps every pre-existing cycle
  // byte-identical. Cap-tube low loops keep their superheat-float unknown untouched
  // (flooded is inert for them, D-P4-1; see singleStage.cpp for the full rationale).
  const bool floodedL =
      std::holds_alternative<cryo::EvaporatorImposedLoad>(evapL) &&
      std::get<cryo::EvaporatorImposedLoad>(evapL).flooded.value_or(false);
  const double shLfix =
      floodedL ? 0
      : std::holds_alternative<cryo::ExpansionTxv>(expL)
          ? std::get<cryo::ExpansionTxv>(expL).superheat
          : 0;
  const double shHfix =
      std::holds_alternative<cryo::ExpansionTxv>(expH) ? std::get<cryo::ExpansionTxv>(expH).superheat : 0;

  const double lnGap = std::log(PC_OVER_PE_MIN);
  std::vector<double> lower = {std::log(bL.lo), std::log(bL.lo) + lnGap, std::log(bH.lo),
                               std::log(bH.lo) + lnGap};
  std::vector<double> upper = {std::log(bL.hi) - lnGap, std::log(bL.hi), std::log(bH.hi) - lnGap,
                               std::log(bH.hi)};
  std::vector<double> fdStep = {1e-4, 1e-4, 1e-4, 1e-4};
  int idxShL = -1;
  int idxShH = -1;
  if (capLon) {
    idxShL = static_cast<int>(lower.size());
    lower.push_back(SH_MIN);
    upper.push_back(SH_MAX);
    fdStep.push_back(0.02);
  }
  if (capHon) {
    idxShH = static_cast<int>(lower.size());
    lower.push_back(SH_MIN);
    upper.push_back(SH_MAX);
    fdStep.push_back(0.02);
  }
  const int n = static_cast<int>(lower.size());

  const bool imposedL = std::holds_alternative<cryo::EvaporatorImposedLoad>(evapL);
  const double Qchar =
      imposedL ? std::max(Q_CHAR_FLOOR, std::fabs(std::get<cryo::EvaporatorImposedLoad>(evapL).Q))
               : std::max(Q_CHAR_FLOOR, std::get<cryo::EvaporatorThermal>(evapL).UA * 10);

  const auto coreLAt = [&](const std::vector<double>& x) -> CycleCore {
    return evalCycleCore(props, fluidL, low.compressor, std::exp(x[0]), std::exp(x[1]),
                         capLon ? x[static_cast<std::size_t>(idxShL)] : shLfix,
                         cascSub, low.lines, low.evapDP.value_or(0), capLlhx);
  };
  const auto coreHAt = [&](const std::vector<double>& x) -> CycleCore {
    return evalCycleCore(props, fluidH, high.compressor, std::exp(x[2]), std::exp(x[3]),
                         capHon ? x[static_cast<std::size_t>(idxShH)] : shHfix, condH.subcooling,
                         high.lines, high.evapDP.value_or(0), capHlhx);
  };

  // --- Initial guess ---------------------------------------------------------
  const double TcritH = props.Tcrit(fluidH);
  const double TcritL = props.Tcrit(fluidL);
  const double TminL = props.Tmin(fluidL);
  const double TminH = props.Tmin(fluidH);

  const double TcH0 = std::min(condH.mediumInletT + 10, TcritH - 3);
  double TeL0 = !imposedL ? std::get<cryo::EvaporatorThermal>(evapL).mediumInletT - 10 : 233.15;
  TeL0 = clamp(TeL0, TminL + 5, TcH0 - 15);
  const double Tmid = 0.5 * (TeL0 + TcH0);
  const double TcL0 = clamp(Tmid + 3, TeL0 + 5, TcritL - 3);
  const double TeH0 = clamp(Tmid - 3, TminH + 5, TcH0 - 5);

  const double PeL0 = pdewClamped(props, fluidL, TeL0, bL.lo, bL.hi / (PC_OVER_PE_MIN + 0.03));
  const double PcL0 = pdewClamped(props, fluidL, TcL0, PeL0 * (PC_OVER_PE_MIN + 0.03), bL.hi);
  const double PeH0 = pdewClamped(props, fluidH, TeH0, bH.lo, bH.hi / (PC_OVER_PE_MIN + 0.03));
  const double PcH0 = pdewClamped(props, fluidH, TcH0, PeH0 * (PC_OVER_PE_MIN + 0.03), bH.hi);
  std::vector<double> x0 = {std::log(PeL0), std::log(PcL0), std::log(PeH0), std::log(PcH0)};
  if (capLon) x0.push_back(5);
  if (capHon) x0.push_back(5);

  // Fixed mass-flow residual scales (deterministic, from the initial guess).
  double mScaleL = std::max(1e-9, low.compressor.displacement * low.compressor.speed * 5);
  double mScaleH = std::max(1e-9, high.compressor.displacement * high.compressor.speed * 5);
  try {
    if (capLon) mScaleL = std::max(1e-9, coreLAt(x0).mdot);
    if (capHon) mScaleH = std::max(1e-9, coreHAt(x0).mdot);
  } catch (const cryo::PropsError&) {
  }

  BoundedProblem problem;
  problem.n = n;
  problem.lower = lower;
  problem.upper = upper;
  problem.fdStep = fdStep;
  problem.residuals =
      [&](const std::vector<double>& x) -> std::optional<std::vector<double>> {
    CycleCore coreL;
    CycleCore coreH;
    try {
      coreL = coreLAt(x);
      coreH = coreHAt(x);
    } catch (const cryo::PropsError&) {
      return std::nullopt;
    }
    const double QeL =
        imposedL ? std::get<cryo::EvaporatorImposedLoad>(evapL).Q
                 : hxHeatFlow(std::get<cryo::EvaporatorThermal>(evapL).UA,
                              std::get<cryo::EvaporatorThermal>(evapL).mediumFlowCapacity,
                              std::get<cryo::EvaporatorThermal>(evapL).mediumInletT - coreL.TsatE);
    const double Qcasc = UAcasc * (coreL.TsatC - coreH.TsatE);
    const double QcH =
        hxHeatFlow(condH.UA, condH.mediumFlowCapacity, coreH.TsatC - condH.mediumInletT);
    std::vector<double> r = {
        (coreL.Qevap - QeL) / Qchar,
        (coreL.Qcond - Qcasc) / Qchar,
        (coreH.Qevap - coreL.Qcond) / Qchar,
        (coreH.Qcond - QcH) / Qchar,
    };
    if (capLon || capHon) {
      try {
        if (capLon) {
          const CapTubeConditions ct = capTubeConditions(props, fluidL, coreL);
          const double mTube =
              capTubeMassFlow(capLd, capLl, capLlhx, ct.rho3, ct.Pin, ct.Pout, ct.subcool);
          r.push_back((mTube - coreL.mdot) / mScaleL);
        }
        if (capHon) {
          const CapTubeConditions ct = capTubeConditions(props, fluidH, coreH);
          const double mTube =
              capTubeMassFlow(capHd, capHl, capHlhx, ct.rho3, ct.Pin, ct.Pout, ct.subcool);
          r.push_back((mTube - coreH.mdot) / mScaleH);
        }
      } catch (const cryo::PropsError&) {
        return std::nullopt;
      }
    }
    return r;
  };
  problem.project = [&](std::vector<double>& x) -> void {
    if (x[1] < x[0] + lnGap) x[1] = x[0] + lnGap;
    if (x[3] < x[2] + lnGap) x[3] = x[2] + lnGap;
  };

  SolveOptions solveOpts;
  solveOpts.maxIterations = MAX_ITERATIONS;
  solveOpts.tol = SOLVE_TOL;
  solveOpts.presweeps = 2;
  const SolveOutcome outcome = solveBounded(problem, x0, solveOpts);
  if (outcome.r.empty()) return noEvalResult(outcome);

  // Decoration at the best point found (props calls hit the per-solve cache).
  const CycleCore coreL = coreLAt(outcome.x);
  const CycleCore coreH = coreHAt(outcome.x);
  const double cascadeQ = UAcasc * (coreL.TsatC - coreH.TsatE);

  LoopBuildOpts lowOpts;
  lowOpts.isCascadeLow = true;
  lowOpts.isCaptube = capLon;
  // Warning honesty (singleStage.cpp mirror): NEGATIVE/HIGH_SUPERHEAT_LIMIT arise
  // exclusively from these cap-tube pinned-bound flags. A flooded TXV low loop never creates
  // the superheat unknown, and cap-tube low loops keep it honestly live (flooded is inert
  // for them, D-P4-1) — nothing to gate.
  lowOpts.shPinnedLow = capLon && outcome.x[static_cast<std::size_t>(idxShL)] <= SH_MIN + 1e-3;
  lowOpts.shPinnedHigh = capLon && outcome.x[static_cast<std::size_t>(idxShL)] >= SH_MAX - 1e-3;
  const cryo::LoopResult lowResult = buildLoopResult(props, low, coreL, lowOpts);

  LoopBuildOpts highOpts;
  highOpts.isCascadeLow = false;
  highOpts.isCaptube = capHon;
  highOpts.shPinnedLow = capHon && outcome.x[static_cast<std::size_t>(idxShH)] <= SH_MIN + 1e-3;
  highOpts.shPinnedHigh = capHon && outcome.x[static_cast<std::size_t>(idxShH)] >= SH_MAX - 1e-3;
  const cryo::LoopResult highResult = buildLoopResult(props, high, coreH, highOpts);

  std::vector<cryo::SimWarning> extraSystemWarnings;
  if (cascadeQ <= 0) {
    cryo::SimWarning w;
    w.code = "CASCADE_DT_INVERTED";
    w.severity = cryo::WarningSeverity::Warning;
    w.message =
        "Cascade HX temperature difference is non-positive at the solution — low-stage condensing "
        "is not above high-stage evaporating temperature";
    extraSystemWarnings.push_back(w);
  }

  SystemBuildArgs sargs;
  sargs.loops = {lowResult, highResult};
  sargs.outcome = outcome;
  sargs.cascadeQ = cascadeQ;
  sargs.extraSystemWarnings = extraSystemWarnings;
  return buildSystemResult(sargs);
}

}  // namespace cryo::cycle
