// ============================================================================================
// cryo/app/plate_transient_config.hpp — E9/α persisted transient config, app-level mirror.
//
// cryo_app's PUBLIC headers do NOT depend on cryo_plate's include path (cryo_plate is a PRIVATE
// link — app_state.hpp:62-70 / libs/app/CMakeLists.txt:79-84), so the persisted transient run
// config is modeled here in PLAIN types and LOWERED to the engine types
// (cryo::plate::TransientSpec / SourceProfile in cryo/plate/transient.hpp) at the cryostudio seam
// (transient_cli.cpp / the transient view-model). This is the same cross-cryo_plate-boundary
// duplication the kMaxStructuralCells constant already uses because "cryo_core cannot include
// cryo_plate" (app_state.cpp / app_app_state_test link note). Absent ⇒ no transient config,
// byte-identical to a pre-E9 design (D-E9-7).
// ============================================================================================
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace cryo::app {

/// App-level mirror of cryo::plate::TransientSpec (D-E9-12). Optionals are present-IFF the engine
/// default is overridden (the D-V4-2/D-V4-7 override precedent — absent ⇒ engine default).
struct PlateTransientConfig {
  double durationS{0};                        ///< March horizon, s (> 0, finite).
  double dtMaxS{0};                           ///< Max substep length, s (> 0, finite).
  std::optional<int> refineAfterBreakpoint;   ///< Geometric refinement nodes after each breakpoint.
  std::optional<int64_t> maxSteps;            ///< Absent ⇒ engine default (20000).
  std::optional<int64_t> frameBudgetBytes;    ///< Keyframe-ring byte budget; absent ⇒ default (512 MB).
  std::optional<int64_t> keyframeStride;      ///< Explicit stride in steps; absent ⇒ budget-derived.
  bool keepPeak{true};                        ///< Always retain the peak-Tj step's field.
  std::optional<double> junctionLimitK;       ///< Tj limit → time-to/above-limit readouts; absent ⇒ none.
  std::optional<int64_t> maxStepCellProduct;  ///< Structural ceiling; absent ⇒ engine default (4e9).
  /// E9/β (D-E9β-1): pool posture. Persisted as `transient.pool { "posture": "dynamic",
  /// "macroStepK"? }`, PRESENT-IFF dynamic (the canonical frozen form is an ABSENT key — α and
  /// pre-β designs are byte-identical). false ⇒ frozen (the α behavior).
  bool poolDynamic{false};
  std::optional<int64_t> poolMacroStepK;  ///< Macro cadence; absent ⇒ engine default (8).
};

/// App-level mirror of cryo::plate::SourceProfile { label, PowerProfile{ breakpoints } }. Persisted
/// riding each LABELED load source's `powerProfile` (D-E9-7); lowered to the label-keyed engine
/// binding at the cryostudio seam. A source without a bound profile holds its static rect power.
struct PlateSourcePowerProfile {
  std::string label;                               ///< Binds to the load source with this exact label.
  std::vector<std::array<double, 2>> breakpoints;  ///< {tS seconds, powerW watts}, nondecreasing tS.
};

}  // namespace cryo::app
