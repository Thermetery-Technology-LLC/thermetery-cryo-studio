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
//   3. cap-tube inertness (D-P4-1): the flooded pin applies to fixed-superheat (TXV) loops
//      only — a flooded cap-tube loop keeps its superheat-float unknown and its honest
//      warnings, byte-identical to the non-flooded twin (mirrors the singleStage.ts rule).
//   4. cascade: the flooded flag on the LOW imposedLoad evaporator pins the low-stage suction;
//      the high stage is untouched (its "evaporator" is the cascade HX).
//   5. (native-only rider — this is the solver-level cap-tube site) lengthHX spec → badge path
//      end-to-end: a set cap-tube lengthHX adds the CAPTUBE_HX_UNMODELED info badge
//      (buildLoopResult derives hxLengthUnmodeled from the spec, report.cpp) and changes
//      NOTHING else — solved numbers bit-exact vs the lengthHX-absent twin (captube.hpp:
//      the factor is deliberately inert pending the effectiveness-model rebuild).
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
// bound — proving the inertness check below covers the non-trivial (warning-emitting) case.
cryo::SystemSpec imposedCaptubeSpec(double Q, double diameter, double length) {
  cryo::SystemSpec spec = imposedTxvSpec(Q);
  cryo::ExpansionCapTube ct;
  ct.diameter = diameter;
  ct.length = length;
  spec.loops[0].expansion = cryo::ExpansionSpec{ct};
  return spec;
}

// R290 cap-tube with lines/volumes, mirroring validation/golden/cases/
// cycle-single-r290-captube-lines.json field-for-field — a known-CONVERGING cap-tube case
// (its expected fixture solves ok with an INTERIOR superheat, ~35.4 K, no bound pin), so
// section 5 proves the lengthHX identity on meaningful solved numbers rather than on the
// pinned-edge geometry above.
cryo::SystemSpec r290CaptubeLinesSpec() {
  cryo::SystemSpec spec;
  spec.kind = cryo::SystemKind::Single;
  cryo::LoopSpec loop;
  loop.id = "captube-r290";
  loop.refrigerant = "R290";
  loop.compressor.displacement = 8e-6;
  loop.compressor.speed = 48.33;
  loop.compressor.etaVolumetric = 0.85;
  loop.compressor.etaVolSlope = 0.015;
  loop.compressor.etaIsentropic = 0.7;
  loop.compressor.heatLossFraction = 0.08;
  {
    cryo::CondenserParams cd;
    cd.UA = 200;
    cd.mediumInletT = 305.15;
    cd.mediumFlowCapacity = 800;
    cd.subcooling = 5;
    loop.condenser = cd;
  }
  {
    cryo::EvaporatorThermal th;
    th.UA = 120;
    th.mediumInletT = 298.15;
    th.mediumFlowCapacity = 400;
    loop.evaporator = cryo::EvaporatorSpec{th};
  }
  {
    cryo::ExpansionCapTube ct;
    ct.diameter = 2.5e-3;
    ct.length = 2.0;
    loop.expansion = cryo::ExpansionSpec{ct};
  }
  {
    cryo::LoopLines lines;
    cryo::LineSpec suction;
    suction.length = 2.0;
    suction.innerDiameter = 0.01;
    suction.bendCount = 2;
    lines.suction = suction;
    cryo::LineSpec discharge;
    discharge.length = 1.5;
    discharge.innerDiameter = 0.008;
    discharge.bendCount = 2;
    lines.discharge = discharge;
    cryo::LineSpec liquid;
    liquid.length = 2.0;
    liquid.innerDiameter = 0.006;
    liquid.bendCount = 1;
    lines.liquid = liquid;
    cryo::LineSpec twoPhase;
    twoPhase.length = 1.0;
    twoPhase.innerDiameter = 0.008;
    twoPhase.bendCount = 1;
    lines.twoPhase = twoPhase;
    loop.lines = lines;
  }
  {
    cryo::ComponentVolumes vols;
    vols.condenser = 3e-4;
    vols.evaporator = 2e-4;
    loop.volumes = vols;
  }
  spec.loops.push_back(loop);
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

  // ==== 3. cap-tube: the flooded flag is INERT (D-P4-1) =====================================
  {
    // The cap-tube superheat unknown is closed by the tube/compressor mass-flow residual;
    // pinning it to 0 would overdetermine the system (3 residuals, 2 unknowns), and dropping
    // the residual would silently make the tube geometry inert — so the flooded pin applies
    // to fixed-superheat (TXV) loops only (singleStage.cpp comment, mirrors singleStage.ts).
    // Non-flooded twin first: a generous bore drives the superheat unknown into a bound, so
    // the inertness check covers the warning-emitting case, not a trivially quiet one. (If
    // CoolProp or solver evolution ever un-pins this geometry, the twin check flags it so
    // the case can be re-tuned.)
    const cryo::SystemResult base =
        cryo::cycle::solveSystem(imposedCaptubeSpec(600, 3e-3, 0.5), *props);
    bool basePinned = false;
    for (const cryo::LoopResult& l : base.loops) {
      basePinned = basePinned || hasCode(l.warnings, "NEGATIVE_SUPERHEAT_LIMIT") ||
                   hasCode(l.warnings, "HIGH_SUPERHEAT_LIMIT");
    }
    cyctest::check(basePinned,
                   "non-flooded cap-tube twin pins a superheat bound (non-trivial scenario)");

    // Flooded twin must be byte-identical: superheat float, state points, and warnings —
    // including the honest *_SUPERHEAT_LIMIT pin — all unchanged by the inert flag.
    cryo::SystemSpec spec = imposedCaptubeSpec(600, 3e-3, 0.5);
    setFlooded(spec, true);
    const json jFlooded = cryo::cycle::solveSystem(spec, *props);
    const json jBase = base;
    cyctest::check(jFlooded.dump() == jBase.dump(),
                   "flooded cap-tube byte-identical to non-flooded twin (flag inert, D-P4-1)");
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

  // ==== 5. cap-tube lengthHX: recorded + badged, numerically inert (spec → badge path) ======
  {
    // End-to-end over solveSystem: buildLoopResult derives hxLengthUnmodeled from the SPEC
    // (report.cpp's std::get_if on ExpansionCapTube), so this is the only place the whole
    // spec → LoopWarningArgs → CAPTUBE_HX_UNMODELED chain is exercised — the loopWarnings
    // unit test in cycle_components_test.cpp enters below that derivation. Contract under
    // test (captube.hpp): lengthHX is recorded but NOT modeled, so the ONLY difference a set
    // lengthHX may produce is the Info badge — every solved number is bit-identical.
    const cryo::SystemSpec specAbsent = r290CaptubeLinesSpec();
    cryo::SystemSpec specHx = r290CaptubeLinesSpec();
    std::get<cryo::ExpansionCapTube>(specHx.loops[0].expansion).lengthHX = 0.75;

    const cryo::SystemResult absent = cryo::cycle::solveSystem(specAbsent, *props);
    const cryo::SystemResult withHx = cryo::cycle::solveSystem(specHx, *props);
    cyctest::check(absent.ok, "lengthHX absent: golden-mirror cap-tube case solves ok");
    cyctest::check(withHx.ok,
                   "lengthHX set: solve still ok (an inert factor cannot break convergence)");
    cyctest::check(absent.loops.size() == 1 && withHx.loops.size() == 1,
                   "lengthHX twins: one loop each");
    if (absent.loops.size() == 1 && withHx.loops.size() == 1) {
      const cryo::LoopResult& a = absent.loops[0];
      const cryo::LoopResult& b = withHx.loops[0];

      // (a) The badge is present iff the spec set lengthHX > 0.
      cyctest::check(!hasCode(a.warnings, "CAPTUBE_HX_UNMODELED"),
                     "lengthHX absent: no CAPTUBE_HX_UNMODELED");
      cyctest::check(hasCode(b.warnings, "CAPTUBE_HX_UNMODELED"),
                     "lengthHX=0.75: loop carries CAPTUBE_HX_UNMODELED");
      // Interior superheat (the golden fixture holds ~35.4 K, inside [0.5, 40]): the numbers
      // below come from a genuinely converged balance, not a bound pin.
      cyctest::check(!hasCode(b.warnings, "NEGATIVE_SUPERHEAT_LIMIT") &&
                         !hasCode(b.warnings, "HIGH_SUPERHEAT_LIMIT"),
                     "lengthHX twins: superheat is interior (no bound pin)");

      // (b) Bit-exact identity of the solved numbers (cyctest::exact is vitest toBe: ===).
      cyctest::exact(b.massFlow, a.massFlow, "lengthHX twins: massFlow bit-identical");
      cyctest::exact(b.Qevap, a.Qevap, "lengthHX twins: Qevap bit-identical");
      cyctest::exact(b.COP, a.COP, "lengthHX twins: COP bit-identical");
      cyctest::exact(b.suctionSuperheat, a.suctionSuperheat,
                     "lengthHX twins: solved superheat bit-identical");
      cyctest::exact(b.Pe, a.Pe, "lengthHX twins: Pe bit-identical");
      cyctest::exact(b.Pc, a.Pc, "lengthHX twins: Pc bit-identical");
    }

    // And the badge is the ONLY difference anywhere in the result: strip warnings (loop level
    // AND the system-level aggregate, which replicates loop warnings with a "Loop …" prefix)
    // and the two serializations must be byte-identical — the file's byte-identity idiom.
    json jAbsent = absent;
    json jHx = withHx;
    jAbsent.erase("warnings");
    jHx.erase("warnings");
    for (json& l : jAbsent["loops"]) l.erase("warnings");
    for (json& l : jHx["loops"]) l.erase("warnings");
    cyctest::check(jAbsent.dump() == jHx.dump(),
                   "lengthHX twins byte-identical once warnings stripped (badge is the only diff)");
  }

  return cyctest::summary("cycle_flooded_test");
}
