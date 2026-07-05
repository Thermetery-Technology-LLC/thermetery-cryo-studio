/**
 * Pure transform math for the part gizmo (PLAN-v2 §2.5). Kept CoolProp-free
 * and R3F-free so it unit-tests in the node vitest env: only imports `three`
 * (pure JS). PartGizmo.tsx is the React/drei wrapper that feeds these the
 * PivotControls local matrix.
 *
 * A PartTransform is (bench-plane position, Y rotation). The gizmo constrains
 * dragging to the bench plane (XZ translate) + Y rotation, but we still
 * sanitize the committed value here — Y stays pinned to the part's original
 * bench height and only the Y component of the drag rotation is kept — so a
 * stray slider axis can never lift a part off the bench or tilt it.
 */
import { Euler, Matrix4, Quaternion, Vector3 } from 'three';
import type { PartTransform } from '../../../store/workshopStore';

// Scratch objects reused across calls — this module is only ever touched from
// the render thread (drag callbacks / effects), never concurrently.
const _pos = /* @__PURE__ */ new Vector3();
const _quat = /* @__PURE__ */ new Quaternion();
const _scl = /* @__PURE__ */ new Vector3();
const _euler = /* @__PURE__ */ new Euler(0, 0, 0, 'YXZ');

/** Build the local Matrix4 for a part transform (bench-plane pose, no scale). */
export function matrixFromTransform(t: PartTransform, out = new Matrix4()): Matrix4 {
  _pos.set(t.position[0], t.position[1], t.position[2]);
  _euler.set(0, t.rotationY, 0, 'YXZ');
  _quat.setFromEuler(_euler);
  _scl.set(1, 1, 1);
  return out.compose(_pos, _quat, _scl);
}

/**
 * Decompose a gizmo-produced local matrix back into a PartTransform, snapping
 * to the bench-plane invariants: X/Z come from the drag, Y is pinned to
 * `benchY` (the part's original height — the bench-plane constraint), and only
 * the rotation about Y is kept. Non-finite inputs fall back to `benchY` / the
 * previous rotation so a degenerate matrix can never poison the store.
 */
export function transformFromMatrix(
  m: Matrix4,
  benchY: number,
  prevRotationY: number,
): PartTransform {
  m.decompose(_pos, _quat, _scl);
  _euler.setFromQuaternion(_quat, 'YXZ');
  const x = Number.isFinite(_pos.x) ? _pos.x : 0;
  const z = Number.isFinite(_pos.z) ? _pos.z : 0;
  const rotationY = Number.isFinite(_euler.y) ? _euler.y : prevRotationY;
  return { position: [x, benchY, z], rotationY };
}
