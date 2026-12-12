// ============================================================================================
// prep_cancel_test — E19 run window (round 2, step P9): the cancel predicate of a Uniform plate
// preparation (voxelize, void classification, and the polls between the phases of preparePlate).
//
// (e) simulatePlate with a predicate that is never true gives the same canonical result dump
//     (canonicalPlateResultJson, the --dump-plate-json bytes) as with no predicate, on the E0
//     sample, a bath (sealed classification), a flooded pool, coupled channels and solve-for
//     (affine and bisection), and the predicate is polled.
// (c) On the E0 sample a true answer at EVERY poll j makes simulatePlate throw
//     cryo::conduction::SolveCancelled with poll j its last poll; on the other fixtures a true
//     answer at the last poll throws. No result is returned in either case.
// The inputs are those of libs/plate/tests/single_solve_note_test.cpp (COOLPROP-free:
// constant-property synthetic tables, the embedded IPA table of the bath).
// ============================================================================================
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/conduction.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "plate_cli_json.hpp"

namespace cp = cryo::plate;
namespace cc = cryo::conduction;

namespace {

int gFailures = 0;

void check(bool condition, const std::string& message, const std::string& detail = {}) {
  if (!condition) {
    ++gFailures;
    std::fprintf(stderr, "FAIL: %s%s%s\n", message.c_str(), detail.empty() ? "" : " -- ",
                 detail.c_str());
  }
}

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

cryo::PlateSimInput floodedInput() {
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
  r.power = 30;
  r.label = "die";
  r.contactResistance = 20;
  input.load.sources.push_back(r);
  return input;
}

double junctionOf(const cryo::PlateSimResult& r, const std::string& label) {
  if (!r.contactSources.has_value()) return std::numeric_limits<double>::quiet_NaN();
  for (const cryo::ContactSourceResult& e : *r.contactSources)
    if (e.label.has_value() && *e.label == label) return e.junctionTempPeak;
  return std::numeric_limits<double>::quiet_NaN();
}

// Counts its calls and the calls made off the thread that built it; true from call `trueAt` on
// (0: never).
struct CountingCancel {
  std::thread::id owner{std::this_thread::get_id()};
  std::int64_t calls{0};
  std::int64_t foreign{0};
  std::int64_t trueAt{0};
  std::function<bool()> predicate() {
    return [this] {
      ++calls;
      if (std::this_thread::get_id() != owner) ++foreign;
      return trueAt > 0 && calls >= trueAt;
    };
  }
};

struct Fixture {
  std::string tag;
  cryo::PlateSimInput input;
  std::optional<cryo::SatTable> table;
};

// A true answer at poll j: simulatePlate throws SolveCancelled and polls no more.
void checkStopsAt(const Fixture& f, std::int64_t j) {
  CountingCancel stopAt;
  stopAt.trueAt = j;
  bool thrown = false;
  bool returned = false;
  try {
    (void)cp::simulatePlate(f.input, f.table, nullptr, {}, std::nullopt, std::nullopt,
                            stopAt.predicate());
    returned = true;
  } catch (const cc::SolveCancelled&) {
    thrown = true;
  }
  check(thrown && !returned && stopAt.calls == j,
        f.tag + ": (c) a true answer at poll " + std::to_string(j) +
            " throws SolveCancelled, returns no result and polls no more",
        "thrown=" + std::to_string(thrown) + " polls=" + std::to_string(stopAt.calls));
}

void runFixture(const Fixture& f, bool everyPoll, std::int64_t expectedPolls = 0) {
  const cryo::PlateSimResult plain = cp::simulatePlate(f.input, f.table);
  CountingCancel never;
  const cryo::PlateSimResult polled = cp::simulatePlate(f.input, f.table, nullptr, {}, std::nullopt,
                                                        std::nullopt, never.predicate());
  check(plain.ok, f.tag + ": the run is ok", plain.error.value_or(""));
  const std::string a = cryostudio::canonicalPlateResultJson(plain).dump();
  const std::string b = cryostudio::canonicalPlateResultJson(polled).dump();
  check(a == b, f.tag + ": (e) a never-true predicate leaves the canonical result dump byte-identical");
  check(never.calls > 0 && never.foreign == 0,
        f.tag + ": the predicate is polled during the preparation, on the calling thread",
        "polls=" + std::to_string(never.calls) + " foreign=" + std::to_string(never.foreign));
  std::printf("[p9] %s: %lld polls, dump %zu bytes\n", f.tag.c_str(),
              static_cast<long long>(never.calls), a.size());
  if (expectedPolls > 0)
    check(never.calls == expectedPolls, f.tag + ": the preparation polls the predicate as expected",
          "polls=" + std::to_string(never.calls) + " expected=" + std::to_string(expectedPolls));
  if (never.calls <= 0) return;
  if (everyPoll) {
    for (std::int64_t j = 1; j <= never.calls; ++j) checkStopsAt(f, j);
  } else {
    checkStopsAt(f, never.calls);
  }
}

}  // namespace

int main() {
  try {
    // E0 sample at 2 mm (30 x 30 x 4, no outside void): voxelize polls once in the bucket pass
    // (80 triangles) and once in the column pass (900 columns), preparePlate polls after
    // voxelize, before the classification and after the boundary faces, and classifyVoids once
    // per k-layer (4) with an empty flood fill: 1 + 1 + 3 + 4 = 9.
    runFixture({"e0", e0Input(), std::nullopt}, /*everyPoll=*/true, /*expectedPolls=*/9);
    runFixture({"bath", bathInput(), std::nullopt}, false);
    runFixture({"flooded", floodedInput(), syntheticTable()}, false);
    runFixture({"channels", e1Input(), syntheticTable()}, false);

    const cryo::PlateSimResult fwd = cp::simulatePlate(e0Input(), std::nullopt);
    cryo::PlateSimInput affine = e0Input();
    affine.solveFor = cryo::SolveForSpec{"die", junctionOf(fwd, "die") - 3};
    runFixture({"solve-for affine", affine, std::nullopt}, false);
    cryo::PlateSimInput bisection = e1Input();
    bisection.voxelSize = 0.002;
    bisection.load = e0Input().load;
    bisection.solveFor = cryo::SolveForSpec{"die", junctionOf(fwd, "die") - 3};
    runFixture({"solve-for bisection", bisection, std::nullopt}, false);
  } catch (const cc::SolveCancelled&) {
    check(false, "an unexpected SolveCancelled escaped");
  } catch (const std::exception& e) {
    check(false, "the test threw", e.what());
  }
  if (gFailures == 0) std::printf("prep_cancel: all checks passed\n");
  return gFailures == 0 ? 0 : 1;
}
