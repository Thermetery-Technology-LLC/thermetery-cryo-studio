// ============================================================================================
// single_solve_note_test — E19 run window (step P3): which paths of simulatePlate report
// kSingleSolveProgressNote before their first conduction solve.
//
// The run window draws a measured bar for a run whose first solve is its only solve. The worker
// cannot see the engine's dispatch, so libs/plate declares the one path that is a single solve:
// the plain Uniform forward run reports kSingleSolveProgressNote immediately before its solve.
// This test pins that, with a counting backend (it delegates to the CPU backend, counts solve()
// calls and records the last progress note at each solve() entry):
//   - E0 sample: exactly one solve, and the note at its entry is the constant;
//   - every other fixture (bath natural convection, flooded pool, coupled channels, TEC E0,
//     solve-for affine and bisection): the note at the FIRST solve's entry is not the constant.
// COOLPROP-FREE: constant-property synthetic tables, the embedded IPA table of the bath.
// ============================================================================================
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "cryo/conduction.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "golden.hpp"

namespace ct = cryo::testing;
namespace cp = cryo::plate;
namespace cc = cryo::conduction;

namespace {

cryo::SatTable syntheticTable() {
  const int n = 16;
  cryo::SatTable s;
  s.fluid = "TESTFLUID";
  s.Pcrit = 4e6;
  s.Tcrit = 374;
  s.molarMass = 0.102;
  s.P.resize(static_cast<std::size_t>(n));
  for (int i = 0; i < n; ++i)
    s.P[static_cast<std::size_t>(i)] =
        std::exp(std::log(5e4) + ((std::log(5e5) - std::log(5e4)) * i) / (n - 1));
  const auto c = [n](double v) { return std::vector<double>(static_cast<std::size_t>(n), v); };
  s.Tbubble = c(250);
  s.Tdew = c(250);
  s.hF = c(200000);
  s.hG = c(400000);
  s.rhoF = c(1200);
  s.rhoG = c(10);
  s.muF = c(2e-4);
  s.muG = c(1e-5);
  s.kF = c(0.09);
  s.kG = c(0.012);
  s.cpF = c(1400);
  s.cpG = c(900);
  s.sigma = c(0.01);
  return s;
}

// The E0 sample: sample plate, internal channels, one die (the solvefor_test e0Input).
cryo::PlateSimInput e0Input() {
  cryo::PlateSimInput input;
  input.mesh = cp::generateSamplePlate();
  input.voxelSize = 0.002;
  input.material = {"copper", 390};
  input.hCoolant = 5000;
  input.Tcoolant = 250;
  input.wettedMode = cryo::WettedMode::InternalChannels;
  cryo::HeatSourceRect r;
  r.x = 0.015;
  r.y = 0.01;
  r.w = 0.026;
  r.d = 0.033;
  r.power = 340;
  r.label = "die";
  r.contactResistance = 20;
  input.load.sources.push_back(r);
  return input;
}

// Coupled channels (the plate-e1-sample-synthetic shape): needs the synthetic table.
cryo::PlateSimInput e1Input() {
  cryo::PlateSimInput input;
  input.mesh = cp::generateSamplePlate();
  input.voxelSize = 0.001;
  input.material = {"copper", 390};
  input.hCoolant = 5000;
  input.Tcoolant = 250;
  input.wettedMode = cryo::WettedMode::InternalChannels;
  cryo::HeatSourceRect r;
  r.x = 0.01;
  r.y = 0.01;
  r.w = 0.04;
  r.d = 0.04;
  r.power = 200;
  r.label = "die";
  r.contactResistance = 25;
  input.load.sources.push_back(r);
  cryo::ChannelFlowSpec spec;
  spec.refrigerant = "TESTFLUID";
  spec.mdotTotal = 0.005;
  spec.inletPressure = 3e5;
  spec.inletEnthalpy = 220000;
  cryo::PortBox inlet;
  inlet.min = {0.0015, 0, 0};
  inlet.max = {0.004, 0.06, 0.008};
  cryo::PortBox outlet;
  outlet.min = {0.056, 0, 0};
  outlet.max = {0.0585, 0.06, 0.008};
  spec.inlet = inlet;
  spec.outlet = outlet;
  input.channels = spec;
  return input;
}

// The dry-ice pot (naturalConvection bath, embedded IPA table).
cryo::PlateSimInput bathInput() {
  cryo::PlateSimInput in;
  in.mesh = cp::generateBathPot();
  in.voxelSize = 0.002;
  in.material.k = 390;
  in.material.name = "copper";
  in.hCoolant = 0;
  in.Tcoolant = 194.7;
  in.wettedMode = cryo::WettedMode::Bath;
  cryo::BathSpec b;
  b.family = cryo::BathFamily::NaturalConvection;
  b.fluid = "IPA";
  b.bathTemp = 194.7;
  b.poured.volumeM3 = 7e-6;
  cryo::PortBox seal;
  seal.min = {0.006, 0.006, 0.0225};
  seal.max = {0.034, 0.034, 0.05};
  b.seal = seal;
  in.bath = b;
  cryo::HeatSourceRect die;
  die.x = 0.014;
  die.y = 0.014;
  die.w = 0.012;
  die.d = 0.012;
  die.power = 4;
  die.label = "die";
  in.load.sources.push_back(die);
  return in;
}

// Flooded pool on a box (the solvefor_test floodedInput).
cryo::PlateSimInput floodedInput(double power) {
  cryo::PlateSimInput input;
  input.mesh = cp::makeBoxMesh({0, 0, 0}, {0.02, 0.02, 0.01});
  input.voxelSize = 1e-3;
  input.material = {"copper", 390};
  input.hCoolant = 0;
  input.Tcoolant = std::numeric_limits<double>::quiet_NaN();
  input.wettedMode = cryo::WettedMode::FloodedPool;
  input.floodLevel = 0.5;
  input.floodVaporH = 40;
  cryo::FloodedPoolSpec fl;
  fl.refrigerant = "TESTFLUID";
  fl.pressure = 3e5;
  input.flooded = fl;
  cryo::HeatSourceRect r;
  r.x = 0.005;
  r.y = 0.005;
  r.w = 0.01;
  r.d = 0.01;
  r.power = power;
  r.label = "die";
  r.contactResistance = 20;
  input.load.sources.push_back(r);
  return input;
}

// TEC E0 (the tec_unit_test e0Input): the direct affine solve.
cryo::PlateSimInput tecE0Input() {
  cryo::TecStageSpec tec;
  tec.qMax = 57;
  tec.dtMax = 66;
  tec.iMax = 6.4;
  tec.vMax = 14.4;
  tec.thRef = 300;
  tec.current = 3.0;
  cryo::PlateSimInput in;
  in.mesh = cp::makeBoxMesh({0, 0, 0}, {0.02, 0.02, 0.006});
  in.voxelSize = 0.002;
  in.material.k = 400;
  in.material.name = "Cu";
  in.hCoolant = 5000;
  in.Tcoolant = 300;
  in.wettedMode = cryo::WettedMode::AllExceptBase;
  cryo::HeatSourceRect die;
  die.x = 0.005;
  die.y = 0.005;
  die.w = 0.01;
  die.d = 0.01;
  die.power = 10;
  die.label = "die";
  die.tec = tec;
  in.load.sources = {die};
  return in;
}

double junctionOf(const cryo::PlateSimResult& r, const std::string& label) {
  if (!r.contactSources.has_value()) return std::numeric_limits<double>::quiet_NaN();
  for (const cryo::ContactSourceResult& e : *r.contactSources)
    if (e.label.has_value() && *e.label == label) return e.junctionTempPeak;
  return std::numeric_limits<double>::quiet_NaN();
}

// Delegates to a CPU backend; counts solve() calls and records the last progress note seen at
// each solve() entry. `lastNote` is written by the run's onProgress callback.
struct CountingBackend final : cc::ConductionBackend {
  std::unique_ptr<cc::ConductionBackend> inner =
      cc::makeConductionBackend(cc::BackendPreference::Cpu);
  const std::string* lastNote{nullptr};
  std::vector<std::string> notesAtSolve;
  cc::ConductionSolution solve(const cc::ConductionProblem& p, int threadCount) override {
    notesAtSolve.push_back(lastNote != nullptr ? *lastNote : std::string());
    return inner->solve(p, threadCount);
  }
  const char* kind() const override { return inner->kind(); }
  const std::string& fallbackReason() const override { return inner->fallbackReason(); }
};

struct Run {
  cryo::PlateSimResult result;
  std::vector<std::string> notesAtSolve;
};

Run runCounted(const cryo::PlateSimInput& input, const std::optional<cryo::SatTable>& table) {
  CountingBackend be;
  std::string lastNote;
  be.lastNote = &lastNote;
  const auto onProgress = [&lastNote](std::optional<double>, const std::string& note) {
    lastNote = note;
  };
  Run run;
  run.result = cp::simulatePlate(input, table, &be, onProgress);
  run.notesAtSolve = std::move(be.notesAtSolve);
  return run;
}

// The first solve of `run` was NOT announced with the single-solve note.
void checkNotSingle(const std::string& tag, const Run& run) {
  ct::check(run.result.ok, tag + ": the run is ok", run.result.error.value_or(""));
  ct::check(!run.notesAtSolve.empty(), tag + ": at least one conduction solve ran");
  if (run.notesAtSolve.empty()) return;
  ct::check(run.notesAtSolve.front() != std::string(cp::kSingleSolveProgressNote),
            tag + ": the note at the first solve's entry is not the single-solve note",
            "note=\"" + run.notesAtSolve.front() + "\" solves=" +
                std::to_string(run.notesAtSolve.size()));
}

void testConstantText() {
  ct::check(std::string(cp::kSingleSolveProgressNote) == "solving conduction (CG)",
            "the constant keeps the characters the engine has always reported");
}

void testE0IsSingle() {
  const Run run = runCounted(e0Input(), std::nullopt);
  ct::check(run.result.ok, "e0: ok", run.result.error.value_or(""));
  ct::check(run.notesAtSolve.size() == 1, "e0: exactly one conduction solve",
            "solves=" + std::to_string(run.notesAtSolve.size()));
  if (run.notesAtSolve.empty()) return;
  ct::check(run.notesAtSolve.front() == std::string(cp::kSingleSolveProgressNote),
            "e0: the note at the first solve's entry is the single-solve note",
            "note=\"" + run.notesAtSolve.front() + "\"");
}

void testBathNaturalConvection() {
  const Run run = runCounted(bathInput(), std::nullopt);
  ct::check(run.notesAtSolve.size() > 1, "bath: a closure runs more than one solve");
  checkNotSingle("bath", run);
}

void testFloodedPool() {
  const Run run = runCounted(floodedInput(30), syntheticTable());
  ct::check(run.notesAtSolve.size() > 1, "flooded: a closure runs more than one solve");
  checkNotSingle("flooded", run);
}

void testCoupledChannels() {
  const Run run = runCounted(e1Input(), syntheticTable());
  ct::check(run.notesAtSolve.size() > 1, "channels: a closure runs more than one solve");
  checkNotSingle("channels", run);
}

void testTecE0() {
  const Run run = runCounted(tecE0Input(), std::nullopt);
  checkNotSingle("tec-e0", run);
}

void testSolveForAffine() {
  const cryo::PlateSimResult fwd = cp::simulatePlate(e0Input(), std::nullopt);
  cryo::PlateSimInput input = e0Input();
  input.solveFor = cryo::SolveForSpec{"die", junctionOf(fwd, "die") - 3};
  const Run run = runCounted(input, std::nullopt);
  ct::check(run.result.solveForResult.has_value() && run.result.solveForResult->method == "affine",
            "solve-for affine: the affine method ran");
  ct::check(run.notesAtSolve.size() > 1, "solve-for affine: more than one conduction solve");
  checkNotSingle("solve-for affine", run);
}

void testSolveForBisection() {
  const cryo::PlateSimResult fwd = cp::simulatePlate(e0Input(), std::nullopt);
  const double limit = junctionOf(fwd, "die") - 3;
  // Channels present and no SatTable: the same uniform-h solve, but bisection (solvefor_test).
  cryo::PlateSimInput input = e1Input();
  input.voxelSize = 0.002;
  input.load = e0Input().load;
  input.solveFor = cryo::SolveForSpec{"die", limit};
  const Run run = runCounted(input, std::nullopt);
  ct::check(run.result.solveForResult.has_value() &&
                run.result.solveForResult->method == "bisection",
            "solve-for bisection: the bisection method ran");
  ct::check(run.notesAtSolve.size() > 1, "solve-for bisection: more than one conduction solve");
  checkNotSingle("solve-for bisection", run);
}

void testSolveForFlooded() {
  const cryo::PlateSimResult fwd = cp::simulatePlate(floodedInput(30), syntheticTable());
  cryo::PlateSimInput input = floodedInput(30);
  input.solveFor = cryo::SolveForSpec{"die", junctionOf(fwd, "die") - 1.0};
  const Run run = runCounted(input, syntheticTable());
  ct::check(run.notesAtSolve.size() > 1, "solve-for flooded: more than one conduction solve");
  checkNotSingle("solve-for flooded", run);
}

}  // namespace

int main() {
  testConstantText();
  testE0IsSingle();
  testBathNaturalConvection();
  testFloodedPool();
  testCoupledChannels();
  testTecE0();
  testSolveForAffine();
  testSolveForBisection();
  testSolveForFlooded();
  return ct::exitCode();
}
