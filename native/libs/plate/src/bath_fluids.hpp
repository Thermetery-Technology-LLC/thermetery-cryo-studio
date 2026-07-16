// ============================================================================================
// bath_fluids.hpp — E7ε bath nucleatePool fluid registry + pressure-semantics constants. 1:1 twin
// of src/engine/plate/bath/fluids.ts (D-E7-23 rev / D-E7-24 rev). Maps a BathSpec.fluid name to
// its property SOURCE (live CoolProp vs an embedded BathSatTable) and its per-fluid pressure FLOOR
// (below ⇒ BATH_BELOW_FLUID_FLOOR refuse; within a margin ⇒ BATH_NEAR_FLUID_FLOOR caveat). Home
// for the D-E7-24-rev warning-matrix thresholds as named constants. See fluids.ts for the ε.0
// two-part CoolProp 6.6.0 audit verdicts (both engines pinned at v6.6.0).
// ============================================================================================
#pragma once

#include <string>

namespace cryo::plate {

/// Property source for a nucleatePool bath fluid ('coolprop' live table vs 'table' embedded).
enum class BathFluidSource { CoolProp, Table };

/// Reduced-pressure floor for the Cooper (1984) fitted database (D-E7-24 rev). Below this pr the
/// boiling coefficient is an extrapolation ⇒ BATH_LOWPR_COOPER. Equals the flooded COOPER_PR_LO.
inline constexpr double COOPER_PR_FLOOR = 1e-3;

/// Open-atmosphere pressure band, Pa (D-E7-24 rev). open + P ∈ [LO, HI] ⇒ BATH_OPEN_ATMOSPHERE.
inline constexpr double BATH_OPEN_ATM_P_LO = 95000;
inline constexpr double BATH_OPEN_ATM_P_HI = 110000;

/// Near-floor margin: pressure ∈ [floor, floor·RATIO) ⇒ BATH_NEAR_FLUID_FLOOR (D-E7-24 rev).
inline constexpr double BATH_NEAR_FLOOR_RATIO = 1.5;

/// Floor verdict for a nucleatePool pressure (mirror of the web bathPressureFloorVerdict).
enum class BathFloorVerdict { Ok, Below, Near };

/// True iff `fluid` is a registered nucleatePool bath fluid; fills `source`/`floorPa` when so.
bool bathFluidEntry(const std::string& fluid, BathFluidSource& source, double& floorPa);

/// True iff `fluid` rides an embedded BathSatTable (source Table) rather than live CoolProp.
bool bathFluidUsesTable(const std::string& fluid);

/// Floor verdict for a nucleatePool pressure. Unknown fluids ⇒ Ok (no floor recorded).
BathFloorVerdict bathPressureFloorVerdict(const std::string& fluid, double pressurePa);

/// The refuse floor (Pa) for `fluid`, or 0 when unregistered (used only for the warning message).
double bathFluidFloorPa(const std::string& fluid);

/// The family-caveat vessel label for `fluid` (mirror of web bathFluidLabel); unregistered / empty
/// ⇒ the fluid-neutral "nucleate pool" (review physics#1).
std::string bathFluidLabel(const std::string& fluid);

/// The per-fluid nucleate-boiling validity superheat (K) for `fluid`; `fallbackK` (the LN2-calibrated
/// default) for an unregistered fluid (mirror of web bathFilmBoilingSuperheatK, review physics#2).
double bathFilmBoilingSuperheatK(const std::string& fluid, double fallbackK);

}  // namespace cryo::plate
