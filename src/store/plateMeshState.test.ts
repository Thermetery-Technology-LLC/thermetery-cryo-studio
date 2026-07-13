import { describe, expect, it } from 'vitest';
import type { PlateSimResult, TriangleMesh } from '../engine/types';
import {
  defaultMeshImportSettings,
  deriveImportedMesh,
  importPlateMeshState,
  meshBoundsOf,
  replacePlateMesh,
  sanitizeMeshImport,
  updatePlateMeshImport,
  type MeshImportSettings,
  type PlateResultPresentationProvenance,
  type PlateMeshTransitionState,
} from './plateMeshState';

/** A compact welded box: 12 triangles over 8 repeated corner coordinates. */
function box(
  ox: number,
  oy: number,
  oz: number,
  sx: number,
  sy: number,
  sz: number,
): number[] {
  const corners: Record<string, [number, number, number]> = {
    '000': [ox, oy, oz],
    '100': [ox + sx, oy, oz],
    '010': [ox, oy + sy, oz],
    '110': [ox + sx, oy + sy, oz],
    '001': [ox, oy, oz + sz],
    '101': [ox + sx, oy, oz + sz],
    '011': [ox, oy + sy, oz + sz],
    '111': [ox + sx, oy + sy, oz + sz],
  };
  const triangles: [string, string, string][] = [
    ['000', '100', '110'],
    ['000', '110', '010'],
    ['001', '011', '111'],
    ['001', '111', '101'],
    ['000', '001', '101'],
    ['000', '101', '100'],
    ['010', '110', '111'],
    ['010', '111', '011'],
    ['000', '010', '011'],
    ['000', '011', '001'],
    ['100', '101', '111'],
    ['100', '111', '110'],
  ];
  const positions: number[] = [];
  for (const triangle of triangles) {
    for (const corner of triangle) positions.push(...corners[corner]);
  }
  return positions;
}

const BOX_A = { origin: [0, 0, 0] as const, size: [0.01, 0.02, 0.03] as const };
const BOX_B = { origin: [1, 0, 0] as const, size: [0.04, 0.05, 0.06] as const };

function twoBoxes(): TriangleMesh {
  return {
    positions: new Float32Array([
      ...box(...BOX_A.origin, ...BOX_A.size),
      ...box(...BOX_B.origin, ...BOX_B.size),
    ]),
  };
}

const solvedResult: PlateSimResult = {
  ok: true,
  grid: { nx: 1, ny: 1, nz: 1, dx: 0.001, origin: [0, 0, 0] },
  solid: new Uint8Array([1]),
  T: new Float32Array([280]),
  Tmax: 280,
  TmaxLocation: [0, 0, 0],
  TbaseAvg: 280,
  Rjc: 0.1,
  totalPower: 10,
  wettedArea: 0.001,
  energyBalance: { Qin: 10, Qout: 10, relError: 0 },
  iterations: 1,
  residual: 0,
  warnings: [],
};

const solvedProvenance: PlateResultPresentationProvenance = {
  loadSources: [{ x: 0, y: 0, w: 0.01, d: 0.01, power: 10, label: 'solved source' }],
  channelsCorrelation: 'kandlikar',
  channelCycleContext: { loopId: 'loop-1', loopQevap: 10, txvSuperheat: 6 },
};

interface TestPlateState extends PlateMeshTransitionState {
  running: boolean;
  progress: { pct: number | null; note: string } | null;
  marker: { readonly id: 'preserve-me' };
}

const marker = { id: 'preserve-me' } as const;

function state(overrides: Partial<TestPlateState> = {}): TestPlateState {
  return {
    mesh: null,
    material: { name: 'Copper', k: 390 },
    hCoolant: 6000,
    TcoolantMode: 'manual',
    TcoolantManual: 253.15,
    wettedMode: 'internalChannels',
    voxelSize: 0.001,
    load: { sources: [] },
    channels: {
      enabled: false,
      source: 'fromCycle',
      refrigerantManual: null,
      mdotManual: 0.005,
      inletPressureManual: 2e5,
      inletQualityManual: 0.2,
      inlet: null,
      outlet: null,
      correlation: 'gungorWinterton',
    },
    floodLevel: 0.5,
    floodVaporH: 0,
    meshName: null,
    meshTriangles: 0,
    meshBounds: null,
    result: null,
    resultPresentationProvenance: null,
    expectedMeshName: null,
    meshImport: defaultMeshImportSettings(),
    rawImport: null,
    bodies: null,
    running: false,
    progress: null,
    marker,
    ...overrides,
  };
}

describe('sanitizeMeshImport', () => {
  it('adopts valid fields and filters hidden-body indices without rewriting their order', () => {
    expect(
      sanitizeMeshImport({
        loadFace: '+x',
        center: true,
        hiddenBodies: [7, -1, 2.5, 0, 9999, 10000, Number.NaN, '3'],
      }),
    ).toEqual({ loadFace: '+x', center: true, hiddenBodies: [7, 0, 9999] });
  });

  it('falls back field by field for a malformed or non-object value', () => {
    expect(sanitizeMeshImport(null)).toEqual(defaultMeshImportSettings());
    expect(
      sanitizeMeshImport({ loadFace: 'sideways', center: 1, hiddenBodies: 'all' }),
    ).toEqual(defaultMeshImportSettings());
  });
});

describe('deriveImportedMesh', () => {
  it('rotates before splitting/hiding and centers from visible bounds while translating every body', () => {
    const { bodies, merged } = deriveImportedMesh(twoBoxes(), {
      loadFace: '-y',
      center: true,
      hiddenBodies: [1],
    });

    expect(bodies).toHaveLength(2);
    expect(merged).not.toBeNull();
    expect(merged!.positions.length / 9).toBe(12);
    const visible = meshBoundsOf(merged!);
    expect((visible[0][0] + visible[1][0]) / 2).toBeCloseTo(0, 5);
    expect((visible[0][1] + visible[1][1]) / 2).toBeCloseTo(0, 5);
    expect(visible[0][2]).toBeCloseTo(0, 5);
    expect(visible[1][0] - visible[0][0]).toBeCloseTo(BOX_A.size[0], 5);
    expect(visible[1][1] - visible[0][1]).toBeCloseTo(BOX_A.size[2], 5);
    expect(visible[1][2] - visible[0][2]).toBeCloseTo(BOX_A.size[1], 5);

    // Hidden B did not affect centering, but receives A's post-rotation offset.
    const hidden = meshBoundsOf(bodies[1]);
    expect(hidden[0][0]).toBeCloseTo(0.995, 4);
    expect(hidden[1][0]).toBeCloseTo(1.035, 4);
    expect(hidden[0][1]).toBeCloseTo(-0.045, 4);
    expect(hidden[1][1]).toBeCloseTo(0.015, 4);
    expect(hidden[0][2]).toBeCloseTo(0, 5);
    expect(hidden[1][2]).toBeCloseTo(0.05, 4);
  });

  it('keeps component order and negative zero when the derivation has no translation', () => {
    const raw = twoBoxes();
    raw.positions[2] = -0;
    const { bodies, merged } = deriveImportedMesh(raw, defaultMeshImportSettings());

    expect(bodies).toHaveLength(2);
    expect(merged).not.toBeNull();
    expect(merged!.positions.length / 9).toBe(24);
    expect(Object.is(bodies[0].positions[2], -0)).toBe(true);
    expect(meshBoundsOf(bodies[0])[1][0]).toBeCloseTo(0.01, 5);
    expect(meshBoundsOf(bodies[1])[0][0]).toBeCloseTo(1, 5);
  });
});

describe('replacePlateMesh', () => {
  it('adopts a non-import mesh, clears import/result state and resolves a matching name hint', () => {
    const imported = twoBoxes();
    const sample: TriangleMesh = {
      positions: new Float32Array(box(2, 3, 4, 0.02, 0.03, 0.04)),
    };
    const before = state({
      mesh: imported,
      meshName: 'old.stl',
      meshTriangles: 24,
      meshBounds: meshBoundsOf(imported),
      result: solvedResult,
      resultPresentationProvenance: solvedProvenance,
      expectedMeshName: 'sample',
      meshImport: { loadFace: '+x', center: true, hiddenBodies: [1] },
      rawImport: imported,
      bodies: [imported],
      running: true,
      progress: { pct: 0.5, note: 'keep runtime metadata' },
    });

    const next = replacePlateMesh(before, sample, 'sample');

    expect(next.mesh).toBe(sample);
    expect(next.meshName).toBe('sample');
    expect(next.meshTriangles).toBe(12);
    expect(next.meshBounds).toEqual(meshBoundsOf(sample));
    expect(next.result).toBeNull();
    expect(next.resultPresentationProvenance).toBeNull();
    expect(next.rawImport).toBeNull();
    expect(next.bodies).toBeNull();
    expect(next.meshImport).toEqual(defaultMeshImportSettings());
    expect(next.expectedMeshName).toBeNull();
    expect(next.running).toBe(true);
    expect(next.progress).toBe(before.progress);
    expect(next.marker).toBe(marker);
    expect(next.material).toBe(before.material);
  });

  it('uses zero/null descriptors for a cleared mesh and preserves an unmatched hint', () => {
    const next = replacePlateMesh(
      state({
        result: solvedResult,
        resultPresentationProvenance: solvedProvenance,
        expectedMeshName: 'expected.stl',
      }),
      null,
      null,
    );
    expect(next.mesh).toBeNull();
    expect(next.meshTriangles).toBe(0);
    expect(next.meshBounds).toBeNull();
    expect(next.result).toBeNull();
    expect(next.resultPresentationProvenance).toBeNull();
    expect(next.expectedMeshName).toBe('expected.stl');
  });
});

describe('importPlateMeshState', () => {
  const saved: MeshImportSettings = { loadFace: '+z', center: false, hiddenBodies: [1] };

  it('keeps saved settings for the expected file and clears the expectation', () => {
    const raw = twoBoxes();
    const before = state({
      meshName: 'old.stl',
      expectedMeshName: 'expected.stl',
      meshImport: saved,
      result: solvedResult,
      resultPresentationProvenance: solvedProvenance,
      running: true,
    });
    const next = importPlateMeshState(before, raw, 'expected.stl');

    expect(next.rawImport).toBe(raw);
    expect(next.meshName).toBe('expected.stl');
    expect(next.meshImport).toBe(saved);
    expect(next.expectedMeshName).toBeNull();
    expect(next.bodies).toHaveLength(2);
    expect(next.meshTriangles).toBe(12);
    expect(next.result).toBeNull();
    expect(next.resultPresentationProvenance).toBeNull();
    expect(next.running).toBe(true);
    expect(next.marker).toBe(marker);
  });

  it('keeps saved settings for the current file without clearing a different expectation', () => {
    const next = importPlateMeshState(
      state({
        meshName: 'current.stl',
        expectedMeshName: 'expected.stl',
        meshImport: saved,
      }),
      twoBoxes(),
      'current.stl',
    );

    expect(next.meshImport).toBe(saved);
    expect(next.expectedMeshName).toBe('expected.stl');
    expect(next.meshTriangles).toBe(12);
  });

  it('resets settings for a different file while retaining the unresolved expectation', () => {
    const next = importPlateMeshState(
      state({
        meshName: 'current.stl',
        expectedMeshName: 'expected.stl',
        meshImport: saved,
      }),
      twoBoxes(),
      'different.stl',
    );

    expect(next.meshImport).toEqual(defaultMeshImportSettings());
    expect(next.expectedMeshName).toBe('expected.stl');
    expect(next.meshTriangles).toBe(24);
  });
});

describe('updatePlateMeshImport', () => {
  it('stores a sanitized patch without touching geometry or a result when no raw import exists', () => {
    const sample: TriangleMesh = {
      positions: new Float32Array(box(0, 0, 0, 0.02, 0.02, 0.02)),
    };
    const bounds = meshBoundsOf(sample);
    const before = state({
      mesh: sample,
      meshName: 'sample',
      meshTriangles: 12,
      meshBounds: bounds,
      result: solvedResult,
      resultPresentationProvenance: solvedProvenance,
      running: true,
    });
    const next = updatePlateMeshImport(before, {
      loadFace: '+x',
      center: true,
      hiddenBodies: [0, -1, 10000],
    });

    expect(next.meshImport).toEqual({ loadFace: '+x', center: true, hiddenBodies: [0] });
    expect(next.mesh).toBe(sample);
    expect(next.meshBounds).toBe(bounds);
    expect(next.meshTriangles).toBe(12);
    expect(next.result).toBe(solvedResult);
    expect(next.resultPresentationProvenance).toBe(solvedProvenance);
    expect(next.bodies).toBeNull();
    expect(next.running).toBe(true);
    expect(next.marker).toBe(marker);
  });

  it('re-derives a live raw import, resets its result and preserves unrelated state', () => {
    const raw = twoBoxes();
    const imported = importPlateMeshState(state(), raw, 'part.stl');
    const before: TestPlateState = {
      ...imported,
      result: solvedResult,
      resultPresentationProvenance: solvedProvenance,
    };
    const next = updatePlateMeshImport(before, { hiddenBodies: [1] });

    expect(next.rawImport).toBe(raw);
    expect(next.meshImport.hiddenBodies).toEqual([1]);
    expect(next.bodies).toHaveLength(2);
    expect(next.meshTriangles).toBe(12);
    expect(next.meshBounds?.[1][0]).toBe(Math.fround(BOX_A.size[0]));
    expect(next.result).toBeNull();
    expect(next.resultPresentationProvenance).toBeNull();
    expect(next.marker).toBe(marker);
    expect(next.material).toBe(before.material);
  });

  it('keeps ghost bodies but emits zero/null solve descriptors when every body is hidden', () => {
    const raw = twoBoxes();
    const imported = importPlateMeshState(state(), raw, 'part.stl');
    const next = updatePlateMeshImport(
      {
        ...imported,
        result: solvedResult,
        resultPresentationProvenance: solvedProvenance,
      },
      { hiddenBodies: [0, 1] },
    );

    expect(next.rawImport).toBe(raw);
    expect(next.bodies).toHaveLength(2);
    expect(next.mesh).toBeNull();
    expect(next.meshTriangles).toBe(0);
    expect(next.meshBounds).toBeNull();
    expect(next.result).toBeNull();
    expect(next.resultPresentationProvenance).toBeNull();
  });
});
