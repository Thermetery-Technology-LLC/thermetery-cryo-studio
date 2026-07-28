// ============================================================================================
// cycle_slhx_sweep_test (labels cpu;coolprop) — E10β refrigerant sweep for the SLHX ε-NTU
// closure across the FULL curated fluid list (native-only; no web twin — open-core lengthHX).
//
// Two tiers, per the β kickoff bullet ("smoke across the FULL curated fluid list — converges,
// signs physical"):
//
//   1. COMPONENT tier, every curated fluid: the exact ε-NTU chain the solver applies
//      (fixed rating states → hxHeatFlow duty → tube-inlet enthalpy drop → reflash → ρ3/subcool
//      boost → capTubeMassFlow with the DESIGN-referenced lever, amendment A2), asserted
//      scale-free: ε ∈ (0,1), forward duty positive, subcool boost positive, density up, flow
//      ratio a small bounded boost. A property failure for ANY curated fluid is a FAIL — the
//      curated list is a standing decision (never prune; R1234ze(E) membership is asserted).
//
//   2. SOLVE tier: an auto-scaled cap-tube rig (displacement sized for ~250 W, bore sized so
//      the adiabatic tube matches the compressor estimate — m ∝ d^2.48 — then landed interior
//      by a deterministic retry ladder, with the HX intensity held NTU-comparable and backed
//      off where a fluid's feedback demands it). GATING SEMANTICS (frozen from measurement,
//      2026-07-28, all 21 then-curated fluids interior-converged on this box): the fluids in
//      kSolveGated below — the full curated list at freeze time, asserted to remain a SUBSET
//      of the curated list (so pruning a fluid still fails, the standing never-prune rule) —
//      must converge absent AND with an active HX, with bounded equilibrium shifts and
//      correct badge/result surfacing. A fluid added to the curated list LATER runs and
//      prints here but does not gate until deliberately frozen into kSolveGated with its own
//      measurement — the auto-scaled rig is a heuristic, and coupling an unrelated
//      fluid-list contribution to this rig's convergence tuning would gate the wrong thing.
// ============================================================================================
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <string>
#include <vector>

#include "cryo/cycle/captube.hpp"  // capTubeMassFlow, kSlhxUAPerMeter
#include "cryo/cycle/cycle.hpp"
#include "cryo/cycle/hx.hpp"  // hxHeatFlow
#include "cryo/props.hpp"
#include "cryo/types.hpp"
#include "cycle_test_util.hpp"

namespace {

constexpr double kLhx = 0.75;        // m, solve-tier heat-exchange length
constexpr double kTubeLen = 2.0;     // m
constexpr double kSubcool = 5.0;     // K, design subcool at the condenser
constexpr double kSuperheat = 10.0;  // K, rating superheat for the component tier

bool hasWarning(const std::vector<cryo::SimWarning>& warnings, const char* code) {
  return std::any_of(warnings.begin(), warnings.end(),
                     [&](const cryo::SimWarning& w) { return w.code == code; });
}

// Rating anchors per fluid: Te from the curated typicalEvapMin (+5 K into the comfortable
// band), Tc a 50 K lift capped 10 K below critical.
struct RatingPoint {
  double Te;
  double Tc;
};

RatingPoint ratingPoint(cryo::PropsAPI& props, const cryo::FluidInfo& fi) {
  const double Te = fi.typicalEvapMin.value_or(248.0) + 5.0;
  const double Tc = std::min(Te + 50.0, props.Tcrit(fi.name) - 10.0);
  return {Te, Tc};
}

// ---- solve-tier rig: auto-scaled cap-tube loop (no lines/volumes — generic rig) ------------
// Bore sizing evaluates the states at the ANTICIPATED OPERATING point, not the nominal rating
// point: with UA 120/200 and ~250 W the thermal balances settle roughly (Te + 8, Tc − 6), and
// sizing at the nominal states was measured (2026-07-28) to underfeed every fluid by ~25%
// flow — the superheat unknown pinned at its 40 K ceiling and every solve refused with
// HIGH_SUPERHEAT_LIMIT (the α rig-hunting failure mode, reproduced on cue).
double sizeBore(cryo::PropsAPI& props, const std::string& fluid, const RatingPoint& rp,
                double* outDisp) {
  const double TeOp = rp.Te + 8.0;
  const double TcOp = rp.Tc - 6.0;
  const double Pe = props.PdewAtT(fluid, TeOp);
  const double Pc = props.PbubbleAtT(fluid, TcOp);
  const double rhoSuc = props.props("D", "P", Pe, "T", TeOp + kSuperheat, fluid);
  const double h1 = props.props("H", "P", Pe, "T", TeOp + kSuperheat, fluid);
  const double h4 = props.props("H", "P", Pc, "T", TcOp - kSubcool, fluid);
  const double mdotTarget = 250.0 / std::max(1e3, h1 - h4);  // ~250 W duty
  *outDisp = mdotTarget / (48.33 * 0.80 * rhoSuc);

  // Bore so the adiabatic tube passes mdotTarget at the operating states (m ∝ d^2.48).
  const double rho3 = props.props("D", "P", Pc, "T", TcOp - kSubcool, fluid);
  const double d0 = 2.5e-3;
  const double m0 = cryo::cycle::capTubeMassFlow(d0, kTubeLen, 0.0, rho3, Pc, Pe, kSubcool);
  return std::clamp(d0 * std::pow(mdotTarget / m0, 1.0 / 2.48), 0.3e-3, 5.0e-3);
}

cryo::SystemSpec sweepSpec(const std::string& fluid, const RatingPoint& rp, double disp,
                           double bore) {
  cryo::SystemSpec spec;
  spec.kind = cryo::SystemKind::Single;
  cryo::LoopSpec loop;
  loop.id = "slhx-sweep";
  loop.refrigerant = fluid;
  loop.compressor.displacement = disp;
  loop.compressor.speed = 48.33;
  loop.compressor.etaVolumetric = 0.85;
  loop.compressor.etaVolSlope = 0.015;
  loop.compressor.etaIsentropic = 0.7;
  loop.compressor.heatLossFraction = 0.08;
  {
    cryo::CondenserParams cd;
    cd.UA = 200;
    cd.mediumInletT = rp.Tc - 8.0;
    cd.mediumFlowCapacity = 800;
    cd.subcooling = kSubcool;
    loop.condenser = cd;
  }
  {
    cryo::EvaporatorThermal th;
    th.UA = 120;
    th.mediumInletT = rp.Te + 10.0;
    th.mediumFlowCapacity = 400;
    loop.evaporator = cryo::EvaporatorSpec{th};
  }
  {
    cryo::ExpansionCapTube ct;
    ct.diameter = bore;
    ct.length = kTubeLen;
    loop.expansion = cryo::ExpansionSpec{ct};
  }
  spec.loops.push_back(loop);
  return spec;
}

}  // namespace

int main() {
  std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
  const std::vector<cryo::FluidInfo> fluids = props->fluids();

  // ---- 0. curated-list guards (standing decision: never prune) -----------------------------
  cyctest::greaterThanOrEqual(static_cast<double>(fluids.size()), 21.0,
                              "curated fluid list holds its full breadth");
  for (const char* must : {"R1234ze(E)", "R717", "R744", "R290", "R134a"}) {
    const bool present = std::any_of(fluids.begin(), fluids.end(),
                                     [&](const cryo::FluidInfo& f) { return f.name == must; });
    cyctest::check(present, std::string("curated list contains ") + must);
  }

  // ---- 1. component tier: the ε-NTU chain, every curated fluid -----------------------------
  std::printf("component tier (%zu fluids):\n", fluids.size());
  for (const cryo::FluidInfo& fi : fluids) {
    const std::string& f = fi.name;
    try {
      const RatingPoint rp = ratingPoint(*props, fi);
      const double Pe = props->PdewAtT(f, rp.Te);
      const double Pc = props->PbubbleAtT(f, rp.Tc);
      const double T3 = rp.Tc - kSubcool;
      const double TevapOut = rp.Te + kSuperheat;
      const double rho3 = props->props("D", "P", Pc, "T", T3, f);
      const double mAd =
          cryo::cycle::capTubeMassFlow(2.5e-3, kTubeLen, 0.0, rho3, Pc, Pe, kSubcool);
      cyctest::greaterThan(mAd, 0.0, f + ": adiabatic tube flow positive");
      const double cpv = props->props("C", "P", Pe, "T", TevapOut, f);
      const double q =
          cryo::cycle::hxHeatFlow(cryo::cycle::kSlhxUAPerMeter * kLhx, mAd * cpv, T3 - TevapOut);
      cyctest::greaterThan(q, 0.0, f + ": forward-drive duty positive");
      const double eps = q / (mAd * cpv * (T3 - TevapOut));
      cyctest::greaterThan(eps, 0.0, f + ": effectiveness > 0");
      cyctest::lessThan(eps, 1.0, f + ": effectiveness < 1 (thermodynamic bound)");
      const double h3 = props->props("H", "P", Pc, "T", T3, f);
      const double h3p = h3 - q / mAd;
      const double rho3p = props->props("D", "P", Pc, "H", h3p, f);
      cyctest::greaterThan(rho3p, rho3, f + ": subcool boost raises liquid density");
      const double scEff = rp.Tc - props->props("T", "P", Pc, "H", h3p, f);
      cyctest::greaterThan(scEff, kSubcool, f + ": effective subcool above design");
      // A2: the correlation lever stays design-referenced — the flow response is the ρ3 route
      // only, a small bounded forward boost.
      // lengthHX arg 0.0 on purpose: capTubeMassFlow ignores it — the HX effect is rho3p.
      const double mHx =
          cryo::cycle::capTubeMassFlow(2.5e-3, kTubeLen, 0.0, rho3p, Pc, Pe, kSubcool);
      const double ratio = mHx / mAd;
      cyctest::greaterThanOrEqual(ratio, 1.0, f + ": flow ratio >= 1");
      cyctest::lessThanOrEqual(ratio, 1.15, f + ": flow ratio bounded (rho route only)");
      std::printf("  %-12s Te=%6.1fK Tc=%6.1fK eps=%.3f q=%7.2fW scEff=%5.2fK ratio=%.4f\n",
                  f.c_str(), rp.Te, rp.Tc, eps, q, scEff, ratio);
    } catch (const std::exception& e) {
      cyctest::check(false, f + ": component tier threw: " + e.what());
    }
  }

  // ---- 2. solve tier: auto-scaled rig, absent vs lengthHX ----------------------------------
  // Measured 2026-07-28: with the interior-targeting ladder and the intensity back-off, every
  // fluid below converges both ways with bounded shifts (max observed: |dQevap| 0.57%,
  // |dmdot| 1.31%, |d dischargeT| 3.39 K — gates keep honest headroom). See the header for
  // the freeze/subset semantics.
  const std::vector<std::string> kSolveGated = {
      "R600a", "R1234ze(E)", "R134a", "R1234yf", "R717", "R290", "R407C",
      "R404A", "R410A",      "R507A", "R1270",   "R32",  "R41",  "R744",
      "R23",   "R170",       "R1150", "R14",     "R50",  "R740", "R728"};
  for (const std::string& g : kSolveGated) {
    const bool present = std::any_of(fluids.begin(), fluids.end(),
                                     [&](const cryo::FluidInfo& fl) { return fl.name == g; });
    cyctest::check(present, "gated fluid " + g + " still in the curated list (never prune)");
  }
  std::printf("solve tier:\n");
  for (const cryo::FluidInfo& fi : fluids) {
    const std::string& f = fi.name;
    const bool isGated =
        std::find(kSolveGated.begin(), kSolveGated.end(), f) != kSolveGated.end();
    try {
      const RatingPoint rp = ratingPoint(*props, fi);
      double disp = 0;
      double bore = sizeBore(*props, f, rp, &disp);

      // Deterministic bore-retry ladder: a HIGH-pin refusal means the tube underfeeds (grow
      // the bore), a NEGATIVE-pin refusal means it overfeeds (shrink); a solve that lands
      // NEAR a superheat bound is nudged toward mid-band, because the HX run needs interior
      // slack (measured 2026-07-28: seven fluids converged absent at SH ≲ 3 K and the HX
      // perturbation dropped them straight through the 0.5 K floor — an honest refusal, but
      // a rig artifact, not fluid physics). Fixed rule, bounded tries, no RNG, no wall clock.
      cryo::SystemResult a;
      for (int tries = 0; tries < 8; ++tries) {
        a = cryo::cycle::solveSystem(sweepSpec(f, rp, disp, bore), *props);
        if (a.loops.empty()) break;
        if (a.ok) {
          const double sh = a.loops[0].suctionSuperheat;
          if (sh < 8.0) {
            bore *= 0.96;  // overfed — lift the superheat off the floor (HX slack below)
          } else if (sh > 20.0) {
            bore *= 1.03;  // underfed — pull it down from the ceiling (fine step: R23's
                           // balance is flat in SH near-critical and a coarse step oscillates)
          } else {
            break;  // interior — done
          }
        } else if (hasWarning(a.loops[0].warnings, "HIGH_SUPERHEAT_LIMIT")) {
          bore *= 1.07;
        } else if (hasWarning(a.loops[0].warnings, "NEGATIVE_SUPERHEAT_LIMIT")) {
          bore *= 0.94;
        } else {
          break;
        }
      }
      // Hold the DIMENSIONLESS HX intensity comparable across rigs: a fixed geometric L_hx
      // means wildly different NTU per fluid (these ~250 W rigs run ~10x less mass flow than
      // the golden-mirror rig, so 0.75 m was measured to be NTU ≈ 1.1 — deep enough that the
      // forward duty drives the evaporator outlet to the superheat floor on 20/21 fluids: the
      // recorded α floodback regime, whose honest-refusal gate lives in cycle_flooded_test
      // Part C, not here). Size L_hx from the absent solve to NTU ≈ 0.3 (ε ≈ 0.26).
      double lhxF = kLhx;
      double ntu = 0.3;
      cryo::SystemResult h;
      // Intensity back-off: fluids with strong suction-density feedback (R717 the classic
      // D&D loser among them) redistribute ~5x harder than the R134a class per unit NTU —
      // measured 2026-07-28: at NTU 0.3 their equilibria drop through the whole superheat
      // slack and the solve honestly refuses (NEGATIVE_SUPERHEAT_LIMIT, the recorded α
      // floodback limit). Halve the intensity (bounded, twice) until the solve is interior:
      // the gate then proves an ACTIVE ε-NTU solve converges for every curated fluid at a
      // meaningful printed intensity, and refusals beyond it stay the documented regime.
      for (int back = 0; back < 3; ++back) {
        if (a.ok && !a.loops.empty()) {
          const cryo::LoopResult& la0 = a.loops[0];
          const double t1 = la0.Te + la0.suctionSuperheat;  // no lines: T1 == TevapOut
          const double cpvA = props->props("C", "P", la0.Pe, "T", t1, f);
          lhxF = std::clamp(ntu * la0.massFlow * cpvA / cryo::cycle::kSlhxUAPerMeter, 0.05, 0.75);
        }
        cryo::SystemSpec specHx = sweepSpec(f, rp, disp, bore);
        std::get<cryo::ExpansionCapTube>(specHx.loops[0].expansion).lengthHX = lhxF;
        h = cryo::cycle::solveSystem(specHx, *props);
        const bool floored = !h.ok && !h.loops.empty() &&
                             hasWarning(h.loops[0].warnings, "NEGATIVE_SUPERHEAT_LIMIT");
        if (!floored) break;
        ntu *= 0.5;
      }
      const bool bothOk = a.ok && h.ok && !a.loops.empty() && !h.loops.empty();
      double q = 0, dQ = 0, dM = 0, dTd = 0, sh0 = 0, sh1 = 0;
      bool badgeOk = false, presenceOk = false;
      if (a.ok && !a.loops.empty()) sh0 = a.loops[0].suctionSuperheat;
      if (bothOk) {
        const cryo::LoopResult& la = a.loops[0];
        const cryo::LoopResult& lh = h.loops[0];
        q = lh.qSuctionHX.value_or(0.0);
        dQ = la.Qevap > 0 ? (lh.Qevap - la.Qevap) / la.Qevap : 0.0;
        dM = la.massFlow > 0 ? (lh.massFlow - la.massFlow) / la.massFlow : 0.0;
        dTd = lh.dischargeT - la.dischargeT;
        sh0 = la.suctionSuperheat;
        sh1 = lh.suctionSuperheat;
        badgeOk = hasWarning(lh.warnings, "CAPTUBE_HX_APPROX") &&
                  !hasWarning(la.warnings, "CAPTUBE_HX_APPROX");
        presenceOk = lh.qSuctionHX.has_value() && !la.qSuctionHX.has_value();
      }
      std::printf(
          "  %-12s bore=%.2fmm Lhx=%.2fm ok=%d/%d SH %5.2f->%5.2fK q=%7.2fW dQ=%+6.2f%% "
          "dM=%+6.2f%% dTd=%+5.2fK badge=%d pres=%d\n",
          f.c_str(), bore * 1e3, lhxF, a.ok ? 1 : 0, h.ok ? 1 : 0, sh0, sh1, q, dQ * 100,
          dM * 100, dTd, badgeOk ? 1 : 0, presenceOk ? 1 : 0);
      for (const cryo::SystemResult* r :
           std::initializer_list<const cryo::SystemResult*>{&a, &h}) {
        if (!r->ok) {
          std::printf("    %s refusal: %s (iters=%d resid=%.3g)\n", r == &a ? "absent" : "hx",
                      r->error.value_or("<no error>").c_str(), r->iterations, r->residual);
          if (!r->loops.empty()) {
            for (const cryo::SimWarning& w : r->loops[0].warnings)
              std::printf("      warn %s\n", w.code.c_str());
          }
        }
      }
      if (isGated) {
        cyctest::check(bothOk, f + ": gated fluid converges absent AND with lengthHX");
        if (bothOk) {
          cyctest::check(presenceOk, f + ": qSuctionHX present iff lengthHX set");
          cyctest::check(badgeOk, f + ": CAPTUBE_HX_APPROX present iff lengthHX set");
          cyctest::check(std::fabs(q) > 1e-9, f + ": solved duty nonzero");
          cyctest::lessThanOrEqual(std::fabs(dQ), 0.10, f + ": |dQevap| bounded 10%");
          cyctest::lessThanOrEqual(std::fabs(dM), 0.10, f + ": |dmdot| bounded 10%");
          cyctest::lessThanOrEqual(std::fabs(dTd), 8.0, f + ": |d dischargeT| bounded 8 K");
        }
      }
    } catch (const std::exception& e) {
      std::printf("  %-12s THREW: %s\n", f.c_str(), e.what());
      if (isGated) cyctest::check(false, f + ": gated fluid threw: " + e.what());
    }
  }

  return cyctest::summary("cycle_slhx_sweep_test");
}
