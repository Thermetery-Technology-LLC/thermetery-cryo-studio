// ============================================================================================
// loopModel.cpp — transliteration of src/engine/cycle/loopModel.ts PLUS the native-only E10α
// SLHX insertions.
//
// Line-locked against loopModel.ts (the module the F reviewer diffs) EXCEPT the guarded
// SLHX (lengthHX) blocks — the ε-NTU closure, its two stream applications, subcoolEff and the
// dispSubcool3 display branch — which are native-only (open-core exception, captube.hpp) and
// execute ONLY when lengthHX > 0, keeping the inactive path bit-identical to the web engine.
// Everything else: the v1 fast path, the fixed two-pass v2 update with all four segmented-line
// splice sites, capTubeConditions, pressureBounds/pdewClamped and buildStatePoints are
// transliterated verbatim; arithmetic association, SAT_EPS_K branch structure keyed on the
// inputs, the SUCTION_P1_FLOOR floor and the VAPOR/LIQUID_MU_FALLBACK surfacing preserved;
// `double` everywhere; section-anchor comments kept.
// ============================================================================================
#include "cryo/cycle/loopModel.hpp"

#include <algorithm>
#include <cmath>
#include <functional>

#include "cryo/cycle/captube.hpp"       // kSlhxUAPerMeter
#include "cryo/cycle/hx.hpp"            // hxHeatFlow (the shared eps-NTU expression)
#include "cryo/cycle/compressor.hpp"    // compressorFlow
#include "cryo/cycle/constants.hpp"     // SAT_EPS_K
#include "cryo/cycle/lineLoss.hpp"      // singlePhaseDP, twoPhaseDP
#include "cryo/cycle/lineSegments.hpp"  // marchLine
#include "cryo/cycle/solverUtils.hpp"   // clamp

namespace cryo::cycle {

namespace {

// loopModel.ts:101-104 — a line participates only when it has developed length. Returns a
// pointer into the caller's optional (null == absent), mirroring `LineSpec | undefined`.
const cryo::LineSpec* activeLine(const std::optional<cryo::LineSpec>& line) {
  return line.has_value() && line->length > 0 ? &(*line) : nullptr;
}

// loopModel.ts:268 / 303 / 351 — has this line role been refined into ≥1 segment?
bool hasSegments(const cryo::LineSpec* line) {
  return line != nullptr && line->segments.has_value() && !line->segments->empty();
}

}  // namespace

// loopModel.ts:106-400
CycleCore evalCycleCore(cryo::PropsAPI& props, const std::string& fluid,
                        const cryo::CompressorParams& comp, double Pe, double Pc, double superheat,
                        double subcooling, const std::optional<cryo::LoopLines>& lines,
                        double evapDP, double slhxLengthHX) {
  const double TdewE = props.TdewAtP(fluid, Pe);
  const double TbubbleE = props.TbubbleAtP(fluid, Pe);
  const double TdewC = props.TdewAtP(fluid, Pc);
  const double TbubbleC = props.TbubbleAtP(fluid, Pc);
  const double TsatE = 0.5 * (TdewE + TbubbleE);
  const double TsatC = 0.5 * (TdewC + TbubbleC);

  const cryo::LineSpec* suction = lines.has_value() ? activeLine(lines->suction) : nullptr;
  const cryo::LineSpec* discharge = lines.has_value() ? activeLine(lines->discharge) : nullptr;
  const cryo::LineSpec* liquid = lines.has_value() ? activeLine(lines->liquid) : nullptr;
  const cryo::LineSpec* twoPhase = lines.has_value() ? activeLine(lines->twoPhase) : nullptr;
  const double evap = std::isfinite(evapDP) && evapDP > 0 ? evapDP : 0;

  if (!suction && !discharge && !liquid && !twoPhase && evap == 0 && !(slhxLengthHX > 0)) {
    // ---- v1 fast path (verbatim) — lines absent or all zero-length. -------
    // State 1 — suction: dew point at Pe plus superheat.
    const double T1 = TdewE + superheat;
    double h1;
    double s1;
    double rho1;
    if (superheat >= SAT_EPS_K) {
      h1 = props.props("H", "P", Pe, "T", T1, fluid);
      s1 = props.props("S", "P", Pe, "T", T1, fluid);
      rho1 = props.props("D", "P", Pe, "T", T1, fluid);
    } else {
      h1 = props.props("H", "P", Pe, "Q", 1, fluid);
      s1 = props.props("S", "P", Pe, "Q", 1, fluid);
      rho1 = props.props("D", "P", Pe, "Q", 1, fluid);
    }

    const CompressorFlow flow = compressorFlow(comp, Pe, Pc, rho1);

    // State 2 — discharge. w_shaft = (h2s − h1)/etaIsentropic; h2 = h1 + w_shaft·(1 − heatLoss).
    const double h2s = props.props("H", "P", Pc, "S", s1, fluid);
    const double wShaft = (h2s - h1) / comp.etaIsentropic;
    const double h2 = h1 + wShaft * (1 - comp.heatLossFraction);

    // State 3 — condenser outlet: bubble point at Pc minus subcooling.
    const double T3 = TbubbleC - subcooling;
    double h3;
    double rho3;
    if (subcooling >= SAT_EPS_K) {
      h3 = props.props("H", "P", Pc, "T", T3, fluid);
      rho3 = props.props("D", "P", Pc, "T", T3, fluid);
    } else {
      h3 = props.props("H", "P", Pc, "Q", 0, fluid);
      rho3 = props.props("D", "P", Pc, "Q", 0, fluid);
    }

    // State 4 — evaporator inlet: isenthalpic expansion.
    const double h4 = h3;

    const double Qevap = flow.mdot * (h1 - h4);
    const double Qcond = flow.mdot * (h2 - h3);
    const double Wcomp = flow.mdot * wShaft;

    CycleCore core;
    core.Pe = Pe;
    core.Pc = Pc;
    core.superheat = superheat;
    core.subcooling = subcooling;
    core.TdewE = TdewE;
    core.TbubbleE = TbubbleE;
    core.TdewC = TdewC;
    core.TbubbleC = TbubbleC;
    core.TsatE = TsatE;
    core.TsatC = TsatC;
    core.T1 = T1;
    core.h1 = h1;
    core.s1 = s1;
    core.rho1 = rho1;
    core.h2s = h2s;
    core.h2 = h2;
    core.T3 = T3;
    core.h3 = h3;
    core.rho3 = rho3;
    core.h4 = h4;
    core.pressureRatio = flow.pressureRatio;
    core.etaVolEff = flow.etaVolEff;
    core.mdot = flow.mdot;
    core.wShaft = wShaft;
    core.Qevap = Qevap;
    core.Qcond = Qcond;
    core.Wcomp = Wcomp;
    core.P1 = Pe;
    core.P2 = Pc;
    core.hEvapOut = h1;
    core.TevapOut = T1;
    core.suctionHeatGain = 0;
    core.viscosityFallback = false;
    core.slhxQhx = 0;
    core.slhxWetSuction = false;
    core.subcoolEff = subcooling;
    return core;
  }

  // ---- v2 path: line losses folded into the state construction ------------
  bool viscosityFallback = false;
  const auto mu = [&](double fallback, const std::string& n1, double v1, const std::string& n2,
                      double v2) -> double {
    try {
      return props.props("V", n1, v1, n2, v2, fluid);
    } catch (const cryo::PropsError&) {
      viscosityFallback = true;
      return fallback;
    }
  };

  // 1. Evaporator outlet 'eo': dew point at Pe plus superheat.
  const double TevapOut = TdewE + superheat;
  const bool satEo = superheat < SAT_EPS_K;
  const double hEo = satEo ? props.props("H", "P", Pe, "Q", 1, fluid)
                           : props.props("H", "P", Pe, "T", TevapOut, fluid);
  const double rhoEo = satEo ? props.props("D", "P", Pe, "Q", 1, fluid)
                             : props.props("D", "P", Pe, "T", TevapOut, fluid);

  // Pass 1: compressor flow at ΔP = 0.
  const double mdot0 = compressorFlow(comp, Pe, Pc, rhoEo).mdot;

  // SLHX (native-only, D-E10-1): counterflow ε-NTU cap-tube/suction-line heat exchange. Guarded
  // on lengthHX > 0 — the inactive path executes no new props calls and no new arithmetic,
  // keeping absent ⇒ byte-identical. cp_v is evaluated once at the suction-side inlet state,
  // mirroring the hEo state selection above (never a per-iteration mix, per captube.hpp).
  double qHx = 0;
  bool slhxWetSuction = false;
  if (slhxLengthHX > 0) {
    const double T3pre = TbubbleC - subcooling;
    const double cpv = satEo ? props.props("C", "P", Pe, "Q", 1, fluid)
                             : props.props("C", "P", Pe, "T", TevapOut, fluid);
    // SIGNED duty via the shared, unit-tested eps-NTU helper (amendment A1): a soldered tube
    // conducts both ways, so when the suction gas leaves the evaporator HOTTER than the
    // subcooled liquid the transfer reverses (gas de-superheats, liquid loses subcool).
    // Physically real, and numerically essential — a max(0,·) clamp put a derivative kink
    // exactly where the counterflow equilibrium self-regulates to (drive → 0), and the square
    // solver cannot converge on a corner (observed: residual plateaus ~6e-2 at the kink).
    qHx = hxHeatFlow(kSlhxUAPerMeter * slhxLengthHX, mdot0 * cpv, T3pre - TevapOut);
  }

  // 2. Suction line: ΔP from mdot⁰ at evaporator-outlet properties; state 1 re-flashed at the
  //    flange (P1, h1) with the line heat gain.
  double dPsuc = 0;  // suction LINE drop only (reported in lineDrops.suction)
  double P1 = Pe;
  double h1;
  double T1;
  double s1;
  double rho1;
  if (suction) {
    const double muEo = satEo ? mu(VAPOR_MU_FALLBACK, "P", Pe, "Q", 1)
                              : mu(VAPOR_MU_FALLBACK, "P", Pe, "T", TevapOut);
    if (hasSegments(suction)) {
      LineMarchOpts opts;
      opts.vaporMuFallback = VAPOR_MU_FALLBACK;
      opts.liquidMuFallback = LIQUID_MU_FALLBACK;
      opts.pFloorFrac = SUCTION_P1_FLOOR;
      opts.heatGain = suction->heatGain;
      opts.onFallback = [&]() { viscosityFallback = true; };
      dPsuc = marchLine(props, fluid, LineRole::Suction, mdot0, *suction->segments,
                        {Pe, hEo, rhoEo, muEo}, opts)
                  .dP;
    } else {
      dPsuc = singlePhaseDP(mdot0, *suction, rhoEo, muEo);
    }
  }
  // evapDP joins as a constant term; lineDrops.suction stays line-only.
  const double dPsucTotal = dPsuc + evap;
  if (dPsucTotal > 0) {
    P1 = std::max(Pe - dPsucTotal, SUCTION_P1_FLOOR * Pe);
    h1 = hEo + (suction ? suction->heatGain.value_or(0) / mdot0 : 0);
    T1 = props.props("T", "P", P1, "H", h1, fluid);
    s1 = props.props("S", "P", P1, "H", h1, fluid);
    rho1 = props.props("D", "P", P1, "H", h1, fluid);
  } else {
    h1 = hEo;
    T1 = TevapOut;
    s1 = satEo ? props.props("S", "P", Pe, "Q", 1, fluid)
               : props.props("S", "P", Pe, "T", T1, fluid);
    rho1 = rhoEo;
  }

  // SLHX suction-side application (D-E10-2): heat the compressor-inlet state before it feeds the
  // discharge estimate/compressor flow below. This applies regardless of line ΔP (unlike the
  // suction->heatGain add above, which stays scoped to the dPsucTotal>0 branch, untouched).
  if (qHx != 0) {
    h1 = h1 + qHx / mdot0;
    T1 = props.props("T", "P", P1, "H", h1, fluid);
    s1 = props.props("S", "P", P1, "H", h1, fluid);
    rho1 = props.props("D", "P", P1, "H", h1, fluid);
    // E10γ wet-suction guard (the recorded α limit (b), captube.hpp): REVERSE transfer cools
    // the suction gas toward the dew line, and the sensible-heat ε-NTU closure keeps marching
    // on a state that may have crossed into the dome. No FLOOR is imposed — a state-conditional
    // clamp is exactly the derivative kink amendment A1 removed — the crossing is DETECTED
    // (decoration-grade: only the final iterate's value ever reaches warnings) and surfaced as
    // SUCTION_WET_VAPOR. Forward transfer (qHx > 0) dries the gas and cannot wet; skip the
    // extra props call there.
    if (qHx < 0) {
      const double hdew1 = props.props("H", "P", P1, "Q", 1, fluid);
      slhxWetSuction = h1 < hdew1;
    } else {
      slhxWetSuction = false;
    }
  }

  // 3+4. Discharge line + compressor. The discharge LINE is adiabatic.
  double dPdis = 0;
  double P2 = Pc;
  if (discharge) {
    const double h2sEst = props.props("H", "P", Pc, "S", s1, fluid);
    const double h2Est = h1 + ((h2sEst - h1) / comp.etaIsentropic) * (1 - comp.heatLossFraction);
    const double rho2Est = props.props("D", "P", Pc, "H", h2Est, fluid);
    const double mu2Est = mu(VAPOR_MU_FALLBACK, "P", Pc, "H", h2Est);
    if (hasSegments(discharge)) {
      LineMarchOpts opts;
      opts.vaporMuFallback = VAPOR_MU_FALLBACK;
      opts.liquidMuFallback = LIQUID_MU_FALLBACK;
      opts.onFallback = [&]() { viscosityFallback = true; };
      dPdis = marchLine(props, fluid, LineRole::Discharge, mdot0, *discharge->segments,
                        {Pc, h2Est, rho2Est, mu2Est}, opts)
                  .dP;
    } else {
      dPdis = singlePhaseDP(mdot0, *discharge, rho2Est, mu2Est);
    }
    P2 = Pc + dPdis;
  }
  const CompressorFlow flow = compressorFlow(comp, P1, P2, rho1);
  const double h2s = props.props("H", "P", P2, "S", s1, fluid);
  const double wShaft = (h2s - h1) / comp.etaIsentropic;
  const double h2 = h1 + wShaft * (1 - comp.heatLossFraction);

  // 5. State 3 unchanged at Pc.
  double T3 = TbubbleC - subcooling;
  const bool satC = subcooling < SAT_EPS_K;
  double h3 = satC ? props.props("H", "P", Pc, "Q", 0, fluid)
                   : props.props("H", "P", Pc, "T", T3, fluid);
  double rho3 = satC ? props.props("D", "P", Pc, "Q", 0, fluid)
                     : props.props("D", "P", Pc, "T", T3, fluid);

  // SLHX tube-side application (D-E10-2): subcool the cap-tube inlet by the same duty pulled
  // from the suction side above — h4 = h3 below then automatically carries h3', so Qevap gains
  // exactly q_hx (the classical SLHX benefit) with no separate bookkeeping.
  if (qHx != 0) {
    h3 = h3 - qHx / mdot0;
    T3 = props.props("T", "P", Pc, "H", h3, fluid);
    rho3 = props.props("D", "P", Pc, "H", h3, fluid);
  }

  // 6. Liquid line: ΔP only — h3' = h3.
  double dPliq = 0;
  if (liquid) {
    // satC alone is stale once the SLHX has run: a nonzero q_hx moves the tube-inlet state off
    // the design subcooling (forward transfer subcools it further; REVERSE transfer walks it
    // toward saturation) — satCEff picks the T3-based viscosity branch whenever the state was
    // touched (T3/h3/rho3 above already carry the effective state; the mu() wrapper's fallback
    // absorbs a saturated-boundary PT lookup).
    const bool satCEff = satC && !(qHx != 0);
    const double mu3 = satCEff ? mu(LIQUID_MU_FALLBACK, "P", Pc, "Q", 0)
                               : mu(LIQUID_MU_FALLBACK, "P", Pc, "T", T3);
    if (hasSegments(liquid)) {
      LineMarchOpts opts;
      opts.vaporMuFallback = VAPOR_MU_FALLBACK;
      opts.liquidMuFallback = LIQUID_MU_FALLBACK;
      opts.onFallback = [&]() { viscosityFallback = true; };
      dPliq = marchLine(props, fluid, LineRole::Liquid, flow.mdot, *liquid->segments,
                        {Pc, h3, rho3, mu3}, opts)
                  .dP;
    } else {
      dPliq = singlePhaseDP(flow.mdot, *liquid, rho3, mu3);
    }
  }

  // 7. Two-phase line: lumped isenthalpic drop; evaporator still sees Pe; h4 = h3.
  const double h4 = h3;
  double dP2ph = 0;
  if (twoPhase) {
    const double hF = props.props("H", "P", Pe, "Q", 0, fluid);
    const double hG = props.props("H", "P", Pe, "Q", 1, fluid);
    const double rhoF = props.props("D", "P", Pe, "Q", 0, fluid);
    const double rhoG = props.props("D", "P", Pe, "Q", 1, fluid);
    const double x4 = clamp((h4 - hF) / std::max(hG - hF, 1e-9), 0, 1);
    const double muF = mu(LIQUID_MU_FALLBACK, "P", Pe, "Q", 0);
    const double muG = mu(VAPOR_MU_FALLBACK, "P", Pe, "Q", 1);
    if (hasSegments(twoPhase)) {
      LineMarchOpts opts;
      opts.vaporMuFallback = VAPOR_MU_FALLBACK;
      opts.liquidMuFallback = LIQUID_MU_FALLBACK;
      opts.onFallback = [&]() { viscosityFallback = true; };
      dP2ph = marchLine(props, fluid, LineRole::TwoPhase, flow.mdot, *twoPhase->segments,
                        {Pe, h4, rhoF, muF}, opts)
                  .dP;
    } else {
      dP2ph = twoPhaseDP(flow.mdot, *twoPhase, rhoF, rhoG, muF, muG, x4);
    }
  }

  // 8. Duties. Suction heat gain is NOT evaporator capacity.
  const double Qevap = flow.mdot * (hEo - h4);
  const double Qcond = flow.mdot * (h2 - h3);
  const double Wcomp = flow.mdot * wShaft;
  const double suctionHeatGain = flow.mdot * (h1 - hEo);

  CycleCore core;
  core.Pe = Pe;
  core.Pc = Pc;
  core.superheat = superheat;
  core.subcooling = subcooling;
  core.TdewE = TdewE;
  core.TbubbleE = TbubbleE;
  core.TdewC = TdewC;
  core.TbubbleC = TbubbleC;
  core.TsatE = TsatE;
  core.TsatC = TsatC;
  core.T1 = T1;
  core.h1 = h1;
  core.s1 = s1;
  core.rho1 = rho1;
  core.h2s = h2s;
  core.h2 = h2;
  core.T3 = T3;
  core.h3 = h3;
  core.rho3 = rho3;
  core.h4 = h4;
  core.pressureRatio = flow.pressureRatio;
  core.etaVolEff = flow.etaVolEff;
  core.mdot = flow.mdot;
  core.wShaft = wShaft;
  core.Qevap = Qevap;
  core.Qcond = Qcond;
  core.Wcomp = Wcomp;
  core.P1 = P1;
  core.P2 = P2;
  core.hEvapOut = hEo;
  core.TevapOut = TevapOut;
  core.suctionHeatGain = suctionHeatGain;
  core.slhxQhx = qHx;
  core.slhxWetSuction = slhxWetSuction;
  // D-E10-2 alpha amendment (stability + no double-leverage): the CORRELATION-facing subcool
  // stays condenser-referenced. The empirical (1 + 0.1*dTsc) term in capTubeMassFlow is a
  // +/-25%-class adiabatic-rating lever calibrated against CONDENSER subcooling; feeding it the
  // SLHX-boosted subcool both double-leverages a crude term and makes d(r2)/d(SH) change sign
  // (the tube side then dominates the compressor side and the square solver orbits). The SLHX
  // duty reaches the tube through the physical state instead: rho3/h3/h4 above carry q_hx.
  core.subcoolEff = subcooling;
  cryo::LineDrops ld;
  ld.suction = dPsuc;
  ld.discharge = dPdis;
  ld.liquid = dPliq;
  ld.twoPhase = dP2ph;
  core.lineDrops = ld;
  core.viscosityFallback = viscosityFallback;
  return core;
}

// loopModel.ts:424-443
CapTubeConditions capTubeConditions(cryo::PropsAPI& props, const std::string& fluid,
                                    const CycleCore& core) {
  const double dpLiq = core.lineDrops.has_value() ? core.lineDrops->liquid : 0;
  const double dp2ph = core.lineDrops.has_value() ? core.lineDrops->twoPhase : 0;
  if (dpLiq <= 0 && dp2ph <= 0) {
    return {core.rho3, core.Pc, core.Pe, core.subcoolEff};
  }
  const double Pin = core.Pc - dpLiq;
  const double Pout = core.Pe + dp2ph;
  double rho3 = core.rho3;
  double subcool = core.subcoolEff;
  if (dpLiq > 0) {
    rho3 = props.props("D", "P", Pin, "H", core.h3, fluid);  // h3' = h3
    // Correlation-facing T3 (pre-SLHX): TbubbleC - subcoolEff re-derives the original
    // expression from the same operands, so the inactive path stays bit-identical while an
    // active SLHX keeps the empirical subcool lever condenser-referenced (alpha amendment).
    subcool = std::max(0.0, props.TbubbleAtP(fluid, Pin) - (core.TbubbleC - core.subcoolEff));
  }
  return {rho3, Pin, Pout, subcool};
}

// loopModel.ts:460-477
PressureBounds pressureBounds(cryo::PropsAPI& props, const std::string& fluid) {
  const double Pcrit = props.Pcrit(fluid);
  const double Tmin = props.Tmin(fluid);
  double lo = 200;
  try {
    lo = std::max(lo, props.Pmin(fluid) * 1.05);
  } catch (const cryo::PropsError&) {
  }
  try {
    lo = std::max(lo, props.PdewAtT(fluid, Tmin + 2));
  } catch (const cryo::PropsError&) {
  }
  const double hi = 0.95 * Pcrit;
  if (!(lo < hi)) throw cryo::PropsError("degenerate pressure bounds for '" + fluid + "'");
  return {lo, hi};
}

// loopModel.ts:480-495
double pdewClamped(cryo::PropsAPI& props, const std::string& fluid, double T, double lo,
                   double hi) {
  bool have = false;
  double P = 0;
  try {
    P = props.PdewAtT(fluid, T);
    have = true;
  } catch (const cryo::PropsError&) {
  }
  if (!have || !std::isfinite(P)) P = std::sqrt(lo * hi);
  return clamp(P, lo, hi);
}

// loopModel.ts:507-596
DecoratedPoints buildStatePoints(cryo::PropsAPI& props, const std::string& fluid,
                                 const CycleCore& core, const std::string& condOutletLabel) {
  // Vapor quality from a P,h flash; nullopt when single phase (CoolProp returns −1).
  const auto quality = [&](double P, double h) -> std::optional<double> {
    try {
      const double q = props.props("Q", "P", P, "H", h, fluid);
      return q >= 0 && q <= 1 ? std::optional<double>(q) : std::nullopt;
    } catch (const cryo::PropsError&) {
      return std::nullopt;
    }
  };

  const double T2 = props.props("T", "P", core.P2, "H", core.h2, fluid);
  const double s2 = props.props("S", "P", core.P2, "H", core.h2, fluid);
  const double rho2 = props.props("D", "P", core.P2, "H", core.h2, fluid);
  const double T2s = props.props("T", "P", core.P2, "H", core.h2s, fluid);
  const double rho2s = props.props("D", "P", core.P2, "H", core.h2s, fluid);
  const double T4 = props.props("T", "P", core.Pe, "H", core.h4, fluid);
  const double s4 = props.props("S", "P", core.Pe, "H", core.h4, fluid);
  const double rho4 = props.props("D", "P", core.Pe, "H", core.h4, fluid);
  // Display subcool: the SLHX moves state 3 off the design subcooling (forward: more subcooled;
  // reverse: toward saturation) - branch off the effective state when touched (slhxQhx != 0),
  // else the design value (plain copy, bit-identical inactive path).
  const double dispSubcool3 =
      core.slhxQhx != 0 ? (core.TbubbleC - core.T3) : core.subcoolEff;
  const double s3 = dispSubcool3 >= SAT_EPS_K
                        ? props.props("S", "P", core.Pc, "T", core.T3, fluid)
                        : props.props("S", "P", core.Pc, "Q", 0, fluid);

  std::vector<cryo::StatePoint> points;

  cryo::StatePoint p1;
  p1.id = "1";
  p1.label = "Suction";
  p1.P = core.P1;
  p1.T = core.T1;
  p1.h = core.h1;
  p1.s = core.s1;
  p1.rho = core.rho1;
  p1.quality = core.superheat < SAT_EPS_K && !core.lineDrops.has_value()
                   ? std::optional<double>(1)
                   : quality(core.P1, core.h1);
  points.push_back(p1);

  cryo::StatePoint p2;
  p2.id = "2";
  p2.label = "Discharge";
  p2.P = core.P2;
  p2.T = T2;
  p2.h = core.h2;
  p2.s = s2;
  p2.rho = rho2;
  p2.quality = quality(core.P2, core.h2);
  points.push_back(p2);

  cryo::StatePoint p2s;
  p2s.id = "2s";
  p2s.label = "Discharge (isentropic)";
  p2s.P = core.P2;
  p2s.T = T2s;
  p2s.h = core.h2s;
  p2s.s = core.s1;
  p2s.rho = rho2s;
  p2s.quality = quality(core.P2, core.h2s);
  points.push_back(p2s);

  cryo::StatePoint p3;
  p3.id = "3";
  p3.label = condOutletLabel;
  p3.P = core.Pc;
  p3.T = core.T3;
  p3.h = core.h3;
  p3.s = s3;
  p3.rho = core.rho3;
  p3.quality =
      dispSubcool3 < SAT_EPS_K ? std::optional<double>(0) : quality(core.Pc, core.h3);
  points.push_back(p3);

  cryo::StatePoint p4;
  p4.id = "4";
  p4.label = "Evaporator inlet";
  p4.P = core.Pe;
  p4.T = T4;
  p4.h = core.h4;
  p4.s = s4;
  p4.rho = rho4;
  p4.quality = quality(core.Pe, core.h4);
  points.push_back(p4);

  return {std::move(points), T2};
}

}  // namespace cryo::cycle
