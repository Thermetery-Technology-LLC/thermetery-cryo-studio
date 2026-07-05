// ============================================================================================
// fluid_tables.hpp — the CHT-lane FluidTables (local header, NOT a contract surface).
//
// The N4 conjugate-heat-transfer lane needs richer fluid data than the 128-knot march SatTable:
// a denser saturation table AND superheated-vapor enthalpy so a vapor state can be looked up by
// (P, T) directly (the march only ever needs saturated properties; the CHT lane crosses into the
// superheat region on the suction side). This is the format the prompt/Amendment-2 pins:
//
//   * SatTable at n = 256 (same buildSatTable, denser grid) — twice the march resolution.
//   * A superheated-vapor h(P, T) subgrid: NP × NT samples of specific enthalpy [J/kg].
//
// SUBGRID DEFINITION (deterministic — N4 consumes it without re-deriving anything)
// --------------------------------------------------------------------------------
//   * NP = 16 pressures, LOG-spaced over the SAME [Plo, Phi] the SatTable spans
//     (P[j] = exp(lnPlo + (lnPhi - lnPlo) * j / (NP - 1)), j = 0..NP-1). Plo/Phi are the
//     ACTUAL endpoints of the built SatTable (sat.P.front()/.back()) — i.e. already clamped to
//     the fluid's usable window — so every subgrid pressure is guaranteed inside the EOS.
//   * NT = 32 temperatures per pressure, LINEARLY spaced over [Tdew(P[j]), Tdew(P[j]) + 80 K]:
//     T[j][k] = Tdew_j + SUPERHEAT_SPAN_K * k / (NT - 1), k = 0..NT-1. Row k = 0 sits exactly on
//     the dew line (h == hG(P[j])); rising k walks 80 K into superheat. The temperature axis is
//     therefore PER-PRESSURE (Tdew shifts with P); Tdew_[j] is stored so N4 can invert (P,T)→k.
//   * hVap is row-major, length NP * NT: hVap[j * NT + k] = h(P[j], T[j][k]) [J/kg]. A cell where
//     CoolProp fails (should not happen strictly inside the superheat region) is back-filled from
//     the dew-line value hG(P[j]) so the grid is always fully finite (never NaN) — flagged via a
//     warning if any cell needed it.
//
// Interpolation is left to N4 (bilinear in (ln P, T) is the intended consumer); this module only
// BUILDS the deterministic grid. Failures surface as SimWarning, never a throw / NaN.
// ============================================================================================
#pragma once

#include <string>
#include <vector>

#include "cryo/props.hpp"
#include "cryo/types.hpp"  // SatTable, SimWarning

namespace cryo {

/// Grid dimensions + span. Constants (not runtime-tunable) so the format is stable for N4.
constexpr int kFluidTablesSatN = 256;       // dense saturation grid (2× the march table).
constexpr int kVaporSubgridNP = 16;         // superheated-vapor pressure samples.
constexpr int kVaporSubgridNT = 32;         // superheated-vapor temperature samples per pressure.
constexpr double kSuperheatSpanK = 80.0;    // [Tdew, Tdew + 80 K] temperature window.

/// The CHT-lane fluid tables for one refrigerant over one pressure window.
struct FluidTables {
  std::string fluid;

  /// Dense (n = 256) saturation table — same columns/semantics as the march SatTable.
  SatTable sat;

  // ---- Superheated-vapor h(P, T) subgrid (see header comment for the exact grid law) ----
  std::vector<double> vaporP;     ///< NP pressures, log-spaced over [sat.P.front(), sat.P.back()], Pa.
  std::vector<double> vaporTdew;  ///< NP dew temperatures Tdew(vaporP[j]), K (the T-axis origin per column).
  /// NP*NT specific enthalpies, row-major (j*NT + k), J/kg. h(vaporP[j], Tdew_j + span*k/(NT-1)).
  std::vector<double> vaporH;
  int vaporNP{kVaporSubgridNP};
  int vaporNT{kVaporSubgridNT};

  /// True iff the tables are usable (sat table built and the subgrid populated). When false,
  /// `warnings` carries the critical reason and the vapor arrays may be empty.
  bool ok{false};
};

/// Build the CHT-lane FluidTables for `fluid` over the requested pressure window [pLo, pHi]
/// (buildSatTable clamps internally; the subgrid inherits the clamped endpoints). Never throws
/// for a property failure — problems come back in `warnings` and `ok`.
FluidTables buildFluidTables(PropsAPI& props, const std::string& fluid, double pLo, double pHi,
                             std::vector<SimWarning>& warnings);

}  // namespace cryo
