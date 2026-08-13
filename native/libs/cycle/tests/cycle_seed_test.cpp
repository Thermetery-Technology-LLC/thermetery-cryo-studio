// ============================================================================================
// cycle_seed_test (labels cpu;coolprop) — 1:1 transliteration of src/engine/cycle/seed.test.ts.
//
// Cycle warm-start seed seam (v0.7, cryo/cycle/seed.hpp). NO production caller passes `seed` — the
// coupled two-stage search was wired to it and unwired the same day (see seed.hpp STATUS) — so this
// file is what keeps the seam honest for its next consumer. It pins the three properties the contract
// promises:
//
//  1. ABSENT ⇒ byte-identical. The frozen non-coupled goldens depend on this, so it is asserted on the
//     serialized result, not on a hand-picked field.
//  2. A solve hands its own solved unknown vector back (in the never-serialized SystemResult.solvedSeed
//     — invisible to to_json(SystemResult), hence to every golden fixture), for BOTH the single-stage
//     and cascade shapes.
//  3. Seeding from a nearby solve lands the SAME operating point as the cold path, and a garbage seed
//     is rejected rather than believed (the accept-or-rerun-cold rule).
//
// REAL CoolProp via makeCoolPropBackend — the seed path is about Newton's start point, which a stub
// cannot model.
// ============================================================================================
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/cycle/cycle.hpp"
#include "cryo/cycle/seed.hpp"
#include "cryo/props.hpp"
#include "cryo/types.hpp"
#include "cycle_test_util.hpp"
#include "json_adapters.hpp"

using nlohmann::json;

namespace {

/// A generous single-stage R134a loop (the coupled tests' SINGLE_GENEROUS_SPEC shape) — the
/// seed.test.ts singleAt(Q) builder, field for field.
cryo::SystemSpec singleAt(double Q) {
  cryo::SystemSpec spec;
  spec.kind = cryo::SystemKind::Single;
  cryo::LoopSpec loop;
  loop.id = "loop-ss";
  loop.refrigerant = "R134a";
  loop.compressor.displacement = 1.5e-5;
  loop.compressor.speed = 50;
  loop.compressor.etaVolumetric = 0.9;
  loop.compressor.etaIsentropic = 0.7;
  loop.compressor.heatLossFraction = 0.1;
  {
    cryo::CondenserParams cd;
    cd.UA = 800;
    cd.mediumInletT = 300;
    cd.mediumFlowCapacity = 3000;
    cd.subcooling = 3;
    loop.condenser = cd;
  }
  {
    cryo::EvaporatorImposedLoad imp;
    imp.Q = Q;
    imp.flooded = true;
    loop.evaporator = cryo::EvaporatorSpec{imp};
  }
  {
    cryo::ExpansionTxv txv;
    txv.superheat = 5;
    loop.expansion = cryo::ExpansionSpec{txv};
  }
  spec.loops.push_back(loop);
  return spec;
}

/// A 1hp/1hp R404A/R1150 cascade (the coupled rig's shape) — the seed.test.ts cascadeAt(Q) builder.
cryo::SystemSpec cascadeAt(double Q) {
  cryo::SystemSpec spec;
  spec.kind = cryo::SystemKind::Cascade;
  cryo::CascadeHXSpec hx;
  hx.UA = 19;
  spec.cascadeHX = hx;

  cryo::LoopSpec low;
  low.id = "low";
  low.refrigerant = "R1150";
  low.compressor.displacement = 1.68e-5;
  low.compressor.speed = 48.33;
  low.compressor.etaVolumetric = 0.234;
  low.compressor.etaIsentropic = 0.55;
  low.compressor.heatLossFraction = 0.1;
  {
    cryo::EvaporatorImposedLoad imp;
    imp.Q = Q;
    imp.flooded = true;
    low.evaporator = cryo::EvaporatorSpec{imp};
  }
  {
    cryo::ExpansionTxv txv;
    txv.superheat = 6;
    low.expansion = cryo::ExpansionSpec{txv};
  }

  cryo::LoopSpec high;
  high.id = "high";
  high.refrigerant = "R404A";
  high.compressor.displacement = 1.571e-5;
  high.compressor.speed = 48.33;
  high.compressor.etaVolumetric = 0.958;
  high.compressor.etaIsentropic = 0.65;
  high.compressor.heatLossFraction = 0.1;
  {
    cryo::CondenserParams cd;
    cd.UA = 300;
    cd.mediumInletT = 303.15;
    cd.mediumFlowCapacity = 1200;
    cd.subcooling = 3;
    high.condenser = cd;
  }
  {
    cryo::ExpansionTxv txv;
    txv.superheat = 5;
    high.expansion = cryo::ExpansionSpec{txv};
  }

  spec.loops.push_back(low);
  spec.loops.push_back(high);
  return spec;
}

bool hasWarning(const cryo::SystemResult& r, const char* code) {
  for (const cryo::SimWarning& w : r.warnings)
    if (w.code == code) return true;
  return false;
}

cryo::SystemSeed seedOf(double Pe, double Pc) {
  cryo::SystemSeedLoop l;
  l.Pe = Pe;
  l.Pc = Pc;
  return cryo::SystemSeed{{l}};
}

}  // namespace

int main() {
  auto props = cryo::makeCoolPropBackend();

  // ==== 1. an ABSENT seed is byte-identical to an explicit nullopt — the frozen-goldens guarantee ==
  {
    const cryo::SystemSpec spec = singleAt(300);
    const json a = cryo::cycle::solveSystem(spec, *props);
    const json b = cryo::cycle::solveSystem(spec, *props, std::nullopt);
    cyctest::check(a.dump() == b.dump(),
                   "absent seed byte-identical to an explicit nullopt");
  }

  // ==== 2. the solved unknown vector rides back INVISIBLY (never serialized) ======================
  {
    const cryo::SystemResult r = cryo::cycle::solveSystem(singleAt(300), *props);
    const std::optional<cryo::SystemSeed> seed = cryo::cycle::readSystemSeed(r);
    cyctest::check(seed.has_value(), "single-stage solve stashes a seed");
    if (seed.has_value()) {
      cyctest::check(seed->loops.size() == 1, "single-stage stash has one loop");
      if (seed->loops.size() == 1 && r.loops.size() == 1) {
        // The stash IS the solver's unknown vector, so it must agree with the reported loop state.
        cyctest::closeTo(seed->loops[0].Pe, r.loops[0].Pe, 6, "stash Pe agrees with loop Pe");
        cyctest::closeTo(seed->loops[0].Pc, r.loops[0].Pc, 6, "stash Pc agrees with loop Pc");
        // A TXV loop has no superheat UNKNOWN (it is a fixed setpoint) — the field stays absent.
        cyctest::check(!seed->loops[0].superheat.has_value(),
                       "TXV loop stash carries no superheat unknown");
      }
    }
    // Never serialized: to_json(SystemResult) is an allowlist, so the stash cannot reach a fixture.
    const json j = r;
    cyctest::check(j.dump().find("solvedSeed") == std::string::npos,
                   "the stash does not appear in the serialized result");
  }

  // ==== 3. a CASCADE stash carries both loops in SystemSpec.loops order ==========================
  {
    const cryo::SystemResult r = cryo::cycle::solveSystem(cascadeAt(300), *props);
    const std::optional<cryo::SystemSeed> seed = cryo::cycle::readSystemSeed(r);
    cyctest::check(seed.has_value(), "cascade solve stashes a seed");
    if (seed.has_value() && r.loops.size() == 2) {
      cyctest::check(seed->loops.size() == 2, "cascade stash has two loops");
      if (seed->loops.size() == 2) {
        cyctest::closeTo(seed->loops[0].Pe, r.loops[0].Pe, 6, "cascade stash low Pe");  // low stage
        cyctest::closeTo(seed->loops[1].Pe, r.loops[1].Pe, 6, "cascade stash high Pe");  // high stage
      }
    }
  }

  // ==== 4. seeding from a NEARBY solve reaches the same operating point as the cold path ==========
  {
    // 300 W → 305 W is the ~2 % step a monotone parameter sweep takes.
    const std::optional<cryo::SystemSeed> seed =
        cryo::cycle::readSystemSeed(cryo::cycle::solveSystem(singleAt(300), *props));
    cyctest::check(seed.has_value(), "nearby-solve seed available");
    const cryo::SystemResult cold = cryo::cycle::solveSystem(singleAt(305), *props);
    const cryo::SystemResult warm = cryo::cycle::solveSystem(singleAt(305), *props, seed);
    cyctest::check(warm.ok, "seeded solve ok");
    // Both are true roots, not stalls.
    cyctest::lessThan(warm.residual, cold.residual * 1e6 + 1e-6, "seeded residual is a true root");
    if (warm.loops.size() == 1 && cold.loops.size() == 1) {
      // Same root: pressures agree far tighter than the solver's own tolerance band.
      cyctest::closeTo(warm.loops[0].Pe, cold.loops[0].Pe, 2, "seeded Pe matches the cold root");
      cyctest::closeTo(warm.loops[0].Pc, cold.loops[0].Pc, 2, "seeded Pc matches the cold root");
    }
    cyctest::check(!hasWarning(warm, "NO_CONVERGENCE"), "seeded solve has no NO_CONVERGENCE");
    cyctest::check(!hasWarning(warm, "LOOSE_CONVERGENCE"), "seeded solve has no LOOSE_CONVERGENCE");
  }

  // ==== 5. an UNUSABLE seed (non-finite / non-positive) is treated as ABSENT — byte-identical =====
  {
    const std::string cold = json(cryo::cycle::solveSystem(singleAt(300), *props)).dump();
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    const std::vector<cryo::SystemSeed> bad = {
        seedOf(nan, nan), seedOf(0, 716077), seedOf(59383, -1), seedOf(inf, 716077),
    };
    for (std::size_t i = 0; i < bad.size(); ++i) {
      const json seeded = cryo::cycle::solveSystem(singleAt(300), *props, bad[i]);
      cyctest::check(seeded.dump() == cold,
                     "unusable seed #" + std::to_string(i) + " is byte-identical to cold");
    }
  }

  // ==== 6. a seed missing a loop entry is treated as ABSENT (cascade needs BOTH loops) ============
  {
    const std::string cold = json(cryo::cycle::solveSystem(cascadeAt(300), *props)).dump();
    const std::optional<cryo::SystemSeed> full =
        cryo::cycle::readSystemSeed(cryo::cycle::solveSystem(cascadeAt(300), *props));
    cyctest::check(full.has_value() && full->loops.size() == 2, "cascade seed to truncate");
    if (full.has_value() && full->loops.size() == 2) {
      const cryo::SystemSeed truncated{{full->loops[0]}};
      const json seeded = cryo::cycle::solveSystem(cascadeAt(300), *props, truncated);
      cyctest::check(seeded.dump() == cold, "a one-loop seed on a cascade is treated as absent");
    }
  }

  // ==== 7. an OUT-OF-BOX seed is CLAMPED into the pressure box, not rejected ======================
  {
    // The seam's one non-obvious semantic, and the reason "absurd seed" is not the same as "rejected
    // seed": a finite, positive but wildly out-of-range pair passes the usability guard and is then
    // clamped by clampProjectPoint onto the SAME box solveBounded would clamp its own x0 onto. The
    // clamped corner is evaluable, so a solve is spent — and Newton from a box corner still converges
    // here, so the accept test (clean convergence below SOLVE_TOL) rightly ACCEPTS it.
    const cryo::SystemResult cold = cryo::cycle::solveSystem(singleAt(305), *props);
    const cryo::SystemResult seeded =
        cryo::cycle::solveSystem(singleAt(305), *props, seedOf(1e-9, 1e12));
    cyctest::check(seeded.ok, "out-of-box seed still solves ok");
    cyctest::check(!hasWarning(seeded, "NO_CONVERGENCE"), "out-of-box seed: no NO_CONVERGENCE");
    cyctest::check(!hasWarning(seeded, "LOOSE_CONVERGENCE"), "out-of-box seed: no LOOSE_CONVERGENCE");
    if (seeded.loops.size() == 1 && cold.loops.size() == 1) {
      // Same root — but NOT byte-identical: a different Newton path reaches the root from a different
      // side, so the two solutions agree to the solver's tolerance, not to the ulp. This is exactly why
      // wiring a seed into a GOLDENED search path forces an engine-version bump + regeneration, and why
      // the coupled module's unwired state is the byte-safe one.
      cyctest::closeTo(seeded.loops[0].Pe, cold.loops[0].Pe, 2, "clamped seed lands the cold Pe");
      cyctest::closeTo(seeded.loops[0].Pc, cold.loops[0].Pc, 2, "clamped seed lands the cold Pc");
    }
    cyctest::check(json(seeded).dump() != json(cold).dump(),
                   "clamped-seed solve is NOT byte-identical to cold (different Newton path)");
  }

  return cyctest::summary("cycle_seed_test");
}
