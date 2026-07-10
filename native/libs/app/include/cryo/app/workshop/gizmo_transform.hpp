// ============================================================================================
// cryo/app/workshop/gizmo_transform.hpp — 1:1 mirror of src/ui/workshop/scene/
// gizmoTransform.ts (50 lines). N8.0 [F] contract; lane U1a implements
// src/workshop/gizmo_transform.cpp.
//
// Pinned semantics:
//   matrixFromTransform(t): Mat4.compose(position, quatFromEulerYXZ(0, t.rotationY, 0),
//     scale (1,1,1)).
//   transformFromMatrix(m, benchY, prevRotationY): decompose; euler = YXZ from quaternion;
//     x/z from the drag (non-finite → 0), y PINNED to benchY, rotationY = euler.y
//     (non-finite → prevRotationY). A stray axis can never lift a part off the bench or
//     tilt it.
// ============================================================================================
#pragma once

#include "cryo/app/vec_math.hpp"
#include "cryo/app/workshop_state.hpp"

namespace cryo::app::workshop {

Mat4 matrixFromTransform(const PartTransform& t);
PartTransform transformFromMatrix(const Mat4& m, double benchY, double prevRotationY);

}  // namespace cryo::app::workshop
