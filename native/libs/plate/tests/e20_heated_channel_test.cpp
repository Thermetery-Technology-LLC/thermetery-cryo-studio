// E20 HVAC, test only. Uniform horizontal circular tube. No public entry point.
// Synthetic R134a label at imposed 560 kPa. No fluid database or hardware claim.
// g++ -std=c++20 -O2 -ffp-contract=off -Ilibs/plate/include -Ilibs/core/include libs/plate/tests/e20_heated_channel_test.cpp -o heated.exe
#include "cryo/plate/channels/hField.hpp"  // existing upper domain boundary only
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <variant>
#include <vector>

namespace {
// Enthalpy datum is arbitrary. h_fg = 182.9 kJ/kg is the synthetic pin
// consistent with the requested rounded quality. No physical dryout prediction.
constexpr double pPa = 560000, hf = 0, hg = 182900, hfg = hg - hf;
constexpr double upperX = cryo::plate::X_DRYOUT;
static_assert(upperX == 0.95 && hfg > 0);

struct Tube {
  double lengthM, idM, pressurePa, xIn, massFluxKgM2s, wallFluxWm2;
};
constexpr Tube fromLab(double mm, double idMm, double kPa, double x,
                       double massFlux, double kWm2) {
  return {mm / 1000, idMm / 1000, kPa * 1000, x, massFlux, kWm2 * 1000};
}
constexpr auto nominal = fromLab(500, 5, 560, .300, 300, 8.26);
static_assert(nominal.lengthM == .5 && nominal.idM == .005 && nominal.pressurePa == pPa &&
              nominal.wallFluxWm2 == 8260 && nominal.massFluxKgM2s == 300 && nominal.xIn == .3);

struct Edge {
  double zM, pressurePa, suppliedW, hJkg, quality;
  bool operator==(const Edge&) const = default;
};
struct Ledger {
  double flowM2, heatedM2, kgS;
  std::vector<Edge> edge;
  bool operator==(const Ledger&) const = default;
};
enum class Refusal { input, pressure, quality, heat, arithmetic };
using Result = std::variant<Ledger, Refusal>;

// All wall energy goes into a steady saturated stream at constant imposed p.
// Neglect potential and kinetic energy changes. A refusal carries no partial ledger.
Result march(Tube t, int count) {
  if (!(count > 0 && std::isfinite(t.lengthM) && t.lengthM > 0 && std::isfinite(t.idM) &&
        t.idM > 0 && std::isfinite(t.massFluxKgM2s) && t.massFluxKgM2s > 0))
    return Refusal::input;
  if (t.pressurePa != pPa) return Refusal::pressure;
  if (!(t.xIn >= 0 && t.xIn < upperX)) return Refusal::quality;
  if (!(std::isfinite(t.wallFluxWm2) && t.wallFluxWm2 >= 0)) return Refusal::heat;

  const double perimeter = std::numbers::pi * t.idM;
  const double area = perimeter * t.idM / 4;
  const double mdot = area * t.massFluxKgM2s;
  const double heated = perimeter * t.lengthM;
  const double dz = t.lengthM / count;
  const double q = t.wallFluxWm2 * (perimeter * dz);
  if (!(area > 0 && std::isfinite(mdot) && mdot > 0 && std::isfinite(heated) &&
        heated > 0 && dz > 0 && std::isfinite(q) && (t.wallFluxWm2 == 0 || q > 0)))
    return Refusal::arithmetic;

  double h = hf + t.xIn * hfg;
  // Reject an exact endpoint at the excluded bound independent of segment rounding.
  const double endH = h + (4 * t.wallFluxWm2 * t.lengthM) / (t.massFluxKgM2s * t.idM);
  if (!std::isfinite(endH)) return Refusal::arithmetic;
  if (endH >= hf + upperX * hfg) return Refusal::quality;
  Ledger out{area, heated, mdot, {{0, t.pressurePa, 0, h, t.xIn}}};
  double total = 0;
  for (int j = 0; j < count; ++j) {
    const double next = h + q / mdot;
    if (!std::isfinite(next) || (q > 0 && !(next > h))) return Refusal::arithmetic;
    const double x = (next - hf) / hfg;
    if (!(x >= 0 && x < upperX)) return Refusal::quality;
    total += q;
    if (!std::isfinite(total)) return Refusal::arithmetic;
    out.edge.push_back({(j+1)*dz, t.pressurePa, total, next, x});
    h = next;
  }
  return out;
}

void check(bool ok, const char* what) {
  if (!ok) throw std::runtime_error(what);
}
void close(double got, long double expected, long double tol, const char* what) {
  check(std::abs(got - expected) <= tol, what);
}

// Independent closed form in the original dimensions. A_flow = 25*pi/4 mm2,
// A_heated = 2500*pi mm2. Pi cancels from the enthalpy rise (33040/3 J/kg).
constexpr long double pi = std::numbers::pi_v<long double>;
constexpr long double mRef = 3*pi/1600, qRef = 413*pi/20;
constexpr long double hStart = 54870, dh = 33040.L/3, dx = dh/182900;
void probe(int n, bool zero) {
  auto t = nominal;
  if (zero) t.wallFluxWm2 = 0;
  const auto run = march(t, n);
  check(std::holds_alternative<Ledger>(run) && run == march(t,n), "refusal or nondeterminism");
  const auto& r = std::get<Ledger>(run);
  check(r.edge.size() == static_cast<size_t>(n+1), "station count");
  close(r.flowM2, 6.25e-6L*pi, 1e-18L, "flow area");
  close(r.heatedM2, 2500e-6L*pi, 1e-16L, "heated area");
  close(r.kgS, mRef, 1e-16L, "mass flow");
  double maxEnergyW = 0, maxMassKgS = 0;
  for (int j=0; j<=n; ++j) {
    const auto& e = r.edge[j];
    const long double u = static_cast<long double>(j)/n;
    const long double f = zero ? 0 : u;
    check(e.pressurePa == 560000, "imposed pressure");
    close(e.zM, .5L*u, 1e-15L, "position");
    close(e.suppliedW, qRef*f, 1e-11L, "cumulative heat");
    close(e.hJkg, hStart + dh*f, 1e-8L, "enthalpy");
    close(e.quality, .3L + dx*f, 1e-13L, "quality");
    const double vapor = r.kgS*e.quality, liquid = r.kgS*(1-e.quality);
    maxMassKgS = std::max(maxMassKgS, std::abs(vapor+liquid-r.kgS));
    maxEnergyW = std::max(maxEnergyW, std::abs(e.suppliedW-r.kgS*(e.hJkg-r.edge[0].hJkg)));
    close(vapor-r.kgS*t.xIn, f*qRef/182900, 1e-15L, "evaporated mass");
    if (zero) check(e.hJkg == r.edge[0].hJkg && e.quality == t.xIn && e.suppliedW==0,
                    "zero heat changed state");
  }
  check(maxMassKgS <= 1e-17 && maxEnergyW <= 1e-10, "conservation");
  const auto& e = r.edge.back();
  std::cout << "n=" << n << " zero=" << zero << " kg/s=" << r.kgS << " W=" << e.suppliedW
            << " houtJ/kg=" << e.hJkg << " xout=" << e.quality
            << " evapKg/s=" << r.kgS*(e.quality-t.xIn)
            << " maxResidualW=" << maxEnergyW << " maxResidualKg/s=" << maxMassKgS << '\n';
}
void refused(Tube t, int n, Refusal code) {
  const auto r = march(t,n);
  check(std::holds_alternative<Refusal>(r) && std::get<Refusal>(r)==code,"missing/wrong refusal");
}
void bounds() {
  constexpr double nan=std::numeric_limits<double>::quiet_NaN();
  constexpr double inf=std::numeric_limits<double>::infinity();
  for (int n : {1,7,100}) {
    for (double q : {89163.75,90000.,120000.}) { // xout=0.95 exactly, above limit, beyond vapor
      auto t=nominal; t.wallFluxWm2=q; refused(t,n,Refusal::quality);
    }
    auto t=nominal; t.wallFluxWm2=89163.74;
    check(std::holds_alternative<Ledger>(march(t,n)),"interior state rejected");
  }
  for (double x : {-0.01,upperX,1.,nan}) {
    auto t=nominal; t.xIn=x; refused(t,7,Refusal::quality);
  }
  for (double p : {560.,559999.,560001.,nan}) {
    auto t=nominal; t.pressurePa=p; refused(t,7,Refusal::pressure);
  }
  for (double q : {-1.,nan,inf}) {
    auto t=nominal; t.wallFluxWm2=q; refused(t,7,Refusal::heat);
  }
  for (double v : {0.,-1.,nan,inf}) {
    auto t=nominal; t.idM=v; refused(t,7,Refusal::input);
    t=nominal; t.lengthM=v; refused(t,7,Refusal::input);
    t=nominal; t.massFluxKgM2s=v; refused(t,7,Refusal::input);
  }
  refused(nominal,0,Refusal::input);
  refused(nominal,-1,Refusal::input);
  auto huge=nominal; huge.idM=std::numeric_limits<double>::max();
  refused(huge,1,Refusal::arithmetic);
}
}  // namespace

int main() try {
  std::cout << std::setprecision(17) << "Synthetic R134a only, imposed 560000 Pa, hf=0 hg=182900 J/kg\n";
  for (int n : {1,2,7,32,100,257}) {
    probe(n,false);
    probe(n,true);
  }
  bounds();
  std::cout << "PASS imposed-pressure heated channel, profiles, replay, zero heat and refusals\n";
  return 0;
} catch(const std::exception& e) {
  std::cerr << "FAIL " << e.what() << '\n';
  return 1;
}
