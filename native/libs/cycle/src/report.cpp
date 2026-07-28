// ============================================================================================
// report.cpp — 1:1 transliteration of src/engine/cycle/report.ts.
//
// Line-locked against report.ts. buildLoopResult, buildSystemResult, the M11.3
// marchSegmentedRoles decoration (mirroring the loopModel pass-2 inlet constructions with the
// mdot0-from-compressorFlow anchor), the profile attach, the charge hand-off, and the terminal
// noEvalResult / errorResult constructors are transliterated verbatim; `double` everywhere.
// Message text (toExponential) is report-only (never gated).
// ============================================================================================
#include "cryo/cycle/report.hpp"

#include <cmath>
#include <cstdio>
#include <limits>
#include <variant>

#include "cryo/cycle/charge.hpp"        // computeCharge, SegmentMarches
#include "cryo/cycle/compressor.hpp"    // compressorFlow
#include "cryo/cycle/constants.hpp"     // OK_RESIDUAL, SAT_EPS_K, SOLVE_TOL
#include "cryo/cycle/lineSegments.hpp"  // marchLine
#include "cryo/cycle/warnings.hpp"      // loopWarnings

namespace cryo::cycle {

namespace {

// report.ts:29-31 — a line participates only when it has developed length.
const cryo::LineSpec* activeLine(const std::optional<cryo::LineSpec>& line) {
  return line.has_value() && line->length > 0 ? &(*line) : nullptr;
}

bool hasSegments(const cryo::LineSpec* line) {
  return line != nullptr && line->segments.has_value() && !line->segments->empty();
}

// Report-only formatting: JS Number.toExponential(digits) → "d.dddde±dd".
std::string toExponential(double v, int digits) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.*e", digits, v);
  return std::string(buf);
}

// report.ts:41-167 — run marchLine once per segmented role at the converged `core`,
// reconstructing each role's inlet exactly as the loopModel pass-2 splice site does.
SegmentMarches marchSegmentedRoles(cryo::PropsAPI& props, const cryo::LoopSpec& spec,
                                   const CycleCore& core) {
  SegmentMarches out;
  if (!spec.lines.has_value()) return out;

  const std::string& fluid = spec.refrigerant;
  const cryo::CompressorParams& comp = spec.compressor;
  const double Pe = core.Pe;
  const double Pc = core.Pc;

  // PropsError-guarded viscosity, decoration-only (no re-flag; identical fallback VALUE only).
  const auto muOr = [&](double fallback, const std::string& n1, double v1, const std::string& n2,
                        double v2) -> double {
    try {
      return props.props("V", n1, v1, n2, v2, fluid);
    } catch (const cryo::PropsError&) {
      return fallback;
    }
  };

  const cryo::LineSpec* suction = activeLine(spec.lines->suction);
  const cryo::LineSpec* discharge = activeLine(spec.lines->discharge);
  const cryo::LineSpec* liquid = activeLine(spec.lines->liquid);
  const cryo::LineSpec* twoPhase = activeLine(spec.lines->twoPhase);

  // mdot⁰ (pass-1 compressor flow at ΔP = 0) drives the suction/discharge march.
  const bool needMdot0 = hasSegments(suction) || hasSegments(discharge);
  double rhoEo = core.rho1;
  double hEo = core.hEvapOut;
  double mdot0 = core.mdot;
  const bool satEo = core.superheat < SAT_EPS_K;
  if (needMdot0) {
    hEo = core.hEvapOut;
    rhoEo = satEo ? props.props("D", "P", Pe, "Q", 1, fluid)
                  : props.props("D", "P", Pe, "T", core.TevapOut, fluid);
    mdot0 = compressorFlow(comp, Pe, Pc, rhoEo).mdot;
  }

  // ---- Suction (downstream from the evaporator outlet, mdot⁰) --------------
  if (hasSegments(suction)) {
    const double muEo = satEo ? muOr(VAPOR_MU_FALLBACK, "P", Pe, "Q", 1)
                              : muOr(VAPOR_MU_FALLBACK, "P", Pe, "T", core.TevapOut);
    LineMarchOpts opts;
    opts.vaporMuFallback = VAPOR_MU_FALLBACK;
    opts.liquidMuFallback = LIQUID_MU_FALLBACK;
    opts.pFloorFrac = SUCTION_P1_FLOOR;
    opts.heatGain = suction->heatGain;
    out.suction = marchLine(props, fluid, LineRole::Suction, mdot0, *suction->segments,
                            {Pe, hEo, rhoEo, muEo}, opts);
  }

  // ---- Discharge (against flow from the condenser inlet, mdot⁰) ------------
  if (hasSegments(discharge)) {
    const double h2sEst = props.props("H", "P", Pc, "S", core.s1, fluid);
    const double h2Est =
        core.h1 + ((h2sEst - core.h1) / comp.etaIsentropic) * (1 - comp.heatLossFraction);
    const double rho2Est = props.props("D", "P", Pc, "H", h2Est, fluid);
    const double mu2Est = muOr(VAPOR_MU_FALLBACK, "P", Pc, "H", h2Est);
    LineMarchOpts opts;
    opts.vaporMuFallback = VAPOR_MU_FALLBACK;
    opts.liquidMuFallback = LIQUID_MU_FALLBACK;
    out.discharge = marchLine(props, fluid, LineRole::Discharge, mdot0, *discharge->segments,
                              {Pc, h2Est, rho2Est, mu2Est}, opts);
  }

  // ---- Liquid (downstream from the condenser outlet, converged mdot) -------
  if (hasSegments(liquid)) {
    const bool satC = core.subcooling < SAT_EPS_K;
    const double mu3 = satC ? muOr(LIQUID_MU_FALLBACK, "P", Pc, "Q", 0)
                            : muOr(LIQUID_MU_FALLBACK, "P", Pc, "T", core.T3);
    LineMarchOpts opts;
    opts.vaporMuFallback = VAPOR_MU_FALLBACK;
    opts.liquidMuFallback = LIQUID_MU_FALLBACK;
    out.liquid = marchLine(props, fluid, LineRole::Liquid, core.mdot, *liquid->segments,
                           {Pc, core.h3, core.rho3, mu3}, opts);
  }

  // ---- Two-phase (against flow from the evaporator inlet, converged mdot) ---
  if (hasSegments(twoPhase)) {
    const double rhoF = props.props("D", "P", Pe, "Q", 0, fluid);
    const double muF = muOr(LIQUID_MU_FALLBACK, "P", Pe, "Q", 0);
    LineMarchOpts opts;
    opts.vaporMuFallback = VAPOR_MU_FALLBACK;
    opts.liquidMuFallback = LIQUID_MU_FALLBACK;
    out.twoPhase = marchLine(props, fluid, LineRole::TwoPhase, core.mdot, *twoPhase->segments,
                             {Pe, core.h4, rhoF, muF}, opts);
  }

  return out;
}

}  // namespace

// report.ts:176-308
cryo::LoopResult buildLoopResult(cryo::PropsAPI& props, const cryo::LoopSpec& spec,
                                 const CycleCore& core, const LoopBuildOpts& opts) {
  const double Pcrit = props.Pcrit(spec.refrigerant);
  const DecoratedPoints dp = buildStatePoints(
      props, spec.refrigerant, core,
      opts.isCascadeLow ? "Cascade HX outlet (liquid)" : "Condenser outlet");
  const double T2 = dp.T2;

  // Liquid-line flash detection — decoration time only.
  bool liquidLineFlash = false;
  if (core.lineDrops.has_value() && core.lineDrops->liquid > 0) {
    try {
      const double hSatExit =
          props.props("H", "P", core.Pc - core.lineDrops->liquid, "Q", 0, spec.refrigerant);
      liquidLineFlash = core.h3 > hSatExit;
    } catch (const cryo::PropsError&) {
    }
  }

  LoopWarningArgs wargs;
  wargs.Pe = core.Pe;
  wargs.Pc = core.Pc;
  wargs.pressureRatio = core.pressureRatio;
  wargs.dischargeT = T2;
  wargs.Pcrit = Pcrit;
  wargs.etaVolEff = core.etaVolEff;
  wargs.isCaptube = opts.isCaptube;
  wargs.shPinnedLow = opts.shPinnedLow;
  wargs.shPinnedHigh = opts.shPinnedHigh;
  // Derived from the spec (not plumbed through LoopBuildOpts) so no call site can forget it.
  if (const auto* ct = std::get_if<cryo::ExpansionCapTube>(&spec.expansion)) {
    wargs.slhxActive = ct->lengthHX.value_or(0.0) > 0.0;
  }
  // E10γ: the wet-suction detection rides the solved core (loopModel.cpp computes it only on
  // reverse transfer); gated on slhxActive so an inactive SLHX can never surface it.
  wargs.slhxWetSuction = wargs.slhxActive && core.slhxWetSuction;
  wargs.lineDrops = core.lineDrops;
  wargs.liquidLineFlash = liquidLineFlash;
  wargs.viscosityFallback = core.viscosityFallback;
  const std::vector<cryo::SimWarning> warnings = loopWarnings(wargs);

  cryo::LoopResult result;
  result.loopId = spec.id;
  result.refrigerant = spec.refrigerant;
  result.Pe = core.Pe;
  result.Pc = core.Pc;
  result.Te = core.TdewE;
  result.Tc = core.TdewC;
  result.massFlow = core.mdot;
  result.Qevap = core.Qevap;
  result.Qcond = core.Qcond;
  result.Wcomp = core.Wcomp;
  result.COP = core.Wcomp > 0 ? core.Qevap / core.Wcomp : 0;
  result.pressureRatio = core.pressureRatio;
  result.dischargeT = T2;
  result.suctionSuperheat = core.T1 - core.TdewE;
  result.subcooling = core.TbubbleC - core.T3;
  result.statePoints = dp.points;
  result.warnings = warnings;

  // lineDrops/P1/P2 present iff the spec had active lines (core.lineDrops set then).
  if (core.lineDrops.has_value()) {
    result.lineDrops = core.lineDrops;
    result.P1 = core.P1;
    result.P2 = core.P2;
  }
  // TevapOut present iff active lines OR the SLHX term is active (D-E10-5).
  if (core.lineDrops.has_value() || wargs.slhxActive) {
    result.TevapOut = core.TevapOut;
  }
  // qSuctionHX present IFF the cap-tube's native-only SLHX term was active — post-assigned,
  // never in the result literal. Presence follows the INPUT opt-in (lengthHX > 0), not the
  // solved duty: the SIGNED eps-NTU duty (amendment A1) may be positive (forward transfer),
  // negative (reverse — suction gas hotter than the condensate), or ~0 at the counterflow
  // pinch; the key is surfaced in every case so the user sees which regime the HX is in.
  if (wargs.slhxActive) {
    result.qSuctionHX = core.slhxQhx;
  }

  // Distributed-line decoration (M11.3): iff any role carries `segments`, march each once.
  bool anySegments = false;
  if (spec.lines.has_value()) {
    const cryo::LoopLines& l = *spec.lines;
    const cryo::LineSpec* roles[4] = {activeLine(l.suction), activeLine(l.discharge),
                                      activeLine(l.liquid), activeLine(l.twoPhase)};
    for (const cryo::LineSpec* s : roles) {
      if (s != nullptr && hasSegments(s)) anySegments = true;
    }
  }
  std::optional<SegmentMarches> segmentMarches;
  if (anySegments) segmentMarches = marchSegmentedRoles(props, spec, core);

  // Attach the boundary profiles per marched role onto lineDrops.profiles.
  if (segmentMarches.has_value() && result.lineDrops.has_value()) {
    cryo::LineDrops::Profiles profiles;
    if (segmentMarches->suction.has_value())
      profiles.suction = segmentMarches->suction->boundaries;
    if (segmentMarches->discharge.has_value())
      profiles.discharge = segmentMarches->discharge->boundaries;
    if (segmentMarches->liquid.has_value())
      profiles.liquid = segmentMarches->liquid->boundaries;
    if (segmentMarches->twoPhase.has_value())
      profiles.twoPhase = segmentMarches->twoPhase->boundaries;
    result.lineDrops->profiles = profiles;
  }

  // Charge inventory — once, at the solved point, iff any line/volume given.
  bool hasActiveLine = false;
  if (spec.lines.has_value()) {
    const cryo::LoopLines& l = *spec.lines;
    const cryo::LineSpec* roles[4] = {activeLine(l.suction), activeLine(l.discharge),
                                      activeLine(l.liquid), activeLine(l.twoPhase)};
    for (const cryo::LineSpec* s : roles)
      if (s != nullptr) hasActiveLine = true;
  }
  bool hasVolume = false;
  if (spec.volumes.has_value()) {
    const cryo::ComponentVolumes& v = *spec.volumes;
    if (v.condenser.value_or(0) > 0 || v.evaporator.value_or(0) > 0) hasVolume = true;
  }
  if (hasActiveLine || hasVolume) {
    ChargeStateInputs cs;
    cs.Pe = core.Pe;
    cs.Pc = core.Pc;
    cs.P1 = core.P1;
    cs.P2 = core.P2;
    cs.hEvapOut = core.hEvapOut;
    cs.h1 = core.h1;
    cs.h2 = core.h2;
    cs.T3 = core.T3;
    cs.h3 = core.h3;
    cs.h4 = core.h4;
    cs.dpLiquid = core.lineDrops.has_value() ? core.lineDrops->liquid : 0;
    const ChargeResult charge = computeCharge(props, spec.refrigerant, spec, cs, segmentMarches);
    cryo::LoopResult::Charge c;
    c.total = charge.total;
    c.items = charge.items;
    result.charge = c;
  }

  return result;
}

// report.ts:317-358
cryo::SystemResult buildSystemResult(const SystemBuildArgs& args) {
  const std::vector<cryo::LoopResult>& loops = args.loops;
  const SolveOutcome& outcome = args.outcome;
  std::vector<cryo::SimWarning> warnings;
  bool ok = true;
  std::optional<std::string> error;

  if (outcome.norm >= OK_RESIDUAL || loops.empty()) {
    ok = false;
    error = "Solver did not converge: max scaled residual " + toExponential(outcome.norm, 2) +
            " after " + std::to_string(outcome.iterations) + " iterations";
    cryo::SimWarning w;
    w.code = "NO_CONVERGENCE";
    w.severity = cryo::WarningSeverity::Critical;
    w.message = *error;
    warnings.push_back(w);
  } else if (outcome.norm >= SOLVE_TOL) {
    cryo::SimWarning w;
    w.code = "LOOSE_CONVERGENCE";
    w.severity = cryo::WarningSeverity::Warning;
    w.message = "Solver stopped with max scaled residual " + toExponential(outcome.norm, 2) +
                " (target " + toExponential(SOLVE_TOL, 0) + "); results are approximate";
    warnings.push_back(w);
  }

  for (const cryo::SimWarning& w : args.extraSystemWarnings) warnings.push_back(w);
  // Aggregate loop warnings so a system-level consumer misses nothing.
  for (const cryo::LoopResult& loop : loops) {
    for (const cryo::SimWarning& w : loop.warnings) {
      cryo::SimWarning agg = w;
      agg.message = "Loop '" + loop.loopId + "': " + w.message;
      warnings.push_back(agg);
    }
  }

  const double netCapacity = !loops.empty() ? loops[0].Qevap : 0;
  double Wtot = 0;
  for (const cryo::LoopResult& l : loops) Wtot += l.Wcomp;

  cryo::SystemResult result;
  result.ok = ok;
  result.loops = loops;
  result.netCapacity = netCapacity;
  result.systemCOP = Wtot > 0 ? netCapacity / Wtot : 0;
  result.iterations = outcome.iterations;
  result.residual = outcome.norm;
  result.warnings = warnings;
  if (args.cascadeQ.has_value()) result.cascadeQ = args.cascadeQ;
  if (error.has_value()) result.error = error;
  return result;
}

// report.ts:361-374
cryo::SystemResult noEvalResult(const SolveOutcome& outcome) {
  const std::string msg =
      "No evaluable cycle state found within the pressure bounds — check refrigerant choice and "
      "component parameters";
  cryo::SystemResult r;
  r.ok = false;
  r.netCapacity = 0;
  r.systemCOP = 0;
  r.iterations = outcome.iterations;
  r.residual = std::numeric_limits<double>::infinity();
  cryo::SimWarning w;
  w.code = "NO_CONVERGENCE";
  w.severity = cryo::WarningSeverity::Critical;
  w.message = msg;
  r.warnings.push_back(w);
  r.error = msg;
  return r;
}

// report.ts:377-388
cryo::SystemResult errorResult(const std::string& message, const std::string& code) {
  cryo::SystemResult r;
  r.ok = false;
  r.netCapacity = 0;
  r.systemCOP = 0;
  r.iterations = 0;
  r.residual = std::numeric_limits<double>::infinity();
  cryo::SimWarning w;
  w.code = code;
  w.severity = cryo::WarningSeverity::Critical;
  w.message = message;
  r.warnings.push_back(w);
  r.error = message;
  return r;
}

}  // namespace cryo::cycle
