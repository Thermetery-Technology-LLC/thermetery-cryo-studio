// ============================================================================================
// coupled_test — v0.5 coupled solve-for-power unit gate (D-V5-6), the native mirror of
// src/engine/coupled/coupled.test.ts. REAL CoolProp (makeCoolPropBackend), the real run path
// (cryo::coupled::runCoupledPlate). The cascade CHF rig is the 1hp/1hp R404A/R1150 flooded pot
// (scratchpad/rig-cascade-pot-ihs.cryostudio.json): the cascade cannot absorb kilowatts at
// −69.8 °C, so the die stays under its junction limit and the LOOP caps the allowable.
//
// The mesh is the committed validation/meshes/cpu-evap.stl (binary CAD export in mm, scaled to SI
// then rotated for loadFace '-y' + body-0 hidden — the deriveImportedMesh contract, replicated with
// the plate stl primitives). The cascade + single-stage SystemSpecs are HAND-BUILT here (compileGraph
// lives in the app layer, above cryo_coupled; the web test uses compileGraph, this one transcribes
// the same params — D-V5-6 documents the choice). CoolProp label.
// ============================================================================================
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "cryo/coupled/coupled.hpp"
#include "cryo/coupled/transient_pool.hpp"  // E9/β quasi-static cycle evaluation (D-E9β-6)
#include "cryo/cycle/cycle.hpp"             // solveSystem (the v0.6 steady anchor)
#include "cryo/plate/sample.hpp"            // generateSamplePlate (the β march rig)
#include "cryo/plate/simulate.hpp"          // simulatePlate (the α steady field anchor)
#include "cryo/plate/stl.hpp"  // parseSTL / scaleMesh / rotateMesh90 / splitComponents
#include "cryo/plate/transient.hpp"         // runTransient + PoolDynamics (the β march)
#include "cryo/props.hpp"      // makeCoolPropBackend
#include "golden.hpp"          // cryo::testing::{validationRoot, check, exitCode}

namespace ct = cryo::testing;
namespace cp = cryo::plate;

namespace {

std::vector<std::uint8_t> readBytes(const std::filesystem::path& p) {
  std::ifstream f(p, std::ios::binary);
  return std::vector<std::uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

// deriveImportedMesh for the rig (loadFace '-y' ⇒ rotate X·1; hiddenBodies [0]; center false),
// with the mm→m scale production applies on import. Replicated from the plate stl primitives.
cryo::TriangleMesh loadRigMesh() {
  const std::vector<std::uint8_t> bytes = readBytes(ct::validationRoot() / "meshes" / "cpu-evap.stl");
  const cryo::TriangleMesh raw = cp::scaleMesh(cp::parseSTL(bytes), 0.001);
  const cryo::TriangleMesh rotated = cp::rotateMesh90(raw, cp::RotAxis::X, 1);
  const std::vector<cryo::TriangleMesh> comps = cp::splitComponents(rotated);
  cryo::TriangleMesh merged;
  for (std::size_t i = 0; i < comps.size(); ++i) {
    if (i == 0) continue;  // hiddenBodies [0]
    merged.positions.insert(merged.positions.end(), comps[i].positions.begin(), comps[i].positions.end());
  }
  return merged;
}

cryo::HeatSourceRect rect(double x, double y, double w, double d, double power, const char* label,
                          double tim1R, double tim2R) {
  cryo::HeatSourceRect r;
  r.x = x;
  r.y = y;
  r.w = w;
  r.d = d;
  r.power = power;
  r.label = label;
  r.tim1R = tim1R;
  r.tim2R = tim2R;
  return r;
}

// The rig plate load (GPU die + 6 HBM), transcribed from the rig plate section.
std::vector<cryo::HeatSourceRect> rigSources() {
  return {
      rect(0.02, 0.0165, 0.026, 0.033, 340, "GPU die", 5.882352941176471, 4),
      rect(0.01125, 0.0155, 0.00775, 0.011, 10, "HBM1", 17.647058823529413, 4),
      rect(0.01125, 0.0275, 0.00775, 0.011, 10, "HBM2", 17.647058823529413, 4),
      rect(0.01125, 0.0395, 0.00775, 0.011, 10, "HBM3", 17.647058823529413, 4),
      rect(0.047, 0.0155, 0.00775, 0.011, 10, "HBM4", 17.647058823529413, 4),
      rect(0.047, 0.0275, 0.00775, 0.011, 10, "HBM5", 17.647058823529413, 4),
      rect(0.047, 0.0395, 0.00775, 0.011, 10, "HBM6", 17.647058823529413, 4),
  };
}

cryo::PlateSimInput rigInput(const cryo::TriangleMesh& mesh, const char* solveForLabel,
                             double maxJunctionTemp, std::vector<cryo::HeatSourceRect> sources) {
  cryo::PlateSimInput in;
  in.mesh = mesh;
  in.voxelSize = 0.003;  // coarsened — loop-binding is mesh-independent (see the web test note).
  in.material.name = "copper";
  in.material.k = 390;
  in.hCoolant = 6000;
  in.Tcoolant = 203.35;
  in.wettedMode = cryo::WettedMode::FloodedPool;
  in.floodLevel = 0.8;
  in.floodVaporH = 40;
  in.load.sources = std::move(sources);
  cryo::IhsBlockSpec ihs;
  ihs.x = 0.0055;
  ihs.y = 0.0105;
  ihs.w = 0.055;
  ihs.d = 0.045;
  ihs.thicknessMm = 2;
  in.ihsBlock = ihs;
  cryo::FloodedPoolSpec seed;  // overridden per candidate
  seed.refrigerant = "R1150";
  seed.pressure = 300000;
  in.flooded = seed;
  cryo::SolveForSpec sf;
  sf.label = solveForLabel;
  sf.maxJunctionTemp = maxJunctionTemp;
  in.solveFor = sf;
  return in;
}

cryo::CompressorParams compressor(double disp, double speed, double etaVol, double etaVolSlope,
                                  double etaIsen, double heatLoss) {
  cryo::CompressorParams c;
  c.displacement = disp;
  c.speed = speed;
  c.etaVolumetric = etaVol;
  c.etaVolSlope = etaVolSlope;
  c.etaIsentropic = etaIsen;
  c.heatLossFraction = heatLoss;
  return c;
}

// The rig cascade (loops = [low R1150, high R404A]; low has the evaporator, high the condenser).
cryo::SystemSpec cascadeSpec() {
  cryo::SystemSpec spec;
  spec.kind = cryo::SystemKind::Cascade;

  cryo::LoopSpec low;
  low.id = "thm-comp-lo";
  low.refrigerant = "R1150";
  low.compressor = compressor(1.68e-5, 48.33, 0.234, 0.01, 0.55, 0.1);
  low.expansion = cryo::ExpansionTxv{6};
  cryo::EvaporatorImposedLoad ev;
  ev.Q = 300;  // overridden per candidate
  low.evaporator = ev;

  cryo::LoopSpec high;
  high.id = "thm-comp-hi";
  high.refrigerant = "R404A";
  high.compressor = compressor(1.571e-5, 48.33, 0.958, 0.0225, 0.65, 0.1);
  high.expansion = cryo::ExpansionTxv{5};
  cryo::CondenserParams cond;
  cond.UA = 300;
  cond.mediumInletT = 303.15;
  cond.mediumFlowCapacity = 1200;
  cond.subcooling = 3;
  high.condenser = cond;

  spec.loops = {low, high};
  cryo::CascadeHXSpec hx;
  hx.UA = 19;
  spec.cascadeHX = hx;
  return spec;
}

// A generous single-stage R134a loop condensing at 300 K — never pins ⇒ the plate binds, not the loop.
cryo::SystemSpec singleGenerousSpec() {
  cryo::SystemSpec spec;
  spec.kind = cryo::SystemKind::Single;
  cryo::LoopSpec loop;
  loop.id = "loop-ss";
  loop.refrigerant = "R134a";
  loop.compressor = compressor(1.5e-5, 50, 0.9, 0.0, 0.7, 0.1);
  loop.expansion = cryo::ExpansionTxv{5};
  cryo::CondenserParams cond;
  cond.UA = 800;
  cond.mediumInletT = 300;
  cond.mediumFlowCapacity = 3000;
  cond.subcooling = 3;
  loop.condenser = cond;
  cryo::EvaporatorImposedLoad ev;
  ev.Q = 300;  // overridden per candidate
  loop.evaporator = ev;
  spec.loops = {loop};
  return spec;
}

// A single-stage R134a loop with a THERMAL (UA) cold-loop evaporator (the MAJOR-1 input class): the
// load is NOT in the spec, so the coupled module solves the cycle as-given to recover Q_ref = solved
// Qevap + the reference pool. Solved reference ≈ Qevap 409 W, Pe 78.9 kPa, Te 241.7 K.
cryo::SystemSpec thermalSingleSpec() {
  cryo::SystemSpec spec;
  spec.kind = cryo::SystemKind::Single;
  cryo::LoopSpec loop;
  loop.id = "loop-thermal";
  loop.refrigerant = "R134a";
  loop.compressor = compressor(1.5e-5, 50, 0.9, 0.0, 0.7, 0.1);
  loop.expansion = cryo::ExpansionTxv{5};
  cryo::CondenserParams cond;
  cond.UA = 800;
  cond.mediumInletT = 300;
  cond.mediumFlowCapacity = 3000;
  cond.subcooling = 3;
  loop.condenser = cond;
  cryo::EvaporatorThermal ev;
  ev.UA = 60;
  ev.mediumInletT = 250;
  ev.mediumFlowCapacity = 150;
  loop.evaporator = ev;
  spec.loops = {loop};
  return spec;
}

bool hasWarning(const cryo::PlateSimResult& r, const char* code) {
  for (const cryo::SimWarning& w : r.warnings)
    if (w.code == code) return true;
  return false;
}

}  // namespace

int main() {
  std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
  const cryo::TriangleMesh mesh = loadRigMesh();
  ct::check(!mesh.positions.empty(), "coupled: rig mesh imported");

  // (a) The cascade CHF rig is loop-limited.
  {
    cryo::coupled::CoupledPlateArgs args;
    args.input = rigInput(mesh, "GPU die", 358.15, rigSources());
    args.cycleSpec = cascadeSpec();
    const cryo::PlateSimResult r = cryo::coupled::runCoupledPlate(args, *props);
    ct::check(r.solveForResult.has_value(), "coupled cascade: solveForResult present");
    if (r.solveForResult.has_value()) {
      const cryo::SolveForResult& s = *r.solveForResult;
      ct::check(s.bindingConstraint.has_value() && *s.bindingConstraint == "loop",
                "coupled cascade: binding 'loop'",
                s.bindingConstraint.value_or("(none)"));
      ct::check(s.allowablePower.has_value() && *s.allowablePower < 620 && *s.allowablePower > 0,
                "coupled cascade: 0 < allowable < 620 W",
                std::to_string(s.allowablePower.value_or(-1)));
      ct::check(s.loop.has_value() && s.loop->cycleConverged && s.loop->poolPressure > 0,
                "coupled cascade: loop readout, cycle converged, sub-critical pool");
      // D-V6-2: the loop block carries the capacity ceiling x (≈329 W = allowable + Σothers) and the
      // turndown floor (~2.25 W). capacity is a Q_total, distinct from the designated allowablePower.
      ct::check(s.loop.has_value() && s.loop->capacity.has_value() && *s.loop->capacity > 320 &&
                    *s.loop->capacity < 340,
                "coupled cascade: loop capacity ≈329 W",
                std::to_string(s.loop.has_value() ? s.loop->capacity.value_or(-1) : -1));
      ct::check(s.loop.has_value() && s.loop->turndownFloor.has_value() && *s.loop->turndownFloor > 1 &&
                    *s.loop->turndownFloor < 6,
                "coupled cascade: turndown floor ~2.25 W");
      // R1/C2 probe-budget pin: the loop-limited path is ONE plate solve — the ceiling probe,
      // whose accepted result the finish() replay cache returns verbatim (coupled-0.8.0). A
      // regression that re-runs the verification (or adds probes) fails this loudly.
      ct::check(s.solves == 1, "coupled cascade: solves == 1 (ceiling probe + replayed finish)",
                std::to_string(s.solves));
    }
    ct::check(hasWarning(r, "SOLVEFOR_LOOP_LIMITED"), "coupled cascade: SOLVEFOR_LOOP_LIMITED");
    ct::check(r.provenance.has_value() && r.provenance->coupledEngineVersion.has_value() &&
                  *r.provenance->coupledEngineVersion == "coupled-0.8.1",
              "coupled cascade: coupledEngineVersion stamped");
  }

  // (b) A loop-generous single-stage lands junction-bound at or below its requested limit.
  {
    constexpr double limit = 245;
    cryo::coupled::CoupledPlateArgs args;
    args.input = rigInput(mesh, "GPU die", limit, rigSources());
    args.cycleSpec = singleGenerousSpec();
    const cryo::PlateSimResult r = cryo::coupled::runCoupledPlate(args, *props);
    ct::check(r.solveForResult.has_value(), "coupled loop-generous: solveForResult present");
    if (r.solveForResult.has_value()) {
      const cryo::SolveForResult& s = *r.solveForResult;
      const std::string b = s.bindingConstraint.value_or("(none)");
      ct::check(b == "junction", "coupled loop-generous: binding junction", b);
      ct::check(s.allowablePower.has_value() && *s.allowablePower > 0,
                "coupled loop-generous: allowable > 0");
      ct::check(s.achievedJunctionTemp.has_value() &&
                    *s.achievedJunctionTemp <= limit + 1e-9,
                "coupled loop-generous: achieved junction at or below requested limit");
      ct::check(s.loop.has_value() && s.loop->cycleConverged,
                "coupled loop-generous: loop readout, cycle converged");
      // D-V6-1 LOOSE hardening: the loop capacity is a NO_CONVERGENCE boundary (not a Pc pin). The
      // cycle converges cleanly to ~4798 W then goes LOOSE (residual ≈ 9e-5..9.4e-4) by ~4799-4800 W;
      // the `ok`-only oracle accepted that CoolProp-state knife-edge, so loop.capacity was not
      // byte-repeatable. The hardened oracle lands capacity in the CLEAN region (< the LOOSE band).
      ct::check(s.loop.has_value() && s.loop->capacity.has_value() && *s.loop->capacity > 4700 &&
                    *s.loop->capacity < 4799,
                "coupled loop-generous: capacity in the CLEAN region, not the LOOSE knife-edge",
                std::to_string(s.loop.has_value() ? s.loop->capacity.value_or(-1) : -1));
      // R1/C3 probe-budget pin: cCeil + the (infeasible) authored-power probe + the floor probe +
      // the hybrid-secant tail (~5 probes, ±1 inside the closure's noise) + a REPLAYED finish
      // (C2). A regression toward the pre-R1 count (11: extra bracket probe, un-cached finish)
      // fails loudly.
      ct::check(s.solves <= 9, "coupled loop-generous: probe budget (solves <= 9, R1)",
                std::to_string(s.solves));
    }
    ct::check(!hasWarning(r, "SOLVEFOR_LOOP_LIMITED"),
              "coupled loop-generous: no SOLVEFOR_LOOP_LIMITED");
    // Byte-repeatable in-process: a second solve reproduces the capacity exactly (the invariant the
    // intermittent web double-solve failure violated). NOTE-4 (v0.6 review): force maximally divergent
    // CoolProp guess-state between the repeats — a cascade solve (R1150 near-critical, a very different
    // region) pollutes the caches the intermittent failure rode — then assert a THIRD solve is still
    // byte-equal.
    const cryo::PlateSimResult r2 = cryo::coupled::runCoupledPlate(args, *props);
    {
      cryo::coupled::CoupledPlateArgs pollute;
      pollute.input = rigInput(mesh, "GPU die", 358.15, rigSources());
      pollute.cycleSpec = cascadeSpec();
      cryo::coupled::runCoupledPlate(pollute, *props);  // divergent guess-state
    }
    const cryo::PlateSimResult r3 = cryo::coupled::runCoupledPlate(args, *props);
    const auto cap = [](const cryo::PlateSimResult& x) {
      return x.solveForResult.has_value() && x.solveForResult->loop.has_value()
                 ? x.solveForResult->loop->capacity
                 : std::optional<double>{};
    };
    ct::check(cap(r).has_value() && cap(r) == cap(r2) && cap(r) == cap(r3),
              "coupled loop-generous: loop.capacity byte-repeatable across divergent-state solves");
  }

  // (c) Infeasible-at-zero: the other sources alone exceed the loop capacity → 0 W, 'loop'.
  {
    std::vector<cryo::HeatSourceRect> cranked = rigSources();
    for (cryo::HeatSourceRect& s : cranked)
      if (s.label.has_value() && *s.label == "GPU die") s.power = 6000;  // now an "other"
    cryo::coupled::CoupledPlateArgs args;
    args.input = rigInput(mesh, "HBM1", 358.15, cranked);
    args.cycleSpec = cascadeSpec();
    const cryo::PlateSimResult r = cryo::coupled::runCoupledPlate(args, *props);
    ct::check(r.solveForResult.has_value(), "coupled infeasible-at-zero: solveForResult present");
    if (r.solveForResult.has_value()) {
      const cryo::SolveForResult& s = *r.solveForResult;
      ct::check(s.bindingConstraint.has_value() && *s.bindingConstraint == "loop",
                "coupled infeasible-at-zero: binding 'loop'");
      ct::check(s.allowablePower.has_value() && *s.allowablePower == 0,
                "coupled infeasible-at-zero: allowable 0 W");
      // R1/C2: this finish(0) has NO probe behind it (xDes <= 0 — stage 2 never ran), so the
      // replay cache must MISS and the verification forward must still run: exactly one solve.
      ct::check(s.solves == 1, "coupled infeasible-at-zero: solves == 1 (uncached finish ran)",
                std::to_string(s.solves));
    }
    ct::check(hasWarning(r, "SOLVEFOR_LIMIT_UNREACHABLE"),
              "coupled infeasible-at-zero: SOLVEFOR_LIMIT_UNREACHABLE");
    ct::check(hasWarning(r, "SOLVEFOR_LOOP_LIMITED"),
              "coupled infeasible-at-zero: SOLVEFOR_LOOP_LIMITED");
  }

  // (c2) R1/C3 — LIMIT_UNREACHABLE at the FLOOR under the demoted floor-probe order. Designate a
  // 10 W HBM while the OTHER sources (die at 200 W + 5 HBM) pin Q_total ≥ 250 W — the pool then
  // cannot ride the turndown into deep vacuum (the sole-source trap: at ~2 W total this cascade's
  // pool legitimately reaches ~140 K), so a 150 K junction limit is genuinely unreachable at
  // every load. The certified-ceiling flow must still CERTIFY that with actual probes, in the
  // NEW order: cCeil (junction-infeasible), then the INTERIOR authored-power probe p0 = 10 W
  // (infeasible → tightens hi), then the floor probe at loDes = 0 (infeasible → the certificate),
  // and finish() REPLAYS the floor probe (C2 cache) — exactly three plate solves, landing 0 W,
  // classified from the floor probe.
  {
    std::vector<cryo::HeatSourceRect> reduced = rigSources();
    for (cryo::HeatSourceRect& s : reduced)
      if (s.label.has_value() && *s.label == "GPU die") s.power = 200;  // Σothers = 250 < capacity
    cryo::coupled::CoupledPlateArgs args;
    args.input = rigInput(mesh, "HBM1", 150.0, reduced);
    args.cycleSpec = cascadeSpec();
    const cryo::PlateSimResult r = cryo::coupled::runCoupledPlate(args, *props);
    ct::check(r.solveForResult.has_value(), "coupled floor-unreachable: solveForResult present");
    if (r.solveForResult.has_value()) {
      const cryo::SolveForResult& s = *r.solveForResult;
      ct::check(s.converged, "coupled floor-unreachable: converged (the floor is a definite answer)");
      ct::check(s.bindingConstraint.has_value() && *s.bindingConstraint == "junction",
                "coupled floor-unreachable: classified from the floor probe (junction)",
                s.bindingConstraint.value_or("(none)"));
      ct::check(s.allowablePower.has_value() && *s.allowablePower == 0,
                "coupled floor-unreachable: allowable == loDes == 0 W",
                std::to_string(s.allowablePower.value_or(-1)));
      ct::check(s.solves == 3,
                "coupled floor-unreachable: solves == 3 (ceiling + interior + floor, replayed finish)",
                std::to_string(s.solves));
    }
    ct::check(hasWarning(r, "SOLVEFOR_LIMIT_UNREACHABLE"),
              "coupled floor-unreachable: SOLVEFOR_LIMIT_UNREACHABLE certified");
  }

  // (d) Determinism: a double solve is byte-identical (allowable + binding + converged).
  {
    cryo::coupled::CoupledPlateArgs args;
    args.input = rigInput(mesh, "GPU die", 358.15, rigSources());
    args.cycleSpec = cascadeSpec();
    const cryo::PlateSimResult a = cryo::coupled::runCoupledPlate(args, *props);
    const cryo::PlateSimResult b = cryo::coupled::runCoupledPlate(args, *props);
    const bool same =
        a.solveForResult.has_value() && b.solveForResult.has_value() &&
        a.solveForResult->allowablePower == b.solveForResult->allowablePower &&
        a.solveForResult->achievedJunctionTemp == b.solveForResult->achievedJunctionTemp &&
        a.solveForResult->bindingConstraint == b.solveForResult->bindingConstraint &&
        a.solveForResult->solves == b.solveForResult->solves &&
        a.solveForResult->loop.has_value() && b.solveForResult->loop.has_value() &&
        a.solveForResult->loop->poolPressure == b.solveForResult->loop->poolPressure &&
        a.Tmax == b.Tmax;
    ct::check(same, "coupled: double solve is byte-identical");
  }

  // The sole-source GPU die alone (Σothers = 0), for the v0.5.1 turndown cases below.
  const auto soleDie = [&]() {
    return std::vector<cryo::HeatSourceRect>{rigSources().front()};
  };

  // (e) v0.5.1 SOLE-SOURCE cascade: the zero probe is Q_total = 0 (TURNDOWN, not capacity), so the
  // allowable is a POSITIVE loop bound — NOT the pre-fix false 0 W + FLOODED_TABLE_MISSING.
  {
    cryo::coupled::CoupledPlateArgs args;
    args.input = rigInput(mesh, "GPU die", 358.15, soleDie());
    args.cycleSpec = cascadeSpec();
    const cryo::PlateSimResult r = cryo::coupled::runCoupledPlate(args, *props);
    ct::check(r.solveForResult.has_value(), "coupled sole-source cascade: solveForResult present");
    if (r.solveForResult.has_value()) {
      const cryo::SolveForResult& s = *r.solveForResult;
      ct::check(s.allowablePower.has_value() && *s.allowablePower > 0,
                "coupled sole-source cascade: allowable > 0 (not false 0 W)",
                std::to_string(s.allowablePower.value_or(-1)));
      const std::string b = s.bindingConstraint.value_or("(none)");
      ct::check(b == "loop" || b == "chf", "coupled sole-source cascade: binding loop/chf", b);
      if (b == "loop")
        ct::check(s.loop.has_value() && s.loop->cycleConverged,
                  "coupled sole-source cascade: loop readout, cycle converged at boundary");
    }
    ct::check(!hasWarning(r, "FLOODED_TABLE_MISSING"),
              "coupled sole-source cascade: no raw FLOODED_TABLE_MISSING");
    ct::check(!hasWarning(r, "SOLVEFOR_LIMIT_UNREACHABLE"),
              "coupled sole-source cascade: no false SOLVEFOR_LIMIT_UNREACHABLE");
  }

  // (f) v0.5.1 SOLE-SOURCE single-stage: the plate binds with a positive allowable, not a false 0 W.
  {
    cryo::coupled::CoupledPlateArgs args;
    args.input = rigInput(mesh, "GPU die", 270, soleDie());
    args.cycleSpec = singleGenerousSpec();
    const cryo::PlateSimResult r = cryo::coupled::runCoupledPlate(args, *props);
    ct::check(r.solveForResult.has_value(), "coupled sole-source single: solveForResult present");
    if (r.solveForResult.has_value()) {
      const cryo::SolveForResult& s = *r.solveForResult;
      ct::check(s.allowablePower.has_value() && *s.allowablePower > 0,
                "coupled sole-source single: allowable > 0");
      const std::string b = s.bindingConstraint.value_or("(none)");
      ct::check(b == "junction" || b == "chf", "coupled sole-source single: binding junction/chf", b);
    }
    ct::check(!hasWarning(r, "FLOODED_TABLE_MISSING"),
              "coupled sole-source single: no raw FLOODED_TABLE_MISSING");
    ct::check(!hasWarning(r, "SOLVEFOR_LIMIT_UNREACHABLE"),
              "coupled sole-source single: no false SOLVEFOR_LIMIT_UNREACHABLE");
  }

  // (g) v0.5.1 SOLE-SOURCE cascade with input.flooded ABSENT (the CLI/native path): the module must
  // reconstruct the reference (seed) pool from Q_ref so the zero probe (TURNDOWN) still resolves a
  // pool — else the answer collapses to 0 W. A positive answer proves the derived seed pool was used.
  {
    cryo::coupled::CoupledPlateArgs args;
    args.input = rigInput(mesh, "GPU die", 358.15, soleDie());
    args.input.flooded = std::nullopt;  // no pre-snapshot — force the Q_ref reconstruction
    args.cycleSpec = cascadeSpec();
    const cryo::PlateSimResult r = cryo::coupled::runCoupledPlate(args, *props);
    ct::check(r.solveForResult.has_value(), "coupled sole-source (no seed): solveForResult present");
    if (r.solveForResult.has_value()) {
      const cryo::SolveForResult& s = *r.solveForResult;
      ct::check(s.allowablePower.has_value() && *s.allowablePower > 0,
                "coupled sole-source (no seed): allowable > 0 (reference pool reconstructed)");
    }
    ct::check(!hasWarning(r, "FLOODED_TABLE_MISSING"),
              "coupled sole-source (no seed): no raw FLOODED_TABLE_MISSING");
    ct::check(!hasWarning(r, "FLOODED_SOURCE_MISSING"),
              "coupled sole-source (no seed): no FLOODED_SOURCE_MISSING");
  }

  // (h) v0.5.1 MAJOR-1: a THERMAL/UA cold-loop evaporator resolves Q_ref from the SOLVED load and
  // reconstructs the seed pool with input.flooded ABSENT (the raw CLI / native-direct path). Pre-fix
  // Q_ref=0 for thermal skipped reconstruction => the original 0-W + FLOODED_*_MISSING re-leak.
  {
    cryo::coupled::CoupledPlateArgs args;
    args.input = rigInput(mesh, "GPU die", 358.15, soleDie());
    args.input.flooded = std::nullopt;  // no pre-snapshot — the CLI/native-direct path
    args.cycleSpec = thermalSingleSpec();
    const cryo::PlateSimResult r = cryo::coupled::runCoupledPlate(args, *props);
    ct::check(r.solveForResult.has_value(), "coupled thermal cold-loop: solveForResult present");
    if (r.solveForResult.has_value()) {
      const cryo::SolveForResult& s = *r.solveForResult;
      ct::check(s.allowablePower.has_value() && *s.allowablePower > 0,
                "coupled thermal cold-loop: allowable > 0 (Q_ref from solved load, seed reconstructed)",
                std::to_string(s.allowablePower.value_or(-1)));
    }
    ct::check(!hasWarning(r, "FLOODED_TABLE_MISSING"),
              "coupled thermal cold-loop: no raw FLOODED_TABLE_MISSING");
    ct::check(!hasWarning(r, "FLOODED_SOURCE_MISSING"),
              "coupled thermal cold-loop: no FLOODED_SOURCE_MISSING");
    ct::check(!hasWarning(r, "SOLVEFOR_LIMIT_UNREACHABLE"),
              "coupled thermal cold-loop: no false SOLVEFOR_LIMIT_UNREACHABLE");
  }

  // (i) D-V6-6 SHIPPING-DEFAULT rig shape: sole source, floodVaporH = 0 (adiabatic vapor space) +
  // level 0.5. The three field failures were the zero anchor on exactly this shape; the two-stage
  // search never probes zero flux ⇒ a positive loop-bound answer with a finite junction, no NaN.
  {
    cryo::coupled::CoupledPlateArgs args;
    args.input = rigInput(mesh, "GPU die", 358.15, soleDie());
    args.input.floodVaporH = 0;
    args.input.floodLevel = 0.5;
    args.cycleSpec = cascadeSpec();
    const cryo::PlateSimResult r = cryo::coupled::runCoupledPlate(args, *props);
    ct::check(r.solveForResult.has_value(), "coupled default-vapor: solveForResult present");
    if (r.solveForResult.has_value()) {
      const cryo::SolveForResult& s = *r.solveForResult;
      ct::check(s.allowablePower.has_value() && *s.allowablePower > 0 && std::isfinite(*s.allowablePower),
                "coupled default-vapor: positive finite allowable (no zero-anchor bail)",
                std::to_string(s.allowablePower.value_or(-1)));
      ct::check(s.loop.has_value() && s.loop->capacity.has_value() && *s.loop->capacity > 328 &&
                    *s.loop->capacity < 331,
                "coupled default-vapor: stage-1 x ≈ 329.45 ± 1 W");
    }
    ct::check(std::isfinite(r.Tmax), "coupled default-vapor: finite Tmax");
    ct::check(!hasWarning(r, "SOLVEFOR_NOT_CONVERGED"), "coupled default-vapor: no NOT_CONVERGED");
    ct::check(!hasWarning(r, "FLOODED_TABLE_MISSING"), "coupled default-vapor: no FLOODED_TABLE_MISSING");
  }

  // (j) D-V6-3 coupled-FORWARD overload (8 kW, solveFor OFF): the cascade cannot absorb it ⇒ REFUSE
  // (LOOP_CAPACITY_EXCEEDED critical, ok:false), not a confident junction temperature.
  {
    std::vector<cryo::HeatSourceRect> cranked = rigSources();
    for (cryo::HeatSourceRect& s : cranked)
      if (s.label.has_value() && *s.label == "GPU die") s.power = 8000;
    cryo::coupled::CoupledPlateArgs args;
    args.input = rigInput(mesh, "GPU die", 358.15, cranked);
    args.input.solveFor = std::nullopt;  // forward run
    args.input.floodVaporH = 0;
    args.input.floodLevel = 0.5;
    args.cycleSpec = cascadeSpec();
    const cryo::PlateSimResult r = cryo::coupled::runCoupledPlate(args, *props);
    ct::check(!r.ok, "coupled forward overload: ok:false refusal");
    ct::check(hasWarning(r, "LOOP_CAPACITY_EXCEEDED"), "coupled forward overload: LOOP_CAPACITY_EXCEEDED");
    ct::check(!r.solveForResult.has_value(), "coupled forward overload: no solveForResult");
    ct::check(!r.forwardLoop.has_value(), "coupled forward overload: no loop block on refusal");
  }

  // (k) D-V6-3 coupled-FORWARD feasible (a sole 50 W die, solveFor OFF): the honest floated pool +
  // the merged cycle envelope warning (subatmospheric low side at 50 W).
  {
    std::vector<cryo::HeatSourceRect> lowDie = {rigSources().front()};
    lowDie.front().power = 50;
    cryo::coupled::CoupledPlateArgs args;
    args.input = rigInput(mesh, "GPU die", 358.15, lowDie);
    args.input.solveFor = std::nullopt;  // forward run
    args.input.floodVaporH = 0;
    args.input.floodLevel = 0.5;
    args.cycleSpec = cascadeSpec();
    const cryo::PlateSimResult r = cryo::coupled::runCoupledPlate(args, *props);
    ct::check(r.ok, "coupled forward feasible: ok");
    ct::check(r.forwardLoop.has_value() && r.forwardLoop->poolPressure > 0 &&
                  r.forwardLoop->cycleConverged,
              "coupled forward feasible: forwardLoop present, cycle converged");
    ct::check(r.forwardLoop.has_value() && !r.forwardLoop->capacity.has_value(),
              "coupled forward feasible: capacity absent on the forward path");
    ct::check(hasWarning(r, "SUBATMOSPHERIC_EVAP"),
              "coupled forward feasible: merged SUBATMOSPHERIC_EVAP");
  }

  // (l) E9/β D-E9β-10b — quasi-static consistency: constant power below capacity, DYNAMIC pool
  // → the march settles onto the v0.6 coupled STEADY operating point (Pe(Q) from solveSystem
  // at the imposed load — exactly what the coupled forward path floats the pool to) and the α
  // steady field at that pool state. Also pins the transient_pool surface: stage-1 capacity +
  // the Pe(Q) inversion round-trip under the STRICT feasibility predicate.
  {
    const cryo::SystemSpec spec = singleGenerousSpec();  // fast single-stage R134a
    const cryo::coupled::TransientLoopCapacity cap =
        cryo::coupled::evaluateTransientLoopCapacity(spec, *props);
    ct::check(cap.ok, "beta pool: capacity evaluation ok", cap.error);
    ct::check(cap.bounded && cap.capacityW > 4700 && cap.capacityW < 4799,
              "beta pool: stage-1 x matches the v0.6 hardened capacity band",
              std::to_string(cap.capacityW));

    // The v0.6 steady anchor at the march duty.
    const double A = 200.0;
    cryo::SystemSpec at = spec;
    {
      cryo::EvaporatorImposedLoad ev;
      ev.Q = A;
      ev.flooded = true;
      at.loops[0].evaporator = ev;
    }
    const cryo::SystemResult cyc = cryo::cycle::solveSystem(at, *props);
    ct::check(cyc.ok && std::isfinite(cyc.loops[0].Pe), "beta pool: steady anchor solves");
    const double PeA = cyc.loops[0].Pe;

    // Inversion round-trip: Q_evap(Pe(A)) must recover A within the relaxed tolerance band.
    const cryo::coupled::TransientCycleDraw draw = cryo::coupled::evalCyclePumpAtPoolPressure(
        spec, *props, PeA, /*warmStartQW=*/150.0, cap.turndownFloorW, cap.capacityW);
    ct::check(draw.ok, "beta pool: inversion returns an operating point");
    ct::check(std::abs(draw.PeSolvedPa - PeA) <= 2e-3 * PeA,
              "beta pool: inversion suction within the relaxed band",
              std::to_string(draw.PeSolvedPa) + " vs " + std::to_string(PeA));
    ct::check(std::abs(draw.QevapW - A) <= 0.05 * A,
              "beta pool: inversion duty recovers the imposed load (5%)",
              std::to_string(draw.QevapW));

    // The DYNAMIC march from a perturbed pool state relaxes onto (PeA, the α steady field).
    cryo::plate::TransientInput tin;
    tin.plate.mesh = cryo::plate::generateSamplePlate();
    tin.plate.voxelSize = 0.002;
    tin.plate.material = {"copper", 390, 8960.0, 385.0};
    tin.plate.hCoolant = 5000;  // unused in flooded mode
    tin.plate.Tcoolant = 250;   // unused in flooded mode
    tin.plate.wettedMode = cryo::WettedMode::FloodedPool;
    tin.plate.floodLevel = 0.7;
    tin.plate.floodVaporH = 40;
    const double P0 = 0.98 * PeA;  // 2% below the steady point
    {
      cryo::FloodedPoolSpec pool;
      pool.refrigerant = "R134a";
      pool.pressure = P0;
      tin.plate.flooded = pool;
    }
    cryo::HeatSourceRect die;
    die.x = 0.01;
    die.y = 0.01;
    die.w = 0.04;
    die.d = 0.04;
    die.power = A;
    die.label = "die";
    tin.plate.load.sources.push_back(die);
    tin.profiles.push_back({"die", cryo::plate::constantProfile(A)});

    std::vector<cryo::SimWarning> tw;
    const cryo::SatTable table = cryo::buildSatTable(*props, "R134a", 0.4 * P0, 1.8 * PeA, 128,
                                                     tw, cryo::SatTableColumns::Eos);
    ct::check(!table.P.empty(), "beta pool: march table built");

    cryo::plate::PoolDynamics dyn;
    dyn.capacityW = cap.capacityW;
    dyn.turndownFloorW = cap.turndownFloorW;
    dyn.cycleEval = [&](double Ppool, double warmQ) {
      const cryo::coupled::TransientCycleDraw d = cryo::coupled::evalCyclePumpAtPoolPressure(
          spec, *props, Ppool, warmQ, cap.turndownFloorW, cap.capacityW);
      cryo::plate::PoolCycleEval ev;
      ev.ok = d.ok;
      ev.QevapW = d.QevapW;
      ev.mdotKgS = d.mdotKgS;
      return ev;
    };
    cryo::plate::TransientSpec mspec;
    mspec.step.dtMaxS = 0.005;  // sample-plate pool is a few mL — windows must stay ≲ its τ
    mspec.pool.posture = cryo::plate::PoolPosture::Dynamic;
    mspec.pool.macroStepK = 2;

    // (l.1) HOLD at the coupled steady point: seeding the pool AT Pe(A) (the plate seed is the
    // steady solve there), the dynamic pool must stay put — Q̄_pool == A == Q_pump(PeA) up to
    // the CG floor and the relaxed inversion band. This is the equilibrium identity of
    // D-E9β-4 measured through the REAL cycle.
    {
      cryo::plate::TransientInput hold = tin;
      hold.plate.flooded->pressure = PeA;
      cryo::plate::TransientSpec hspec = mspec;
      hspec.durationS = 0.2;
      const cryo::plate::TransientResult r =
          cryo::plate::runTransient(hold, hspec, {}, table, nullptr, 0, &dyn);
      ct::check(r.ok, "beta pool hold: dynamic march ok", r.error.value_or(""));
      if (r.ok) {
        const double Pend = r.poolPressurePa.back();
        ct::check(std::abs(Pend - PeA) <= 5e-3 * PeA,
                  "beta pool hold: the pool HOLDS the v0.6 steady point (<0.5% drift)",
                  "Pend = " + std::to_string(Pend) + " PeA = " + std::to_string(PeA));
        // α steady field at the pool state.
        cryo::PlateSimInput steadyIn = hold.plate;
        const cryo::PlateSimResult steady = cryo::plate::simulatePlate(steadyIn, table);
        ct::check(steady.ok, "beta pool hold: α steady anchor solves");
        ct::check(std::abs(r.lastStep.Tmax - steady.Tmax) < 0.5,
                  "beta pool hold: final field within 0.5 K of the α steady field",
                  std::to_string(r.lastStep.Tmax) + " vs " + std::to_string(steady.Tmax));
        bool rising = false;
        for (const cryo::SimWarning& w : r.warnings)
          rising = rising || w.code == "TRANSIENT_POOL_RISING";
        ct::check(!rising, "beta pool hold: no capacity badge below the ceiling");
      }
    }

    // (l.2) CONTRACTION from a perturbed pool: seeded 2% below Pe(A) the pool must move
    // MONOTONICALLY toward the steady point and close ≥ 30% of the gap inside the short
    // horizon. (Full convergence rides the PLATE's own thermal constant — the seed field is
    // steady at P0, so part of the duty warms the plate while T_sat chases it; the residual
    // offset decays with τ_plate ≈ 4 s, far past a ctest horizon. Documented in D-E9β-10b.)
    {
      cryo::plate::TransientSpec cspec = mspec;
      cspec.durationS = 0.12;
      const cryo::plate::TransientResult r =
          cryo::plate::runTransient(tin, cspec, {}, table, nullptr, 0, &dyn);
      ct::check(r.ok, "beta pool contraction: dynamic march ok", r.error.value_or(""));
      if (r.ok) {
        const double Pend = r.poolPressurePa.back();
        ct::check(Pend > P0 && Pend < PeA + 0.01 * PeA,
                  "beta pool contraction: pool moves toward the steady point, no overshoot",
                  "P0 = " + std::to_string(P0) + " Pend = " + std::to_string(Pend) +
                      " PeA = " + std::to_string(PeA));
        ct::check(std::abs(Pend - PeA) < 0.7 * std::abs(P0 - PeA),
                  "beta pool contraction: >=30% of the gap closed in the horizon",
                  "gap0 = " + std::to_string(std::abs(P0 - PeA)) +
                      " gapEnd = " + std::to_string(std::abs(Pend - PeA)));
      }
    }
  }

  return ct::exitCode();
}
