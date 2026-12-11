// ============================================================================================
// cryo/coolant_table.hpp — E15/M0 (D-E15-2/3): the coolant fluid SOURCE → LiquidPropTable
// builder for the four CoolantFluidSpec kinds, plus the registry that feeds the UI combos.
//
// Two layers, one header:
//   * cryo_coolant (STATIC, ALWAYS built, CoolProp-FREE): coolantLibrary(), the library knot
//     table (isopropanol, promoted from libs/plate/src/bath_ipa_props.cpp — the bath keeps its
//     own byte-frozen copy), buildLibraryCoolantTable, buildCustomCoolantTable. Linked by the app
//     shell in every build so the channels-card selector and the --check-coolant-table CLI work
//     for kinds (c)/(d) without CoolProp, and so the custom-table math is gated by the light
//     preset (D-E15-16).
//   * cryo_props (CRYO_BUILD_COOLPROP only): buildCoolantTable — kind (a) is the former
//     solver_thread.cpp buildAppLiquidPropTable body VERBATIM (absent spec ⇒ byte-identical
//     table), kind (b) samples CoolProp's incompressible backend by (T, P) through the SAME
//     PropsAPI::props door (the kind-aware AbstractState factory in coolprop_backend.cpp),
//     kinds (c)/(d) dispatch to the CoolProp-free layer.
//
// Determinism rule (D-E15-2): a table is built ONCE per run at prep from (spec, P, tLo, tHi)
// only, with a FIXED knot count (kCoolantTableN for (a)/(b)/(d), the library knots for (c));
// nothing here reads a clock or RNG; every loop runs in array-index order.
//
// Validity ceiling (D-E15-3, recorded deviation in docs/design/e15-coolant-loop-status.md):
// kinds (b)–(d) have no dome, so `LiquidPropTable::Tsat` carries the FLUID's property-validity
// ceiling — the INCOMP backend's Tmax, the library band top, a custom fluid's first positive
// zero-crossing of ρ/k/cp above the span (or +∞ when every slope is non-negative) — and the
// prep-owned remap turns the closure's SP_BOILING_ONSET into COOLANT_TABLE_CEILING. The sampled
// span top is NOT used as the ceiling: the prep sizes the span at T_in + max(10 K, 1.5·ΔT_est)
// and a wall above that is routine, so a ceiling there would warn on nearly every brine run.
// ============================================================================================
#pragma once

#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

#include "cryo/plate_loop.hpp"  // CoolantFluidSpec, CoolantFluidKind
#include "cryo/props.hpp"       // PropsAPI
#include "cryo/types.hpp"       // LiquidPropTable, SimWarning

namespace cryo {

/// FNV-1a 64 over the IEEE-754 bytes of every knot column, column-major in the fixed order
/// T, h, rho, mu, k, cp, followed by any local pressure/temperature saturation knots.
/// ONE definition (E15/M1): the --check-coolant-table dump's `knotHashFnv1a64` and the secondary
/// loop result's `tableHash` are this value, so a loop run is reproducible from either dump.
inline std::uint64_t liquidTableKnotHash(const LiquidPropTable& t) {
  std::uint64_t h = 1469598103934665603ULL;
  auto feed = [&h](const auto& col) {
    for (double v : col) {
      unsigned char bytes[sizeof(double)];
      std::memcpy(bytes, &v, sizeof(double));
      for (unsigned char b : bytes) {
        h ^= b;
        h *= 1099511628211ULL;
      }
    }
  };
  feed(t.T);
  feed(t.h);
  feed(t.rho);
  feed(t.mu);
  feed(t.k);
  feed(t.cp);
  for (const auto& knot : t.saturationByPressure) feed(knot);
  return h;
}

/// liquidTable.ts buildLiquidPropTable constants (DEFAULT_N / TSAT_MARGIN_K / MIN_VALID_POINTS),
/// moved here from solver_thread.cpp unchanged (the kind-(a) arm is byte-verbatim).
inline constexpr int kCoolantTableN = 64;
inline constexpr double kCoolantTsatMarginK = 0.5;
inline constexpr int kCoolantMinValidPoints = 4;

/// Warning codes the builder and the prep emit (registered in warnings_registry.cpp).
inline constexpr const char* COOLANT_TABLE_CEILING = "COOLANT_TABLE_CEILING";
inline constexpr const char* COOLANT_FREEZE_MARGIN = "COOLANT_FREEZE_MARGIN";
/// D-E15-3: the COOLANT_FREEZE_MARGIN advisory band, K — the secondary loop warns when its freeze
/// margin falls below it. E15/M5 (NO BUMP): moved here from secondary_loop.cpp (E18 2F.1) so the
/// Loop card's pre-run advisory and the engine read one value; the value and the warning text
/// ("advisory band 5 K") are unchanged, so PLATE_LOOP_ENGINE_VERSION is not bumped.
inline constexpr double kCoolantFreezeMarginK = 5.0;
inline constexpr const char* COOLANT_BELOW_FREEZE = "COOLANT_BELOW_FREEZE";
inline constexpr const char* COOLANT_FLUID_UNKNOWN = "COOLANT_FLUID_UNKNOWN";
inline constexpr const char* COOLANT_FRACTION_OUT_OF_RANGE = "COOLANT_FRACTION_OUT_OF_RANGE";
inline constexpr const char* COOLANT_TABLE_INVALID = "COOLANT_TABLE_INVALID";
inline constexpr const char* COOLANT_TABLE_CLIPPED = "COOLANT_TABLE_CLIPPED";

/// The builder's outcome. `table` is present IFF usable; `warnings` carries the COOLANT_*
/// refusals (critical, table absent) and clips (warning, table present over the clipped span).
/// `domeless` is true for kinds (b)–(d): `table->Tsat` is a validity ceiling, not a boiling
/// point — the prep-owned remap keys on it (D-E15-3).
struct CoolantTableBuild {
  std::optional<LiquidPropTable> table;
  std::vector<SimWarning> warnings;
  bool domeless{false};
};

/// One registry row for the UI combos / the CLI (D-E15-16 "a fluid registry"). `solution` ⇒ the
/// INCOMP entry takes a mass fraction (the fitted range is read from CoolProp at build time, never
/// typed here); `label` is the human text the panel model shows.
struct CoolantLibraryEntry {
  CoolantFluidKind kind{CoolantFluidKind::CoolProp};
  std::string name;   ///< CoolProp / registry name ("Water", "MEG", "IPA").
  std::string label;  ///< Human label ("MEG — ethylene glycol brine").
  bool solution{false};
};

/// The initial fluid library (kickoff Q4 recommendation): HEOS Water/Ethanol/Methanol; INCOMP
/// Water, MEG, MPG, MEA, MMA, MKA, MKC, MNA, MCA; library IPA. Fixed order (combo order).
const std::vector<CoolantLibraryEntry>& coolantLibrary();

/// (c) The native library table for `spec.name` ("IPA" only at M0): the authored knots inside
/// [tLo, tHi] plus the two span endpoints (linear-in-T between knots, the bath's own
/// interpolation), `h` by the trapezoid rule from the first built knot (`h = 0` there), `Tsat` =
/// the band top, `freezeT` = the band floor. A span outside the band is clipped with
/// COOLANT_TABLE_CLIPPED; an unknown name ⇒ COOLANT_FLUID_UNKNOWN. CoolProp-free.
CoolantTableBuild buildLibraryCoolantTable(const CoolantFluidSpec& spec, double pressure,
                                           double tLo, double tHi);

/// (d) The custom constants + slopes fluid expanded onto kCoolantTableN uniform knots over
/// [max(tLo, freezeT), tHi] (COOLANT_TABLE_CLIPPED when freezeT raises the floor) with `h` in
/// closed form, `h(T_0) = 0`. Refuses (COOLANT_TABLE_INVALID) when any required value is absent
/// or non-finite, `\mu_0 \leq 0`, or ρ/k/cp reaches ≤ 0 anywhere inside the span. CoolProp-free.
CoolantTableBuild buildCustomCoolantTable(const CoolantFluidSpec& spec, double pressure,
                                          double tLo, double tHi);

/// The validity ceiling of a custom fluid: the smallest zero-crossing of ρ/k/cp above T0 among
/// the negative linear slopes, or +∞ when none is negative. Exposed for the tests.
double customCoolantCeiling(const CoolantFluidSpec& spec);

/// The one builder every prep calls (D-E15-2). Dispatches on `spec.kind`:
///   (a) CoolProp: the former buildAppLiquidPropTable body VERBATIM — Tsat by a `Q = 0` read (a
///       failure ⇒ no table, NO warning: the engine dispatch's single SP_PROPS_RANGE stays the
///       sole emitter on this kind), span top clamped to Tsat − 0.5 K, 64 knots, per-row drop,
///       ≥ 4 valid rows. `freezeT` stays absent (Water keeps today's bytes).
///   (b) Incomp: fraction checked against CoolProp's own fraction_min/max
///       (COOLANT_FRACTION_OUT_OF_RANGE), span clipped to [max(Tmin, T_freeze), Tmax]
///       (COOLANT_TABLE_CLIPPED), 64 knots by (T, P) through PropsAPI::props, `freezeT` =
///       T_freeze, `Tsat` = Tmax. A name CoolProp does not know ⇒ COOLANT_FLUID_UNKNOWN.
///   (c)/(d): the CoolProp-free builders above.
/// With localSaturation, HEOS also samples bubble-point temperatures over the
/// supported pressure range. Any failure on that curve refuses the entire table.
/// Never throws for a property failure. Defined in cryo_props only (CRYO_BUILD_COOLPROP).
CoolantTableBuild buildCoolantTable(PropsAPI& props, const CoolantFluidSpec& spec, double pressure,
                                    double tLo, double tHi, bool localSaturation = false);

}  // namespace cryo
