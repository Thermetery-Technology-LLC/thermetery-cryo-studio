// ============================================================================================
// convection.hpp - the van Leer deferred-correction kernel of plan 2.7, shared by momentum and
// energy.
//
// For a face with mass (or heat-capacity) flux F, signed outward from the row's control volume,
// upwind node U, downwind node D and far-upwind node UU (the next node beyond U on the same line,
// away from D):
//
//   a = phi_U - phi_UU,  b = phi_D - phi_U,
//   phi_f^TVD = phi_U + 0.5 (a |b| + |a| b) / (|a| + |b|)      (0 correction when |a| + |b| = 0)
//
// which is the van Leer limiter psi(r) = (r + |r|) / (1 + |r|) written without a division by b
// and without a libm call. The deferred correction of the face is -F (phi_f^TVD - phi_U); the
// caller adds it to the right-hand side. When UU does not exist as an unknown or a known value at
// full distance the caller does not call the kernel (the correction is 0).
// ============================================================================================
#pragma once

#include <cmath>
#include <stdexcept>
#include <string>

namespace e19a {

enum class Scheme { VanLeer, Upwind };

inline Scheme parseScheme(const std::string& s) {
  if (s == "vanleer") return Scheme::VanLeer;
  if (s == "upwind") return Scheme::Upwind;
  throw std::runtime_error("--scheme must be vanleer or upwind (got '" + s + "')");
}
inline const char* schemeName(Scheme s) { return s == Scheme::VanLeer ? "vanleer" : "upwind"; }

/// phi_f^TVD - phi_U for the van Leer limiter (no division by b, no libm call).
inline double vanLeerIncrement(double phiUU, double phiU, double phiD) {
  const double a = phiU - phiUU;
  const double b = phiD - phiU;
  const double aa = std::fabs(a);
  const double ab = std::fabs(b);
  const double den = aa + ab;
  if (den == 0.0) return 0.0;
  return 0.5 * (a * ab + aa * b) / den;
}

/// The deferred correction of one face, -F (phi_f^TVD - phi_U), F outward from the row's control
/// volume. The caller has already chosen U, D and UU from the sign of F.
inline double dcFace(double phiUU, double phiU, double phiD, double F) {
  return -F * vanLeerIncrement(phiUU, phiU, phiD);
}

}  // namespace e19a
