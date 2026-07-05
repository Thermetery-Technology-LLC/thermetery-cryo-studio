// ============================================================================================
// props_cache.hpp — internal (NOT a contract header): the per-solve memoization wrapper factory.
//
// Port of src/engine/cycle/propsCache.ts (makeCachedProps). Wraps a base PropsAPI so the Newton
// solver, its finite-difference Jacobian, and the bisection fallback do not re-issue identical
// CoolProp calls. Keyed on the exact input tuple (exact-float keys, verbatim TS policy). Failures
// (PropsError) are cached too, so a known-bad state is never retried — and call counts (hence
// warning-emission sites) line up with the TS side during cycle-port parity work.
//
// This header lives in src/ (not include/cryo/) on purpose: it is an implementation detail of the
// props layer, not part of the [F] contract surface. The cycle port pulls it from here.
// ============================================================================================
#pragma once

#include <memory>

#include "cryo/props.hpp"

namespace cryo {

/// Wrap `base` in an unbounded (within this object's lifetime) exact-float-keyed memo cache.
/// The returned PropsAPI owns nothing about `base` beyond the reference it is handed — `base`
/// must outlive the wrapper (same ownership contract as TS makeCachedProps(base)).
std::unique_ptr<PropsAPI> makeCachedProps(PropsAPI& base);

}  // namespace cryo
