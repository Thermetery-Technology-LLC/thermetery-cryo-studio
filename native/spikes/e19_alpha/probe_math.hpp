// Fixed-order scalar math for the two spike diagnostics that need logarithms and the
// trigonometric restart field. Compared files must be independent of libm (plan section 0).
#pragma once

#include <cmath>

namespace e19a::probe_math {

constexpr double pi = 3.14159265358979323846;
constexpr double ln2 = 0.69314718055994530942;

// For finite x > 0. frexp and ldexp only change the binary exponent.
inline double logPositive(double x) {
  int exponent = 0;
  const double m = std::frexp(x, &exponent);
  const double z = (m - 1) / (m + 1);  // |z| <= 1/3, log(m) = 2 atanh(z)
  double s = 0;
  for (int i = 39; i >= 1; i -= 2) s = 1.0 / i + z * z * s;
  return exponent * ln2 + 2 * z * s;
}

inline double expMean(double x) {
  const int n = static_cast<int>(x / ln2);
  const double r = x - n * ln2;  // |r| <= ln(2)
  double s = 1;
  for (int i = 18; i > 0; --i) s = 1 + r * s / i;
  return std::ldexp(s, n);
}

// Nonnegative grid phases only. Reduce to [-pi/2, pi/2] before the degree-23 polynomial.
inline double sinPhase(double x) {
  const int n = static_cast<int>(x / pi + 0.5);
  const double r = x - n * pi;
  double s = 1;
  for (int i = 23; i >= 3; i -= 2) s = 1 - r * r * s / (i * (i - 1));
  return (n % 2 ? -r : r) * s;
}

}  // namespace e19a::probe_math
