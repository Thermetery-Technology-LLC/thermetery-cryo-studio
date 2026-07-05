// ============================================================================================
// cryo/cycle/constants.hpp — 1:1 transliteration of src/engine/cycle/constants.ts.
//
// Cycle-solver policy constants. SI units throughout.
//
// Transliteration conventions (docs/design/v3alpha-native-foundation.md, binding): identical
// camelCase/UPPER_SNAKE names and values, `double` everywhere, section-anchor comments
// preserved so a side-by-side diff against constants.ts is line-locked.
// ============================================================================================
#pragma once

#include <string_view>

namespace cryo::cycle {

/**
 * Cycle-engine semantic version — bumped only when the cycle solver's numerics
 * change. Recorded in the validation-ledger fixture metadata (M10.1) so a golden
 * diff can distinguish an intentional numeric change (version bumped in the same
 * commit) from silent drift. It is NOT stamped onto SystemResult — the result
 * shape is unchanged (design D-8).
 */
inline constexpr std::string_view CYCLE_ENGINE_VERSION = "cycle-2.2.0";

/** Outer iteration cap for the damped-Newton / bisection solver. */
inline constexpr int MAX_ITERATIONS = 150;

/** Converged when max |scaled residual| drops below this. */
inline constexpr double SOLVE_TOL = 1e-7;

/**
 * Above this max |scaled residual| the result is reported ok=false with a
 * NO_CONVERGENCE critical warning (never silently-wrong numbers).
 * Residuals are scaled by a characteristic heat flow, so 1e-3 = 0.1%.
 */
inline constexpr double OK_RESIDUAL = 1e-3;

/** Cap-tube superheat unknown bounds, K. */
inline constexpr double SH_MIN = 0.5;
inline constexpr double SH_MAX = 40;

/** Enforced minimum condensing/evaporating pressure ratio. */
inline constexpr double PC_OVER_PE_MIN = 1.02;

/** Default subcooling at the cascade condenser outlet (low stage), K. */
inline constexpr double DEFAULT_CASCADE_SUBCOOL = 2;

/** Minimum characteristic heat flow used to scale residuals, W. */
inline constexpr double Q_CHAR_FLOOR = 50;

/** Below this superheat/subcooling the saturated endpoint is used directly, K. */
inline constexpr double SAT_EPS_K = 0.05;

/// Out-of-line echo of CYCLE_ENGINE_VERSION (defined in constants.cpp) for callers that want a
/// stable linked symbol for the version string rather than the header-only inline constant.
std::string_view cycleEngineVersion();

}  // namespace cryo::cycle
