// ============================================================================================
// cycle_flooded_test (labels cpu;coolprop) — E4/P4 flooded cycle exit, solver-level.
//
// Transliteration of the E4/P4 web cycle test additions (cycle.test.ts style: spec builders in
// code, real CoolProp backend, solveSystem end-to-end) per the pinned P4 contract:
//
//   1. flooded imposedLoad + TXV  ⇒ suction pinned to SATURATED VAPOR: suctionSuperheat == 0
//      exactly (T1 = TdewE + 0), state-1 h/s/rho from the Q = 1 saturated branch
//      (loopModel.cpp:64-72 fast path), state-1 quality == 1, TXV setpoint (8 K) bypassed;
//      capacity still matches the imposed load.
//   2. non-flooded byte-identity: `flooded` ABSENT and `flooded = false` (the flag is read
//      ONLY at == true) serialize byte-identically; the flooded solve itself is deterministic.
//   3. no setpoint warnings: a flooded loop NEVER emits NEGATIVE_SUPERHEAT_LIMIT /
//      HIGH_SUPERHEAT_LIMIT (the bypassed-superheat gating in singleStage.cpp/cascade.cpp) —
//      exercised against a cap-tube twin whose NON-flooded solve pins the superheat bound.
//   4. cascade: the flooded flag on the LOW imposedLoad evaporator pins the low-stage suction;
//      the high stage is untouched (its "evaporator" is the cascade HX).
// ============================================================================================
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/cycle/cycle.hpp"
#include "cryo/props.hpp"
#include "cryo/types.hpp"
#include "cycle_test_util.hpp"
#include "json_adapters.hpp"

using nlohmann::json;

namespace {

// ---- spec builders (cycle.test.ts mirrors; fresh objects per call) --------------------------

cryo::CompressorParams r134aComp() {
  cryo::CompressorParams c;
  c.displacement = 20e-6;
  c.speed = 48.33;
  c.etaVolumetric = 0.85;
  c.etaVolSlope = 0.015;
  c.etaIsentropic = 0.7;
  c.heatLossFraction = 0.08;
  return c;
}

cryo::CondenserParams stdCondenser() {
  cryo::CondenserParams cd;
  cd.UA = 300;
  cd.mediumInletT = 305.15;
  cd.mediumFlowCapacity = 1000;
  cd.subcooling = 5;
  return cd;
}

// R134a single stage, imposedLoad Q, TXV superheat 8 K (cycle.test.ts r134aImposedSpec).
cryo::SystemSpec imposedTxvSpec(double Q) {
  cryo::SystemSpec spec;
  spec.kind = cryo::SystemKind::Single;
  cryo::LoopSpec loop;
  loop.id = "main";
  loop.refrigerant = "R134a";
  loop.compressor = r134aComp();
  loop.condenser = stdCondenser();
  cryo::EvaporatorImposedLoad imp;
  imp.Q = Q;
  loop.evaporator = cryo::EvaporatorSpec{imp};
  cryo::ExpansionTxv txv;
  txv.superheat = 8;
  loop.expansion = cryo::ExpansionSpec{txv};
  spec.loops.push_back(loop);
  return spec;
}

// Cap-tube twin: generous bore so the mass-flow balance drives the superheat unknown to a
// bound on the NON-flooded solve (the setpoint-noise scenario the flooded gating silences).
cryo::SystemSpec imposedCaptubeSpec(double Q, double diameter, double length) {
  cryo::SystemSpec spec = imposedTxvSpec(Q);
  cryo::ExpansionCapTube ct;
  ct.diameter = diameter;
  ct.length = length;
  spec.loops[0].expansion = cryo::ExpansionSpec{ct};
  return spec;
}

// R507A / R290 cascade at 400 W (cycle.test.ts cascadeSpec), TXV both stages.
cryo::SystemSpec cascadeSpec() {
  cryo::SystemSpec spec;
  spec.kind = cryo::SystemKind::Cascade;
  {
    cryo::LoopSpec low;
    low.id = "low";
    low.refrigerant = "R507A";
    low.compressor.displacement = 9e-6;
    low.compressor.speed = 48.33;
    low.compressor.etaVolumetric = 0.8;
    low.compressor.etaIsentropic = 0.6;
    low.compressor.heatLossFraction = 0.1;
    cryo::EvaporatorImposedLoad imp;
    imp.Q = 400;
    low.evaporator = cryo::EvaporatorSpec{imp};
    cryo::ExpansionTxv txv;
    txv.superheat = 6;
    low.expansion = cryo::ExpansionSpec{txv};
    low.cascadeSubcooling = 2;
    spec.loops.push_back(low);
  }
  {
    cryo::LoopSpec high;
    high.id = "high";
    high.refrigerant = "R290";
    high.compressor.displacement = 14e-6;
    high.compressor.speed = 48.33;
    high.compressor.etaVolumetric = 0.85;
    high.compressor.etaIsentropic = 0.65;
    high.compressor.heatLossFraction = 0.1;
    cryo::CondenserParams cd;
    cd.UA = 250;
    cd.mediumInletT = 298.15;
    cd.mediumFlowCapacity = 800;
    cd.subcooling = 3;
    high.condenser = cd;
    cryo::ExpansionTxv txv;
    txv.superheat = 5;
    high.expansion = cryo::ExpansionSpec{txv};
    spec.loops.push_back(high);
  }
  cryo::CascadeHXSpec hx;
  hx.UA = 120;
  spec.cascadeHX = hx;
  return spec;
}

// Set/clear the E4/P4 flag on loop 0's imposedLoad evaporator.
void setFlooded(cryo::SystemSpec& spec, std::optional<bool> flooded) {
  std::get<cryo::EvaporatorImposedLoad>(*spec.loops[0].evaporator).flooded = flooded;
}

const cryo::StatePoint* point(const cryo::LoopResult& loop, const std::string& id) {
  for (const cryo::StatePoint& p : loop.statePoints) {
    if (p.id == id) return &p;
  }
  return nullptr;
}

bool hasCode(const std::vector<cryo::SimWarning>& warnings, const std::string& code) {
  return std::any_of(warnings.begin(), warnings.end(),
                     [&](const cryo::SimWarning& w) { return w.code == code; });
}

double relDiff(double a, double b) { return std::fabs(a - b) / std::fabs(b); }

}  // namespace

int main() {
  auto props = cryo::makeCoolPropBackend();

  // ==== 1. flooded imposedLoad + TXV: saturated suction, setpoint bypassed ==================
  {
    cryo::SystemSpec spec = imposedTxvSpec(600);
    setFlooded(spec, true);
    const cryo::SystemResult res = cryo::cycle::solveSystem(spec, *props);
    cyctest::check(res.ok, "flooded TXV solve ok");
    cyctest::check(res.loops.size() == 1, "flooded TXV one loop");
    if (res.ok && res.loops.size() == 1) {
      const cryo::LoopResult& loop = res.loops[0];

      // Suction pinned to saturated vapor: T1 = TdewE + 0 exactly ⇒ suctionSuperheat == 0.
      cyctest::exact(loop.suctionSuperheat, 0.0, "flooded suctionSuperheat is exactly 0");

      // State 1 comes from the Q = 1 saturated branch: h/s/rho match PropsSI(…,'Q',1) and
      // quality is pinned to 1 (loopModel fast path + buildStatePoints).
      const cryo::StatePoint* p1 = point(loop, "1");
      cyctest::check(p1 != nullptr, "flooded state point 1 present");
      if (p1 != nullptr) {
        const double h1 = props->props("H", "P", loop.Pe, "Q", 1, "R134a");
        const double s1 = props->props("S", "P", loop.Pe, "Q", 1, "R134a");
        const double rho1 = props->props("D", "P", loop.Pe, "Q", 1, "R134a");
        cyctest::lessThan(relDiff(p1->h, h1), 1e-12, "flooded h1 = H(Pe, Q=1)");
        cyctest::lessThan(relDiff(p1->s, s1), 1e-12, "flooded s1 = S(Pe, Q=1)");
        cyctest::lessThan(relDiff(p1->rho, rho1), 1e-12, "flooded rho1 = D(Pe, Q=1)");
        cyctest::check(p1->quality.has_value() && *p1->quality == 1.0,
                       "flooded state 1 quality pinned to 1");
        // T1 sits exactly on the dew line.
        const double Tdew = props->TdewAtP("R134a", loop.Pe);
        cyctest::lessThan(std::fabs(p1->T - Tdew), 1e-9, "flooded T1 = Tdew(Pe)");
      }

      // Capacity still matches the imposed load (residual balance unchanged).
      cyctest::lessThan(relDiff(loop.Qevap, 600), 0.005, "flooded Qevap matches 600 W");
      cyctest::lessThan(relDiff(res.netCapacity, 600), 0.005, "flooded netCapacity matches 600 W");

      // No setpoint noise from the bypassed superheat (TXV loops never emitted these; pinning
      // superheat to 0 must not introduce them either).
      cyctest::check(!hasCode(loop.warnings, "NEGATIVE_SUPERHEAT_LIMIT"),
                     "flooded TXV: no NEGATIVE_SUPERHEAT_LIMIT");
      cyctest::check(!hasCode(loop.warnings, "HIGH_SUPERHEAT_LIMIT"),
                     "flooded TXV: no HIGH_SUPERHEAT_LIMIT");
    }

    // The TXV setpoint (8 K) is genuinely bypassed: the non-flooded twin holds it.
    const cryo::SystemResult base = cryo::cycle::solveSystem(imposedTxvSpec(600), *props);
    cyctest::check(base.ok, "non-flooded TXV twin solve ok");
    if (base.ok && !base.loops.empty()) {
      cyctest::lessThan(std::fabs(base.loops[0].suctionSuperheat - 8), 0.05,
                        "non-flooded twin holds the 8 K TXV setpoint");
    }
  }

  // ==== 2. non-flooded byte-identity: absent vs false; flooded determinism ==================
  {
    // The flag is read ONLY at flooded == true: an explicit `false` must be byte-identical to
    // an absent flag (the schema's canonical form of false IS an absent key; this pins the
    // read rule if a false ever arrives via hand-edited JSON).
    cryo::SystemSpec specAbsent = imposedTxvSpec(600);
    cryo::SystemSpec specFalse = imposedTxvSpec(600);
    setFlooded(specFalse, false);
    const json jAbsent = cryo::cycle::solveSystem(specAbsent, *props);
    const json jFalse = cryo::cycle::solveSystem(specFalse, *props);
    cyctest::check(jAbsent.dump() == jFalse.dump(),
                   "flooded=false result byte-identical to flooded-absent");

    // Determinism of the flooded solve itself (worker-owns-props contract mirror).
    cryo::SystemSpec f1 = imposedTxvSpec(600);
    setFlooded(f1, true);
    cryo::SystemSpec f2 = imposedTxvSpec(600);
    setFlooded(f2, true);
    const json ja = cryo::cycle::solveSystem(f1, *props);
    const json jb = cryo::cycle::solveSystem(f2, *props);
    cyctest::check(ja.dump() == jb.dump(), "flooded solve deterministic (byte-identical)");

    // And the flag demonstrably changes the solution (it is actually read from the spec).
    cyctest::check(ja.dump() != jAbsent.dump(), "flooded=true result differs from non-flooded");
  }

  // ==== 3. cap-tube: flooded gating silences the pinned-superheat setpoint noise ============
  {
    // Non-flooded twin first: a generous bore forces the cap-tube mass-flow balance to drive
    // the superheat unknown into a bound, emitting a *_SUPERHEAT_LIMIT warning. (If CoolProp
    // or solver evolution ever un-pins this geometry, the twin check below flags it so the
    // case can be re-tuned — the flooded absence checks stay meaningful regardless.)
    const cryo::SystemResult base =
        cryo::cycle::solveSystem(imposedCaptubeSpec(600, 3e-3, 0.5), *props);
    bool basePinned = false;
    for (const cryo::LoopResult& l : base.loops) {
      basePinned = basePinned || hasCode(l.warnings, "NEGATIVE_SUPERHEAT_LIMIT") ||
                   hasCode(l.warnings, "HIGH_SUPERHEAT_LIMIT");
    }
    cyctest::check(basePinned,
                   "non-flooded cap-tube twin pins a superheat bound (setpoint-noise scenario)");

    // Flooded: the superheat feed is bypassed (pinned to 0) — the loop must NEVER emit the
    // NEGATIVE/HIGH_SUPERHEAT_LIMIT codes, whatever the inert unknown does at its bounds.
    cryo::SystemSpec spec = imposedCaptubeSpec(600, 3e-3, 0.5);
    setFlooded(spec, true);
    const cryo::SystemResult res = cryo::cycle::solveSystem(spec, *props);
    cyctest::check(!hasCode(res.warnings, "NEGATIVE_SUPERHEAT_LIMIT"),
                   "flooded cap-tube: no NEGATIVE_SUPERHEAT_LIMIT (system)");
    cyctest::check(!hasCode(res.warnings, "HIGH_SUPERHEAT_LIMIT"),
                   "flooded cap-tube: no HIGH_SUPERHEAT_LIMIT (system)");
    for (const cryo::LoopResult& l : res.loops) {
      cyctest::check(!hasCode(l.warnings, "NEGATIVE_SUPERHEAT_LIMIT"),
                     "flooded cap-tube: no NEGATIVE_SUPERHEAT_LIMIT (loop)");
      cyctest::check(!hasCode(l.warnings, "HIGH_SUPERHEAT_LIMIT"),
                     "flooded cap-tube: no HIGH_SUPERHEAT_LIMIT (loop)");
      // The correlation-accuracy info warning is NOT gated — it is about the mass-flow model,
      // not the bypassed setpoint.
      cyctest::check(hasCode(l.warnings, "CAPTUBE_APPROX"),
                     "flooded cap-tube keeps CAPTUBE_APPROX");
      // Suction still saturated.
      cyctest::exact(l.suctionSuperheat, 0.0, "flooded cap-tube suctionSuperheat is exactly 0");
    }
  }

  // ==== 4. cascade: flooded LOW loop pins the low-stage suction; high stage untouched ========
  {
    cryo::SystemSpec spec = cascadeSpec();
    setFlooded(spec, true);  // loop 0 == low stage (the only imposedLoad evaporator)
    const cryo::SystemResult res = cryo::cycle::solveSystem(spec, *props);
    cyctest::check(res.ok, "flooded cascade solve ok");
    cyctest::check(res.loops.size() == 2, "flooded cascade two loops");
    if (res.ok && res.loops.size() == 2) {
      const cryo::LoopResult& low = res.loops[0];
      const cryo::LoopResult& high = res.loops[1];

      cyctest::exact(low.suctionSuperheat, 0.0, "flooded cascade low suctionSuperheat exactly 0");
      const cryo::StatePoint* p1 = point(low, "1");
      cyctest::check(p1 != nullptr, "flooded cascade low state point 1 present");
      if (p1 != nullptr) {
        const double h1 = props->props("H", "P", low.Pe, "Q", 1, "R507A");
        cyctest::lessThan(relDiff(p1->h, h1), 1e-12, "flooded cascade low h1 = H(Pe, Q=1)");
        cyctest::check(p1->quality.has_value() && *p1->quality == 1.0,
                       "flooded cascade low state 1 quality pinned to 1");
      }
      // High stage keeps its own TXV setpoint (5 K) — the flag never crosses the cascade HX.
      cyctest::lessThan(std::fabs(high.suctionSuperheat - 5), 0.05,
                        "flooded cascade high stage holds its 5 K TXV setpoint");
      // Load still met.
      cyctest::lessThan(relDiff(res.netCapacity, 400), 0.005,
                        "flooded cascade netCapacity matches 400 W");
    }
  }

  return cyctest::summary("cycle_flooded_test");
}
