/**
 * E17 W1 — the web freeze guard: the two lists, the refusals and their resets.
 *
 * These test the web's own behaviour (ruling 45 forbids only new tests of native behaviour or of
 * repository documents under src/). Native-written cases that no file under validation/designs/
 * provides are small inline objects here; nothing under native/ is read (step W2 removes such
 * reads).
 */
import { readdirSync, readFileSync } from 'node:fs';
import { join } from 'node:path';
import { beforeEach, describe, expect, it, vi } from 'vitest';

const engine = vi.hoisted(() => ({ getEngine: vi.fn() }));
vi.mock('../engine/worker/client', () => ({ getEngine: engine.getEngine }));

import type { TriangleMesh } from '../engine/types';
import { useAppStore } from './appStore';
import { demos } from './demos';
import { setEngineAvailability } from './engineCoordinator';
import { analyzeDesignForFreeze, hasContent } from './freezeGuard';
import {
  describeFreezePaths,
  selectCycleRunFreezeBlock,
  selectPlateIgnoredNote,
  selectPlateRunFreezeBlock,
  selectSaveFreezeBlock,
  type FreezeGuard,
} from './freezeGuardSelectors';
import { useWorkshopStore } from './workshopStore';

const DESIGNS_DIR = join(process.cwd(), 'validation', 'designs');
const INITIAL_APP = useAppStore.getState();
const INITIAL_WORKSHOP = useWorkshopStore.getState();

beforeEach(() => {
  useAppStore.setState(INITIAL_APP, true);
  useWorkshopStore.setState(INITIAL_WORKSHOP, true);
  engine.getEngine.mockReset();
  engine.getEngine.mockImplementation(() => {
    throw new Error('the engine must not be reached by a refused run');
  });
});

function readDesign(name: string): string {
  return readFileSync(join(DESIGNS_DIR, name), 'utf8');
}

/** Lists as plain arrays, for readable equality. */
function lists(guard: FreezeGuard) {
  return {
    graphDropped: [...guard.graph.dropped],
    plateDropped: [...guard.plate.dropped],
    notSolved: [...guard.plate.notSolved],
  };
}

const NONE = { graphDropped: [], plateDropped: [], notSolved: [] };

/** A small v5 design as the desktop app writes one: a cap tube loop and a channel plate. */
function nativeDesign(patch: {
  captube?: Record<string, unknown>;
  plate?: Record<string, unknown>;
  channels?: Record<string, unknown>;
  top?: Record<string, unknown>;
  version?: number;
} = {}): string {
  return JSON.stringify({
    version: patch.version ?? 5,
    app: 'cryo-studio',
    nodes: [
      {
        id: 'comp',
        type: 'compressor',
        position: { x: 0, y: 0 },
        data: { kind: 'compressor', refrigerant: 'R290', displacement: 1.2e-5, speed: 48 },
      },
      {
        id: 'ct',
        type: 'captube',
        position: { x: 100, y: 0 },
        data: { kind: 'captube', diameter: 1.1e-3, length: 2.0, ...patch.captube },
      },
    ],
    edges: [{ id: 'e1', source: 'comp', target: 'ct' }],
    ambient: { T: 300, relHumidity: 0.4 },
    workshop: { transforms: {}, routes: {} },
    plate: {
      material: { name: 'Copper', k: 390 },
      hCoolant: 6000,
      wettedMode: 'internalChannels',
      voxelSize: 0.001,
      load: { sources: [{ x: 0.01, y: 0.01, w: 0.02, d: 0.02, power: 150, label: 'die' }] },
      meshName: 'plate.stl',
      channels: { enabled: true, source: 'manual', phase: 'singlePhase', inletTemperature: 295, ...patch.channels },
      ...patch.plate,
    },
    ...patch.top,
  });
}

function triangleMesh(): TriangleMesh {
  return { positions: new Float32Array([0, 0, 0, 0.01, 0, 0, 0, 0.02, 0]) };
}

function load(json: string): void {
  const result = useAppStore.getState().loadDesign(json);
  expect(result).toEqual({ ok: true });
}

describe('freeze guard — table over every design under validation/designs/', () => {
  // A false alarm or a miss shows as a diff of this table. A new file must be added to it.
  const EXPECTED: Record<string, ReturnType<typeof lists>> = {
    'cpu-evap-import.design.json': NONE,
    'demo1-r290-chiller.json': NONE,
    'demo2-cascade.json': NONE,
    'minimal-v1.json': NONE,
    'native-workshop-edited.design.json': NONE,
    'plate-e0-sample-200w.design.json': NONE,
    'plate-e1-sample-r134a.design.json': NONE,
    'plate-e9-transient-gpu.design.json': {
      graphDropped: [],
      plateDropped: [],
      notSolved: ['plate.load.sources[0].powerProfile'],
    },
    'plate-flooded.design.json': NONE,
    'plate-generated-serpentine.design.json': {
      graphDropped: [],
      plateDropped: ['plate.generator'],
      notSolved: [],
    },
    'segmented-suction-v4.json': NONE,
  };

  it('covers exactly the files in the directory', () => {
    const files = readdirSync(DESIGNS_DIR).filter((name) => name.endsWith('.json')).sort();
    expect(files).toEqual(Object.keys(EXPECTED).sort());
  });

  for (const [name, expected] of Object.entries(EXPECTED)) {
    it(`${name} gives the pinned lists`, () => {
      expect(lists(analyzeDesignForFreeze(readDesign(name)))).toEqual(expected);
    });
  }
});

describe('freeze guard — a design the web wrote itself is never refused', () => {
  function expectUnrefused(guard: FreezeGuard): void {
    expect(lists(guard)).toEqual(NONE);
    expect(selectSaveFreezeBlock(guard)).toBeNull();
    expect(selectCycleRunFreezeBlock(guard)).toBeNull();
    expect(selectPlateRunFreezeBlock(guard)).toBeNull();
    expect(selectPlateIgnoredNote(guard)).toBeNull();
  }

  for (const demo of demos) {
    it(`demo ${demo.id}, serialized by the web and loaded, gives empty lists`, () => {
      useAppStore.getState().setGraph(structuredClone(demo.nodes), structuredClone(demo.edges));
      const json = useAppStore.getState().serializeDesign();
      expectUnrefused(analyzeDesignForFreeze(json));
      load(json);
      expectUnrefused(useAppStore.getState().freezeGuard);
    });
  }

  const INSIDE_THE_SET = [
    'cpu-evap-import.design.json',
    'demo1-r290-chiller.json',
    'demo2-cascade.json',
    'minimal-v1.json',
    'native-workshop-edited.design.json',
    'plate-e0-sample-200w.design.json',
    'plate-e1-sample-r134a.design.json',
    'plate-flooded.design.json',
    'segmented-suction-v4.json',
  ];
  for (const name of INSIDE_THE_SET) {
    it(`${name} loads unrefused, and its web save loads unrefused too`, () => {
      load(readDesign(name));
      expectUnrefused(useAppStore.getState().freezeGuard);
      const saved = useAppStore.getState().serializeDesign();
      expectUnrefused(analyzeDesignForFreeze(saved));
    });
  }

  it('React Flow view state on the web\'s own nodes is not content', () => {
    useAppStore.getState().setGraph(structuredClone(demos[0].nodes), structuredClone(demos[0].edges));
    const saved = JSON.parse(useAppStore.getState().serializeDesign()) as {
      nodes: Array<Record<string, unknown>>;
    };
    for (const node of saved.nodes) {
      Object.assign(node, {
        measured: { width: 120, height: 48 },
        selected: false,
        dragging: false,
        width: 120,
        height: 48,
      });
    }
    expectUnrefused(analyzeDesignForFreeze(JSON.stringify(saved)));
  });

  it('keys the web writes but omits at their default are not dropped', () => {
    const json = nativeDesign({
      plate: {
        floodVaporH: 0,
        jet: {
          jets: 4,
          nozzleDiameter: 0.001,
          pitch: 0.004,
          standoff: 0.002,
          target: { x: 0, y: 0, w: 0.01, d: 0.01 },
          nozzleVelocity: 2,
          fromCycle: false,
        },
      },
      channels: {
        phase: 'twoPhase',
        inletTemperature: 290,
        bathFamily: 'nucleatePool',
        bathFluid: 'Nitrogen',
        bathLoop: 'open',
      },
    });
    const withFloodedFalse = JSON.parse(json) as { nodes: Array<{ data: Record<string, unknown> }> };
    withFloodedFalse.nodes.push({
      id: 'cp',
      type: 'coldplate',
      position: { x: 0, y: 0 },
      data: { kind: 'coldplate', Q: 100, flooded: false },
    } as never);
    expectUnrefused(analyzeDesignForFreeze(JSON.stringify(withFloodedFalse)));
  });

  it('null, an empty object and an empty array are not content', () => {
    expect(hasContent(null)).toBe(false);
    expect(hasContent({})).toBe(false);
    expect(hasContent([])).toBe(false);
    expect(hasContent({ a: null, b: [] })).toBe(false);
    expect(hasContent(0)).toBe(true);
    const json = nativeDesign({
      plate: { generator: null, geometry: {}, sourceBodies: [], interfaces: [] },
      top: { futureTopLevel: [] },
    });
    expectUnrefused(analyzeDesignForFreeze(json));
  });
});

describe('freeze guard — native-written content', () => {
  it('a generated plate (plate.generator) refuses plate Run and Save', () => {
    const guard = analyzeDesignForFreeze(readDesign('plate-generated-serpentine.design.json'));
    expect(selectPlateRunFreezeBlock(guard)).toContain('plate.generator');
    expect(selectSaveFreezeBlock(guard)).toContain('plate.generator');
    expect(selectCycleRunFreezeBlock(guard)).toBeNull();
  });

  it('a channel coolant (plate.channels.fluid) is dropped on the plate side', () => {
    const guard = analyzeDesignForFreeze(
      nativeDesign({ channels: { fluid: { kind: 'incomp', name: 'MEG', massFraction: 0.3 } } }),
    );
    expect(lists(guard)).toEqual({
      graphDropped: [],
      plateDropped: ['plate.channels.fluid'],
      notSolved: [],
    });
    expect(selectPlateRunFreezeBlock(guard)).toContain('plate.channels.fluid');
    expect(selectCycleRunFreezeBlock(guard)).toBeNull();
  });

  it('a cap tube with lengthHX is dropped on the graph side, matched by node id', () => {
    const guard = analyzeDesignForFreeze(nativeDesign({ captube: { lengthHX: 0.8 } }));
    expect(lists(guard)).toEqual({
      graphDropped: ['nodes[ct].data.lengthHX'],
      plateDropped: [],
      notSolved: [],
    });
    expect(selectCycleRunFreezeBlock(guard)).toContain('nodes[ct].data.lengthHX');
    expect(selectSaveFreezeBlock(guard)).toContain('nodes[ct].data.lengthHX');
    expect(selectPlateRunFreezeBlock(guard)).toBeNull();
  });

  it('an embedded geometry and unknown top-level, edge-line and ambient keys are caught by path', () => {
    const design = JSON.parse(
      nativeDesign({
        plate: { geometry: { version: 1, positions: [0, 0, 0, 1, 0, 0, 0, 1, 0] } },
        top: { futureTopLevel: { a: 1 } },
      }),
    ) as Record<string, unknown> & { edges: Array<Record<string, unknown>>; ambient: Record<string, unknown> };
    design.edges[0].data = { line: { length: 1, innerDiameter: 0.006, bendCount: 0, futureLineKey: 2 } };
    design.ambient.pressure = 101325;
    const guard = analyzeDesignForFreeze(JSON.stringify(design));
    expect(lists(guard)).toEqual({
      graphDropped: ['edges[e1].data.line.futureLineKey', 'ambient.pressure', 'futureTopLevel'],
      plateDropped: ['plate.geometry'],
      notSolved: [],
    });
  });

  it('source bodies and interfaces are kept but not solved, and refuse plate Run only', () => {
    const guard = analyzeDesignForFreeze(
      nativeDesign({
        plate: {
          sourceBodies: [{ id: 'b1', x: 0, y: 0, w: 0.01, d: 0.01, h: 0.001, power: 80 }],
          interfaces: [{ a: 'b1', b: 'plate', resistance: 1e-5 }],
        },
      }),
    );
    expect(lists(guard)).toEqual({
      graphDropped: [],
      plateDropped: [],
      notSolved: ['plate.sourceBodies', 'plate.interfaces'],
    });
    expect(selectPlateRunFreezeBlock(guard)).toBe(
      'Plate run is refused: this design carries plate.sourceBodies and plate.interfaces, which ' +
        'the web does not solve (it solves only load.sources), so it would run with part of its ' +
        'heat or none. Open the design in the desktop app to run it.',
    );
    expect(selectSaveFreezeBlock(guard)).toBeNull();
    expect(selectCycleRunFreezeBlock(guard)).toBeNull();
    expect(selectPlateIgnoredNote(guard)).toBeNull();
  });

  it('a loop, a transient block and a powerProfile are listed, not refused', () => {
    const design = JSON.parse(
      nativeDesign({
        plate: {
          loop: { enabled: true, branches: 2, stationsPerBranch: 4 },
          transient: { durationS: 10, step: { dtMaxS: 0.5 }, frames: { keepPeak: true } },
        },
      }),
    ) as { plate: { load: { sources: Array<Record<string, unknown>> } } };
    design.plate.load.sources[0].powerProfile = {
      breakpoints: [
        { tS: 0, powerW: 100 },
        { tS: 5, powerW: 200 },
      ],
    };
    const guard = analyzeDesignForFreeze(JSON.stringify(design));
    expect(lists(guard)).toEqual({
      graphDropped: [],
      plateDropped: [],
      notSolved: ['plate.loop', 'plate.transient', 'plate.load.sources[0].powerProfile'],
    });
    expect(selectPlateRunFreezeBlock(guard)).toBeNull();
    expect(selectSaveFreezeBlock(guard)).toBeNull();
    expect(selectPlateIgnoredNote(guard)).toBe(
      'This design carries plate.loop, plate.transient, plate.load.sources[0].powerProfile; this ' +
        'app does not use them (it runs one plate, steady state).',
    );
  });

  it('a version-1 file has no dropped list, whatever keys it carries', () => {
    const guard = analyzeDesignForFreeze(
      nativeDesign({
        version: 1,
        captube: { lengthHX: 0.8 },
        plate: { generator: { kind: 'coldPlate' } },
        top: { futureTopLevel: 1 },
      }),
    );
    expect(lists(guard)).toEqual(NONE);
  });

  it('a file the web cannot parse gives empty lists', () => {
    expect(lists(analyzeDesignForFreeze('{ not json'))).toEqual(NONE);
    expect(lists(analyzeDesignForFreeze('{"app":"other","nodes":[],"edges":[]}'))).toEqual(NONE);
  });
});

describe('freeze guard — refusal messages', () => {
  const many: FreezeGuard = {
    graph: { dropped: ['nodes[ct].data.lengthHX', 'futureTopLevel'], notSolved: [] },
    plate: { dropped: ['plate.generator', 'plate.geometry', 'plate.channels.fluid'], notSolved: [] },
  };

  it('names up to three paths and how many more there are', () => {
    expect(describeFreezePaths(['a'])).toBe('a');
    expect(describeFreezePaths(['a', 'b', 'c'])).toBe('a, b, c');
    expect(describeFreezePaths(['a', 'b', 'c', 'd', 'e'])).toBe('a, b, c and 2 more');
  });

  it('Save', () => {
    expect(selectSaveFreezeBlock(many)).toBe(
      'Save is refused: this design carries content the web app does not model ' +
        '(nodes[ct].data.lengthHX, futureTopLevel, plate.generator and 2 more). A save here ' +
        'would remove them from the file. Open the design in the desktop app to edit and save it.',
    );
  });

  it('Run (cycle)', () => {
    expect(selectCycleRunFreezeBlock(many)).toBe(
      'Run is refused: this design carries cycle content the web app does not model ' +
        '(nodes[ct].data.lengthHX, futureTopLevel), so the web would solve a different system ' +
        'than the file describes. Open the design in the desktop app to run it.',
    );
  });

  it('Run plate sim', () => {
    const guard: FreezeGuard = {
      graph: many.graph,
      plate: { dropped: ['plate.generator'], notSolved: ['plate.sourceBodies', 'plate.loop'] },
    };
    expect(selectPlateRunFreezeBlock(guard)).toBe(
      'Plate run is refused: this design carries plate content the web app does not model ' +
        '(plate.generator), so the web would solve a different plate than the file describes; ' +
        'this design carries plate.sourceBodies, which the web does not solve (it solves only ' +
        'load.sources), so it would run with part of its heat or none. Open the design in the ' +
        'desktop app to run it.',
    );
    expect(selectPlateIgnoredNote(guard)).toBe(
      'This design carries plate.loop; this app does not use it (it runs one plate, steady state).',
    );
  });

  it('an absent guard (a one-slice harness) refuses nothing', () => {
    expect(selectSaveFreezeBlock(undefined)).toBeNull();
    expect(selectCycleRunFreezeBlock(undefined)).toBeNull();
    expect(selectPlateRunFreezeBlock(undefined)).toBeNull();
    expect(selectPlateIgnoredNote(undefined)).toBeNull();
  });
});

describe('freeze guard — store wiring', () => {
  it('a load replaces both sides', () => {
    load(nativeDesign({ captube: { lengthHX: 0.8 }, plate: { generator: { kind: 'coldPlate' } } }));
    expect(lists(useAppStore.getState().freezeGuard)).toEqual({
      graphDropped: ['nodes[ct].data.lengthHX'],
      plateDropped: ['plate.generator'],
      notSolved: [],
    });
    load(readDesign('demo1-r290-chiller.json'));
    expect(lists(useAppStore.getState().freezeGuard)).toEqual(NONE);
  });

  it('the lists come from the file alone, never from the session mesh', () => {
    useAppStore.getState().setPlateMesh(triangleMesh(), 'plate.stl');
    load(readDesign('plate-generated-serpentine.design.json'));
    const state = useAppStore.getState();
    expect(state.plate.mesh).not.toBeNull(); // the web keeps the session mesh on load
    expect(lists(state.freezeGuard).plateDropped).toEqual(['plate.generator']);
  });

  it('a demo (setGraph) clears the graph side and keeps the plate side', () => {
    load(nativeDesign({ captube: { lengthHX: 0.8 }, channels: { fluid: { kind: 'coolprop', name: 'Water' } } }));
    const demo = demos[0];
    useAppStore.getState().setGraph(structuredClone(demo.nodes), structuredClone(demo.edges));
    expect(lists(useAppStore.getState().freezeGuard)).toEqual({
      graphDropped: [],
      plateDropped: ['plate.channels.fluid'],
      notSolved: [],
    });
  });

  it('a plate preset clears the plate side and keeps the graph side', () => {
    load(
      nativeDesign({
        captube: { lengthHX: 0.8 },
        plate: { generator: { kind: 'coldPlate' }, loop: { enabled: true } },
      }),
    );
    useAppStore.getState().loadPlateDesignPreset('ln2-pot');
    expect(lists(useAppStore.getState().freezeGuard)).toEqual({
      graphDropped: ['nodes[ct].data.lengthHX'],
      plateDropped: [],
      notSolved: [],
    });
  });

  it('serializeDesign refuses when called directly', () => {
    load(readDesign('plate-generated-serpentine.design.json'));
    expect(() => useAppStore.getState().serializeDesign()).toThrow(
      'Save is refused: this design carries content the web app does not model (plate.generator).',
    );
  });

  it('runCycle refuses when called directly, before compiling or reaching the engine', async () => {
    load(nativeDesign({ captube: { lengthHX: 0.8 } }));
    await useAppStore.getState().runCycle();
    const state = useAppStore.getState();
    expect(state.cycleResult?.ok).toBe(false);
    expect(state.cycleResult?.error).toBe(selectCycleRunFreezeBlock(state.freezeGuard));
    expect(state.compileErrors).toEqual([]);
    expect(engine.getEngine).not.toHaveBeenCalled();
  });

  it('runPlate refuses a generated plate when called directly, with a mesh in the session', async () => {
    useAppStore.getState().setPlateMesh(triangleMesh(), 'plate.stl');
    load(readDesign('plate-generated-serpentine.design.json'));
    await useAppStore.getState().runPlate();
    const state = useAppStore.getState();
    expect(state.plate.result?.ok).toBe(false);
    expect(state.plate.result?.error).toBe(selectPlateRunFreezeBlock(state.freezeGuard));
    expect(state.plate.result?.error).toContain('plate.generator');
    expect(engine.getEngine).not.toHaveBeenCalled();
  });

  it('runPlate refuses source bodies when called directly', async () => {
    useAppStore.getState().setPlateMesh(triangleMesh(), 'plate.stl');
    load(nativeDesign({ plate: { sourceBodies: [{ id: 'b1', power: 80 }] } }));
    await useAppStore.getState().runPlate();
    expect(useAppStore.getState().plate.result?.error).toContain('plate.sourceBodies');
    expect(engine.getEngine).not.toHaveBeenCalled();
  });

  it('the discretization and face-load refusals keep their place before the freeze refusal', async () => {
    useAppStore.getState().setPlateMesh(triangleMesh(), 'plate.stl');
    load(
      nativeDesign({
        plate: {
          generator: { kind: 'coldPlate' },
          load: { sources: [{ x: 0, y: 0, w: 0.01, d: 0.01, power: 50, label: 'side', face: '+x' }] },
        },
      }),
    );
    await useAppStore.getState().runPlate();
    expect(useAppStore.getState().plate.result?.error).toContain('Face-directed heat loads');

    load(
      nativeDesign({
        plate: { generator: { kind: 'coldPlate' }, discretization: { version: 1, mode: 'adaptive' } },
      }),
    );
    await useAppStore.getState().runPlate();
    const error = useAppStore.getState().plate.result?.error ?? '';
    expect(error).not.toContain('plate.generator');
    expect(error).not.toBe('');
  });

  it('a loop, a transient block and a powerProfile do not stop runPlate reaching the engine', async () => {
    useAppStore.getState().setPlateMesh(triangleMesh(), 'plate.stl');
    load(nativeDesign({ plate: { loop: { enabled: true }, transient: { durationS: 1 } } }));
    expect(selectPlateRunFreezeBlock(useAppStore.getState().freezeGuard)).toBeNull();
    useAppStore.setState({
      engineCoordinator: setEngineAvailability(useAppStore.getState().engineCoordinator, 'ready'),
    });
    engine.getEngine.mockImplementation(() => ({
      runPlate: () => Promise.reject(new Error('reached the engine')),
      runCoupledPlate: () => Promise.reject(new Error('reached the engine')),
    }));
    await useAppStore.getState().runPlate();
    expect(engine.getEngine).toHaveBeenCalled();
  });
});
