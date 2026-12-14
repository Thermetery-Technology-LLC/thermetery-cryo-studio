#include "cryo/plate/adaptive_channels.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/transient.hpp"
#include "open_bath_fixture.hpp"
#include "open_bath_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <iomanip>
#include <iostream>
#include <limits>

using namespace cryo;
using namespace cryo::plate;

namespace {
int failures = 0;

void check(bool ok, const char* description) {
  if (!ok) {
    ++failures;
    std::cerr << "FAIL " << description << '\n';
  }
}

void expectRefusal(const AdaptivePlatePreparation& prep, const char* label) {
  const auto g = openBathGeometry(prep);
  std::cout << "control=" << label << " refusal=" << g.error << '\n';
  check(!g.ok() && !g.error.empty() && std::isnan(g.volumeAt(.001)), label);
}

// Same rectangular pot, clipped collar and budgets as adaptive_pool_test.
// Verify this entry point without invoking a heat or pressure solve.
void controls() {
  PlateSimInput in;
  in.mesh = generateBathPotMesh(.06, .06, .016, .006, .006);
  in.material = {"Copper", 390, 8960, 385};
  in.Tcoolant = 250;
  in.hCoolant = 1000;
  in.wettedMode = WettedMode::Bath;
  in.load.sources = {HeatSourceRect{.02, .02, .02, .02, 30, "die"}};
  BathSpec bath;
  bath.family = BathFamily::NaturalConvection;
  bath.fluid = "IPA";
  bath.bathTemp = 194.7;
  bath.poured.volumeM3 = 15e-6;
  bath.seal = PortBox{{.006, .006, .0145}, {.054, .054, .042}};
  in.bath = bath;
  in.discretization.emplace();
  in.discretization->mode = DiscretizationMode::Adaptive;
  in.discretization->adaptive = AdaptiveDiscretizationPolicy{.002, .004, 50000, 4, .2};
  for (const auto family : {BathFamily::NaturalConvection, BathFamily::NucleatePool}) {
    auto coarse = in;
    coarse.bath->family = family;
    if (family == BathFamily::NucleatePool) {
      coarse.bath->fluid = "TESTFLUID";
      coarse.bath->pressure = 3e5;
    }
    coarse.discretization->adaptive->minCellSize = .004;
    const auto p = prepareAdaptivePlate(coarse, *coarse.discretization->adaptive);
    check(!p.ok() && p.refusal && !p.refusal->warnings.empty() &&
          p.refusal->warnings.front().code == "E16_GEOMETRY_UNRESOLVED", "coarse rim leak");
    expectRefusal(p, family == BathFamily::NucleatePool ? "nucleate-rim" : "natural-rim");
    const auto open = prepareAdaptivePlate(coarse, *coarse.discretization->adaptive, {}, {}, PatchProjection::OpenBath);
    check(!open.ok() && open.refusal && !open.refusal->warnings.empty() &&
          open.refusal->warnings.front().code == "E16_GEOMETRY_UNRESOLVED", "open projection coarse rim");
    expectRefusal(open, "open-projection-rim");
  }
  // Unlike the coarse rim case (which can stop on a CAD corner), this
  // resolved mesh leaves a literal opening between the collar and wall.
  auto leaky = in;
  leaky.bath->seal = PortBox{{.010, .010, .0145}, {.050, .050, .042}};
  const auto leak = prepareAdaptivePlate(leaky, *leaky.discretization->adaptive, {}, {}, PatchProjection::OpenBath);
  check(!leak.ok() && leak.partition && leak.refusal && !leak.refusal->warnings.empty() &&
        leak.refusal->warnings.front().code == "E16_GEOMETRY_UNRESOLVED", "undercovered mouth");
  expectRefusal(leak, "undercovered-mouth");
  auto limited = in;
  limited.discretization->adaptive->maxCells = 10;
  const auto over = prepareAdaptivePlate(limited, *limited.discretization->adaptive);
  check(!over.ok() && over.refusal && !over.refusal->warnings.empty() &&
        over.refusal->warnings.front().code == "E16_RESOURCE_LIMIT", "cell budget");
  expectRefusal(over, "resource-limit");

  auto p = prepareAdaptivePlate(in, *in.discretization->adaptive);
  const auto g = openBathGeometry(p);
  check(p.ok() && g.ok(), "rectangular control must prepare");
  if (!p.ok() || !g.ok()) {
    std::cerr << g.error << '\n';
    return;
  }
  constexpr double depth = 15e-6 / (.048 * .048);
  std::cout << "control=rectangle capacityM3=" << g.capacityM3
            << " depthM=" << g.depthAt(15e-6) << " areaM2=" << g.areaAt(depth) << '\n';
  check(g.regions == 1 && std::abs(g.capacityM3 - .048 * .048 * .010) < 3e-11 &&
        std::abs(g.floorZ - .006) < 1e-8 && std::abs(g.rimZ - .016) < 1e-8 &&
        std::abs(g.depthAt(15e-6) - depth) < 1e-8 &&
        std::abs(g.areaAt(depth) - (.048 * .048 + 4 * .048 * depth)) < 4e-9,
        "rectangular capacity, floor, rim, inverse and partial vertical faces");
  check(g.volumeAt(0) == 0 && g.depthAt(0) == 0 && g.areaAt(0) == 0 &&
        std::abs(g.depthAt(g.capacityM3) - (g.rimZ - g.floorZ)) < 1e-10,
        "empty and exact-capacity endpoints");
  constexpr double film = 1e-10;
  check(std::abs(g.areaAt(film) - .048 * .048) < 4e-9 &&
        g.areaAt(film) == g.areaAt(film, true) &&
        std::abs(g.depthAt(g.volumeAt(film)) - film) < 1e-18,
        "positive sub-ulp depth wets the floor");
  for (double v : {-1., 1., std::numeric_limits<double>::infinity(),
                   std::numeric_limits<double>::quiet_NaN()}) {
    check(std::isnan(g.volumeAt(v)) && std::isnan(g.areaAt(v)) && std::isnan(g.depthAt(v)),
          "invalid geometry queries");
  }

  const auto wet = std::find(p.coolantFace.begin(), p.coolantFace.end(), 1);
  check(wet != p.coolantFace.end(), "rectangular coolant patches");
  if (wet == p.coolantFace.end()) return;
  const size_t f = static_cast<size_t>(wet - p.coolantFace.begin());
  const auto original = p.faceVoid[f];
  p.faceVoid[f] = -1;
  expectRefusal(p, "missing-void-mapping");
  p.faceVoid[f] = static_cast<int64_t>(p.partition->cells.size());
  expectRefusal(p, "out-of-range-mapping");
  p.faceVoid[f] = original;
  p.coolantFace[f] = 0;
  expectRefusal(p, "missing-coolant");
  p.coolantFace[f] = 1;
  check(p.sourcePatchAreas.size() == 1, "rectangular source mapping");
  if (p.sourcePatchAreas.empty()) return;
  p.sourcePatchAreas.front().emplace_back(f, p.diffusion.mesh->faces[f].area);
  expectRefusal(p, "source-overlap");
  p.sourcePatchAreas.front().pop_back();
  const size_t cell = static_cast<size_t>(original);
  p.exteriorVoid.at(cell) = 1;
  expectRefusal(p, "stale-void-mask");
  p.exteriorVoid.at(cell) = 0;

  // Insert a complete solid layer across the liquid. The exterior mask
  // stays correct, isolating disconnection from a stale classification.
  for (size_t i = 0; i < p.solid.size(); ++i) {
    if (p.solid[i] || p.exteriorVoid[i]) continue;
    const auto& b = p.partition->cells[i].bounds;
    if (b.min[2] <= .011 && .011 < b.max[2]) p.solid[i] = 1;
  }
  const auto split = classifyAdaptiveVoids(p, {in.bath->seal});
  check(split.ok() && split.components.size() == 2 && split.outside == p.exteriorVoid,
        "two sealed void groups in negative control");
  expectRefusal(p, "disconnected");
}

void legacyRefusals() {
  TransientInput request;
  request.plate = revb::input(.001);
  request.plate.voxelSize = .001;
  request.profiles.push_back({"marker", PowerProfile{{{0, 0}, {1, 0}}}});
  TransientSpec spec;
  spec.durationS = 1;
  spec.step.dtMaxS = .25;
  spec.pool.posture = PoolPosture::Dynamic;
  check(buildTransientSchedule(request, spec).ok, "valid schedule for capability refusals");
  for (bool adaptive : {true, false}) {
    if (!adaptive) request.plate.discretization.reset();
    const auto r = runTransient(request, spec);
    const auto code = adaptive ? "TRANSIENT_UNSUPPORTED_MODE" : "TRANSIENT_BAD_SPEC";
    check(!r.ok && r.timeS.empty() && std::any_of(r.warnings.begin(), r.warnings.end(),
          [&](const auto& w) { return w.code == code; }), "existing dynamic bath capability refusal");
    std::cout << "legacyDynamicBath=" << (adaptive ? "Adaptive" : "Uniform")
              << " refusal=" << r.error.value_or("missing reason") << '\n';
  }
}

bool assess(double minCell) {
  const auto fixture = revb::prepare(minCell);
  const auto& p = fixture.prep;
  const auto& g = fixture.profile;
  const auto& policy = p.input.discretization.value().adaptive.value();
  std::cout << "policy minCellM=" << policy.minCellSize << " maxCellM=" << policy.maxCellSize
            << " maxCells=" << policy.maxCells << " passes=" << policy.maxRefinementPasses
            << " toleranceK=" << policy.temperatureTolerance << '\n';
  check(policy.minCellSize == minCell && policy.maxCellSize == .004 && policy.maxCells == 600000 &&
        policy.maxRefinementPasses == 4 && policy.temperatureTolerance == .2, "Rev B trial policy");
  for (const auto& d : p.preparationDiagnostics) std::cout << d.code << ' ' << d.message << '\n';
  if (p.refusal) std::cout << "preparation=" << p.refusal->error.value_or("refused") << '\n';
  if (!p.ok() || !g.ok()) {
    std::cout << "status=refused reason=" << g.error << '\n';
    return false;
  }

  std::cout << "fingerprint=" << p.geometryField->meshFingerprint
            << " cells=" << p.partition->cells.size() << " solidCells=" << p.diffusion.mesh->cells.size()
            << " voidCells=" << g.voidCells << " regions=" << g.regions
            << " sourcePatches=" << (p.sourcePatchAreas.empty() ? 0 : p.sourcePatchAreas.front().size())
            << " coolantPatches=" << std::count(p.coolantFace.begin(), p.coolantFace.end(), 1)
            << " floorZ=" << g.floorZ << " rimZ=" << g.rimZ << " capacityM3=" << g.capacityM3
            << " capacityErrorPct=" << 100 * (g.capacityM3 / 238.2953e-6 - 1) << '\n';
  const bool passes = revb::qualifies(fixture, true);
  std::cout << "status=" << (passes ? "qualified" : "rejected") << '\n';
  return passes;
}
}  // namespace

int main() try {
  std::cout << std::setprecision(16)
            << "E20-R728-Pot-B-mm.stl triangles=70140 scale=0.001 rotation=identity "
               "gravity=-z propertySource=NIST-Reference-R728\n";
  controls();
  legacyRefusals();
  // Exercise the scale guard even when no adaptive policy can be prepared.
  auto unscaled = revb::input(.001).mesh;
  for (float& x : unscaled.positions) x *= 1000.f;
  const bool rejected = !revb::validMesh(unscaled);
  std::cout << "control=millimetres-as-SI rejected=" << rejected << '\n';
  check(rejected, "reject mm coordinates as SI");
  int accepted = 0;
  for (const double minCell : {.001, .0005}) {
    try {
      if (assess(minCell)) ++accepted;
    } catch (const std::exception& e) {
      std::cerr << "minCellM=" << minCell << " error=" << e.what() << '\n';
      ++failures;
    }
  }
  check(accepted > 0, "no Rev B policy satisfied all geometry gates");
  std::cout << "qualifiedPolicies=" << accepted << " failures=" << failures << '\n';
  return failures ? 1 : 0;
} catch (const std::exception& e) {
  std::cerr << "FAIL open_bath_geometry " << e.what() << '\n';
  return 1;
}
