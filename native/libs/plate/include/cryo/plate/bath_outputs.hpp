// ============================================================================================
// bath_outputs.hpp — public bath-output presentation policy constants (E7α / E7δ, ui F1).
//
// The single home for the CHF-margin tone thresholds so BOTH the engine decoration
// (libs/plate/src/bath.{hpp,cpp}) and the presentation model
// (apps/cryostudio/ui/platelab/results_panel_model.cpp) reference ONE definition — the native
// mirror of the web `src/engine/plate/bath/outputs.ts` exports. Keeping the readout tone keyed to
// the same constants the warning emission uses means a retune tracks by construction instead of
// drifting between the emitted BATH_CHF_MARGIN banner and the results-row colour.
//
// Byte-pinned to the web values: BATH_CHF_WARN_RATIO = 0.7, BATH_CHF_CRIT_RATIO = 1.0.
// ============================================================================================
#ifndef CRYO_PLATE_BATH_OUTPUTS_HPP
#define CRYO_PLATE_BATH_OUTPUTS_HPP

namespace cryo::plate {

/// CHF-margin warning threshold (peak pool flux / Zuber CHF) — warn ≥ 0.7.
inline constexpr double BATH_CHF_WARN_RATIO = 0.7;
/// CHF-margin critical threshold (peak pool flux / Zuber CHF) — critical ≥ 1.0.
inline constexpr double BATH_CHF_CRIT_RATIO = 1.0;

}  // namespace cryo::plate

#endif  // CRYO_PLATE_BATH_OUTPUTS_HPP
