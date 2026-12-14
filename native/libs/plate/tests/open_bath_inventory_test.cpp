#include "open_bath_fixture.hpp"
#include "open_bath_inventory.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>

using namespace cryo;
using namespace cryo::plate;
namespace {
// Reference and Geometry sheets of E20-R728-verification.xlsx. SI values.
// Keep the expected rate and events independent of the implementation constants.
constexpr double rho = 806.087887, hfg = 199179.1094858618, rate = .0005020606842661792;
constexpr double stepV20 = 41.22271926685773e-6, stlV20 = 41.21760497718861e-6;
constexpr double stepCross = 132.99361496, stlCross = 133.00182625, dry = 199.179109486;
constexpr double massTol = 1e-10, energyTol = 1e-5, timeTol = 1e-6;
using Status = OpenBathStatus;

void require(bool ok, const std::string& message) {
  if (!ok) throw std::runtime_error(message);
}
bool near(double observed, double expected, double tol) {
  return std::abs(observed - expected) <= tol;
}
const char* label(Status status) {
  switch (status) {
    case Status::Active: return "active";
    case Status::Depleted: return "depleted";
    case Status::Complete: return "complete";
    case Status::Refused: return "refused";
  }
  throw std::runtime_error("unknown inventory status");
}
void report(const std::string& name, const std::string& csv) {
  const char* root = std::getenv("CRYO_E20_OUTPUT");
  if (!root || !*root) {
    std::cout << name << '\n' << csv;
    return;
  }
  std::filesystem::create_directories(root);
  std::ofstream file(std::filesystem::path(root) / name, std::ios::binary);
  file << csv;
  file.close();
  require(file.good(), "cannot write " + name);
}
std::string trajectory(const OpenBathTrace<OpenBathInventoryRow>& run) {
  std::ostringstream out;
  out << std::setprecision(17)
      << "timeS,dtS,pressurePa,tsatK,netFluidW,liquidKg,ventedKg,volumeM3,depthM,submergedAreaM2,"
         "heatInJ,latentJ,massResidualKg,energyResidualJ,status\n";
  for (const auto& r : run.rows)
    out << r.timeS << ',' << r.dtS << ',' << r.pressurePa << ',' << r.tsatK << ',' << r.netFluidW
        << ',' << r.liquidKg << ',' << r.ventedKg << ',' << r.volumeM3 << ',' << r.depthM
        << ',' << r.submergedAreaM2 << ',' << r.heatInJ << ',' << r.latentJ << ',' << r.massResidualKg
        << ',' << r.energyResidualJ << ',' << label(r.status) << '\n';
  return out.str();
}

// Every accepted endpoint gets a clock-based check as well as a conservation check.
template<class Row>
void audit(const OpenBathTrace<Row>& run, int dt, double crossing, const std::string& name) {
  require(run.error.empty() && run.status() == Status::Depleted, name + " refused: " + run.error);
  require(run.rows.size() == static_cast<size_t>(std::ceil(dry / dt)) + 1, name + " endpoint count");
  require(run.crossing20mmS && near(*run.crossing20mmS, crossing, timeTol), name + " tip event");
  double maxMass = 0, maxEnergy = 0, prev = 0;
  for (size_t i = 0; i < run.rows.size(); ++i) {
    const auto& r = run.rows[i];
    const bool final = i + 1 == run.rows.size();
    const double t = std::min(static_cast<double>(i) * dt, dry);
    const double loss = std::min(.100, rate * t);
    require(near(r.timeS, t, timeTol) && near(r.dtS, t - prev, timeTol) &&
            near(r.dtS, r.timeS - prev, timeTol) && r.netFluidW == (i ? 100 : 0) &&
            r.pressurePa == 101325 && r.tsatK == 77.355 &&
            r.status == (final ? Status::Depleted : Status::Active), name + " clock/state");
    prev = r.timeS;
    const double massError = .100 - r.liquidKg - r.ventedKg;
    const double energyError = r.heatInJ - hfg * r.ventedKg;
    require(near(r.liquidKg, .100 - loss, massTol) && near(r.ventedKg, loss, massTol) &&
            near(r.volumeM3 * rho, r.liquidKg, massTol) && near(massError, 0, massTol) &&
            near(r.massResidualKg, 0, massTol), name + " mass balance");
    require(near(r.heatInJ, 100 * t, energyTol) && near(r.latentJ, 100 * t, energyTol) &&
            near(energyError, 0, energyTol) && near(r.energyResidualJ, 0, energyTol),
            name + " energy balance");
    maxMass = std::max(maxMass, std::abs(massError));
    maxEnergy = std::max(maxEnergy, std::abs(energyError));
  }
  const auto& first = run.rows.front();
  require(first.dtS == 0 && first.heatInJ == 0 && first.latentJ == 0 && first.ventedKg == 0,
          name + " seed");
  if (dt == 1)
    require(near(run.rows[60].liquidKg, .069876358944, massTol) &&
            near(run.rows[1].ventedKg, .000502060684266, massTol), name + " 60 s and rate");
  const auto& end = run.rows.back();
  require(end.dtS > 0 && end.dtS < dt && end.liquidKg == 0 && end.volumeM3 == 0 &&
          near(end.heatInJ, 19917.9109486, energyTol), name + " shortened final step");
  std::cout << name << " dt_s=" << dt << " rows=" << run.rows.size()
            << " crossing_s=" << *run.crossing20mmS << " depleted_s=" << end.timeS
            << " last_dt_s=" << end.dtS << " heat_J=" << end.heatInJ
            << " max_mass_residual_kg=" << maxMass << " max_energy_residual_J=" << maxEnergy << '\n';
}

void depletionClocks(const BathSpec& bath) {
  const double dryS = .100 * hfg / 100;
  const double before = std::nextafter(dryS, 0.);
  for (int parts : {3, 9}) {
    const double step = dryS / parts;
    require(parts * step == before, "expected an adjacent binary64 clock");
    for (double horizon : {dryS, 210.}) {
      const auto run = openBathBalance(bath, {100, step, horizon}, stepV20);
      require(run.status() == Status::Depleted && run.rows.size() == static_cast<size_t>(parts + 1),
              "adjacent clock must end on the intended step");
      const auto& end = run.rows.back();
      require(end.timeS == dryS && end.dtS > 0 && end.liquidKg == 0 &&
              near(end.ventedKg, .100, massTol) && near(end.heatInJ, 100 * dryS, energyTol) &&
              near(end.massResidualKg, 0, massTol) && near(end.energyResidualJ, 0, energyTol),
              "adjacent clock lost mass or heat");
    }
    const auto early = openBathBalance(bath, {100, step, before}, stepV20);
    require(early.status() == Status::Complete && early.rows.size() == static_cast<size_t>(parts + 1),
            "do not deplete beyond the requested horizon");
    const auto& end = early.rows.back();
    require(end.timeS == before && end.liquidKg > 0 && end.liquidKg < massTol &&
            near(end.heatInJ, 100 * before, energyTol) && near(end.massResidualKg, 0, massTol) &&
            near(end.energyResidualJ, 0, energyTol), "liquid just before depletion");
    std::cout << "adjacent clock parts=" << parts << " depleted_s=" << dryS
              << " early_s=" << end.timeS << " early_liquid_kg=" << end.liquidKg << '\n';
  }
}

// Run the same schedule and refusal checks even when the mesh does not qualify.
template<class Advance>
void controls(const BathSpec& bath, const Advance& advance) {
  const OpenBathHeating normal{100, 7, 210};
  const auto held = advance(bath, {0, 7, 210});
  require(held.status() == Status::Complete && !held.crossing20mmS && held.rows.size() == 31,
          "zero input must span the horizon without a crossing");
  for (const auto& row : held.rows) {
    require(row.liquidKg == .100 && row.ventedKg == 0 && row.heatInJ == 0 && row.latentJ == 0 &&
            row.volumeM3 == held.rows.front().volumeM3, "zero input must hold inventory");
    if constexpr (requires { row.depthM; })
      require(row.depthM == held.rows.front().depthM && row.submergedAreaM2 == held.rows.front().submergedAreaM2,
              "zero input must hold level and area");
  }

  auto charge = bath;
  charge.poured.massKg = 0;
  const auto empty = advance(charge, normal);
  require(empty.status() == Status::Depleted && empty.rows.size() == 1 && !empty.crossing20mmS &&
          empty.rows.front().timeS == 0 && empty.rows.front().volumeM3 == 0, "empty starts terminal");
  if constexpr (requires { empty.rows.front().depthM; })
    require(empty.rows.front().depthM == 0 && empty.rows.front().submergedAreaM2 == 0,
            "empty starts dry");
  const auto shortRun = advance(bath, {100, 7, 10});
  require(shortRun.status() == Status::Complete && !shortRun.crossing20mmS &&
          shortRun.rows.size() == 3 && shortRun.rows.back().dtS == 3 &&
          shortRun.rows.back().heatInJ == 1000, "shortened horizon before event");
  const auto single = advance(bath, {100, 210, 210});
  require(single.status() == Status::Depleted && single.rows.size() == 2 && single.crossing20mmS &&
          *single.crossing20mmS < single.rows.back().timeS, "crossing and depletion in one step");

  const auto refuse = [&](const BathSpec& spec, const OpenBathHeating& load, const char* reason) {
    const auto bad = advance(spec, load);
    require(bad.status() == Status::Refused && !bad.error.empty() && bad.rows.empty() && !bad.crossing20mmS,
            std::string("expected refusal: ") + reason);
    std::cout << "refused " << reason << " - " << bad.error << '\n';
  };
  constexpr double nan = std::numeric_limits<double>::quiet_NaN();
  constexpr double inf = std::numeric_limits<double>::infinity();
  charge.poured.massKg = -1;
  refuse(charge, normal, "negative mass");
  charge.poured.massKg = nan;
  refuse(charge, normal, "nonfinite mass");
  charge.poured.massKg.reset();
  refuse(charge, normal, "missing charge");
  charge.poured.volumeM3 = .1 / rho;
  refuse(charge, normal, "volume instead of mass");
  charge.poured.massKg = .100;
  refuse(charge, normal, "ambiguous charge");
  charge = bath;
  charge.fluid = "IPA";
  refuse(charge, normal, "unsupported fluid");
  charge = bath;
  charge.family = BathFamily::NaturalConvection;
  refuse(charge, normal, "unsupported family");
  charge = bath;
  charge.loop = BathLoop::Closed;
  refuse(charge, normal, "closed loop");
  charge = bath;
  charge.bathTemp = 78;
  refuse(charge, normal, "specified bulk temperature");
  charge = bath;
  charge.pressure = 1e5;
  refuse(charge, normal, "wrong pressure");
  charge.pressure = inf;
  refuse(charge, normal, "nonfinite pressure");
  refuse(bath, {-1, 1, 210}, "negative heat");
  refuse(bath, {inf, 1, 210}, "nonfinite heat");
  refuse(bath, {100, 0, 210}, "zero step");
  refuse(bath, {100, -1, 210}, "negative step");
  refuse(bath, {100, nan, 210}, "nonfinite step");
  refuse(bath, {100, 1, -1}, "negative duration");
  refuse(bath, {100, 1, inf}, "nonfinite duration");
  refuse(bath, {100, 1, 210, 0, hfg}, "zero density");
  refuse(bath, {100, 1, 210, -1, hfg}, "negative density");
  refuse(bath, {100, 1, 210, nan, hfg}, "nonfinite density");
  refuse(bath, {100, 1, 210, rho, 0}, "zero latent heat");
  refuse(bath, {100, 1, 210, rho, -1}, "negative latent heat");
  refuse(bath, {100, 1, 210, rho, inf}, "nonfinite latent heat");
  refuse(bath, {100, .001, 210}, "step budget");
}

void geometryControls(const OpenBathGeometry& g, const BathSpec& bath) {
  const OpenBathHeating normal{100, 7, 210};
  auto charge = bath;
  charge.poured.massKg = g.capacityM3 * rho;
  const auto full = openBathInventory(charge, {0, 1, 0}, g);
  require(full.status() == Status::Complete && full.rows.front().volumeM3 == g.capacityM3 &&
          near(full.rows.front().depthM, g.rimZ - g.floorZ, 1e-6), "exact capacity");
  charge.poured.massKg = std::nextafter(g.capacityM3 * rho, std::numeric_limits<double>::infinity());
  const auto excess = openBathInventory(charge, normal, g);
  require(excess.status() == Status::Refused && !excess.error.empty() && excess.rows.empty() &&
          !excess.crossing20mmS, "excess charge");
  auto invalid = OpenBathGeometry{};
  invalid.error = "Disconnected cavity";
  const auto rejected = openBathInventory(bath, normal, invalid);
  require(rejected.status() == Status::Refused && !rejected.error.empty() && rejected.rows.empty(),
          "refused geometry cannot produce a partial trajectory");
}


void integrated(const OpenBathGeometry& g, const BathSpec& bath) {
  const double marker = g.volumeAt(.020);
  require(near(marker / stepV20, 1, .01), "native 20 mm volume outside STEP tolerance");
  const double crossing = (.100 - rho * marker) / rate;
  std::ostringstream events;
  events << std::setprecision(17)
         << "dtS,volumeAt20mmM3,crossing20mmS,deltaStepS,deltaStlS,depletedS\n";
  for (int dt : {1, 7}) {
    const OpenBathHeating heat{100, static_cast<double>(dt), 210};
    const auto run = openBathInventory(bath, heat, g);
    audit(run, dt, crossing, "native");
    const auto replay = openBathInventory(bath, heat, g);
    const auto csv = trajectory(run);
    require(run.rows == replay.rows && run.crossing20mmS == replay.crossing20mmS &&
            csv == trajectory(replay), "non-deterministic inventory");
    const double tip = *run.crossing20mmS;
    bool crossed = false;
    for (size_t i = 0; i < run.rows.size(); ++i) {
      const auto& r = run.rows[i];
      if (r.status == Status::Depleted) {
        require(r.depthM == 0 && r.submergedAreaM2 == 0, "terminal wet area");
      } else {
        require(r.depthM > 0 && r.submergedAreaM2 > 0 &&
                near(g.volumeAt(r.depthM) * rho, r.liquidKg, massTol) &&
                r.submergedAreaM2 == g.areaAt(r.depthM), "native volume inversion or wet area");
      }
      if (i == 0) continue;
      const auto& prev = run.rows[i - 1];
      require(r.depthM < prev.depthM && r.submergedAreaM2 <= prev.submergedAreaM2,
              "level or wet area did not fall monotonically");
      if (prev.depthM > .020 && r.depthM <= .020) {
        require(prev.timeS <= tip && tip <= r.timeS, "tip crossing outside the traversed step");
        crossed = true;
      }
    }
    require(crossed, "trajectory did not traverse the tip plane");
    std::cout << "native V20_m3=" << marker << " delta_STEP_s=" << tip - stepCross
              << " delta_STL_s=" << tip - stlCross << '\n';
    events << dt << ',' << marker << ',' << tip << ',' << tip - stepCross << ','
           << tip - stlCross << ',' << run.rows.back().timeS << '\n';
    report("open-bath-inventory-" + std::to_string(dt) + "s.csv", csv);
  }
  report("open-bath-events.csv", events.str());
  controls(bath, [&](const BathSpec& b, const OpenBathHeating& q) { return openBathInventory(b, q, g); });
  geometryControls(g, bath);
}
}  // namespace

int main() try {
  std::cout << std::setprecision(17)
            << "R-728 E20-R728-verification.xlsx Reference 5-8 (NIST) rho_kg_m3=" << rho
            << " hfg_J_kg=" << hfg << " pressure_Pa=101325 tsat_K=77.355\n";
  BathSpec bath;
  bath.family = BathFamily::NucleatePool;
  bath.fluid = "Nitrogen";
  bath.loop = BathLoop::Open;
  bath.pressure = 101325;
  bath.poured.massKg = .100;
  for (int dt : {1, 7}) {
    const OpenBathHeating heat{100, static_cast<double>(dt), 210};
    audit(openBathBalance(bath, heat, stepV20), dt, stepCross, "STEP");
    audit(openBathBalance(bath, heat, stlV20), dt, stlCross, "STL");
  }
  depletionClocks(bath);
  controls(bath, [](const BathSpec& b, const OpenBathHeating& q) { return openBathBalance(b, q, stepV20); });
  std::cout << "PASS arithmetic and refusal controls\n";
  for (double minCell : {.001, .0005}) {
    const auto f = revb::prepare(minCell);
    std::cout << "Rev B minimum_m=" << minCell << " capacity_m3=" << f.profile.capacityM3 << '\n';
    if (!revb::qualifies(f)) {
      std::cout << "Geometry did not qualify " << f.profile.error << '\n';
      continue;
    }
    require(f.prep.input.bath.has_value(), "missing Rev B bath");
    integrated(f.profile, *f.prep.input.bath);
    std::cout << "PASS open_bath_inventory\n";
    return 0;
  }
  throw std::runtime_error("no qualified Rev B cavity");
} catch (const std::exception& ex) {
  std::cerr << "FAIL open_bath_inventory: " << ex.what() << '\n';
  return 1;
}
