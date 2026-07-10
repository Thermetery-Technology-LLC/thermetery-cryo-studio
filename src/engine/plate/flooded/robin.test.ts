/**
 * E4/P2 M1 — buildFloodedRobin classification truth table on a tiny synthetic
 * grid. Pure math, no voxelization: cells are addressed directly by linear
 * index c = i + nx·(j + ny·k) on a 2×2×nz grid with dx chosen so the pinned
 * ties are exact in binary floating point.
 */
import { describe, expect, it } from 'vitest';
import { buildFloodedRobin, classifySubmerged, floodedZLevel } from './robin';

const TSAT = 250;

/** Linear cell index on a 2×2 XY grid. */
function cell(i: number, j: number, k: number): number {
  return i + 2 * (j + 2 * k);
}

describe('floodedZLevel', () => {
  it('spans the SOLID z-extent, not the full domain', () => {
    // Solid layers k = 2..3 at dx = 0.5: bottom 1.0, top 2.0.
    expect(floodedZLevel(2, 3, 0.5, 0)).toBe(1.0);
    expect(floodedZLevel(2, 3, 0.5, 1)).toBe(2.0);
    expect(floodedZLevel(2, 3, 0.5, 0.5)).toBe(1.5);
  });
});

describe('buildFloodedRobin — classification truth table (2×2×2 solid, dx = 1)', () => {
  // One wetted face per layer: cell (0,0,0) and cell (0,0,1).
  const wetted = [cell(0, 0, 0), cell(0, 0, 1)];
  const hFace = Float64Array.from([100, 200]);

  it('level 0 → nothing submerged; vaporH 0 → empty robin set', () => {
    const robin = buildFloodedRobin({
      nx: 2, ny: 2, dx: 1, wetted, kminSolid: 0, kmaxSolid: 1,
      floodLevel: 0, floodVaporH: 0, Tsat: TSAT, hFace,
    });
    expect(robin).toEqual([]);
  });

  it('level 0 with vaporH > 0 → every face present with h = vaporH at Tsat', () => {
    const robin = buildFloodedRobin({
      nx: 2, ny: 2, dx: 1, wetted, kminSolid: 0, kmaxSolid: 1,
      floodLevel: 0, floodVaporH: 7, Tsat: TSAT, hFace,
    });
    expect(robin).toEqual([
      { cell: wetted[0], h: 7, Tf: TSAT },
      { cell: wetted[1], h: 7, Tf: TSAT },
    ]);
  });

  it('level 1 → everything submerged with the per-face h at Tsat', () => {
    const robin = buildFloodedRobin({
      nx: 2, ny: 2, dx: 1, wetted, kminSolid: 0, kmaxSolid: 1,
      floodLevel: 1, floodVaporH: 7, Tsat: TSAT, hFace,
    });
    expect(robin).toEqual([
      { cell: wetted[0], h: 100, Tf: TSAT },
      { cell: wetted[1], h: 200, Tf: TSAT },
    ]);
  });

  it('exact zc == zLevel tie → submerged (liquid)', () => {
    // zLevel = 0 + 0.25·(2 − 0) = 0.5 exactly; cell k=0 has zc = 0.5 → tie →
    // liquid. Cell k=1 (zc = 1.5) stays above.
    const zLevel = floodedZLevel(0, 1, 1, 0.25);
    expect(zLevel).toBe(0.5);
    const sub = classifySubmerged(2, 2, 1, wetted, zLevel);
    expect(Array.from(sub)).toEqual([1, 0]);
    const robin = buildFloodedRobin({
      nx: 2, ny: 2, dx: 1, wetted, kminSolid: 0, kmaxSolid: 1,
      floodLevel: 0.25, floodVaporH: 0, Tsat: TSAT, hFace,
    });
    // Above-level face absent at vaporH 0; the tie face carries its hFace.
    expect(robin).toEqual([{ cell: wetted[0], h: 100, Tf: TSAT }]);
  });

  it('above-level faces: absent at vaporH 0, present with h = vaporH when > 0', () => {
    const common = {
      nx: 2, ny: 2, dx: 1, wetted, kminSolid: 0, kmaxSolid: 1,
      floodLevel: 0.5, Tsat: TSAT, hFace,
    };
    // zLevel = 1.0: k=0 (zc 0.5) submerged, k=1 (zc 1.5) above.
    const adiabatic = buildFloodedRobin({ ...common, floodVaporH: 0 });
    expect(adiabatic).toEqual([{ cell: wetted[0], h: 100, Tf: TSAT }]);
    const vapor = buildFloodedRobin({ ...common, floodVaporH: 12.5 });
    expect(vapor).toEqual([
      { cell: wetted[0], h: 100, Tf: TSAT },
      { cell: wetted[1], h: 12.5, Tf: TSAT },
    ]);
  });

  it('submerged face with hFace === 0 emits NO entry (subcooled-face rule)', () => {
    const robin = buildFloodedRobin({
      nx: 2, ny: 2, dx: 1, wetted, kminSolid: 0, kmaxSolid: 1,
      floodLevel: 1, floodVaporH: 40, Tsat: TSAT, hFace: Float64Array.from([0, 50]),
    });
    expect(robin).toEqual([{ cell: wetted[1], h: 50, Tf: TSAT }]);
  });

  it('non-zero kminSolid: the level spans only the solid extent', () => {
    // Solid k = 2..3 at dx = 0.5 → zBottom 1.0, zTop 2.0; level 0.5 → 1.5.
    // Cell k=2: zc = 1.25 → submerged; cell k=3: zc = 1.75 → above.
    const w = [cell(1, 1, 2), cell(1, 1, 3)];
    const robin = buildFloodedRobin({
      nx: 2, ny: 2, dx: 0.5, wetted: w, kminSolid: 2, kmaxSolid: 3,
      floodLevel: 0.5, floodVaporH: 0, Tsat: TSAT, hFace: Float64Array.from([33, 44]),
    });
    expect(robin).toEqual([{ cell: w[0], h: 33, Tf: TSAT }]);
  });
});
