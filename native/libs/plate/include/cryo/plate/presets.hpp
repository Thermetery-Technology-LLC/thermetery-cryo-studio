// ============================================================================================
// presets.hpp — load-map presets (1:1 port of src/engine/plate/presets.ts).
//
// [F]-OWNED CONTRACT (E3/N7.0). Geometry is APPROXIMATE (public die-shot / package dimensions,
// not vendor drawings) and clearly labeled as such. Power is expressed as fractions of the
// total (fractions sum to 1); build(totalPower) returns rects with power = fraction·totalPower.
//
// Rect coordinates are relative to the preset footprint's min corner (m). The UI/tests are
// responsible for offsetting/scaling the footprint onto the plate's bottom face
// (cryo::app::centerPresetSources — the plate_geometry.hpp port).
//
// Layering deviation (recorded): the web declares LoadPreset in engine/types.ts; natively the
// type lives HERE beside its only data (cryo/types.hpp mirrors data-only DTO contracts, and
// LoadPreset carries a build function — the sole function-typed member in the web contract).
// ============================================================================================
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "cryo/types.hpp"

namespace cryo::plate {

/// Mirror of engine/types.ts LoadPreset. `build` returns sources with power = fraction·total.
struct LoadPreset {
  std::string id;
  std::string name;
  std::string description;
  double footprintW{0};  ///< Footprint the sources are laid out for, m.
  double footprintD{0};
  std::vector<cryo::HeatSourceRect> (*build)(double totalPower){nullptr};
  /// E8/β (D-E8-6): total-power the UI seeds into the preset-power field on selection (the meshed
  /// Threadripper carries 1400 W ≈ 148.75 W/CCD). Absent ⇒ keep the current value. DMI keeps the
  /// existing positional aggregate-init literals arity-stable (the E5α rule).
  std::optional<double> defaultPower{};
  /// E8/β (D-E8-6): optional meshed-IHS slab this preset seeds alongside its sources, in the SAME
  /// preset-LOCAL convention as `build`'s rects; the apply path centers it with the identical
  /// offset. Present ⇒ the sources carry split `tim1R`/`tim2R` instead of a lumped R″; absent ⇒
  /// lumped, and the apply path CLEARS any prior slab (the α-remediated unconditional seed).
  std::optional<cryo::IhsBlockSpec> ihsBlock{};
};

/// The canned presets, id order VERBATIM from presets.ts: "uniform", "threadripper", "a100"
/// (plate.test.ts gates the order). Names/descriptions byte-verbatim (they render in the UI
/// combo + tooltip). Returns a function-local static (no global-init order hazards).
const std::vector<LoadPreset>& loadPresets();

}  // namespace cryo::plate
