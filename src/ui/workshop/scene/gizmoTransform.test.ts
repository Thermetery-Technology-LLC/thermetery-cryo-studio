/**
 * Pure gizmo transform math (PLAN-v2 §2.5/§2.7). These are the testable core
 * of the drag pipeline: PartGizmo seeds a Matrix4 from the store transform,
 * PivotControls mutates it, and on drag end we decompose it back — snapping to
 * the bench-plane invariants (Y pinned to bench height, only Y rotation kept).
 */
import { describe, expect, it } from 'vitest';
import { Euler, Matrix4, Quaternion, Vector3 } from 'three';
import { matrixFromTransform, transformFromMatrix } from './gizmoTransform';
import type { PartTransform } from '../../../store/workshopStore';

const T = (position: [number, number, number], rotationY: number): PartTransform => ({
  position,
  rotationY,
});

describe('matrixFromTransform', () => {
  it('encodes position with no scale', () => {
    const m = matrixFromTransform(T([0.6, 0, -0.3], 0));
    const p = new Vector3();
    const q = new Quaternion();
    const s = new Vector3();
    m.decompose(p, q, s);
    expect(p.x).toBeCloseTo(0.6, 12);
    expect(p.y).toBeCloseTo(0, 12);
    expect(p.z).toBeCloseTo(-0.3, 12);
    expect(s.x).toBeCloseTo(1, 12);
    expect(s.y).toBeCloseTo(1, 12);
    expect(s.z).toBeCloseTo(1, 12);
  });

  it('encodes a pure Y rotation (no X/Z tilt)', () => {
    const m = matrixFromTransform(T([0, 0, 0], Math.PI / 3));
    const e = new Euler().setFromRotationMatrix(m, 'YXZ');
    expect(e.y).toBeCloseTo(Math.PI / 3, 10);
    expect(e.x).toBeCloseTo(0, 10);
    expect(e.z).toBeCloseTo(0, 10);
  });

  it('writes into the provided out matrix (no allocation)', () => {
    const out = new Matrix4();
    const ret = matrixFromTransform(T([1, 0, 2], 0), out);
    expect(ret).toBe(out);
  });
});

describe('transformFromMatrix', () => {
  it('round-trips a bench-plane transform', () => {
    const original = T([0.42, 0, -0.18], Math.PI / 4);
    const m = matrixFromTransform(original);
    const back = transformFromMatrix(m, 0, 0);
    expect(back.position[0]).toBeCloseTo(0.42, 10);
    expect(back.position[1]).toBeCloseTo(0, 12);
    expect(back.position[2]).toBeCloseTo(-0.18, 10);
    expect(back.rotationY).toBeCloseTo(Math.PI / 4, 10);
  });

  it('pins Y to the bench height even if the matrix carries a Y offset', () => {
    // Simulate a matrix that (wrongly) lifted the part off the bench.
    const m = new Matrix4().makeTranslation(0.5, 0.37, 0.25);
    const back = transformFromMatrix(m, 0, 0);
    expect(back.position[1]).toBe(0); // pinned to benchY, not 0.37
    expect(back.position[0]).toBeCloseTo(0.5, 12);
    expect(back.position[2]).toBeCloseTo(0.25, 12);
  });

  it('honours a non-zero bench height', () => {
    const m = new Matrix4().makeTranslation(0.1, 0.9, 0.2);
    const back = transformFromMatrix(m, 0.05, 0);
    expect(back.position[1]).toBe(0.05);
  });

  it('keeps only the Y component of a tilted rotation', () => {
    // A matrix rotated about X and Y — the gizmo should never produce this, but
    // if it did we must discard the tilt and keep the plane heading.
    const q = new Quaternion().setFromEuler(new Euler(0.3, Math.PI / 2, 0, 'YXZ'));
    const m = new Matrix4().compose(new Vector3(), q, new Vector3(1, 1, 1));
    const back = transformFromMatrix(m, 0, 0);
    expect(back.rotationY).toBeCloseTo(Math.PI / 2, 8);
  });

  it('falls back to previous rotation / bench Y on a non-finite matrix', () => {
    const m = new Matrix4();
    m.elements[12] = Number.NaN; // corrupt X translation
    const back = transformFromMatrix(m, 0.02, 1.23);
    expect(back.position[0]).toBe(0); // NaN X → 0
    expect(back.position[1]).toBe(0.02); // benchY
    expect(Number.isFinite(back.rotationY)).toBe(true);
  });
});
