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
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <vector>

#include "cryo/coupled/coupled.hpp"
#include "cryo/coupled_htc_version.hpp"
#include "cryo/coupled/transient_pool.hpp"  // E9/β quasi-static cycle evaluation (D-E9β-6)
#include "cryo/cycle/cycle.hpp"             // solveSystem (the v0.6 steady anchor)
#include "cryo/plate/sample.hpp"            // generateSamplePlate (the β march rig)
#include "cryo/plate/simulate.hpp"          // simulatePlate (the α steady field anchor)
#include "cryo/plate/solve_for.hpp"         // kSolveForChfResolutionRel (E12 inheritance band)
#include "cryo/plate/stl.hpp"  // parseSTL / scaleMesh / rotateMesh90 / splitComponents
#include "cryo/plate/thin_features.hpp"  // 2C.5b: the measurement count and the cache test switch
#include "cryo/plate/transient.hpp"         // runTransient + PoolDynamics (the β march)
#include "cryo/props.hpp"      // makeCoolPropBackend
#include "golden.hpp"          // cryo::testing::{validationRoot, check, exitCode}

namespace ct = cryo::testing;
namespace cp = cryo::plate;

namespace {

struct CountingDiscretizationProps final : cryo::PropsAPI {
  int calls{0};
  double props(const std::string&, const std::string&, double, const std::string&, double,
               const std::string&) override { ++calls; return 0; }
  double TdewAtP(const std::string&, double) override { ++calls; return 0; }
  double TbubbleAtP(const std::string&, double) override { ++calls; return 0; }
  double PdewAtT(const std::string&, double) override { ++calls; return 0; }
  double PbubbleAtT(const std::string&, double) override { ++calls; return 0; }
  double Tcrit(const std::string&) override { ++calls; return 0; }
  double Pcrit(const std::string&) override { ++calls; return 0; }
  double Tmin(const std::string&) override { ++calls; return 0; }
  double Pmin(const std::string&) override { ++calls; return 0; }
  cryo::SaturationDome saturationDome(const std::string&, int) override { ++calls; return {}; }
  std::vector<cryo::FluidInfo> fluids() override { ++calls; return {}; }
};
void checkDiscretizationBeforeCycle() {
  CountingDiscretizationProps props;
  cryo::coupled::CoupledPlateArgs args;
  args.input.wettedMode = cryo::WettedMode::Bath;  // no cycle-backed bath closure
  cryo::DiscretizationSpec method;
  method.mode = cryo::DiscretizationMode::Adaptive;
  method.adaptive = cryo::AdaptiveDiscretizationPolicy{};
  args.input.discretization = method;
  for (bool solveFor : {false, true}) {
    if (solveFor) args.input.solveFor = cryo::SolveForSpec{};
    const auto r = cryo::coupled::runCoupledPlate(args, props);
    ct::check(props.calls == 0 && !r.ok && r.T.empty() && r.warnings.size() == 1 &&
              r.warnings[0].code == "E16_ADAPTIVE_UNAVAILABLE",
              "E16: coupled forward and inverse refuse adaptive before cycle/property work");
  }
  args.input.discretization->adaptive->maxCells = 9007199254740992LL;
  const auto invalid = cryo::coupled::runCoupledPlate(args, props);
  ct::check(props.calls == 0 && !invalid.ok && invalid.warnings.size() == 1 &&
            invalid.warnings[0].code == "E16_DISCRETIZATION_INVALID",
            "E16: coupled typed invalid budget refuses before cycle/property work");
}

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

bool hasCriticalWarning(const cryo::PlateSimResult& r, const char* code) {
  for (const cryo::SimWarning& w : r.warnings)
    if (w.code == code && w.severity == cryo::WarningSeverity::Critical) return true;
  return false;
}

/// The message carried by the first warning with `code`, or "(absent)" — so a missing row fails a
/// text comparison loudly instead of comparing two empty strings. Web twin: messageOf().
std::string warningMessage(const cryo::PlateSimResult& r, const char* code) {
  for (const cryo::SimWarning& w : r.warnings)
    if (w.code == code) return w.message;
  return "(absent)";
}

// R1 remediation: the demo1-r290-chiller loop, hand-transcribed (the compileGraph rule — the app
// layer sits above cryo_coupled). A generous single-stage R290 chiller whose FLOODED plate hits
// the pool CHF bound long before the loop capacity — the geometric-tightening rig's cycle.
cryo::SystemSpec r290ChillerSpec() {
  cryo::SystemSpec spec;
  spec.kind = cryo::SystemKind::Single;
  cryo::LoopSpec loop;
  loop.id = "loop-r290";
  loop.refrigerant = "R290";
  loop.compressor = compressor(1.6e-5, 48.33, 0.85, 0.02, 0.65, 0.1);
  loop.expansion = cryo::ExpansionTxv{6};
  cryo::CondenserParams cond;
  cond.UA = 250;
  cond.mediumInletT = 298.15;
  cond.mediumFlowCapacity = 800;
  cond.subcooling = 3;
  loop.condenser = cond;
  cryo::EvaporatorImposedLoad ev;
  ev.Q = 300;  // overridden per candidate
  loop.evaporator = ev;
  spec.loops = {loop};
  return spec;
}

// The box-mesh flooded plate (the solvefor_test floodedInput shape, floodLevel 0.8) — a sole
// 10×10 mm die on a 20×20×10 mm block, submerged to 80 %: the pool CHF binds at a load far
// below the R290 chiller's multi-kW ceiling, so the stage-2 ceiling probe is CHF-OVER.
cryo::PlateSimInput boxFloodedInput(double power, const char* solveForLabel, double maxJunctionTemp) {
  cryo::PlateSimInput in;
  in.mesh = cp::makeBoxMesh({0, 0, 0}, {0.02, 0.02, 0.01});
  in.voxelSize = 1e-3;
  in.material = {"copper", 390};
  in.hCoolant = 0;
  in.Tcoolant = std::numeric_limits<double>::quiet_NaN();
  in.wettedMode = cryo::WettedMode::FloodedPool;
  in.floodLevel = 0.8;
  in.floodVaporH = 40;
  cryo::FloodedPoolSpec seed;  // overridden per candidate
  seed.refrigerant = "R290";
  seed.pressure = 100000;
  in.flooded = seed;
  cryo::HeatSourceRect r;
  r.x = 0.005;
  r.y = 0.005;
  r.w = 0.01;
  r.d = 0.01;
  r.power = power;
  r.label = "die";
  r.contactResistance = 20;
  in.load.sources.push_back(r);
  cryo::SolveForSpec sf;
  sf.label = solveForLabel;
  sf.maxJunctionTemp = maxJunctionTemp;
  in.solveFor = sf;
  return in;
}

// E12δ (#56/#57) — THE RE-AIMED JET RIG. A thin 40×40×4 mm plate with a centred 10×10 mm die, the
// same shape the seam suite re-aimed to (jetSeam.test.ts / jet_seam_test.cpp boxInput), for the
// same reason: on a 10 mm-thick block the governing pool face is a SIDEWALL, which a top-face jet
// never credits after #56, so the block cannot demonstrate an uplift at any flood level (measured:
// 167.8125 W with and without the jet at floodLevel 1). On the thin plate the `+z` family governs.
//
// `floodLevel` is a PARAMETER because both values are load-bearing: at 0.8 the only `+z` faces
// (cell centre 3.5 mm) sit above the 3.2 mm liquid line, so the eligible set footprint ∧ submerged
// is EMPTY and the credit must hard-drop (#57); at 1.0 they are all submerged and it lands.
// `solveForLabel == nullptr` ⇒ a plain coupled FORWARD run (no solve-for block).
cryo::PlateSimInput jetPlateInput(double power, const char* solveForLabel, double maxJunctionTemp,
                                  double floodLevel) {
  cryo::PlateSimInput in;
  in.mesh = cp::makeBoxMesh({0, 0, 0}, {0.04, 0.04, 0.004});
  in.voxelSize = 1e-3;
  in.material = {"copper", 390};
  in.hCoolant = 0;
  in.Tcoolant = std::numeric_limits<double>::quiet_NaN();
  in.wettedMode = cryo::WettedMode::FloodedPool;
  in.floodLevel = floodLevel;
  in.floodVaporH = 40;
  cryo::FloodedPoolSpec seed;  // overridden per candidate
  seed.refrigerant = "R290";
  seed.pressure = 100000;
  in.flooded = seed;
  cryo::HeatSourceRect r;
  r.x = 0.015;
  r.y = 0.015;
  r.w = 0.01;
  r.d = 0.01;
  r.power = power;
  r.label = "die";
  r.contactResistance = 20;
  in.load.sources.push_back(r);
  if (solveForLabel != nullptr) {
    cryo::SolveForSpec sf;
    sf.label = solveForLabel;
    sf.maxJunctionTemp = maxJunctionTemp;
    in.solveFor = sf;
  }
  return in;
}

void checkCycleHtcCapacity(cryo::PropsAPI& props) {
  cryo::coupled::CoupledPlateArgs args;
  args.cycleSpec = cascadeSpec();
  auto& input = args.input;
  input.mesh = cp::generateSamplePlate();
  input.voxelSize = 0.001;
  input.material = {"copper", 390};
  input.hCoolant = 6000;
  input.Tcoolant = 0;  // No cached cycle result available.
  input.load.sources = {{.015, .015, .030, .030, 400, "die", 2},
                        {.002, .003, .008, .008, 20, "other"}};
  input.solveFor = cryo::SolveForSpec{"die", 358.15};
  const auto ceiling = cryo::coupled::runCoupledPlate(args, props);
  ct::check(ceiling.ok && ceiling.solveForResult && ceiling.solveForResult->loop &&
            ceiling.solveForResult->loop->capacity && ceiling.solveForResult->allowablePower,
            "Cycle-backed HTC returns a verified die and cold-stage operating point",
            ceiling.error.value_or(""));
  if (!ceiling.ok || !ceiling.solveForResult || !ceiling.solveForResult->loop ||
      !ceiling.solveForResult->loop->capacity || !ceiling.solveForResult->allowablePower) return;
  const auto& sf = *ceiling.solveForResult;
  const double duty = *sf.loop->capacity;
  ct::check(duty > 329 && duty < 331 && sf.bindingConstraint == "loop" &&
            sf.loop->cycleConverged && std::abs(*sf.allowablePower + 20 - duty) < 1e-8 &&
            ceiling.provenance && ceiling.provenance->coupledEngineVersion == cryo::COUPLED_HTC_ENGINE_VERSION,
            "1 hp cascade caps aggregate watts and budgets the other 20 W", std::to_string(duty));
  auto independentSpec = args.cycleSpec;
  const auto baseline = cryo::cycle::solveSystem(independentSpec, props);
  std::get<cryo::EvaporatorImposedLoad>(*independentSpec.loops[0].evaporator).Q = duty;
  const auto independent = cryo::cycle::solveSystem(independentSpec, props);
  ct::check(independent.ok && baseline.ok && !independent.loops.empty() && !baseline.loops.empty() &&
            std::abs(sf.loop->poolTemp - independent.loops[0].Te) < 1e-6 &&
            std::abs(sf.loop->poolTemp - baseline.loops[0].Te) > 1,
            "HTC uses the actual DX cycle at final watts and preserves its superheat");
  auto independentInput = cp::withDesignatedPower(input, 0, *sf.allowablePower);
  independentInput.solveFor.reset();
  independentInput.Tcoolant = sf.loop->poolTemp;
  const auto forward = cp::simulatePlate(independentInput, std::nullopt);
  ct::check(forward.ok && std::abs(ceiling.Tmax - forward.Tmax) < 1e-7,
            "accepted field matches a separate forward solve at the updated Te and die watts");

  input.solveFor->maxJunctionTemp = *sf.achievedJunctionTemp - 8;
  const auto junction = cryo::coupled::runCoupledPlate(args, props);
  ct::check(junction.ok && junction.solveForResult && junction.solveForResult->loop &&
            junction.solveForResult->bindingConstraint == "junction" &&
            junction.solveForResult->allowablePower < sf.allowablePower &&
            junction.solveForResult->achievedJunctionTemp <= input.solveFor->maxJunctionTemp &&
            std::abs(junction.solveForResult->loop->poolTemp - sf.loop->poolTemp) > .1,
            "junction-bound HTC search updates Te while bisecting die power", junction.error.value_or(""));
  input.load.sources[1].power = 400;
  const auto overloaded = cryo::coupled::runCoupledPlate(args, props);
  ct::check(!overloaded.ok && !overloaded.solveForResult && hasWarning(overloaded, "LOOP_CAPACITY_EXCEEDED"),
            "infeasible other loads cannot publish an allowable die power");
  input.hAmbient = 10;
  const auto ambient = cryo::coupled::runCoupledPlate(args, props);
  ct::check(!ambient.ok && !ambient.solveForResult, "unsupported ambient exchange cannot fall back to fixed cooling");
}
}  // namespace

int main() {
  checkDiscretizationBeforeCycle();
  std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
  checkCycleHtcCapacity(*props);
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
      // R1 remediation (replay-identity invariant): the replayed ceiling probe ran AT the
      // returned power — totalPower == allowablePower + Σothers (60 W of HBMs).
      ct::check(s.allowablePower.has_value() &&
                    std::abs(r.totalPower - (*s.allowablePower + 60.0)) < 1e-6,
                "coupled cascade: replayed finish ran AT the returned power",
                std::to_string(r.totalPower));
    }
    ct::check(hasWarning(r, "SOLVEFOR_LOOP_LIMITED"), "coupled cascade: SOLVEFOR_LOOP_LIMITED");
    ct::check(r.provenance.has_value() && r.provenance->coupledEngineVersion.has_value() &&
                  *r.provenance->coupledEngineVersion == "coupled-0.9.0",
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
      // R1 probe-budget pin (adversarial review: "<= 9" admitted the FULL pre-branch count —
      // reverting C2+C3 still passed; the pin is now the realized integer): cCeil + the
      // (infeasible) authored-power probe + the floor probe + 5 hybrid-secant probes + a
      // REPLAYED finish = 8. Any probe-policy or cache drift moves this.
      ct::check(s.solves == 8, "coupled loop-generous: probe budget (solves == 8, R1)",
                std::to_string(s.solves));
      // R1 remediation (the replay-identity invariant at the test seam): the returned artifact
      // must be a solve AT the returned power — totalPower == allowablePower + Σothers (60 W of
      // HBMs). A wrong-power replay (any other cached probe) breaks this equality.
      ct::check(s.allowablePower.has_value() &&
                    std::abs(r.totalPower - (*s.allowablePower + 60.0)) < 1e-6,
                "coupled loop-generous: replayed finish ran AT the returned power",
                "totalPower=" + std::to_string(r.totalPower) +
                    " allowable+60=" + std::to_string(s.allowablePower.value_or(-1) + 60.0));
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

  // (b2) Step 2C.5b (spec 2C's risks table): one cycle-coupled search measures the plate mesh's thin
  // features once, through the run's cache, where it measured once per plate solve before. With the
  // cache forced off (the test switch) every plate solve measures again, and the result, warnings
  // and field included, is the same bytes. The rig is case (b)'s: cpu-evap.stl at 3 mm, which
  // carries THIN_FEATURE_LOST and THIN_FEATURE_UNRESOLVED.
  {
    namespace dt = cryo::plate::detail;
    cryo::coupled::CoupledPlateArgs args;
    args.input = rigInput(mesh, "GPU die", 245, rigSources());
    args.cycleSpec = singleGenerousSpec();
    std::uint64_t c0 = dt::thinFeatureMeasurementCount();
    const cryo::PlateSimResult on = cryo::coupled::runCoupledPlate(args, *props);
    const std::uint64_t measuredOn = dt::thinFeatureMeasurementCount() - c0;
    dt::setThinFeatureCacheForTesting(false);
    c0 = dt::thinFeatureMeasurementCount();
    const cryo::PlateSimResult off = cryo::coupled::runCoupledPlate(args, *props);
    const std::uint64_t measuredOff = dt::thinFeatureMeasurementCount() - c0;
    dt::setThinFeatureCacheForTesting(true);
    std::printf("coupled 2C.5b: measurements with the cache %llu, without %llu, solves %d\n",
                static_cast<unsigned long long>(measuredOn), static_cast<unsigned long long>(measuredOff),
                on.solveForResult.has_value() ? on.solveForResult->solves : -1);
    ct::check(measuredOn == 1, "coupled 2C.5b: one search measures the plate mesh once",
              std::to_string(measuredOn));
    ct::check(measuredOff > 1, "coupled 2C.5b: without the cache every plate solve measures",
              std::to_string(measuredOff));
    ct::check(hasWarning(on, "THIN_FEATURE_LOST") && hasWarning(on, "THIN_FEATURE_UNRESOLVED"),
              "coupled 2C.5b: the rig result carries both thin codes");
    bool sameWarnings = on.warnings.size() == off.warnings.size();
    for (std::size_t i = 0; sameWarnings && i < on.warnings.size(); ++i)
      sameWarnings = on.warnings[i].code == off.warnings[i].code &&
                     on.warnings[i].severity == off.warnings[i].severity &&
                     on.warnings[i].message == off.warnings[i].message;
    ct::check(sameWarnings, "coupled 2C.5b: warnings byte-identical with and without the cache");
    const bool sameField = on.T.size() == off.T.size() &&
                           (on.T.empty() || std::memcmp(on.T.data(), off.T.data(), on.T.size() * sizeof(on.T[0])) == 0);
    ct::check(sameField && on.solveForResult.has_value() && off.solveForResult.has_value() &&
                  on.solveForResult->allowablePower == off.solveForResult->allowablePower &&
                  on.solveForResult->solves == off.solveForResult->solves,
              "coupled 2C.5b: field, allowable power and solves unchanged by the cache");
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
      // R1 remediation (adversarial review: a wrong-power replay reporting 0 W passed all five
      // original assertions): the replayed floor probe must show its own INFEASIBLE temperature —
      // the certificate is a solve whose junction EXCEEDS the limit — and the returned artifact
      // must be a solve AT the landing (totalPower == 0 + Σothers = 250 W).
      ct::check(s.achievedJunctionTemp.has_value() && *s.achievedJunctionTemp > 150.0,
                "coupled floor-unreachable: the certificate's junction EXCEEDS the limit",
                std::to_string(s.achievedJunctionTemp.value_or(-1)));
      ct::check(std::abs(r.totalPower - 250.0) < 1e-6,
                "coupled floor-unreachable: replayed certificate ran AT the landing (250 W total)",
                std::to_string(r.totalPower));
    }
    ct::check(hasWarning(r, "SOLVEFOR_LIMIT_UNREACHABLE"),
              "coupled floor-unreachable: SOLVEFOR_LIMIT_UNREACHABLE certified");
  }

  // (c3) R1 remediation — LIMIT_UNREACHABLE at a POSITIVE floor (adversarial review: the (c2)
  // allowable==loDes assertion is degenerate at 0). Sole source ⇒ loDes = tf ≈ 2.25 W > 0, and a
  // 100 K limit sits below anything this pool can reach even at the deep-vacuum floor (~140 K —
  // the (c2) note's measurement; R1150's triple point is ~104 K). p0 = min(340, xDes≈329) = xDes
  // is NOT interior, so the flow is: cCeil (infeasible) → floor probe at tf (infeasible, the
  // certificate) → REPLAYED finish. Exactly two plate solves, landing tf > 0.
  {
    cryo::coupled::CoupledPlateArgs args;
    args.input = rigInput(mesh, "GPU die", 100.0, {rigSources().front()});  // sole die
    args.cycleSpec = cascadeSpec();
    const cryo::PlateSimResult r = cryo::coupled::runCoupledPlate(args, *props);
    ct::check(r.solveForResult.has_value(), "coupled floor-unreachable+: solveForResult present");
    if (r.solveForResult.has_value()) {
      const cryo::SolveForResult& s = *r.solveForResult;
      ct::check(s.converged, "coupled floor-unreachable+: converged");
      ct::check(s.allowablePower.has_value() && *s.allowablePower > 0 && *s.allowablePower < 6,
                "coupled floor-unreachable+: allowable == the POSITIVE floor",
                std::to_string(s.allowablePower.value_or(-1)));
      ct::check(s.loop.has_value() && s.loop->turndownFloor.has_value() &&
                    s.allowablePower.has_value() &&
                    *s.allowablePower == *s.loop->turndownFloor,
                "coupled floor-unreachable+: landing IS loDes (= tf, sole source)");
      ct::check(s.achievedJunctionTemp.has_value() && *s.achievedJunctionTemp > 100.0,
                "coupled floor-unreachable+: the certificate's junction EXCEEDS the limit",
                std::to_string(s.achievedJunctionTemp.value_or(-1)));
      ct::check(s.solves == 2,
                "coupled floor-unreachable+: solves == 2 (ceiling + floor, replayed finish)",
                std::to_string(s.solves));
      ct::check(s.allowablePower.has_value() &&
                    std::abs(r.totalPower - *s.allowablePower) < 1e-6,
                "coupled floor-unreachable+: replayed certificate ran AT the landing",
                std::to_string(r.totalPower));
    }
    ct::check(hasWarning(r, "SOLVEFOR_LIMIT_UNREACHABLE"),
              "coupled floor-unreachable+: SOLVEFOR_LIMIT_UNREACHABLE certified");
  }

  // (d) Determinism: a double solve is byte-identical. R1 remediation: the old label said
  // "byte-identical" while comparing six scalars — the compare is now the FULL published field
  // (T bytes, NaN==NaN) plus the solve-for block and the finalize scalars, so the label is earned.
  {
    cryo::coupled::CoupledPlateArgs args;
    args.input = rigInput(mesh, "GPU die", 358.15, rigSources());
    args.cycleSpec = cascadeSpec();
    const cryo::PlateSimResult a = cryo::coupled::runCoupledPlate(args, *props);
    const cryo::PlateSimResult b = cryo::coupled::runCoupledPlate(args, *props);
    bool sameT = a.T.size() == b.T.size();
    for (std::size_t i = 0; sameT && i < a.T.size(); ++i)
      sameT = a.T[i] == b.T[i] || (std::isnan(a.T[i]) && std::isnan(b.T[i]));
    const auto deq = [](double x, double y) { return x == y || (std::isnan(x) && std::isnan(y)); };
    const bool same =
        sameT && a.solveForResult.has_value() && b.solveForResult.has_value() &&
        a.solveForResult->allowablePower == b.solveForResult->allowablePower &&
        a.solveForResult->achievedJunctionTemp == b.solveForResult->achievedJunctionTemp &&
        a.solveForResult->bindingConstraint == b.solveForResult->bindingConstraint &&
        a.solveForResult->solves == b.solveForResult->solves &&
        a.solveForResult->loop.has_value() && b.solveForResult->loop.has_value() &&
        a.solveForResult->loop->poolPressure == b.solveForResult->loop->poolPressure &&
        deq(a.Tmax, b.Tmax) && deq(a.TbaseAvg, b.TbaseAvg) && deq(a.Rjc, b.Rjc) &&
        a.totalPower == b.totalPower && a.warnings.size() == b.warnings.size();
    ct::check(same, "coupled: double solve is byte-identical (full T field + scalars)");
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

  // (m) R1 remediation — the HEADLINE path had no committed rig (adversarial review: deleting the
  // interior-probe-first block stayed green): an authored-FEASIBLE junction-bound rig on the
  // E0 route (allExceptBase — burnout is never evaluable, `over` stays false, so the ceiling is
  // junction-infeasible-only and the SECANT works the certified [authored, xDes] bracket with no
  // floor probe and no doubling). The path is: cCeil (junction-infeasible) → p0 = 340 W FEASIBLE
  // (becomes lo directly — the cLo demotion's win) → hybrid-secant tail → REPLAYED finish.
  {
    cryo::coupled::CoupledPlateArgs args;
    args.input = rigInput(mesh, "GPU die", 358.15, rigSources());
    args.input.wettedMode = cryo::WettedMode::AllExceptBase;  // E0 route: over never arms
    args.cycleSpec = singleGenerousSpec();
    const cryo::PlateSimResult r = cryo::coupled::runCoupledPlate(args, *props);
    ct::check(r.solveForResult.has_value(), "coupled authored-feasible: solveForResult present");
    if (r.solveForResult.has_value()) {
      const cryo::SolveForResult& s = *r.solveForResult;
      ct::check(s.converged, "coupled authored-feasible: converged");
      ct::check(s.bindingConstraint.has_value() && *s.bindingConstraint == "junction",
                "coupled authored-feasible: binding junction",
                s.bindingConstraint.value_or("(none)"));
      ct::check(s.allowablePower.has_value() && *s.allowablePower > 340.0,
                "coupled authored-feasible: allowable ABOVE the authored power",
                std::to_string(s.allowablePower.value_or(-1)));
      ct::check(s.achievedJunctionTemp.has_value() && *s.achievedJunctionTemp <= 358.15 + 1e-9 &&
                    *s.achievedJunctionTemp >= 358.15 - 0.06,
                "coupled authored-feasible: landing inside the Tj-resolution band",
                std::to_string(s.achievedJunctionTemp.value_or(-1)));
      ct::check(s.solves == 7,
                "coupled authored-feasible: solves == 7 (ceiling + authored + 4 secant, replayed finish)",
                std::to_string(s.solves));
      ct::check(s.allowablePower.has_value() &&
                    std::abs(r.totalPower - (*s.allowablePower + 60.0)) < 1e-6,
                "coupled authored-feasible: replayed finish ran AT the returned power",
                std::to_string(r.totalPower));
    }
  }

  // (n) R1 remediation — the GEOMETRIC-TIGHTENING loop had zero coverage in either engine
  // (adversarial review). The rig arms every entry condition: the ceiling probe on the R290
  // chiller + 1 cm² box die is CHF-OVER (proved below by the forward-at-capacity check), the
  // authored 20 W probe is FEASIBLE (lo = 20 > 0), hi == xDes, and lo·2 < xDes — so the loop
  // doubles up from lo (40, 80, …, never probing xDes itself) until an interior over point
  // tightens hi, then the midpoint tail lands on the CHF bound.
  {
    cryo::coupled::CoupledPlateArgs args;
    args.input = boxFloodedInput(20, "die", 358.15);
    args.cycleSpec = r290ChillerSpec();
    const cryo::PlateSimResult r = cryo::coupled::runCoupledPlate(args, *props);
    ct::check(r.solveForResult.has_value(), "coupled tightening: solveForResult present");
    if (r.solveForResult.has_value()) {
      const cryo::SolveForResult& s = *r.solveForResult;
      ct::check(s.converged, "coupled tightening: converged");
      ct::check(s.bindingConstraint.has_value() && *s.bindingConstraint == "chf",
                "coupled tightening: binding chf", s.bindingConstraint.value_or("(none)"));
      ct::check(s.allowablePower.has_value() && *s.allowablePower > 20.0,
                "coupled tightening: allowable above the authored 20 W",
                std::to_string(s.allowablePower.value_or(-1)));
      // CHF-resolution exit (2026-08-17, coupled-0.9.0): the midpoint tail on the tightened
      // CHF-over bracket now terminates once the bracket's stashed-chfRatio span is inside
      // kSolveForChfResolutionRel — 5 tail probes fewer on this rig (18 pre-exit, one cause).
      ct::check(s.solves == 13,
                "coupled tightening: solves == 13 (doubling + midpoint + CHF-resolution exit)",
                std::to_string(s.solves));
      // The arming condition, proved not assumed: a coupled FORWARD at the loop capacity must
      // burn out (critical FLOODED_CHF_MARGIN) — the ceiling probe was CHF-over.
      if (s.loop.has_value() && s.loop->capacity.has_value()) {
        cryo::coupled::CoupledPlateArgs fargs;
        fargs.input = boxFloodedInput(*s.loop->capacity, "die", 358.15);
        fargs.input.solveFor = std::nullopt;  // forward run
        fargs.cycleSpec = r290ChillerSpec();
        const cryo::PlateSimResult fr = cryo::coupled::runCoupledPlate(fargs, *props);
        ct::check(hasCriticalWarning(fr, "FLOODED_CHF_MARGIN"),
                  "coupled tightening: the ceiling IS CHF-over (forward at capacity burns out)");
      }
    }
  }

  // (n2) E12 (D-E12-7) — THE COUPLED HALF OF THE COMPOSITION-INVARIANT PIN. The coupled
  // controller reads the SAME stashed chfRatio the plate-local one does (measureBurnout →
  // PlateSimResult::solveForFloodedChf), so a jet-raised ceiling must reach it with ZERO change
  // to coupled.cpp — no second constant, no new branch, no edit to the CHF-resolution exit. This
  // is the "one coupled-path inheritance check" the arc requires, on the CHF-bound re-aimed jet
  // rig (jetPlateInput — see its header for why the (n) block's 10 mm box cannot carry this pin
  // any more).
  {
    // The whole top surface is inside the footprint, so the ceiling rises across the governing +z
    // family. In-envelope array; only the R290 pool's density ratio and the standing
    // confined→unconfined configuration transfer are off-database (both transfer warnings, not
    // drops). Standoff 4 mm ⇒ inside the 6.2·D_n potential core ⇒ f_arr = 1. A-2: the 8x8 array at
    // a 5 mm pitch TILES the 40x40 mm target exactly (64·25 mm² = 1600 mm², span 35 mm ≤ 40 mm,
    // mismatch 0), so the spec is realizable.
    cryo::FloodedJetSpec jet;
    jet.jets = 64;
    jet.nozzleDiameter = 1e-3;
    jet.nozzleVelocity = 1.0;
    jet.pitch = 5e-3;
    jet.standoff = 4e-3;
    jet.target = cryo::FloodedJetTarget{0.0, 0.0, 0.04, 0.04};
    // The same array at 2 m/s: on this plate the landing pressure moved, so 1 m/s no longer
    // reaches the 3.0 clamp and the cap claim is made where the cap actually binds.
    cryo::FloodedJetSpec jetFast = jet;
    jetFast.nozzleVelocity = 2.0;

    // --- E12δ (#57): THE PARTIALLY-FLOODED ARM — an ineligible credit is WITHDRAWN -------------
    // The identical spec on the identical rig at floodLevel 0.8. Every `+z` face is dry, so the
    // eligible set is empty and the credit is hard-dropped BEFORE any advisory is built: the
    // coupled solve-for lands exactly where the jet-absent one does, and the only jet sentence a
    // user sees names `targetNoOverlap`. Before the guard fix this run reported `applied` with a
    // 3.00x capped ceiling that no face received — the state #57 exists to eliminate.
    {
      cryo::coupled::CoupledPlateArgs dryBase;
      dryBase.input = jetPlateInput(20, "die", 358.15, 0.8);
      dryBase.cycleSpec = r290ChillerSpec();
      const cryo::PlateSimResult rDryBase = cryo::coupled::runCoupledPlate(dryBase, *props);

      cryo::coupled::CoupledPlateArgs dryJet;
      dryJet.input = jetPlateInput(20, "die", 358.15, 0.8);
      dryJet.input.flooded->jet = jet;
      dryJet.cycleSpec = r290ChillerSpec();
      const cryo::PlateSimResult rDry = cryo::coupled::runCoupledPlate(dryJet, *props);

      ct::check(rDry.solveForFloodedChf.has_value() && !rDry.solveForFloodedChf->jetApplied &&
                    rDry.solveForFloodedChf->jetMultiplier == 1.0,
                "coupled jet partial-flood: the credit is WITHDRAWN, not silently no-op'd",
                std::to_string(rDry.solveForFloodedChf.has_value()
                                   ? rDry.solveForFloodedChf->jetMultiplier
                                   : -1.0));
      const double pDryBase = rDryBase.solveForResult.has_value()
                                  ? rDryBase.solveForResult->allowablePower.value_or(0.0)
                                  : -1.0;
      const double pDry = rDry.solveForResult.has_value()
                              ? rDry.solveForResult->allowablePower.value_or(0.0)
                              : -2.0;
      ct::check(pDryBase == pDry,
                "coupled jet partial-flood: the landing is the jet-absent landing exactly",
                "base=" + std::to_string(pDryBase) + " jet=" + std::to_string(pDry));
      ct::check(warningMessage(rDry, "JET_CHF_DROPPED") ==
                    "jet CHF: no jet credit applied (targetNoOverlap) - the effective ceiling "
                    "stays at the Zuber value everywhere.",
                "coupled jet partial-flood: the drop names targetNoOverlap",
                warningMessage(rDry, "JET_CHF_DROPPED"));
      ct::check(!hasWarning(rDry, "JET_CHF_TRANSFER") && !hasWarning(rDry, "JET_CHF_CAPPED") &&
                    !hasWarning(rDry, "JET_CHF_OVERRIDE"),
                "coupled jet partial-flood: no applied-credit advisory survives the withdrawal");
      // ...and the margin sentence falls back to the byte-frozen Zuber arm, word for word what the
      // jet-absent run prints. `applied`, not "a jet was authored", is what switches the wording.
      ct::check(warningMessage(rDry, "FLOODED_CHF_MARGIN") ==
                    warningMessage(rDryBase, "FLOODED_CHF_MARGIN"),
                "coupled jet partial-flood: FLOODED_CHF_MARGIN is the jet-absent sentence",
                warningMessage(rDry, "FLOODED_CHF_MARGIN"));
    }

    cryo::coupled::CoupledPlateArgs base;
    base.input = jetPlateInput(20, "die", 358.15, 1.0);
    base.cycleSpec = r290ChillerSpec();
    const cryo::PlateSimResult rBase = cryo::coupled::runCoupledPlate(base, *props);

    cryo::coupled::CoupledPlateArgs args;
    args.input = jetPlateInput(20, "die", 358.15, 1.0);
    args.input.flooded->jet = jet;
    args.cycleSpec = r290ChillerSpec();
    const cryo::PlateSimResult r = cryo::coupled::runCoupledPlate(args, *props);

    ct::check(rBase.solveForResult.has_value() && r.solveForResult.has_value(),
              "coupled jet inheritance: both rigs returned a solve-for result");
    if (rBase.solveForResult.has_value() && r.solveForResult.has_value()) {
      const cryo::SolveForResult& s = *r.solveForResult;
      const double pBase = rBase.solveForResult->allowablePower.value_or(0.0);
      const double pJet = s.allowablePower.value_or(0.0);
      ct::check(s.converged, "coupled jet inheritance: converged");
      // The binding must STAY 'chf' — the jet raised the CHF bound, it did not hand the binding
      // to the junction or the loop (either of which would silently change what the number means).
      ct::check(s.bindingConstraint.has_value() && *s.bindingConstraint == "chf",
                "coupled jet inheritance: bindingConstraint stays 'chf'",
                s.bindingConstraint.value_or("(none)"));
      // C-4: a REALIZED BAND, not a bare threshold. `> 1.2x` survived a multiplier wrong by more
      // than a factor of two, which is exactly the vacuity the house doctrine forbids ("every pin
      // is a realized-value pin ... never > 0 or != 1"). This is THE SAME BAND its web twin pins
      // on the identical rig (coupled.test.ts: 87.5 W -> 170 W, 1.943x), so the two engines are
      // held to one realized uplift instead of two different claims. A band rather than an
      // equality because #52 documented an exit-quantum verdict flip on CHF-bound landings.
      ct::check(pJet > 1.88 * pBase && pJet < 2.00 * pBase,
                "coupled jet inheritance: allowable power rises into the realized band under the "
                "jet ceiling",
                "base=" + std::to_string(pBase) + " jet=" + std::to_string(pJet));
      // THE inheritance pin: the landing's own stashed chfRatio sits in the SAME resolution band
      // the jet-absent path lands in — now measured against the EFFECTIVE ceiling, by an exit
      // that has never heard of jets.
      ct::check(r.solveForFloodedChf.has_value() && r.solveForFloodedChf->evaluable &&
                    r.solveForFloodedChf->ratio < 1.0 &&
                    r.solveForFloodedChf->ratio >
                        1.0 - cryo::plate::kSolveForChfResolutionRel,
                "coupled jet inheritance: landing chfRatio in (1 - band, 1) vs the EFFECTIVE ceiling",
                r.solveForFloodedChf.has_value()
                    ? "ratio=" + std::to_string(r.solveForFloodedChf->ratio)
                    : "ratio=absent");
      ct::check(r.solveForFloodedChf.has_value() && r.solveForFloodedChf->jetApplied,
                "coupled jet inheritance: the stash reports the jet credit as applied");
    }

    // The coupled module rebuilds the pool spec from the solved loop at THREE places (the
    // solve-for probe, the search's forward evaluation, and the plain coupled-forward run), and
    // every one of them has to carry the user's jet across. The solve-for pins above exercise the
    // probe path; these two exercise the other two, so a carry-through that is dropped at any
    // single site cannot ship green (each site was mutation-verified separately).
    cryo::coupled::CoupledPlateArgs fwd;
    fwd.input = jetPlateInput(20, nullptr, 0.0, 1.0);  // plain coupled FORWARD run
    fwd.input.flooded->jet = jetFast;
    fwd.cycleSpec = r290ChillerSpec();
    const cryo::PlateSimResult rf = cryo::coupled::runCoupledPlate(fwd, *props);
    ct::check(rf.solveForFloodedChf.has_value() && rf.solveForFloodedChf->jetApplied,
              "coupled jet carry-through: the FORWARD path keeps the jet spec");
    // Realized: on the R290 pool at its solved evaporating pressure this array's correlation
    // value exceeds the cap, so the applied multiplier is EXACTLY the 3.0 cap and the distinct
    // capped flag is set. That is the "the cap is load-bearing, not a safety belt" claim showing
    // up on a real coupled rig rather than only in the unit suite — the printed ceiling here is
    // the cap, not the correlation's own answer.
    ct::check(rf.solveForFloodedChf.has_value() && rf.solveForFloodedChf->jetMultiplier == 3.0 &&
                  rf.solveForFloodedChf->jetCapped,
              "coupled jet carry-through: the cap binds on the R290 pool (multiplier == 3.0)",
              std::to_string(rf.solveForFloodedChf.has_value()
                                 ? rf.solveForFloodedChf->jetMultiplier
                                 : -1.0));

    // E12δ review F-A4. The re-aim moved the "the cap binds at exactly 3.0" claim from the
    // coupled SOLVE-FOR arm to the coupled FORWARD arm (the forward check just above), because on
    // the thinner plate 1 m/s no longer reaches the clamp. That left "the cap binds INSIDE a
    // search" — where the multiplier is re-resolved at every candidate's own solved pool state,
    // not once at an authored load — with no pin at all. This is that arm restored: the same
    // jetFast spec, on the same re-aimed rig, under a solve-for label.
    {
      cryo::coupled::CoupledPlateArgs capSolve;
      capSolve.input = jetPlateInput(20, "die", 358.15, 1.0);
      capSolve.input.flooded->jet = jetFast;
      capSolve.cycleSpec = r290ChillerSpec();
      const cryo::PlateSimResult rc = cryo::coupled::runCoupledPlate(capSolve, *props);
      ct::check(rc.solveForResult.has_value() &&
                    rc.solveForResult->allowablePower.has_value(),
                "coupled jet cap-in-search: the search landed");
      ct::check(rc.solveForFloodedChf.has_value() && rc.solveForFloodedChf->jetApplied &&
                    rc.solveForFloodedChf->jetMultiplier == 3.0 &&
                    rc.solveForFloodedChf->jetCapped,
                "coupled jet cap-in-search: the cap binds at exactly 3.0 at the LANDING candidate",
                std::to_string(rc.solveForFloodedChf.has_value()
                                   ? rc.solveForFloodedChf->jetMultiplier
                                   : -1.0));
      ct::check(hasWarning(rc, "JET_CHF_CAPPED"),
                "coupled jet cap-in-search: the landing publishes the cap advisory");
      // The clamp is what the ceiling claim rests on, so the landing must still be CHF-bound and
      // inside the resolution band — a capped credit is not an excuse for a looser exit.
      ct::check(rc.solveForFloodedChf.has_value() && rc.solveForFloodedChf->evaluable &&
                    rc.solveForFloodedChf->ratio < 1.0 &&
                    rc.solveForFloodedChf->ratio > 1.0 - cryo::plate::kSolveForChfResolutionRel,
                "coupled jet cap-in-search: landing chfRatio in (1 - band, 1) under the CAPPED "
                "ceiling",
                rc.solveForFloodedChf.has_value()
                    ? "ratio=" + std::to_string(rc.solveForFloodedChf->ratio)
                    : "ratio=absent");
    }

    // The THIRD candidate-build site is `forwardAt`, which serves the finish replay and the two
    // solve-for fallbacks. A bad-label solve-for takes the SOLVEFOR_BAD_SOURCE fallback — a plain
    // forward at the authored powers built through forwardAt — and must still honour the jet.
    cryo::coupled::CoupledPlateArgs bad;
    bad.input = jetPlateInput(20, "nosuchdie", 358.15, 1.0);
    bad.input.flooded->jet = jetFast;
    bad.cycleSpec = r290ChillerSpec();
    const cryo::PlateSimResult rb = cryo::coupled::runCoupledPlate(bad, *props);
    ct::check(hasCriticalWarning(rb, "SOLVEFOR_BAD_SOURCE"),
              "coupled jet carry-through: the bad-label fallback path was actually taken");
    ct::check(rb.solveForFloodedChf.has_value() && rb.solveForFloodedChf->jetApplied,
              "coupled jet carry-through: forwardAt (fallback/finish replay) keeps the jet spec");
  }

  // (n3) E12γ (R1/R2/R3) — THE FROM-CYCLE DRIVE, RESOLVED AGAINST A REAL SOLVED LOOP.
  //
  // Same array as (n2), same rig, same cycle — only the DRIVE changes, from an authored velocity to
  // `fromCycle`. Everything below is measured against numbers this test derives INDEPENDENTLY:
  // the cycle is re-solved here at the same imposed load, and ρf is taken from a first-principles
  // CoolProp saturated-liquid call, so no pin can be satisfied by the resolution agreeing with
  // itself.
  {
    // NOT (n2)'s 16x1 mm array, and the reason is the physics the from-cycle drive exists to
    // surface: a 20 W load on this chiller circulates well under 0.1 g/s, and the LIQUID part of
    // that is a trickle — 16 one-millimetre nozzles would see ~7 mm/s, fifteen times below the
    // correlation's fitted 0.125 m/s floor, and the credit would (correctly) hard-drop on arrival
    // velocity. An array actually fed by this cycle is a SMALL one: a single 0.4 mm nozzle (the
    // database's own minimum diameter) on the 20x20 mm target it tiles exactly, at a 2 mm standoff
    // — inside the 6.2·D_n potential core, so f_arr = 1. That lands ~0.6 m/s, comfortably inside
    // the fitted band, and it is the honest geometry for this duty rather than one chosen to make
    // a number come out.
    // E12δ (#56/#57) — THE FROM-CYCLE RIG'S FLOOD LEVEL. `boxFloodedInput` is authored at
    // floodLevel 0.8, and every eligibility pin below needs a landing that actually GRANTS the
    // credit. After E12δ it cannot: on a 20x20x10 mm block the only canonical +z faces sit at cell
    // centre 9.5 mm, above the 8 mm liquid line, so `footprint ∧ submerged` is EMPTY and the seam
    // hard-drops as `targetNoOverlap`. That is correct engine behavior — it is what #57 asked for —
    // and it makes the 0.8 rig a HARD-DROP rig, not a resolution rig.
    //
    // Re-aim, do not widen (the owner's own move in 13c7a1a/00d03ef): the same block fully flooded.
    // Nothing else about the rig moves — same mesh, same die, same load, same array, same target —
    // and in particular NOTHING about the DISCLOSED numbers moves, because they come from the
    // cycle solve at Q_total, which the plate's flood level cannot touch. The 0.8 arm is kept and
    // is now pinned as exactly what it is, in (vii) below.
    auto fromCycleRig = [](double power, const char* label, double maxTj) {
      cryo::PlateSimInput in = boxFloodedInput(power, label, maxTj);
      in.floodLevel = 1.0;
      return in;
    };
    auto fromCycleJet = [](std::optional<double> cr) {
      cryo::FloodedJetSpec j;
      j.jets = 1;
      j.nozzleDiameter = 0.4e-3;
      j.pitch = 20e-3;
      j.standoff = 2e-3;
      j.target = cryo::FloodedJetTarget{0.0, 0.0, 0.02, 0.02};
      j.fromCycle = true;
      j.circulationRatio = cr;
      return j;
    };
    auto findWarning = [](const cryo::PlateSimResult& r,
                          const char* code) -> const cryo::SimWarning* {
      for (const cryo::SimWarning& w : r.warnings)
        if (w.code == code) return &w;
      return nullptr;
    };
    auto countWarnings = [](const cryo::PlateSimResult& r, const char* code) {
      int n = 0;
      for (const cryo::SimWarning& w : r.warnings)
        if (w.code == code) ++n;
      return n;
    };
    // Pull one realized number back out of the disclosure message. The message IS the R2 surface,
    // so reading it is reading the product's own report of what it ran on — not an internal.
    auto numberAfter = [](const std::string& s, const std::string& label) -> double {
      const std::size_t at = s.find(label);
      if (at == std::string::npos) return std::numeric_limits<double>::quiet_NaN();
      try {
        return std::stod(s.substr(at + label.size()));
      } catch (const std::exception&) {
        return std::numeric_limits<double>::quiet_NaN();
      }
    };

    // --- THE INDEPENDENT ANCHOR ------------------------------------------------------------
    // The coupled FORWARD path solves the cycle once, at Q_total = Σ input powers. Re-solve that
    // exact cycle here and read mdot and x_in straight off it, so the pins below compare the
    // resolution against the cycle rather than against the resolver.
    const double kFwdLoad = 20.0;
    cryo::SystemSpec atLoad = r290ChillerSpec();
    {
      cryo::EvaporatorImposedLoad ev;
      ev.Q = kFwdLoad;
      ev.flooded = true;
      atLoad.loops[0].evaporator = ev;
    }
    const cryo::SystemResult refCyc = cryo::cycle::solveSystem(atLoad, *props);
    ct::check(refCyc.ok && !refCyc.loops.empty(), "e12gamma anchor: the reference cycle solves");
    double mdotRef = std::numeric_limits<double>::quiet_NaN();
    double xRef = std::numeric_limits<double>::quiet_NaN();
    double peRef = std::numeric_limits<double>::quiet_NaN();
    if (refCyc.ok && !refCyc.loops.empty()) {
      mdotRef = refCyc.loops[0].massFlow;
      peRef = refCyc.loops[0].Pe;
      for (const cryo::StatePoint& p : refCyc.loops[0].statePoints)
        if (p.id == "4" && p.quality.has_value()) xRef = *p.quality;
    }
    ct::check(std::isfinite(mdotRef) && mdotRef > 0,
              "e12gamma anchor: the cycle's own mdot (LoopResult::massFlow)",
              std::to_string(mdotRef));
    // The liquid-only pins below are only meaningful if this rig actually flashes. Pinned, so a
    // rig change that made x_in zero would turn the (1 − x_in) pins vacuous LOUDLY.
    ct::check(std::isfinite(xRef) && xRef > 0.05 && xRef < 0.95,
              "e12gamma anchor: evaporator-inlet quality (statePoint \"4\") is genuinely two-phase",
              std::to_string(xRef));
    const double rhoFRef = props->props("D", "P", peRef, "Q", 0, "R290");

    // --- (i) THE RESOLUTION, on the coupled FORWARD path -------------------------------------
    cryo::coupled::CoupledPlateArgs fc;
    fc.input = fromCycleRig(kFwdLoad, "die", 358.15);
    fc.input.solveFor = std::nullopt;  // plain coupled FORWARD run
    fc.input.flooded->jet = fromCycleJet(std::nullopt);  // CR absent ⇒ the 1.0 floor
    fc.cycleSpec = r290ChillerSpec();
    const cryo::PlateSimResult rfc = cryo::coupled::runCoupledPlate(fc, *props);

    const cryo::SimWarning* info = findWarning(rfc, "JET_FLOW_FROM_CYCLE");
    ct::check(info != nullptr, "e12gamma: the resolution disclosure is emitted (R2)");
    ct::check(countWarnings(rfc, "JET_FLOW_FROM_CYCLE") == 1,
              "e12gamma: EXACTLY ONE disclosure per returned result",
              std::to_string(countWarnings(rfc, "JET_FLOW_FROM_CYCLE")));
    if (info != nullptr) {
      ct::check(info->severity == cryo::WarningSeverity::Info,
                "e12gamma: the disclosure is INFO — a derived number, not a fault");
      const std::string m = info->message;
      const double qMsg = numberAfter(m, "jet flow from cycle: ");
      const double mdotMsg = numberAfter(m, "mdot ");
      const double xMsg = numberAfter(m, "x_in ");
      const double crMsg = numberAfter(m, "CR ");
      const double rhoMsg = numberAfter(m, "rhoF ");
      const double unMsg = numberAfter(m, "nozzle velocity ");

      // WHERE THE INPUTS CAME FROM — the claim this whole arc rests on, checked field by field
      // against the independently solved cycle.
      ct::check(std::abs(mdotMsg - mdotRef) <= 1e-6 * mdotRef,
                "e12gamma: the disclosed mdot IS the cycle's solved massFlow",
                std::to_string(mdotMsg) + " vs " + std::to_string(mdotRef));
      ct::check(std::abs(xMsg - xRef) <= 1e-3,
                "e12gamma: the disclosed x_in IS the EVAPORATOR-INLET quality (state point 4)",
                std::to_string(xMsg) + " vs " + std::to_string(xRef));
      ct::check(crMsg == 1.0,
                "e12gamma: an absent circulationRatio resolves at the CONSERVATIVE 1.0 floor",
                std::to_string(crMsg));
      // ρf is the SatTable interpolant at the pool pressure, so it is not bit-equal to a direct
      // CoolProp call — but it must be the SAME QUANTITY AT THE SAME PRESSURE, which 1 % pins.
      ct::check(std::isfinite(rhoFRef) && std::abs(rhoMsg - rhoFRef) <= 0.01 * rhoFRef,
                "e12gamma: the disclosed rhoF is saturated-liquid density at the POOL pressure",
                std::to_string(rhoMsg) + " vs " + std::to_string(rhoFRef));

      // THE FORMULA, on the disclosed realized numbers: Q = mdot·(1 − x_in)·CR/ρf, to the
      // message's own printed precision.
      const double qHand = mdotMsg * (1.0 - xMsg) * crMsg / rhoMsg;
      ct::check(std::abs(qMsg - qHand) <= 1e-4 * qHand,
                "e12gamma: Q == mdot*(1-x_in)*CR/rhoF on the realized numbers",
                std::to_string(qMsg) + " vs " + std::to_string(qHand));

      // LIQUID-ONLY CREDIT, as a REALIZED DIFFERENCE rather than a direction. The counterfactual
      // that ignores flash gas would resolve mdot·CR/ρf; the liquid-only rule resolves (1 − x_in)
      // of that, and the pin states the realized shortfall — a change that quietly dropped the
      // factor would move Q by exactly this much and fail here, not merely "still be positive".
      const double qIgnoringFlash = mdotMsg * crMsg / rhoMsg;
      ct::check(std::abs(qMsg / qIgnoringFlash - (1.0 - xMsg)) <= 1e-5,
                "e12gamma: liquid-only credit — the resolved flow is EXACTLY (1 - x_in) of the "
                "flash-ignoring flow",
                std::to_string(qMsg / qIgnoringFlash) + " vs " + std::to_string(1.0 - xMsg));
      ct::check(qMsg < qIgnoringFlash,
                "e12gamma: …so a two-phase inlet REDUCES the credited flow (conservative)",
                std::to_string(qIgnoringFlash - qMsg));

      // THE REALIZED OPERATING POINT, pinned as NUMBERS (house doctrine: a realized-value pin, not
      // a direction). The R290 chiller at 20 W settles at Pe ≈ 26.8 kPa, circulating 8.446e-5 kg/s
      // that arrives 47.57 % flashed; the liquid remainder at rhoF ≈ 610.3 kg/m3 is 7.255e-8 m3/s,
      // which through one 0.4 mm nozzle is 0.577 m/s — 4.6x above the fitted 0.125 m/s floor, which
      // is what makes this rig a CREDIT rather than an arrival-velocity drop. Bands are ±2 %, loose
      // enough for a CoolProp point release and far tighter than any of the mutants this suite
      // kills. If a rig or property change moves these, the numbers in the evidence artifact and
      // the commit record are wrong too, and this is where that surfaces.
      ct::check(std::abs(mdotMsg / 8.44576e-05 - 1.0) <= 0.02,
                "e12gamma realized: mdot 8.446e-5 kg/s", std::to_string(mdotMsg));
      ct::check(std::abs(xMsg / 0.475716 - 1.0) <= 0.02,
                "e12gamma realized: x_in 0.4757 (the rig genuinely flashes ~48 %)",
                std::to_string(xMsg));
      ct::check(std::abs(rhoMsg / 610.305 - 1.0) <= 0.02,
                "e12gamma realized: rhoF 610.3 kg/m3 at Pe ~26.8 kPa", std::to_string(rhoMsg));
      ct::check(std::abs(qMsg / 7.25534e-08 - 1.0) <= 0.02,
                "e12gamma realized: resolved array-total flow 7.255e-8 m3/s", std::to_string(qMsg));
      ct::check(std::abs(unMsg / 0.5774 - 1.0) <= 0.02 && unMsg > 0.125,
                "e12gamma realized: U_n 0.5774 m/s — above the fitted 0.125 floor, not a drop",
                std::to_string(unMsg));

      // U_n is the number the correlation is actually written in — Q/(N·A_n).
      const double unHand = qMsg / (1.0 * 0.25 * 3.14159265358979323846 * 0.4e-3 * 0.4e-3);
      ct::check(std::abs(unMsg - unHand) <= 1e-3 * unHand,
                "e12gamma: the disclosed nozzle velocity is Q/(N*A_n)",
                std::to_string(unMsg) + " vs " + std::to_string(unHand));

      // --- (ii) CR SCALES THE FLOW EXACTLY -------------------------------------------------
      cryo::coupled::CoupledPlateArgs cr25;
      cr25.input = fromCycleRig(kFwdLoad, "die", 358.15);
      cr25.input.solveFor = std::nullopt;
      cr25.input.flooded->jet = fromCycleJet(2.5);
      cr25.cycleSpec = r290ChillerSpec();
      const cryo::PlateSimResult rcr = cryo::coupled::runCoupledPlate(cr25, *props);
      const cryo::SimWarning* infoCr = findWarning(rcr, "JET_FLOW_FROM_CYCLE");
      ct::check(infoCr != nullptr, "e12gamma: the CR rig discloses too");
      if (infoCr != nullptr) {
        const double qCr = numberAfter(infoCr->message, "jet flow from cycle: ");
        ct::check(numberAfter(infoCr->message, "CR ") == 2.5,
                  "e12gamma: the authored CR 2.5 is disclosed verbatim");
        ct::check(std::abs(qCr / qMsg - 2.5) <= 1e-4,
                  "e12gamma: CR scales the resolved flow EXACTLY (2.5x)",
                  std::to_string(qCr / qMsg));
      }

      // --- (iii) R3 COMPOSITION: the resolved flow feeds the EXISTING drive path ------------
      // Author the resolved flow directly as a volumetricFlow drive. The two runs must agree on
      // the multiplier the seam applied — proof that resolution rewrites the drive and then gets
      // out of the way, rather than reaching the correlation by a private route.
      cryo::coupled::CoupledPlateArgs asFlow;
      asFlow.input = fromCycleRig(kFwdLoad, "die", 358.15);
      asFlow.input.solveFor = std::nullopt;
      cryo::FloodedJetSpec authored = fromCycleJet(std::nullopt);
      authored.fromCycle = false;
      authored.circulationRatio.reset();
      authored.volumetricFlow = qMsg;  // the disclosed array total
      asFlow.input.flooded->jet = authored;
      asFlow.cycleSpec = r290ChillerSpec();
      const cryo::PlateSimResult raf = cryo::coupled::runCoupledPlate(asFlow, *props);
      ct::check(findWarning(raf, "JET_FLOW_FROM_CYCLE") == nullptr,
                "e12gamma: an AUTHORED flow drive discloses nothing (there was no resolution)");
      ct::check(rfc.solveForFloodedChf.has_value() && raf.solveForFloodedChf.has_value() &&
                    rfc.solveForFloodedChf->jetApplied && raf.solveForFloodedChf->jetApplied,
                "e12gamma: both the resolved and the authored-flow rigs applied a credit",
                m + " | resolved-drop=" +
                    (findWarning(rfc, "JET_CHF_DROPPED") != nullptr
                         ? findWarning(rfc, "JET_CHF_DROPPED")->message
                         : "(none)") +
                    " | authored-drop=" +
                    (findWarning(raf, "JET_CHF_DROPPED") != nullptr
                         ? findWarning(raf, "JET_CHF_DROPPED")->message
                         : "(none)"));
      if (rfc.solveForFloodedChf.has_value() && raf.solveForFloodedChf.has_value()) {
        ct::check(std::abs(rfc.solveForFloodedChf->jetMultiplier -
                           raf.solveForFloodedChf->jetMultiplier) <= 1e-6,
                  "e12gamma: R3 — the resolved drive and the same flow authored by hand reach the "
                  "SAME multiplier",
                  std::to_string(rfc.solveForFloodedChf->jetMultiplier) + " vs " +
                      std::to_string(raf.solveForFloodedChf->jetMultiplier));
      }
    }

    // --- (ii-b) THE PUBLIC API ENFORCES THE CLOSED CR CONTRACT ----------------------------
    // The design readers fail fast on these values, but runCoupledPlate is public and accepts a
    // hand-built FloodedJetSpec. The coupled resolver owns the same [1, 10] defense. On refusal it
    // leaves the authored drive in place; the plate backstop then hard-drops and never sees a
    // manufactured flow.
    //
    // E12δ (#60 AC-3): that hard drop now NAMES THE CAUSE. Before, a user who typed CR = 12 got
    // the identical sentence as a user whose cycle simply had no readable quality
    // ("fromCycleUnresolved"), i.e. the reason pointed at the wrong thing. The refusal is still
    // the resolver's, but the spelling is CirculationRatioOutOfRange, decided from the spec's own
    // out-of-contract CR — no cycle state is consulted to say it.
    auto runCr = [&](double cr) {
      cryo::coupled::CoupledPlateArgs args;
      args.input = fromCycleRig(kFwdLoad, "die", 358.15);
      args.input.solveFor = std::nullopt;
      args.input.flooded->jet = fromCycleJet(cr);
      args.cycleSpec = r290ChillerSpec();
      return cryo::coupled::runCoupledPlate(args, *props);
    };
    for (const double cr : {1.0, 10.0}) {
      const cryo::PlateSimResult result = runCr(cr);
      const cryo::SimWarning* disclosure = findWarning(result, "JET_FLOW_FROM_CYCLE");
      ct::check(countWarnings(result, "JET_FLOW_FROM_CYCLE") == 1 && disclosure != nullptr,
                "e12gamma CR endpoint: exactly one successful resolution disclosure",
                std::to_string(cr));
      if (disclosure != nullptr) {
        ct::check(numberAfter(disclosure->message, "CR ") == cr,
                  "e12gamma CR endpoint: the closed endpoint is accepted and disclosed",
                  std::to_string(cr));
      }
      ct::check(findWarning(result, "JET_CHF_DROPPED") == nullptr &&
                    result.solveForFloodedChf.has_value() &&
                    result.solveForFloodedChf->jetApplied,
                "e12gamma CR endpoint: the jet credit is applied", std::to_string(cr));
    }

    struct InvalidCrCase {
      const char* label;
      double value;
    };
    const InvalidCrCase invalidCrCases[] = {
        {"below minimum", 0.999},
        {"above maximum", 10.0001},
        {"NaN", std::numeric_limits<double>::quiet_NaN()},
        {"positive infinity", std::numeric_limits<double>::infinity()},
        {"negative infinity", -std::numeric_limits<double>::infinity()},
    };
    const std::string expectedDrop =
        "jet CHF: no jet credit applied (circulationRatioOutOfRange) - the effective ceiling "
        "stays at the Zuber value everywhere.";
    // …and it is NOT the umbrella any more. A realized-value discriminator, so a mutant that
    // reverted the classifier to the generic reason fails here and not only on the string above.
    const std::string umbrellaDrop =
        "jet CHF: no jet credit applied (fromCycleUnresolved) - the effective ceiling stays at "
        "the Zuber value everywhere.";
    for (const InvalidCrCase& c : invalidCrCases) {
      const cryo::PlateSimResult result = runCr(c.value);
      const cryo::SimWarning* dropped = findWarning(result, "JET_CHF_DROPPED");
      ct::check(result.ok, std::string("e12gamma invalid CR: solve remains valid: ") + c.label,
                result.error.value_or(""));
      ct::check(countWarnings(result, "JET_FLOW_FROM_CYCLE") == 0,
                std::string("e12gamma invalid CR: no successful disclosure: ") + c.label);
      ct::check(countWarnings(result, "JET_CHF_DROPPED") == 1 && dropped != nullptr &&
                    dropped->message == expectedDrop,
                std::string("e12d #60 AC-3 invalid CR: exact circulationRatioOutOfRange hard "
                            "drop: ") +
                    c.label,
                dropped != nullptr ? dropped->message : "(absent)");
      ct::check(dropped != nullptr && dropped->message != umbrellaDrop,
                std::string("e12d #60 AC-3 invalid CR: the reason is NOT the generic "
                            "fromCycleUnresolved umbrella: ") +
                    c.label,
                dropped != nullptr ? dropped->message : "(absent)");
      ct::check(result.solveForFloodedChf.has_value() &&
                    !result.solveForFloodedChf->jetApplied &&
                    result.solveForFloodedChf->jetMultiplier == 1.0,
                std::string("e12gamma invalid CR: credit withdrawn exactly: ") + c.label);
      ct::check(findWarning(result, "JET_CHF_TRANSFER") == nullptr &&
                    findWarning(result, "JET_CHF_CAPPED") == nullptr,
                std::string("e12gamma invalid CR: no applied-credit advisories: ") + c.label);
    }
    {
      cryo::coupled::CoupledPlateArgs args;
      args.input = fromCycleRig(kFwdLoad, "die", 358.15);
      args.input.solveFor = std::nullopt;
      cryo::FloodedJetSpec jet = fromCycleJet(10.0001);
      jet.chfMultiplier = 2.0;
      args.input.flooded->jet = jet;
      args.cycleSpec = r290ChillerSpec();
      const cryo::PlateSimResult result = cryo::coupled::runCoupledPlate(args, *props);
      ct::check(countWarnings(result, "JET_FLOW_FROM_CYCLE") == 0 &&
                    warningMessage(result, "JET_CHF_DROPPED") == expectedDrop &&
                    findWarning(result, "JET_CHF_OVERRIDE") == nullptr,
                "e12gamma invalid CR: override cannot bypass the public [1, 10] contract",
                warningMessage(result, "JET_CHF_DROPPED"));
    }

    // The umbrella's OTHER causes keep the umbrella. That discriminator lives one layer down, on
    // the classifier itself, where the cause can be varied without also varying the cycle:
    // plate/tests/jet_chf_test.cpp `fromCycleContract` sweeps absent / 1 / 10 (umbrella) against
    // 0.999 / 10.0001 / non-finite (the new reason) on the same otherwise-identical spec.

    // --- (iv) SOLVE-FOR INHERITANCE under an OPERATING-POINT-DEPENDENT multiplier ----------
    // This is the composition invariant of R3 at its hardest: the search moves the load, which
    // moves mdot and x_in, which moves the resolved flow and therefore M — so unlike (n2)'s fixed
    // velocity drive, the ceiling this solve is bisecting against MOVES WITH THE PROBE. The
    // invariant holds anyway and needs NO code change, because the exit consumes the SAME stashed
    // chfRatio measureBurnout stashes at each probe: the band is relative to THAT SOLVE'S OWN
    // ceiling, whatever it turned out to be. Verified here; the exit is never edited.
    cryo::coupled::CoupledPlateArgs sfc;
    sfc.input = fromCycleRig(20, "die", 358.15);
    sfc.input.flooded->jet = fromCycleJet(std::nullopt);
    sfc.cycleSpec = r290ChillerSpec();
    const cryo::PlateSimResult rsf = cryo::coupled::runCoupledPlate(sfc, *props);
    ct::check(rsf.solveForResult.has_value(),
              "e12gamma solve-for: the from-cycle rig returns a solve-for result");
    if (rsf.solveForResult.has_value()) {
      const cryo::SolveForResult& s = *rsf.solveForResult;
      ct::check(s.converged, "e12gamma solve-for: converged");
      ct::check(s.bindingConstraint.has_value() && *s.bindingConstraint == "chf",
                "e12gamma solve-for: bindingConstraint stays 'chf' — the jet raised the CHF bound, "
                "it did not hand the binding elsewhere",
                s.bindingConstraint.value_or("(none)"));
      ct::check(rsf.solveForFloodedChf.has_value() && rsf.solveForFloodedChf->evaluable &&
                    rsf.solveForFloodedChf->ratio < 1.0 &&
                    rsf.solveForFloodedChf->ratio > 1.0 - cryo::plate::kSolveForChfResolutionRel,
                "e12gamma solve-for: landing chfRatio in (1 - band, 1) vs THIS SOLVE'S OWN ceiling",
                rsf.solveForFloodedChf.has_value()
                    ? "ratio=" + std::to_string(rsf.solveForFloodedChf->ratio)
                    : "ratio=absent");
      ct::check(rsf.solveForFloodedChf.has_value() && rsf.solveForFloodedChf->jetApplied,
                "e12gamma solve-for: the stash reports the jet credit as applied");
      // The landing carries its OWN disclosure — the probe finish() replayed, at the operating
      // point it actually landed on, and exactly once.
      ct::check(countWarnings(rsf, "JET_FLOW_FROM_CYCLE") == 1,
                "e12gamma solve-for: the returned landing carries exactly one disclosure",
                std::to_string(countWarnings(rsf, "JET_FLOW_FROM_CYCLE")));
      // …and it is the LANDING's operating point, not the 20 W forward one: a CHF-bound solve-for
      // on this rig lands far above the authored power, so its mdot — and its resolved flow —
      // must differ from the forward run's. A resolution frozen at the first probe fails here.
      const cryo::SimWarning* infoSf = findWarning(rsf, "JET_FLOW_FROM_CYCLE");
      if (infoSf != nullptr && info != nullptr) {
        const double qLanding = numberAfter(infoSf->message, "jet flow from cycle: ");
        const double qForward = numberAfter(info->message, "jet flow from cycle: ");
        ct::check(std::isfinite(qLanding) && qLanding > qForward * 1.05,
                  "e12gamma solve-for: the disclosure tracks the LANDING's operating point (a "
                  "higher load circulates more liquid), not the authored 20 W",
                  std::to_string(qForward) + " -> " + std::to_string(qLanding));
      }
    }

    // --- (v) THE LABELED ESCAPE HATCH SUPPRESSES RESOLUTION -------------------------------
    // An override bypasses the correlation, so the drive is never read and a resolved flow would
    // determine nothing. Disclosing one anyway would be the product reporting a number that did
    // not shape the answer — so nothing is resolved and nothing is disclosed, and the override is
    // applied exactly as it would be on a plate-local run.
    cryo::coupled::CoupledPlateArgs ovr;
    ovr.input = fromCycleRig(kFwdLoad, "die", 358.15);
    ovr.input.solveFor = std::nullopt;
    cryo::FloodedJetSpec ovrJet = fromCycleJet(std::nullopt);
    ovrJet.chfMultiplier = 2.0;
    ovr.input.flooded->jet = ovrJet;
    ovr.cycleSpec = r290ChillerSpec();
    const cryo::PlateSimResult rov = cryo::coupled::runCoupledPlate(ovr, *props);
    ct::check(findWarning(rov, "JET_FLOW_FROM_CYCLE") == nullptr,
              "e12gamma: a labeled chfMultiplier SUPPRESSES resolution — no flow shaped the "
              "ceiling, so none is disclosed");
    ct::check(rov.solveForFloodedChf.has_value() && rov.solveForFloodedChf->jetApplied &&
                  rov.solveForFloodedChf->jetMultiplier == 2.0,
              "e12gamma: …and the override applies unchanged (2.00x), coupled exactly as "
              "plate-local",
              std::to_string(rov.solveForFloodedChf.has_value()
                                 ? rov.solveForFloodedChf->jetMultiplier
                                 : -1.0));

    // --- (vi) THE THIRD SITE: forwardAt, via the bad-label fallback ------------------------
    cryo::coupled::CoupledPlateArgs badfc;
    badfc.input = fromCycleRig(20, "nosuchdie", 358.15);
    badfc.input.flooded->jet = fromCycleJet(std::nullopt);
    badfc.cycleSpec = r290ChillerSpec();
    const cryo::PlateSimResult rbf = cryo::coupled::runCoupledPlate(badfc, *props);
    ct::check(hasCriticalWarning(rbf, "SOLVEFOR_BAD_SOURCE"),
              "e12gamma: the bad-label fallback path (forwardAt) was actually taken");
    ct::check(countWarnings(rbf, "JET_FLOW_FROM_CYCLE") == 1 &&
                  rbf.solveForFloodedChf.has_value() && rbf.solveForFloodedChf->jetApplied,
              "e12gamma: forwardAt resolves the drive too — all three carryJetSpec sites");

    // --- (vii) E12δ (#57's COUPLED HALF): A DISCLOSURE IS NOT A GRANT ----------------------
    // The R2 disclosure is produced BEFORE the plate solve, so on its own it can only report the
    // drive that was OFFERED. Whether the seam GRANTS the credit is decided afterwards. Until
    // E12δ the sentence was published verbatim either way, so a run that resolved a flow and then
    // hard-dropped it printed a confident array flow and nozzle velocity that nothing received —
    // #57's own defect, one layer up, and the from-cycle artifact recorded it as behavior.
    //
    // Pinned across ALL THREE trigger classes, because they enter by three different doors:
    //   (a) targetNoOverlap  — the target rect overlaps no eligible face at all;
    //   (b) partial flood    — the target overlaps +z faces that are DRY (this is the 0.8 arm of
    //                          the rig re-aimed above, kept and now pinned as what it is);
    //   (c) CR out of range  — the resolver refuses, so there is NO disclosure to annotate. The
    //                          honest surface there is its ABSENCE plus the named drop, which is
    //                          pinned as an explicit member of this set rather than left implied.
    // Plus the POSITIVE control: on a landing that granted the credit the sentence is unchanged,
    // byte for byte. Without it "annotate always" would pass (a) and (b) vacuously.
    const std::string kNotApplied =
        " NOT APPLIED: the plate landing granted no jet credit, so these are the drive numbers "
        "that were offered, not a ceiling this result used - JET_CHF_DROPPED names the reason.";

    auto endsWithNotApplied = [&](const std::string& m) {
      return m.size() > kNotApplied.size() &&
             m.compare(m.size() - kNotApplied.size(), kNotApplied.size(), kNotApplied) == 0;
    };

    // (a) the resolved drive lands on a target that is wholly off-plate.
    {
      cryo::coupled::CoupledPlateArgs off;
      off.input = fromCycleRig(kFwdLoad, "die", 358.15);
      off.input.solveFor = std::nullopt;
      cryo::FloodedJetSpec offJet = fromCycleJet(std::nullopt);
      offJet.target = cryo::FloodedJetTarget{0.5, 0.5, 0.02, 0.02};  // metres — nowhere near it
      off.input.flooded->jet = offJet;
      off.cycleSpec = r290ChillerSpec();
      const cryo::PlateSimResult roff = cryo::coupled::runCoupledPlate(off, *props);
      const cryo::SimWarning* d = findWarning(roff, "JET_FLOW_FROM_CYCLE");
      ct::check(countWarnings(roff, "JET_FLOW_FROM_CYCLE") == 1 && d != nullptr,
                "e12d #57 coupled (a): the resolution still happens and is still reported");
      ct::check(d != nullptr && endsWithNotApplied(d->message),
                "e12d #57 coupled (a) targetNoOverlap: the disclosure is NOT confident — it "
                "carries the landing's verdict",
                d != nullptr ? d->message : "(absent)");
      ct::check(d != nullptr && d->severity == cryo::WarningSeverity::Info,
                "e12d #57 coupled (a): severity stays Info — JET_CHF_DROPPED is the alarm, this "
                "is its footnote (the registry row is untouched)");
      ct::check(warningMessage(roff, "JET_CHF_DROPPED") ==
                    "jet CHF: no jet credit applied (targetNoOverlap) - the effective ceiling "
                    "stays at the Zuber value everywhere.",
                "e12d #57 coupled (a): …and the drop it points at names targetNoOverlap",
                warningMessage(roff, "JET_CHF_DROPPED"));
      // The realized numbers are NOT suppressed: a reader still needs to see what was offered.
      ct::check(d != nullptr && numberAfter(d->message, "jet flow from cycle: ") > 0 &&
                    numberAfter(d->message, "CR ") == 1.0,
                "e12d #57 coupled (a): the resolved numbers survive the annotation",
                d != nullptr ? d->message : "(absent)");
    }

    // (b) the same resolved drive on the PARTIALLY FLOODED arm of this rig — the +z faces the
    // target does overlap are above the liquid line, so the eligible set is empty for a different
    // physical reason than (a). floodLevel 0.8 is boxFloodedInput's own authored value.
    {
      cryo::coupled::CoupledPlateArgs dry;
      dry.input = boxFloodedInput(kFwdLoad, "die", 358.15);  // floodLevel 0.8, deliberately
      dry.input.solveFor = std::nullopt;
      dry.input.flooded->jet = fromCycleJet(std::nullopt);
      dry.cycleSpec = r290ChillerSpec();
      const cryo::PlateSimResult rdry = cryo::coupled::runCoupledPlate(dry, *props);
      const cryo::SimWarning* d = findWarning(rdry, "JET_FLOW_FROM_CYCLE");
      ct::check(countWarnings(rdry, "JET_FLOW_FROM_CYCLE") == 1 && d != nullptr,
                "e12d #57 coupled (b): the resolution still happens and is still reported");
      ct::check(d != nullptr && endsWithNotApplied(d->message),
                "e12d #57 coupled (b) partial flood: the disclosure is NOT confident — it carries "
                "the landing's verdict",
                d != nullptr ? d->message : "(absent)");
      ct::check(rdry.solveForFloodedChf.has_value() && !rdry.solveForFloodedChf->jetApplied &&
                    rdry.solveForFloodedChf->jetMultiplier == 1.0,
                "e12d #57 coupled (b): and the credit really was withdrawn (the annotation is "
                "reporting a fact, not decorating a granted credit)");
      ct::check(!hasWarning(rdry, "JET_CHF_TRANSFER") && !hasWarning(rdry, "JET_CHF_CAPPED"),
                "e12d #57 coupled (b): no applied-credit advisory survives");
    }

    // (c) CR out of contract: the resolver refuses, so there is nothing to annotate. Absence of
    // the disclosure IS the honest surface — pinned here as a member of the trigger set so the
    // three classes are enumerated in one place.
    {
      const cryo::PlateSimResult rcr12 = runCr(12.0);
      ct::check(countWarnings(rcr12, "JET_FLOW_FROM_CYCLE") == 0,
                "e12d #57 coupled (c) CR out of range: no disclosure exists to be confident WITH");
      ct::check(warningMessage(rcr12, "JET_CHF_DROPPED") == expectedDrop,
                "e12d #57 coupled (c): the drop names circulationRatioOutOfRange",
                warningMessage(rcr12, "JET_CHF_DROPPED"));
    }

    // --- E12δ review F-A2: THE SAME CLASS, AT THE OTHER TWO CARRY SITES ----------------------
    // The three cases above all set `solveFor = nullopt`, so every one of them lands on the PLAIN
    // COUPLED-FORWARD carry site and nothing else. The C3 helper is shared, so the mechanism is
    // right at all three sites — but "a fourth site cannot forget it" is a code-structure
    // argument, and the review demonstrated it is not a TESTED one: mutants that push the RAW
    // disclosure at the solve-for probe site and at the forwardAt site both survived the full
    // battery. These are the closing cases. Same trigger as (a) — a wholly off-plate target, the
    // cheapest unambiguous drop — routed through the other two doors.

    // (d) SOLVE-FOR: the disclosure the caller gets is the one the search's PROBE produced and
    // finish() replayed. A regression there would ship a confident sentence on every solve-for
    // run in the product, which is the most-used path of the three.
    {
      cryo::coupled::CoupledPlateArgs sfOff;
      sfOff.input = fromCycleRig(kFwdLoad, "die", 358.15);  // solveFor KEPT, deliberately
      cryo::FloodedJetSpec offJet = fromCycleJet(std::nullopt);
      offJet.target = cryo::FloodedJetTarget{0.5, 0.5, 0.02, 0.02};
      sfOff.input.flooded->jet = offJet;
      sfOff.cycleSpec = r290ChillerSpec();
      const cryo::PlateSimResult rsfOff = cryo::coupled::runCoupledPlate(sfOff, *props);
      const cryo::SimWarning* d = findWarning(rsfOff, "JET_FLOW_FROM_CYCLE");
      ct::check(rsfOff.solveForResult.has_value(),
                "e12d #57 coupled (d): the solve-for path was actually taken");
      ct::check(countWarnings(rsfOff, "JET_FLOW_FROM_CYCLE") == 1 && d != nullptr,
                "e12d #57 coupled (d): the landing carries exactly one disclosure",
                std::to_string(countWarnings(rsfOff, "JET_FLOW_FROM_CYCLE")));
      ct::check(d != nullptr && endsWithNotApplied(d->message),
                "e12d #57 coupled (d) SOLVE-FOR PROBE site: the disclosure is NOT confident — it "
                "carries the landing's verdict",
                d != nullptr ? d->message : "(absent)");
      ct::check(rsfOff.solveForFloodedChf.has_value() &&
                    !rsfOff.solveForFloodedChf->jetApplied,
                "e12d #57 coupled (d): and the landing really granted no credit");
    }

    // (e) forwardAt, reached through the SOLVEFOR_BAD_SOURCE fallback — the finish-replay and
    // fallback door. (vi) above covers this site only on a landing that GRANTS the credit, where
    // the annotation is invisible by construction; this is the arm where it has to appear.
    {
      cryo::coupled::CoupledPlateArgs badOff;
      badOff.input = fromCycleRig(kFwdLoad, "nosuchdie", 358.15);
      cryo::FloodedJetSpec offJet = fromCycleJet(std::nullopt);
      offJet.target = cryo::FloodedJetTarget{0.5, 0.5, 0.02, 0.02};
      badOff.input.flooded->jet = offJet;
      badOff.cycleSpec = r290ChillerSpec();
      const cryo::PlateSimResult rbadOff = cryo::coupled::runCoupledPlate(badOff, *props);
      const cryo::SimWarning* d = findWarning(rbadOff, "JET_FLOW_FROM_CYCLE");
      ct::check(hasCriticalWarning(rbadOff, "SOLVEFOR_BAD_SOURCE"),
                "e12d #57 coupled (e): the bad-label fallback path (forwardAt) was actually taken");
      ct::check(countWarnings(rbadOff, "JET_FLOW_FROM_CYCLE") == 1 && d != nullptr,
                "e12d #57 coupled (e): the fallback result carries exactly one disclosure",
                std::to_string(countWarnings(rbadOff, "JET_FLOW_FROM_CYCLE")));
      ct::check(d != nullptr && endsWithNotApplied(d->message),
                "e12d #57 coupled (e) forwardAt site: the disclosure is NOT confident — it carries "
                "the landing's verdict",
                d != nullptr ? d->message : "(absent)");
      ct::check(rbadOff.solveForFloodedChf.has_value() &&
                    !rbadOff.solveForFloodedChf->jetApplied,
                "e12d #57 coupled (e): and the landing really granted no credit");
    }

    // POSITIVE CONTROL: the granted landing's sentence is untouched. `rfc` is the (i) forward run,
    // whose credit applied — its message must carry NO annotation anywhere in it.
    ct::check(info != nullptr && info->message.find(kNotApplied) == std::string::npos,
              "e12d #57 coupled: a GRANTED landing's disclosure is byte-unchanged — the "
              "annotation is conditional, not unconditional",
              info != nullptr ? info->message : "(absent)");

    // --- (viii) E12ε FINDING 8: EXCLUSIVITY IS CHECKED BEFORE RESOLUTION --------------------
    // A spec carrying `fromCycle` AND an authored drive is TWO SUPPLIED DRIVES — the D-E12-5 spec
    // error every design-file reader rejects. runCoupledPlate is PUBLIC, so such a spec can arrive
    // hand-built, and the resolver used to branch on `jet.fromCycle` alone: it resolved a flow,
    // OVERWROTE the authored `volumetricFlow` with it, and cleared the flag. What reached the
    // plate seam was then an ordinary well-formed flow-driven spec that EARNED A CREDIT — the spec
    // error laundered into a valid spec, with the authored number silently discarded on the way.
    // The exclusivity test now runs BEFORE any resolution at every carry site, so the drive is
    // left exactly as authored and the plate module's own classifier hard-drops it as
    // `specInvalid` (jetChf.cpp refuses `fromCycle` FIRST, and `fromCycleAlone` is false here, so
    // this is NOT the from-cycle backstop's umbrella).
    const std::string kLaunderDrop =
        "jet CHF: no jet credit applied (specInvalid) - the effective ceiling stays at the Zuber "
        "value everywhere.";
    struct LaunderCase {
      const char* label;
      std::optional<double> velocity;
      std::optional<double> flow;
      std::optional<double> overrideMultiplier;
    };
    // 1e-4 m3/s is ~1400x the flow this rig actually resolves (7.26e-8), so a run that credited at
    // the AUTHORED drive and a run that credited at the RESOLVED one are both visibly wrong here.
    // Both are excluded: the only accepted outcome is no credit at all.
    const LaunderCase launderCases[] = {
        {"fromCycle + authored flow", std::nullopt, 1e-4, std::nullopt},
        {"fromCycle + authored velocity", 1.0, std::nullopt, std::nullopt},
        {"fromCycle + both authored drives", 1.0, 1e-4, std::nullopt},
        {"fromCycle + authored flow + override", std::nullopt, 1e-4, 2.0},
    };
    // Site 1 of 2: the plain coupled-FORWARD carry site (solveFor cleared).
    for (const LaunderCase& lc : launderCases) {
      cryo::coupled::CoupledPlateArgs args;
      args.input = fromCycleRig(kFwdLoad, "die", 358.15);
      args.input.solveFor = std::nullopt;
      cryo::FloodedJetSpec j = fromCycleJet(std::nullopt);
      j.nozzleVelocity = lc.velocity;
      j.volumetricFlow = lc.flow;
      j.chfMultiplier = lc.overrideMultiplier;
      args.input.flooded->jet = j;
      args.cycleSpec = r290ChillerSpec();
      const cryo::PlateSimResult r = cryo::coupled::runCoupledPlate(args, *props);
      const std::string tag = std::string("e12e F8 forward/") + lc.label;
      // NOTHING was resolved, so there is no disclosure to publish. (Before the fix this was 1.)
      ct::check(countWarnings(r, "JET_FLOW_FROM_CYCLE") == 0,
                tag + ": the ambiguous drive is NEVER resolved",
                std::to_string(countWarnings(r, "JET_FLOW_FROM_CYCLE")));
      const cryo::SimWarning* drop = findWarning(r, "JET_CHF_DROPPED");
      ct::check(drop != nullptr && drop->message == kLaunderDrop,
                tag + ": the credit is refused as specInvalid — an ambiguous drive, not a "
                      "missing cycle",
                drop != nullptr ? drop->message : "(absent)");
      ct::check(findWarning(r, "JET_CHF_TRANSFER") == nullptr &&
                    findWarning(r, "JET_CHF_CAPPED") == nullptr &&
                    findWarning(r, "JET_CHF_FLOORED") == nullptr &&
                    findWarning(r, "JET_CHF_OVERRIDE") == nullptr,
                tag + ": no applied-credit advisory survives");
      ct::check(r.solveForFloodedChf.has_value() && !r.solveForFloodedChf->jetApplied,
                tag + ": the landing's own verdict is NO CREDIT");
    }
    // Site 2 of 2: the SOLVE-FOR probe site — the most-used door in the product, and the one where
    // a laundered credit moves the reported allowable power, not merely a sentence.
    {
      cryo::coupled::CoupledPlateArgs args;
      args.input = fromCycleRig(kFwdLoad, "die", 358.15);  // solveFor KEPT, deliberately
      cryo::FloodedJetSpec j = fromCycleJet(std::nullopt);
      j.volumetricFlow = 1e-4;
      args.input.flooded->jet = j;
      args.cycleSpec = r290ChillerSpec();
      const cryo::PlateSimResult r = cryo::coupled::runCoupledPlate(args, *props);
      ct::check(r.solveForResult.has_value(),
                "e12e F8 solve-for: the solve-for path was actually taken");
      ct::check(countWarnings(r, "JET_FLOW_FROM_CYCLE") == 0,
                "e12e F8 SOLVE-FOR PROBE site: the ambiguous drive is NEVER resolved",
                std::to_string(countWarnings(r, "JET_FLOW_FROM_CYCLE")));
      const cryo::SimWarning* drop = findWarning(r, "JET_CHF_DROPPED");
      ct::check(drop != nullptr && drop->message == kLaunderDrop,
                "e12e F8 SOLVE-FOR PROBE site: refused as specInvalid",
                drop != nullptr ? drop->message : "(absent)");
      ct::check(r.solveForFloodedChf.has_value() && !r.solveForFloodedChf->jetApplied,
                "e12e F8 solve-for: the landing granted no credit");
      // …and the landing is measured against the PLAIN Zuber ceiling, so the refusal reached the
      // number the user acts on and not only the warning list.
      const cryo::SimWarning* margin = findWarning(r, "FLOODED_CHF_MARGIN");
      ct::check(margin != nullptr && margin->message.find("% of Zuber CHF") != std::string::npos &&
                    margin->message.find("jet-informed") == std::string::npos,
                "e12e F8 solve-for: the margin is against the PLAIN Zuber ceiling",
                margin != nullptr ? margin->message : "(absent)");
    }

    // --- (ix) E12ε FINDING 9: THE SUFFIX MUST NOT PROMISE A WARNING THAT NEVER FIRED --------
    // The VAPOR-ONLY solve (no submerged face) returns before the jet warnings are merged, so it
    // publishes NO JET_CHF_* code whatsoever (flooded.cpp: "the vapor-only path above (no CHF
    // check runs there)"). The resolution still happens — it reads the CYCLE, not the pool — so
    // the disclosure is still published, and it used to end "JET_CHF_DROPPED names the reason" on
    // a run where JET_CHF_DROPPED does not exist. That sends a reader hunting a warning that never
    // fired.
    //
    // The honest copy for this exact state already exists: the plate arm of the results readout
    // (results_panel_model.cpp jetChfPresentation / resultsPanelModel.ts), which keys the SAME
    // choice on the SAME predicate — JET_CHF_DROPPED present or not — and says why it cannot name
    // a reason. The suffix below REUSES that clause, transliterated to the plain ASCII every jet
    // engine message is written in (the em dash becomes " - ", exactly as the confident arm
    // already spells "used - JET_CHF_DROPPED").
    {
      cryo::coupled::CoupledPlateArgs args;
      args.input = fromCycleRig(kFwdLoad, "die", 358.15);
      args.input.solveFor = std::nullopt;
      args.input.floodLevel = 0.0;  // vapor-only: nothing submerged, so no CHF check runs
      args.input.flooded->jet = fromCycleJet(std::nullopt);
      args.cycleSpec = r290ChillerSpec();
      const cryo::PlateSimResult r = cryo::coupled::runCoupledPlate(args, *props);
      // The rig really is the no-check class: vapor-only, and NOT ONE jet code on the surface.
      ct::check(findWarning(r, "FLOODED_NO_SUBMERGED") != nullptr,
                "e12e F9: the rig really is the vapor-only (no-check) class");
      int jetCodes = 0;
      for (const cryo::SimWarning& w : r.warnings)
        if (w.code.rfind("JET_CHF", 0) == 0) ++jetCodes;
      ct::check(jetCodes == 0, "e12e F9: the vapor-only solve emits NO JET_CHF_* code at all",
                std::to_string(jetCodes));
      // The resolution still happened and is still reported — the numbers are not suppressed.
      const cryo::SimWarning* d = findWarning(r, "JET_FLOW_FROM_CYCLE");
      ct::check(countWarnings(r, "JET_FLOW_FROM_CYCLE") == 1 && d != nullptr,
                "e12e F9: the resolution still happens and is still reported",
                std::to_string(countWarnings(r, "JET_FLOW_FROM_CYCLE")));
      // …but it does NOT promise JET_CHF_DROPPED, because none was emitted.
      ct::check(d != nullptr && d->message.find("JET_CHF_DROPPED") == std::string::npos,
                "e12e F9: the suffix does not point at a warning that never fired",
                d != nullptr ? d->message : "(absent)");
      // Spelled out here, like kNotApplied above: the engine constant lives in coupled.cpp's
      // anonymous namespace, so the test states the shipped bytes independently and a one-sided
      // reword fails loudly. Byte-identical to the web twin (poolMapping.ts).
      const std::string noCheck =
          " NOT APPLIED: the plate landing granted no jet credit, and this solve ran no CHF check "
          "at all (no submerged face - an empty or vapor-only pool), so these are the drive "
          "numbers that were offered, not a ceiling this result used, and the engine states no "
          "jet reason either.";
      ct::check(d != nullptr && d->message.size() > noCheck.size() &&
                    d->message.compare(d->message.size() - noCheck.size(), noCheck.size(),
                                       noCheck) == 0,
                "e12e F9: it carries the NO-CHECK arm — the plate readout's own honest clause",
                d != nullptr ? d->message : "(absent)");
      ct::check(d != nullptr && !endsWithNotApplied(d->message),
                "e12e F9: …and NOT the confident-refusal arm",
                d != nullptr ? d->message : "(absent)");
      ct::check(d != nullptr && d->severity == cryo::WarningSeverity::Info,
                "e12e F9: severity stays Info");
      // The two arms are DISJOINT, so neither is reachable by accident from the other's state.
      ct::check(noCheck.find("JET_CHF_DROPPED") == std::string::npos,
                "e12e F9: the no-check arm names no warning at all");
      ct::check(noCheck.find("no CHF check at all") != std::string::npos &&
                    noCheck.find("offered") != std::string::npos,
                "e12e F9: it reuses the plate arm's clause and still says the numbers were OFFERED");
    }

    // A plate refusal can also happen before flooded/CHF classification. It has neither
    // JET_CHF_DROPPED nor FLOODED_NO_SUBMERGED, so it must report the earlier failure without
    // inventing a vapor-only diagnosis.
    {
      cryo::coupled::CoupledPlateArgs args;
      args.input = fromCycleRig(kFwdLoad, "die", 358.15);
      args.input.solveFor = std::nullopt;
      args.input.mesh.positions.clear();
      args.input.flooded->jet = fromCycleJet(std::nullopt);
      args.cycleSpec = r290ChillerSpec();
      const cryo::PlateSimResult r = cryo::coupled::runCoupledPlate(args, *props);
      ct::check(!r.ok, "e12e F9 early exit: the empty mesh is refused");
      ct::check(findWarning(r, "EMPTY_MESH") != nullptr,
                "e12e F9 early exit: the earlier failure remains visible");
      ct::check(findWarning(r, "FLOODED_NO_SUBMERGED") == nullptr,
                "e12e F9 early exit: this is not diagnosed as vapor-only");
      const cryo::SimWarning* d = findWarning(r, "JET_FLOW_FROM_CYCLE");
      ct::check(countWarnings(r, "JET_FLOW_FROM_CYCLE") == 1 && d != nullptr,
                "e12e F9 early exit: the resolved drive is still disclosed");
      const std::string earlyExit =
          " NOT APPLIED: the plate run ended before a jet-CHF landing was reported, so these are "
          "the drive numbers that were offered, not a ceiling this result used; the plate warnings "
          "state the earlier failure.";
      ct::check(d != nullptr && d->message.size() > earlyExit.size() &&
                    d->message.compare(d->message.size() - earlyExit.size(), earlyExit.size(),
                                       earlyExit) == 0,
                "e12e F9 early exit: the generic early-refusal arm is used",
                d != nullptr ? d->message : "(absent)");
      ct::check(d != nullptr && d->message.find("empty or vapor-only") == std::string::npos &&
                    d->message.find("JET_CHF_DROPPED") == std::string::npos,
                "e12e F9 early exit: no false vapor/drop diagnosis",
                d != nullptr ? d->message : "(absent)");
    }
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
