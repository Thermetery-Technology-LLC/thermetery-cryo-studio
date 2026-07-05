// ============================================================================================
// cryo/cycle/env.hpp — 1:1 transliteration of src/engine/cycle/env.ts.
//
// Ambient-air advisory: Magnus dew point + condensation/frost warnings. Pure decoration — never
// touches cycle numbers. decorateAmbient() runs on an ok result when the spec carries
// AmbientConditions; absent ambient leaves the result byte-identical.
// ============================================================================================
#pragma once

#include "cryo/types.hpp"  // AmbientConditions, SystemResult

namespace cryo::cycle {

/**
 * Magnus dew point, K. `relHumidity` is a fraction (0–1], clamped to [1e-4, 1] so pathological
 * inputs stay finite; RH = 1 returns T exactly (up to float noise).
 */
double dewPointK(double T, double relHumidity);

/**
 * Attach `result.ambient` and push condensation/frost warnings. Returns the same object
 * (mutation is safe: callers own the freshly built result). No-ops on error results; without
 * relHumidity only the echo is attached (no dew point ⇒ no warnings).
 */
cryo::SystemResult& decorateAmbient(const cryo::AmbientConditions& ambient,
                                    cryo::SystemResult& result);

}  // namespace cryo::cycle
