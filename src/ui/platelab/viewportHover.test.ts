/**
 * Pick→cell→format tests for the 3D surface-voxel hover readout (D-V4-5).
 *
 * The three.js raycast (instanceId) is exercised in the browser; this pins the
 * WebGL-free remainder: instance→cell mapping, the finite-temperature guard,
 * and the byte-exact tooltip string (shared fmtMm/fmtT formatters — the native
 * ImGui tooltip must assemble the identical string).
 */
import { describe, expect, it } from 'vitest';
import { fmtMm, fmtT } from '../units';
import { voxelHoverReadout, type VoxelHoverSource } from './viewportHover';

// Three instances → cells 5, 2, 9. Instance 1's cell is a void (NaN T).
const source: VoxelHoverSource = {
  surfaceIndices: [5, 2, 9],
  worldCenters: new Float64Array([
    0.001, 0.002, 0.003, // instance 0 → 1 mm, 2 mm, 3 mm
    0.0015, 0.0, 0.0005, // instance 1 → 1.5 mm, 0 mm, 0.5 mm
    0.01, 0.02, 0.03, // instance 2 → 10 mm, 20 mm, 30 mm
  ]),
};
const T = new Float32Array(10).fill(NaN);
T[5] = 350; // instance 0 → 76.85 °C
T[9] = 300; // instance 2 → 26.85 °C
// T[2] stays NaN → instance 1 is a void hit.

describe('voxelHoverReadout', () => {
  it('maps an instance to its cell, temperature, and world center', () => {
    const readout = voxelHoverReadout(0, source, T);
    expect(readout).not.toBeNull();
    expect(readout!.cellIndex).toBe(5);
    expect(readout!.tempK).toBe(350);
    expect(readout!.world).toEqual([0.001, 0.002, 0.003]);
  });

  it('formats the tooltip byte-exactly (positions in mm, temperature in °C)', () => {
    // Pinned literal so a formatter or separator drift is caught here as well as
    // by the byte-verbatim native mirror.
    expect(voxelHoverReadout(0, source, T)!.label).toBe('x 1 mm, y 2 mm, z 3 mm → 76.85 °C');
    // Cross-check the composition reuses the shared units formatters.
    expect(voxelHoverReadout(2, source, T)!.label).toBe(
      `x ${fmtMm(0.01, 1)}, y ${fmtMm(0.02, 1)}, z ${fmtMm(0.03, 1)} → ${fmtT(300, 2)}`,
    );
  });

  it('returns null for a void (non-finite temperature) cell', () => {
    expect(voxelHoverReadout(1, source, T)).toBeNull();
  });

  it('returns null for an out-of-range or non-integer instance (stale mesh / miss)', () => {
    expect(voxelHoverReadout(-1, source, T)).toBeNull();
    expect(voxelHoverReadout(3, source, T)).toBeNull();
    expect(voxelHoverReadout(0.5, source, T)).toBeNull();
  });
});
