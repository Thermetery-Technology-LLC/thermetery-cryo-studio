// ============================================================================================
// fluid_tables.cpp — build the CHT-lane FluidTables (dense SatTable + superheated-vapor h(P,T)).
//
// See fluid_tables.hpp for the deterministic grid definition N4 consumes. This module is a thin
// composition over buildSatTable (n = 256) plus a fixed-shape superheat sweep; it does NO
// interpolation of its own (that is N4's job) — it only produces the deterministic grid.
// ============================================================================================
#include "fluid_tables.hpp"

#include <cmath>
#include <string>
#include <vector>

namespace cryo {
namespace {
const char* const kFluidTablesRange = "FLUID_TABLES_RANGE";
}  // namespace

FluidTables buildFluidTables(PropsAPI& props, const std::string& fluid, double pLo, double pHi,
                             std::vector<SimWarning>& warnings) {
  FluidTables ft;
  ft.fluid = fluid;

  // --- 1. Dense (n = 256) saturation table via the same builder as the march. ---
  ft.sat = buildSatTable(props, fluid, pLo, pHi, kFluidTablesSatN, warnings);
  if (ft.sat.P.size() < 2) {
    // buildSatTable already pushed a critical CHANNEL_PROPS_RANGE; nothing more to build.
    ft.ok = false;
    return ft;
  }

  // --- 2. Superheated-vapor h(P, T) subgrid. ---
  // Pressures: NP log-spaced over the CLAMPED endpoints of the built sat table (guaranteed
  // inside the EOS). Temperatures per pressure: NT linear over [Tdew(P), Tdew(P) + span].
  const double loP = ft.sat.P.front();
  const double hiP = ft.sat.P.back();
  const double lnLo = std::log(loP);
  const double lnHi = std::log(hiP);
  const int NP = kVaporSubgridNP;
  const int NT = kVaporSubgridNT;

  ft.vaporP.resize(NP);
  ft.vaporTdew.resize(NP);
  ft.vaporH.assign(static_cast<std::size_t>(NP) * NT, 0.0);
  ft.vaporNP = NP;
  ft.vaporNT = NT;

  int backfilled = 0;
  bool fatalSubgrid = false;

  for (int j = 0; j < NP; ++j) {
    const double Pj = std::exp(lnLo + (lnHi - lnLo) * j / (NP - 1));
    ft.vaporP[j] = Pj;

    // Dew temperature at this pressure = the T-axis origin for the column. Also the dew-line
    // enthalpy hG(Pj), used as the deterministic back-fill value for any failed cell.
    double Tdew_j, hDew_j;
    try {
      Tdew_j = props.TdewAtP(fluid, Pj);
      hDew_j = props.props("H", "P", Pj, "Q", 1, fluid);
    } catch (const PropsError& err) {
      // A dew-line failure at a pressure strictly inside the sat table's range is unexpected;
      // record it and fill the whole column with a sentinel-free 0 so the grid stays finite.
      warnings.push_back({kFluidTablesRange, WarningSeverity::Warning,
                          "buildFluidTables('" + fluid + "'): dew line failed at P=" +
                              std::to_string(Pj) + " Pa — " + err.what()});
      ft.vaporTdew[j] = 0.0;
      for (int k = 0; k < NT; ++k) ft.vaporH[static_cast<std::size_t>(j) * NT + k] = 0.0;
      fatalSubgrid = true;
      continue;
    }
    ft.vaporTdew[j] = Tdew_j;

    for (int k = 0; k < NT; ++k) {
      const double Tk = Tdew_j + kSuperheatSpanK * k / (NT - 1);
      double h;
      if (k == 0) {
        // Row 0 sits exactly on the dew line; use hG(Pj) directly (avoids a redundant PropsSI
        // and a T-vs-Q rounding mismatch right at the saturation boundary).
        h = hDew_j;
      } else {
        try {
          h = props.props("H", "P", Pj, "T", Tk, fluid);
        } catch (const PropsError&) {
          // Should not happen strictly inside superheat; back-fill from the dew-line value so
          // the grid is fully finite. Flagged once via `backfilled`.
          h = hDew_j;
          ++backfilled;
        }
      }
      ft.vaporH[static_cast<std::size_t>(j) * NT + k] = h;
    }
  }

  if (backfilled > 0) {
    warnings.push_back({kFluidTablesRange, WarningSeverity::Warning,
                        "buildFluidTables('" + fluid + "'): back-filled " +
                            std::to_string(backfilled) +
                            " superheated-vapor cell(s) from the dew line."});
  }

  ft.ok = !fatalSubgrid;
  return ft;
}

}  // namespace cryo
