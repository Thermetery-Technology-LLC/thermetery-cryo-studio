import { describe, expect, it } from 'vitest';

import type { PlateSimResult, TriangleMesh } from '../engine/types';
import { planDesignAdoption } from './designAdoption';
import type { ParsedDesign } from './designFile';
import { defaultPartData, type PartNode } from './graphTypes';
import { defaultPlateChannelsUI, defaultSolveForUiState, type PlateInputState } from './plateInput';
import {
  defaultMeshImportSettings,
  meshBoundsOf,
  type PlateMeshSessionState,
} from './plateMeshState';

interface TestPlate extends PlateInputState, PlateMeshSessionState {
  running: boolean;
  progress: { pct: number | null; note: string } | null;
}

function triangle(offset = 0): TriangleMesh {
  return {
    positions: new Float32Array([
      offset, 0, 0,
      offset + 1, 0, 0,
      offset, 1, 0,
    ]),
  };
}

function plate(overrides: Partial<TestPlate> = {}): TestPlate {
  const mesh = triangle();
  return {
    mesh,
    material: { name: 'Copper', k: 390 },
    hCoolant: 6000,
    TcoolantMode: 'manual',
    TcoolantManual: 260,
    wettedMode: 'internalChannels',
    voxelSize: 0.001,
    load: { sources: [{ x: 0, y: 0, w: 1, d: 1, power: 100 }] },
    channels: defaultPlateChannelsUI(),
    floodLevel: 0.5,
    floodVaporH: 75,
    solveFor: defaultSolveForUiState(),
    meshName: 'session.stl',
    meshTriangles: 1,
    meshBounds: meshBoundsOf(mesh),
    result: { ok: true } as PlateSimResult,
    resultPresentationProvenance: {
      loadSources: [{ x: 0, y: 0, w: 1, d: 1, power: 100 }],
      channelsCorrelation: null,
      channelCycleContext: null,
      bathFluid: null,
      poolFromCycle: false,
      jetRequested: false,
      jetOverride: null,
    },
    expectedMeshName: 'old-hint.stl',
    meshImport: defaultMeshImportSettings(),
    rawImport: mesh,
    bodies: [mesh],
    running: true,
    progress: { pct: 12, note: 'old job' },
    ...overrides,
  };
}

function node(id: string): PartNode {
  return {
    id,
    type: 'compressor',
    position: { x: 0, y: 0 },
    data: defaultPartData('compressor'),
  };
}

function design(overrides: Partial<ParsedDesign> = {}): ParsedDesign {
  return {
    version: 5,
    nodes: [node('compressor-7')],
    edges: [],
    ambientPatch: {},
    workshop: { transforms: {}, routes: {} },
    plate: {
      // The parser always supplies canonical zero even when the key was absent.
      values: { floodVaporH: 0 },
      channels: { present: false },
      meshImport: { present: false },
      meshName: null,
    },
    ...overrides,
  };
}

describe('planDesignAdoption', () => {
  it('plans all store resets, ambient fallback, node observation, and workshop selection reset', () => {
    const currentPlate = plate();
    const parsed = design({
      ambientPatch: { T: 310 },
      workshop: {
        transforms: {
          'compressor-7': { position: [1, 2, 3], rotationY: 0.25 },
        },
        routes: {},
      },
    });
    const plan = planDesignAdoption(parsed, {
      ambient: { T: 295, relHumidity: 0.4 },
      plate: currentPlate,
    });

    expect(plan.appPatch.nodes).toBe(parsed.nodes);
    expect(plan.appPatch.edges).toBe(parsed.edges);
    expect(plan.observedNodes).toBe(parsed.nodes);
    expect(plan.appPatch.ambient).toEqual({ T: 310, relHumidity: 0.4 });
    expect(plan.appPatch.cycleResult).toBeNull();
    expect(plan.appPatch.cycleStale).toBe(false);
    expect(plan.appPatch.compileErrors).toEqual([]);
    expect(plan.appPatch.selectedNodeId).toBeNull();
    expect(plan.workshopPatch).toEqual({
      transforms: parsed.workshop.transforms,
      routes: parsed.workshop.routes,
      selected: null,
      pendingPort: null,
    });
    expect('collisions' in plan.workshopPatch).toBe(false);
  });

  it('is a pure plan: it mutates neither the parsed design nor current session', () => {
    const currentPlate = plate();
    const parsed = design({
      plate: {
        values: { hCoolant: 4321, floodVaporH: 0 },
        channels: { present: false },
        meshImport: { present: false },
        meshName: 'other.stl',
      },
    });
    const currentSnapshot = structuredClone(currentPlate);
    const parsedSnapshot = structuredClone(parsed);

    const plan = planDesignAdoption(parsed, {
      ambient: { T: 295, relHumidity: 0.4 },
      plate: currentPlate,
    });

    expect(currentPlate).toEqual(currentSnapshot);
    expect(parsed).toEqual(parsedSnapshot);
    expect(plan.appPatch.plate).not.toBe(currentPlate);
    expect(plan.appPatch.plate.hCoolant).toBe(4321);
    expect(plan.appPatch.plate.floodVaporH).toBe(0);
  });

  it('keeps absent channels but adopts a present sanitized channel value', () => {
    const seededChannels = {
      ...defaultPlateChannelsUI(),
      enabled: true,
      mdotManual: 0.009,
    };
    const currentPlate = plate({ channels: seededChannels });

    const absent = planDesignAdoption(design(), {
      ambient: { T: 295, relHumidity: 0.4 },
      plate: currentPlate,
    });
    expect(absent.appPatch.plate.channels).toBe(seededChannels);

    const replacement = {
      ...defaultPlateChannelsUI(),
      source: 'manual' as const,
      refrigerantManual: 'R290',
    };
    const present = planDesignAdoption(
      design({
        plate: {
          values: { floodVaporH: 0 },
          channels: { present: true, value: replacement },
          meshImport: { present: false },
          meshName: null,
        },
      }),
      { ambient: { T: 295, relHumidity: 0.4 }, plate: currentPlate },
    );
    expect(present.appPatch.plate.channels).toBe(replacement);
  });

  it('keeps session geometry and settings when meshImport is absent while clearing the result', () => {
    const currentPlate = plate();
    const plan = planDesignAdoption(
      design({
        plate: {
          values: { material: { name: 'Aluminum', k: 205 }, floodVaporH: 0 },
          channels: { present: false },
          meshImport: { present: false },
          meshName: 'design.stl',
        },
      }),
      { ambient: { T: 295, relHumidity: 0.4 }, plate: currentPlate },
    );
    const next = plan.appPatch.plate;

    expect(next.material).toEqual({ name: 'Aluminum', k: 205 });
    expect(next.meshImport).toBe(currentPlate.meshImport);
    expect(next.mesh).toBe(currentPlate.mesh);
    expect(next.rawImport).toBe(currentPlate.rawImport);
    expect(next.bodies).toBe(currentPlate.bodies);
    expect(next.meshBounds).toBe(currentPlate.meshBounds);
    expect(next.meshTriangles).toBe(1);
    expect(next.meshName).toBe('session.stl');
    expect(next.expectedMeshName).toBe('design.stl');
    expect(next.result).toBeNull();
    expect(next.resultPresentationProvenance).toBeNull();
    expect(next.running).toBe(true);
    expect(next.progress).toEqual({ pct: 12, note: 'old job' });
  });

  it('does not rederive equal present settings and clears a missing/matching mesh hint', () => {
    const currentPlate = plate();
    const equalWithDifferentKeyOrder = {
      hiddenBodies: [],
      center: false,
      loadFace: '-z' as const,
    };
    for (const fileMeshName of [null, 'session.stl']) {
      const plan = planDesignAdoption(
        design({
          plate: {
            values: { floodVaporH: 0 },
            channels: { present: false },
            meshImport: { present: true, value: equalWithDifferentKeyOrder },
            meshName: fileMeshName,
          },
        }),
        { ambient: { T: 295, relHumidity: 0.4 }, plate: currentPlate },
      );
      expect(plan.appPatch.plate.mesh).toBe(currentPlate.mesh);
      expect(plan.appPatch.plate.bodies).toBe(currentPlate.bodies);
      expect(plan.appPatch.plate.meshBounds).toBe(currentPlate.meshBounds);
      expect(plan.appPatch.plate.expectedMeshName).toBeNull();
    }
  });

  it('rederives a live raw import exactly when present settings change', () => {
    const currentPlate = plate();
    const nextSettings = { loadFace: '-z' as const, center: false, hiddenBodies: [0] };
    const plan = planDesignAdoption(
      design({
        plate: {
          values: { floodVaporH: 0 },
          channels: { present: false },
          meshImport: { present: true, value: nextSettings },
          meshName: 'session.stl',
        },
      }),
      { ambient: { T: 295, relHumidity: 0.4 }, plate: currentPlate },
    );
    const next = plan.appPatch.plate;

    expect(next.meshImport).toBe(nextSettings);
    expect(next.rawImport).toBe(currentPlate.rawImport);
    expect(next.mesh).toBeNull();
    expect(next.meshTriangles).toBe(0);
    expect(next.meshBounds).toBeNull();
    expect(next.bodies).not.toBe(currentPlate.bodies);
    expect(next.bodies).toHaveLength(1);
    expect(next.result).toBeNull();
    expect(next.resultPresentationProvenance).toBeNull();
  });

  it('adopts changed settings without touching geometry when no raw import is live', () => {
    const sessionMesh = triangle(10);
    const currentPlate = plate({
      mesh: sessionMesh,
      meshName: 'sample',
      meshTriangles: 1,
      meshBounds: meshBoundsOf(sessionMesh),
      rawImport: null,
      bodies: null,
    });
    const nextSettings = { loadFace: '+z' as const, center: true, hiddenBodies: [4] };
    const plan = planDesignAdoption(
      design({
        plate: {
          values: { floodVaporH: 0 },
          channels: { present: false },
          meshImport: { present: true, value: nextSettings },
          meshName: 'expected.stl',
        },
      }),
      { ambient: { T: 295, relHumidity: 0.4 }, plate: currentPlate },
    );

    expect(plan.appPatch.plate.meshImport).toBe(nextSettings);
    expect(plan.appPatch.plate.mesh).toBe(sessionMesh);
    expect(plan.appPatch.plate.meshBounds).toBe(currentPlate.meshBounds);
    expect(plan.appPatch.plate.meshTriangles).toBe(1);
    expect(plan.appPatch.plate.expectedMeshName).toBe('expected.stl');
  });

  it('is load-authoritative for the opaque transient block and the cell-cap overrides', () => {
    const transientBlock = { durationS: 60, step: { dtMaxS: 0.5 } };

    // Present: a native-authored plate.transient rides through a web load→save unread so a
    // native → web → native trip is content-preserving (D-E9-7). It is a SIBLING of `values` on
    // ParsedPlateSection, not a member of it, so the spread in planDesignAdoption cannot carry
    // it — the explicit assignment is the only thing that does.
    const adopted = planDesignAdoption(
      design({
        plate: {
          values: { floodVaporH: 0, maxTotalCells: 1_200_000, maxSolidCells: 900_000 },
          channels: { present: false },
          meshImport: { present: false },
          meshName: null,
          transientRaw: transientBlock,
        },
      }),
      { ambient: { T: 295, relHumidity: 0.4 }, plate: plate() },
    );
    expect(adopted.appPatch.plate.transientRaw).toBe(transientBlock);
    expect(adopted.appPatch.plate.maxTotalCells).toBe(1_200_000);
    expect(adopted.appPatch.plate.maxSolidCells).toBe(900_000);

    // Absent: load is authoritative BOTH ways — a stale block or cap from the prior session must
    // CLEAR, since the spread only overwrites keys the design actually carries.
    const cleared = planDesignAdoption(design(), {
      ambient: { T: 295, relHumidity: 0.4 },
      plate: plate({
        transientRaw: transientBlock,
        maxTotalCells: 1_200_000,
        maxSolidCells: 900_000,
      }),
    });
    expect(cleared.appPatch.plate.transientRaw).toBeUndefined();
    expect(cleared.appPatch.plate.maxTotalCells).toBeUndefined();
    expect(cleared.appPatch.plate.maxSolidCells).toBeUndefined();
  });

  it('E13 (D-E13-19): sourceBodies / interfaces / loop are load-authoritative BOTH ways (adopt by reference, absent clears)', () => {
    // The two-die P1 fixture's arrays, inlined; the native app authors and executes
    // these, the web only carries them. Siblings of `values` on ParsedPlateSection, so the spread
    // cannot carry them — the three explicit assignments are the only thing that does.
    const sourceBodies = [
      { id: 'gpu-0', x: 0.012, y: 0.015, w: 0.016, d: 0.03, h: 0.002, power: 100, material: { name: 'silicon', k: 150 } },
      { id: 'gpu-1', x: 0.032, y: 0.015, w: 0.016, d: 0.03, h: 0.002, power: 100, material: { name: 'silicon', k: 150 } },
    ];
    const interfaces = [
      { a: 'gpu-0', b: 'plate', resistance: 5, timThicknessMm: 0.05, timK: 4 },
      { a: 'gpu-1', b: 'plate', resistance: 5, timThicknessMm: 0.2, timK: 4 },
    ];
    const loop = { enabled: true, branches: 2, stationsPerBranch: 2 };

    // Present: adopted BY REFERENCE (never copied or interpreted).
    const adopted = planDesignAdoption(
      design({
        plate: {
          values: { floodVaporH: 0 },
          channels: { present: false },
          meshImport: { present: false },
          meshName: null,
          sourceBodiesRaw: sourceBodies,
          interfacesRaw: interfaces,
          loopRaw: loop,
        },
      }),
      { ambient: { T: 295, relHumidity: 0.4 }, plate: plate() },
    );
    expect(adopted.appPatch.plate.sourceBodiesRaw).toBe(sourceBodies);
    expect(adopted.appPatch.plate.interfacesRaw).toBe(interfaces);
    expect(adopted.appPatch.plate.loopRaw).toBe(loop);

    // Absent: a stale block from the prior session must CLEAR — bodies are plate geometry and
    // would otherwise inherit onto a different plate.
    const cleared = planDesignAdoption(design(), {
      ambient: { T: 295, relHumidity: 0.4 },
      plate: plate({ sourceBodiesRaw: sourceBodies, interfacesRaw: interfaces, loopRaw: loop }),
    });
    expect(cleared.appPatch.plate.sourceBodiesRaw).toBeUndefined();
    expect(cleared.appPatch.plate.interfacesRaw).toBeUndefined();
    expect(cleared.appPatch.plate.loopRaw).toBeUndefined();
  });

  it('E12beta (D-E12-3): the jet array is load-authoritative BOTH ways (adopts, and clears a stale one)', () => {
    const authored = {
      jets: 36,
      nozzleDiameter: 2e-3,
      pitch: 10e-3,
      standoff: 8e-3,
      target: { x: 0, y: 0, w: 0.06, d: 0.06 },
      drive: 'nozzleVelocity' as const,
      nozzleVelocity: 1,
      volumetricFlow: 1e-5,
    };
    // A design that CARRIES an array installs it.
    const adopted = planDesignAdoption(
      design({
        plate: {
          values: { floodVaporH: 0, jet: authored },
          channels: { present: false },
          meshImport: { present: false },
          meshName: null,
        },
      }),
      { ambient: { T: 295, relHumidity: 0.4 }, plate: plate() },
    );
    expect(adopted.appPatch.plate.jet).toEqual(authored);

    // A design WITHOUT one clears the session's array — it must never ride onto a different
    // plate, where its footprint means something else entirely (the ihsBlock rule).
    const cleared = planDesignAdoption(design(), {
      ambient: { T: 295, relHumidity: 0.4 },
      plate: plate({ jet: authored }),
    });
    expect(cleared.appPatch.plate.jet).toBeUndefined();
  });
});


it('E16 load replaces raw discretization and clears it for a legacy design', () => {
  const parsed = design();
  const raw = { version: 1, mode: 'adaptive', future: ['preserved'] };
  parsed.plate.discretizationRaw = raw;
  const context = { ambient: { T: 298, relHumidity: 0.5 }, plate: plate() };
  const adopted = planDesignAdoption(parsed, context).appPatch.plate;
  expect(adopted.discretizationRaw).toEqual(raw);
  const legacy = planDesignAdoption(design(), { ...context, plate: adopted }).appPatch.plate;
  expect(legacy.discretizationRaw).toBeUndefined();
});
