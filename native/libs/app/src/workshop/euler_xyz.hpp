// ============================================================================================
// workshop/euler_xyz.hpp — shared three.js Quaternion.setFromEuler order 'XYZ' helper for the
// workshop scene/pick translation units. Kept LOCAL to libs/app/src/workshop (deliberately NOT
// in the vec_math [F] contract header, which only ships the workshop's YXZ order): scene.cpp
// and pick.cpp both need the primitive tables' JSX rotation=[x, y, z] Euler-XYZ placements, so
// the identical transliteration lives here once instead of duplicated in each TU.
// ============================================================================================
#ifndef CRYO_APP_WORKSHOP_EULER_XYZ_HPP
#define CRYO_APP_WORKSHOP_EULER_XYZ_HPP

#include <cmath>

#include "cryo/app/vec_math.hpp"

namespace cryo::app::workshop {

/// three.js Quaternion.setFromEuler order 'XYZ' (Quaternion.js) — verbatim element formulas.
/// Local because vec_math ([F]) only ships the workshop's YXZ order.
inline Quat quatFromEulerXYZ(double ex, double ey, double ez) {
  const double c1 = std::cos(ex / 2), c2 = std::cos(ey / 2), c3 = std::cos(ez / 2);
  const double s1 = std::sin(ex / 2), s2 = std::sin(ey / 2), s3 = std::sin(ez / 2);
  Quat q;
  q.x = s1 * c2 * c3 + c1 * s2 * s3;
  q.y = c1 * s2 * c3 - s1 * c2 * s3;
  q.z = c1 * c2 * s3 + s1 * s2 * c3;
  q.w = c1 * c2 * c3 - s1 * s2 * s3;
  return q;
}

}  // namespace cryo::app::workshop

#endif  // CRYO_APP_WORKSHOP_EULER_XYZ_HPP
