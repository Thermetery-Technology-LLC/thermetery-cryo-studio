// Minimal test scaffolding for the props ctests (no external framework — matches the N0.2
// canary style: a plain main() returning nonzero on failure). Local to libs/props/tests.
#pragma once

#include <cmath>
#include <cstdio>
#include <string>

namespace cryotest {

inline int g_failures = 0;

inline void check(bool cond, const std::string& what) {
  if (!cond) {
    std::printf("  FAIL: %s\n", what.c_str());
    ++g_failures;
  }
}

// Relative error |a-b|/max(|b|, tinyfloor). tinyfloor guards near-zero references.
inline double relErr(double a, double b, double tinyfloor = 1e-30) {
  const double denom = std::fabs(b) > tinyfloor ? std::fabs(b) : tinyfloor;
  return std::fabs(a - b) / denom;
}

inline void checkRel(double got, double want, double tol, const std::string& what) {
  const double r = relErr(got, want);
  if (!(r <= tol) || !std::isfinite(got)) {
    std::printf("  FAIL: %s  got=%.17g want=%.17g relErr=%.3e tol=%.3e\n", what.c_str(), got,
                want, r, tol);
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

}  // namespace cryotest
