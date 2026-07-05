// ============================================================================================
// cycle_test_util.hpp — minimal no-framework test scaffolding for the libs/cycle ctests.
//
// Matches the N0.2 canary / libs/props style: a plain main() returning nonzero on failure, no
// external framework. The comparators reproduce the exact vitest matcher semantics the ported
// TS tests rely on, so the anchor numbers carry over 1:1:
//
//   toBeCloseTo(expected, numDigits)  →  |actual − expected| < 0.5 · 10^(−numDigits)
//     (vitest/jest definition; numDigits defaults to 2)
//   toBeLessThan / toBeGreaterThan / toBeLessThanOrEqual / toBeGreaterThanOrEqual  →  <, >, <=, >=
//   toBe(x) for doubles  →  exact bit-for-bit equality (===)
// ============================================================================================
#pragma once

#include <cmath>
#include <cstdio>
#include <string>

namespace cyctest {

inline int g_failures = 0;

inline void check(bool cond, const std::string& what) {
  if (!cond) {
    std::printf("  FAIL: %s\n", what.c_str());
    ++g_failures;
  }
}

// vitest toBeCloseTo(expected, numDigits): pass iff |actual − expected| < 0.5 · 10^(−numDigits).
inline void closeTo(double actual, double expected, int numDigits, const std::string& what) {
  const double tol = 0.5 * std::pow(10.0, -numDigits);
  const double diff = std::fabs(actual - expected);
  if (!(diff < tol) || !std::isfinite(actual)) {
    std::printf("  FAIL: %s  actual=%.17g expected=%.17g |diff|=%.3e tol=%.3e (digits=%d)\n",
                what.c_str(), actual, expected, diff, tol, numDigits);
    ++g_failures;
  }
}

// vitest toBe(x) on numbers is === (exact). Used for the "is zero", "is 0/1" anchors.
inline void exact(double actual, double expected, const std::string& what) {
  if (!(actual == expected)) {
    std::printf("  FAIL: %s  actual=%.17g expected=%.17g (expected exact equality)\n",
                what.c_str(), actual, expected);
    ++g_failures;
  }
}

inline void lessThan(double actual, double bound, const std::string& what) {
  if (!(actual < bound)) {
    std::printf("  FAIL: %s  %.17g is not < %.17g\n", what.c_str(), actual, bound);
    ++g_failures;
  }
}

inline void greaterThan(double actual, double bound, const std::string& what) {
  if (!(actual > bound)) {
    std::printf("  FAIL: %s  %.17g is not > %.17g\n", what.c_str(), actual, bound);
    ++g_failures;
  }
}

inline void lessThanOrEqual(double actual, double bound, const std::string& what) {
  if (!(actual <= bound)) {
    std::printf("  FAIL: %s  %.17g is not <= %.17g\n", what.c_str(), actual, bound);
    ++g_failures;
  }
}

inline void greaterThanOrEqual(double actual, double bound, const std::string& what) {
  if (!(actual >= bound)) {
    std::printf("  FAIL: %s  %.17g is not >= %.17g\n", what.c_str(), actual, bound);
    ++g_failures;
  }
}

inline int summary(const char* name) {
  if (g_failures == 0) {
    std::printf("%s: PASS\n", name);
    return 0;
  }
  std::printf("%s: FAILED (%d checks)\n", name, g_failures);
  return 1;
}

}  // namespace cyctest
