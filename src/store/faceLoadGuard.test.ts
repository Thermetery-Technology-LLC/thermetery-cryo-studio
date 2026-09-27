// ============================================================================================
// E14 / M2 acceptance (ix) — the per-source `face` key on the web.
//
// Two claims, and they are deliberately different claims:
//   1. PRESERVATION. A non-default `face` round-trips byte-for-byte through parse → save. It
//      costs the web nothing: `sanitizeLoadMap` builds `{ ...source, x, y, w, d, power }`
//      (designValidation.ts:79) so unknown per-source keys survive, and `designFile.ts` emits
//      `load: snapshot.plate.load` wholesale. D-E14-6 claimed this; this file verifies it
//      rather than trusting it.
//   2. REFUSAL. The web must NOT execute it. `src/engine/plate/voxelize.ts`'s findLoadedCells is
//      the bit-exact twin of the native walk and IS executed by forward.ts / solveFor.ts, so a
//      preserved-but-ignored face would be silently solved on the plate BOTTOM — a wrong answer,
//      strictly worse than a refusal (D-E14-20). An explicit '-z' is the engine's own identity
//      face and therefore still executes, mirroring the native D-E14-10 rule.
// ============================================================================================
import { describe, expect, it } from 'vitest';

import type { LoadMap, TriangleMesh } from '../engine/types';
import {
  parseDesignFile,
  serializeDesignFile,
  type DesignSaveSnapshot,
  type ParsedDesign,
} from './designFile';
import {
  defaultPlateChannelsUI,
  defaultSolveForUiState,
  derivePlateInput,
  selectFaceLoadBlock,
  type PlateInputState,
  type PlateSelectorState,
} from './plateInput';
import { defaultMeshImportSettings } from './plateMeshState';

const MESH: TriangleMesh = {
  positions: new Float32Array([0, 0, 0, 0.01, 0, 0, 0, 0.01, 0]),
};

function loadWith(face?: string): LoadMap {
  const source: Record<string, unknown> = {
    x: 0.004,
    y: 0.004,
    w: 0.004,
    d: 0.004,
    power: 100,
    label: 'ic-left',
  };
  if (face !== undefined) source.face = face;
  return { sources: [source] } as unknown as LoadMap;
}

function plateState(load: LoadMap): PlateInputState {
  return {
    mesh: MESH,
    material: { name: 'Copper', k: 390 },
    hCoolant: 5000,
    TcoolantMode: 'manual',
    TcoolantManual: 300,
    wettedMode: 'allExceptBase',
    voxelSize: 0.001,
    load,
    channels: defaultPlateChannelsUI(),
    floodLevel: 0.5,
    floodVaporH: 0,
    solveFor: defaultSolveForUiState(),
  };
}

function selectorState(load: LoadMap): PlateSelectorState {
  return { nodes: [], cycleResult: null, plate: plateState(load) };
}

function saveSnapshot(load: LoadMap): DesignSaveSnapshot {
  return {
    nodes: [],
    edges: [],
    ambient: { T: 298.15, relHumidity: 0.45 },
    workshop: { transforms: {}, routes: {} },
    plate: {
      material: { name: 'Copper', k: 390 },
      hCoolant: 5000,
      TcoolantMode: 'manual',
      TcoolantManual: 300,
      wettedMode: 'allExceptBase',
      floodLevel: 0.5,
      floodVaporH: 0,
      voxelSize: 0.001,
      load,
      meshName: null,
      meshImport: defaultMeshImportSettings(),
      channels: defaultPlateChannelsUI(),
    },
  } as unknown as DesignSaveSnapshot;
}

function parsed(json: string): ParsedDesign {
  const result = parseDesignFile(json);
  expect(result.ok, result.ok ? undefined : result.error).toBe(true);
  if (!result.ok) throw new Error(result.error);
  return result.design;
}

describe('E14 (D-E14-6): the per-source face key round-trips through the web', () => {
  it.each(['-x', '+x', '-y', '+y', '-z', '+z'])(
    'preserves face "%s" byte-for-byte through parse → save',
    (face) => {
      const json = serializeDesignFile(saveSnapshot(loadWith(face)));
      expect(json).toContain(`"face": "${face}"`);
      const design = parsed(json);
      expect(design.plate.values.load!.sources[0]).toMatchObject({ face });
      // save → load → save is byte-identical: the key is neither dropped nor re-ordered.
      const rebuilt = saveSnapshot(design.plate.values.load!);
      expect(serializeDesignFile(rebuilt)).toBe(json);
    },
  );

  it('emits NO face key for an untagged source (pre-E14 designs stay byte-identical)', () => {
    const json = serializeDesignFile(saveSnapshot(loadWith()));
    expect(json.includes('"face"')).toBe(false);
    expect(parsed(json).plate.values.load!.sources[0]).not.toHaveProperty('face');
  });
});

describe('E14 (D-E14-20): the web REFUSES to execute a face it cannot honour', () => {
  it('marks the plate input unexecutable with a named reason for every non-default face', () => {
    for (const face of ['-x', '+x', '-y', '+y', '+z']) {
      const reason = selectFaceLoadBlock(loadWith(face));
      expect(reason, `face ${face}`).not.toBeNull();
      expect(reason).toContain(face);
      expect(reason).toContain('ic-left');
      expect(reason).toContain('native');
      expect(derivePlateInput(selectorState(loadWith(face))), `face ${face}`).toBeNull();
    }
  });

  it('does NOT refuse an untagged source, nor an explicit "-z" (the identity face, D-E14-10)', () => {
    expect(selectFaceLoadBlock(loadWith())).toBeNull();
    expect(selectFaceLoadBlock(loadWith('-z'))).toBeNull();
    const untagged = derivePlateInput(selectorState(loadWith()));
    const negZ = derivePlateInput(selectorState(loadWith('-z')));
    expect(untagged).not.toBeNull();
    expect(negZ).not.toBeNull();
    // The two spellings lower to the same SOLVE. The '-z' string itself rides through on the
    // raw source (the web preserves every unknown per-source key and its findLoadedCells twin
    // never reads it), which is exactly the preserve-but-ignore contract; strip it and the two
    // engine inputs are identical — the web mirror of the native "same load authored two ways
    // agrees" rule.
    const strip = (input: unknown) =>
      JSON.stringify(input, (key, value) => (key === 'face' ? undefined : value));
    expect(strip(negZ)).toBe(strip(untagged));
  });

  it('names every blocked source, not just the first', () => {
    const load = {
      sources: [
        { x: 0, y: 0, w: 0.004, d: 0.004, power: 40, label: 'ic-left', face: '-x' },
        { x: 0, y: 0, w: 0.004, d: 0.004, power: 40, label: 'ic-right', face: '+x' },
        { x: 0, y: 0, w: 0.004, d: 0.004, power: 20, label: 'plain' },
      ],
    } as unknown as LoadMap;
    const reason = selectFaceLoadBlock(load)!;
    expect(reason).toContain('ic-left (-x)');
    expect(reason).toContain('ic-right (+x)');
    expect(reason).not.toContain('plain');
  });

  it('ignores a malformed face value rather than refusing on it', () => {
    // A non-string `face` never reached the native reader either (it leaves the optional
    // absent), so the web must not refuse a design the engine would happily solve.
    const load = {
      sources: [{ x: 0, y: 0, w: 0.004, d: 0.004, power: 40, label: 'odd', face: 7 }],
    } as unknown as LoadMap;
    expect(selectFaceLoadBlock(load)).toBeNull();
  });
});
