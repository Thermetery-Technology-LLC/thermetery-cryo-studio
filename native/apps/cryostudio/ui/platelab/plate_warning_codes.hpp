// ============================================================================================
// plate_warning_codes.hpp — UI-layer warning-code constants the Plate-Lab result models key on.
//
// ui NOTE 7: the results-panel relabel / degraded-TEC framing depend on specific engine warning
// CODES (a closed loop ⇒ BATH_CONDENSER_ASSUMED; a degraded TEC ⇒ TEC_THERMAL_RUNAWAY /
// TEC_UNSUPPORTED_MODE). The engine's own code constants are file-static inside the solver sources
// (bath.cpp / tec.cpp), unreachable from the UI, so the UI would otherwise hardcode the strings and
// a one-sided code rename would silently break the relabel/framing with no gate failure. These
// named constants replace the hardcoded literals in results_panel_model.cpp; a cross-check test
// (plate_warning_codes_test) asserts each is a REGISTERED code (warnings_registry.cpp), so a rename
// that updates the engine + registry but not these constants fails loudly. Web twin: the UI imports
// BATH_WARNING_CODES / TEC_WARNING_CODES from the engine warnings modules directly.
// ============================================================================================
#pragma once

#include <string_view>

namespace cryostudio::ui {

/// A closed vapor loop reinterprets boil-off as vapor generation + surfaces the condenser duty.
inline constexpr std::string_view kBathCondenserAssumed = "BATH_CONDENSER_ASSUMED";
/// A configured TEC hit thermal runaway: no steady state (the degraded field is not an operating point).
inline constexpr std::string_view kTecThermalRunaway = "TEC_THERMAL_RUNAWAY";
/// A configured TEC ran on a deferred composition — E1 coupled / single-phase / supercritical
/// channels or the E4 flooded pool — where it is not applied (no tecStages). Bath is the one
/// fully-composed non-E0 mode (TecFold) and never emits this.
inline constexpr std::string_view kTecUnsupportedMode = "TEC_UNSUPPORTED_MODE";
/// E12β (review A3/UB-2): a jet credit was refused and the engine NAMED the reason. The jet-CHF
/// readout's "not applied" tooltip may only send a reader to this warning when it is on the list —
/// a vapor-only solve reaches the same state with no JET_CHF_* row at all.
inline constexpr std::string_view kJetChfDropped = "JET_CHF_DROPPED";

}  // namespace cryostudio::ui
