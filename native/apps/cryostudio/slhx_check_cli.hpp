// ============================================================================================
// slhx_check_cli.hpp — E10β fail-closed SLHX validation gate (--check-slhx-validation).
//
// The native, CoolProp-live counterpart of a golden: because the web engine has no lengthHX
// (open-core exception), the E10 validation CANNOT be a wasm-anchored golden — it is a native
// CLI gate in the transient-CLI-gate pattern (D-E10-4). Every sub-check recomputes live from
// CoolProp and the shipped model constants and fails closed: any property failure, any band
// miss, any envelope surprise exits nonzero.
//
// Sub-checks (bands + pins documented at each site in slhx_check_cli.cpp):
//   1. Wolf & Pate Eq.(5) at ASHRAE Example 5  — primary-source anchor + regression pin.
//   2. Wolf & Pate Eq.(6) at ASHRAE Example 6  — property-convention anchor (no π11 term).
//   3. Figure-61 shape: the π3 exponent's in-band ratios vs the chart band.
//   4. The shipped ε-NTU chain at the Example-5 configuration — bounds + regression pin.
//   5. Fitted-envelope self-checks (in-envelope accepted, out-of-envelope flagged).
//   6. Domanski & Didion sign structure, recomputed with CoolProp (canonical fluid set).
// ============================================================================================
#pragma once

#include "cli_options.hpp"

namespace cryostudio {

/// Exit 0 iff every SLHX validation sub-check passes (prints one line per sub-check and a
/// final "SLHX VALIDATION:" verdict). Exit 2 on a COOLPROP-off build (the ctest is only
/// registered under CRYO_BUILD_COOLPROP, matching cryostudio::transient_golden).
int runSlhxValidationCommand(const Options& opts);

}  // namespace cryostudio
