// ============================================================================================
// bath_ipa_props.hpp — isopropanol (IPA / 2-propanol) subcooled-liquid property table for the
// dry-ice bath natural-convection closure (D-E7-5). 1:1 twin of src/engine/plate/bath/ipaProps.ts
// (same node arrays, same linear-in-T interpolation with edge clamping, same band). CoolProp has
// no isopropanol, so the bath carries this hardcoded provenance-cited table (see the .cpp for the
// per-column provenance and the correlation30 accuracy caveat).
// ============================================================================================
#pragma once

#include "bath.hpp"  // BathLiquidState, BathLiquidProps

namespace cryo::plate {

/// IPA liquid band edges, K (freezing floor .. table top). Film-T outside ⇒ BATH_IPA_PROPS_RANGE.
inline constexpr double IPA_BAND_MIN = 184;
inline constexpr double IPA_BAND_MAX = 300;

/// Interpolate the IPA table at temperature T (film temperature), edge-clamped.
BathLiquidState ipaLiquidStateAt(double T);

/// True iff T is inside the tabulated band [IPA_BAND_MIN, IPA_BAND_MAX] (no extrapolation).
bool ipaInBand(double T);

/// The IPA liquid-property source the naturalConvection closure consumes (at + inBand bound).
BathLiquidProps ipaLiquidProps();

}  // namespace cryo::plate
