// ============================================================================================
// dome_smoke_test — saturationDome + fluids() + FluidTables sanity.
//
//   * saturationDome('R290'): P strictly monotone increasing; Tbubble <= Tdew at every point;
//     endpoints sane (Tcrit/Pcrit positive, P ends below Pcrit, T within [Tmin, Tcrit]).
//   * fluids(): non-empty and includes the app's curated list (src/engine/props/index.ts FLUIDS).
//   * FluidTables('R290'): dense sat table (256 knots) + the 16×32 superheated-vapor subgrid is
//     fully finite and physically ordered (row 0 == hG on the dew line; h rises with T; the
//     T-axis origin is Tdew(P) for each pressure column).
// ============================================================================================
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "cryo/props.hpp"
#include "cryo/types.hpp"
#include "fluid_tables.hpp"
#include "test_util.hpp"

int main() {
  auto props = cryo::makeCoolPropBackend();

  // --- saturationDome('R290') ---
  cryo::SaturationDome dome = props->saturationDome("R290");
  cryotest::check(dome.P.size() >= 8, "dome has >=8 points (" + std::to_string(dome.P.size()) + ")");
  cryotest::check(dome.Tcrit > 0 && dome.Pcrit > 0, "dome Tcrit/Pcrit positive");

  bool monoP = true, order = true, endsSane = true;
  for (std::size_t i = 0; i < dome.P.size(); ++i) {
    if (i > 0 && !(dome.P[i] > dome.P[i - 1])) monoP = false;
    if (!(dome.Tbubble[i] <= dome.Tdew[i] + 1e-6)) order = false;
    if (!(dome.P[i] > 0 && dome.P[i] < dome.Pcrit)) endsSane = false;
    if (!(dome.Tdew[i] > 0 && dome.Tdew[i] < dome.Tcrit + 1e-6)) endsSane = false;
    if (!(dome.hVap[i] > dome.hLiq[i])) order = false;  // vapor enthalpy above liquid
  }
  cryotest::check(monoP, "dome P strictly monotone increasing");
  cryotest::check(order, "dome Tbubble <= Tdew and hVap > hLiq at every point");
  cryotest::check(endsSane, "dome points within (0, Pcrit) / (0, Tcrit)");
  // Top of the dome should approach (but stay below) the critical pressure.
  cryotest::check(dome.P.back() < dome.Pcrit && dome.P.back() > 0.5 * dome.Pcrit,
                  "dome top sweeps to near Pcrit");

  // Dome cache: a second call returns an equivalent (same-size) dome.
  cryo::SaturationDome dome2 = props->saturationDome("R290");
  cryotest::check(dome2.P.size() == dome.P.size(), "dome cache returns same-size dome");

  // --- fluids() includes the app's curated list ---
  std::vector<cryo::FluidInfo> fl = props->fluids();
  cryotest::check(!fl.empty(), "fluids() non-empty");
  const char* expected[] = {"R134a", "R32",  "R290",     "R404A",     "R407C",
                            "R410A", "R507A", "R600a",    "R717",      "R744",
                            "R1234yf", "R1234ze(E)", "R23", "R170",    "R1150"};
  for (const char* name : expected) {
    const bool found =
        std::any_of(fl.begin(), fl.end(), [&](const cryo::FluidInfo& fi) { return fi.name == name; });
    cryotest::check(found, std::string("fluids() includes ") + name);
  }

  // --- FluidTables('R290') smoke ---
  {
    const double P0 = 300000.0;
    std::vector<cryo::SimWarning> w;
    cryo::FluidTables ft = cryo::buildFluidTables(*props, "R290", 0.4 * P0, 1.6 * P0, w);
    cryotest::check(ft.ok, "FluidTables built ok");
    cryotest::check(ft.sat.P.size() == static_cast<std::size_t>(cryo::kFluidTablesSatN),
                    "FluidTables sat has 256 knots (got " + std::to_string(ft.sat.P.size()) + ")");
    cryotest::check(ft.vaporP.size() == static_cast<std::size_t>(cryo::kVaporSubgridNP),
                    "vapor subgrid has 16 pressures");
    cryotest::check(ft.vaporH.size() ==
                        static_cast<std::size_t>(cryo::kVaporSubgridNP) * cryo::kVaporSubgridNT,
                    "vapor subgrid is 16*32");

    bool allFinite = true, monotoneT = true, dewOrigin = true;
    for (int j = 0; j < ft.vaporNP; ++j) {
      // Row 0 must equal hG(P[j]) on the dew line (within interpolation-free direct eval).
      const double hG = props->props("H", "P", ft.vaporP[j], "Q", 1, "R290");
      const double h0 = ft.vaporH[static_cast<std::size_t>(j) * ft.vaporNT + 0];
      if (cryotest::relErr(h0, hG) > 1e-9) dewOrigin = false;
      double prev = -1e300;
      for (int k = 0; k < ft.vaporNT; ++k) {
        const double h = ft.vaporH[static_cast<std::size_t>(j) * ft.vaporNT + k];
        if (!std::isfinite(h)) allFinite = false;
        if (h < prev - 1.0) monotoneT = false;  // enthalpy rises with superheat
        prev = h;
      }
      // Tdew origin positive and below Tcrit.
      if (!(ft.vaporTdew[j] > 0 && ft.vaporTdew[j] < ft.sat.Tcrit)) dewOrigin = false;
    }
    cryotest::check(allFinite, "vapor subgrid fully finite (never NaN)");
    cryotest::check(monotoneT, "vapor h rises with superheat temperature");
    cryotest::check(dewOrigin, "vapor row 0 == hG on the dew line; Tdew origin sane");
  }

  return cryotest::summary("dome_smoke_test");
}
