// ============================================================================================
// workshop/gizmo_transform.cpp — 1:1 port of src/ui/workshop/scene/gizmoTransform.ts (50
// lines), U1a. DOUBLE-precision transliteration; the web's module-scope scratch Vector3/
// Quaternion/Euler objects are plain locals here (they exist only to avoid JS allocations —
// value semantics make them free in C++, and the fold order is unchanged).
// ============================================================================================
#include "cryo/app/workshop/gizmo_transform.hpp"

#include <cmath>

namespace cryo::app::workshop {

// gizmoTransform.ts:24-30 — Matrix4.compose(position, quatFromEuler(0, rotationY, 0, 'YXZ'),
// scale (1,1,1)).
Mat4 matrixFromTransform(const PartTransform& t) {
  const Vec3 pos(t.position[0], t.position[1], t.position[2]);
  Quat quat;
  quat.setFromEulerYXZ(0, t.rotationY, 0);
  const Vec3 scl(1, 1, 1);
  Mat4 out;
  out.compose(pos, quat, scl);
  return out;
}

// gizmoTransform.ts:39-50 — decompose → euler YXZ; x/z from the drag (non-finite → 0), y
// PINNED to benchY, rotationY = euler.y (non-finite → prevRotationY). A stray axis can never
// lift a part off the bench or tilt it.
PartTransform transformFromMatrix(const Mat4& m, double benchY, double prevRotationY) {
  Vec3 pos;
  Quat quat;
  Vec3 scl;
  m.decompose(pos, quat, scl);
  const EulerYXZ euler = eulerYXZFromQuaternion(quat);
  const double x = std::isfinite(pos.x) ? pos.x : 0;
  const double z = std::isfinite(pos.z) ? pos.z : 0;
  const double rotationY = std::isfinite(euler.y) ? euler.y : prevRotationY;
  PartTransform out;
  out.position = {x, benchY, z};
  out.rotationY = rotationY;
  return out;
}

}  // namespace cryo::app::workshop
