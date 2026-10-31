import { describe, expect, it } from 'vitest';

import { jetChfMultiplier } from '../engine/plate/channels/jetChf';
import { FLOODED_JET_COUNT_MAX, type HeatSourceRect } from '../engine/types';
import {
  parseDesignFile,
  serializeDesignFile,
  type DesignSaveSnapshot,
  type ParsedDesign,
} from './designFile';
import { defaultPartData, type PartEdge, type PartNode } from './graphTypes';
import { defaultPlateChannelsUI, lowerJetUi, type PlateJetUI } from './plateInput';
import { defaultMeshImportSettings } from './plateMeshState';

function designJson(overrides: Record<string, unknown> = {}): string {
  return JSON.stringify({
    version: 5,
    app: 'cryo-studio',
    nodes: [],
    edges: [],
    ...overrides,
  });
}

function rawNode(
  kind: PartNode['data']['kind'],
  id: string,
  data: Record<string, unknown> = {},
): Record<string, unknown> {
  return {
    id,
    type: kind,
    position: { x: 10, y: 20 },
    data: { ...defaultPartData(kind), ...data },
  };
}

function parsed(json: string): ParsedDesign {
  const result = parseDesignFile(json);
  expect(result.ok, result.ok ? undefined : result.error).toBe(true);
  if (!result.ok) throw new Error(result.error);
  return result.design;
}

function saveSnapshot(overrides: Partial<DesignSaveSnapshot> = {}): DesignSaveSnapshot {
  return {
    nodes: [],
    edges: [],
    ambient: { T: 298.15, relHumidity: 0.45 },
    workshop: { transforms: {}, routes: {} },
    plate: {
      material: { name: 'Copper', k: 390 },
      hCoolant: 6000,
      TcoolantMode: 'fromCycle',
      TcoolantManual: 253.15,
      wettedMode: 'internalChannels',
      floodLevel: 0.5,
      floodVaporH: 0,
      voxelSize: 0.001,
      load: {
        sources: [
          { x: 0.015, y: 0.015, w: 0.03, d: 0.03, power: 400, label: 'die' },
        ],
      },
      meshName: null,
      meshImport: defaultMeshImportSettings(),
      channels: defaultPlateChannelsUI(),
    },
    ...overrides,
  };
}

describe('parseDesignFile envelope and graph sanitization', () => {
  it('rejects malformed JSON, non-design envelopes, and unsupported versions', () => {
    const malformed = parseDesignFile('{not json');
    expect(malformed.ok).toBe(false);
    if (!malformed.ok) expect(malformed.error.length).toBeGreaterThan(0);

    for (const value of [
      null,
      [],
      { app: 'other', nodes: [], edges: [] },
      { app: 'cryo-studio', nodes: {}, edges: [] },
      { app: 'cryo-studio', nodes: [], edges: {} },
    ]) {
      expect(parseDesignFile(JSON.stringify(value))).toEqual({
        ok: false,
        error: 'Not a Cryo Studio design file',
      });
    }

    for (const version of [0, 6, 999, -1, 4294967297]) {
      const result = parseDesignFile(designJson({ version }));
      expect(result).toEqual({
        ok: false,
        error: `Unsupported design file version ${version} (this build accepts 1-5)`,
      });
    }
  });

  it('defaults missing/non-numeric versions to v1 and truncates numeric tokens', () => {
    for (const version of [undefined, null, '5']) {
      const document: Record<string, unknown> = {
        app: 'cryobench',
        nodes: [],
        edges: [],
      };
      if (version !== undefined) document.version = version;
      expect(parsed(JSON.stringify(document)).version).toBe(1);
    }
    expect(parsed(designJson({ version: 5.9 })).version).toBe(5);
  });

  it('rejects malformed/unknown nodes with exact errors and normalizes modeled data', () => {
    expect(
      parseDesignFile(designJson({ nodes: [{ data: { kind: 'compressor' } }] })),
    ).toEqual({
      ok: false,
      error: 'Design file node #1 is malformed (missing string id)',
    });
    expect(
      parseDesignFile(
        designJson({ nodes: [{ id: 'reactor-7', data: { kind: 'reactor' } }] }),
      ),
    ).toEqual({
      ok: false,
      error: "Design file node 'reactor-7' has an unknown part kind ('reactor')",
    });

    const design = parsed(
      designJson({
        nodes: [
          {
            id: 'compressor-1',
            type: 'wrong-type-is-ignored',
            position: { x: 7, y: 'bad' },
            futureNode: 'discarded',
            data: {
              kind: 'compressor',
              refrigerant: 'R507A',
              speed: 'fast',
              displacement: null,
              refrigerantCharge: 250,
              futureNodeData: 'discarded',
            },
          },
          rawNode('coldplate', 'coldplate-2', { flooded: true }),
          rawNode('condenser', 'condenser-3', {
            mediumFlowCapacity: 'Infinity',
          }),
        ],
      }),
    );

    const compressor = design.nodes[0];
    const defaults = defaultPartData('compressor');
    expect(compressor.type).toBe('compressor');
    expect(compressor.position).toEqual({ x: 7, y: 0 });
    expect(compressor.data).toMatchObject({
      ...defaults,
      refrigerant: 'R507A',
      refrigerantCharge: 250,
    });
    expect(compressor.data.speed).toBe(defaults.speed);
    expect(compressor.data.displacement).toBe(defaults.displacement);
    expect('futureNode' in compressor).toBe(false);
    expect('futureNodeData' in compressor.data).toBe(false);
    expect((design.nodes[1].data as Record<string, unknown>).flooded).toBe(true);
    expect((design.nodes[2].data as Record<string, unknown>).mediumFlowCapacity).toBe(
      Number.POSITIVE_INFINITY,
    );
  });

  it.each(['heavy', 0, -50, Number.NaN, undefined])(
    'drops a non-positive/non-finite commanded charge (%s) through parse and re-save',
    (refrigerantCharge) => {
      const design = parsed(
        designJson({
          nodes: [rawNode('compressor', 'compressor-1', { refrigerantCharge })],
        }),
      );
      expect('refrigerantCharge' in design.nodes[0].data).toBe(false);

      const saved = JSON.parse(
        serializeDesignFile(saveSnapshot({ nodes: design.nodes })),
      ) as { nodes: Array<{ data: Record<string, unknown> }> };
      expect('refrigerantCharge' in saved.nodes[0].data).toBe(false);
    },
  );

  it('drops malformed/dangling edges and accepts primitive edge.data as no modeled data', () => {
    const nodes = [rawNode('compressor', 'a'), rawNode('condenser', 'b')];
    const design = parsed(
      designJson({
        nodes,
        edges: [
          { id: 'null', source: 'a', target: 'b', data: null },
          { id: 'string', source: 'a', target: 'b', data: 'junk' },
          { id: 'array', source: 'a', target: 'b', data: [] },
          { id: 'dangling', source: 'a', target: 'ghost' },
          { id: 7, source: 'a', target: 'b' },
        ],
      }),
    );

    expect(design.edges.map((edge) => edge.id)).toEqual(['null', 'string', 'array']);
    for (const edge of design.edges) expect('data' in edge).toBe(false);
  });

  it('keeps edge/data siblings while sanitizing line and segment policy', () => {
    const validSegments = [
      { length: 1, innerDiameter: 0.008, bendCount: 1, totalBendAngle: 1 },
      { length: 2, innerDiameter: 0.008, bendCount: 1, totalBendAngle: 2 },
    ];
    const line = {
      length: 3,
      innerDiameter: 0.008,
      bendCount: 2,
      totalBendAngle: 3,
      segments: validSegments,
      futureLineKey: 'discarded',
    };
    const design = parsed(
      designJson({
        nodes: [rawNode('compressor', 'a'), rawNode('condenser', 'b')],
        edges: [
          {
            id: 'good',
            source: 'a',
            target: 'b',
            futureEdgeKey: 'preserved',
            data: { futureDataKey: 'preserved', line },
          },
          {
            id: 'bad-segments',
            source: 'a',
            target: 'b',
            data: { line: { ...line, segments: [{ ...validSegments[0], length: 3 }] } },
          },
          {
            id: 'bad-line',
            source: 'a',
            target: 'b',
            data: { futureDataKey: 9, line: { length: -1 } },
          },
        ],
      }),
    );

    const good = design.edges[0] as PartEdge & { futureEdgeKey?: string };
    expect(good.futureEdgeKey).toBe('preserved');
    expect((good.data as Record<string, unknown>).futureDataKey).toBe('preserved');
    expect(good.data?.line?.segments).toEqual(validSegments);
    expect(Object.hasOwn(good.data?.line ?? {}, 'futureLineKey')).toBe(false);
    expect(design.edges[1].data?.line?.segments).toBeUndefined();
    expect(design.edges[1].data?.line).toMatchObject({
      length: 3,
      innerDiameter: 0.008,
      bendCount: 2,
    });
    expect(design.edges[2].data).toEqual({ futureDataKey: 9 });
  });
});

describe('parseDesignFile persisted-section presence', () => {
  it('distinguishes absent channels/meshImport from present malformed values', () => {
    const absent = parsed(designJson({ plate: {} })).plate;
    expect(absent.channels).toEqual({ present: false });
    expect(absent.meshImport).toEqual({ present: false });
    // Canonical absence is a real persisted value for this one field.
    expect(absent.values).toHaveProperty('floodVaporH', 0);

    const present = parsed(
      designJson({ plate: { channels: null, meshImport: null } }),
    ).plate;
    expect(present.channels).toEqual({
      present: true,
      value: defaultPlateChannelsUI(),
    });
    expect(present.meshImport).toEqual({
      present: true,
      value: defaultMeshImportSettings(),
    });
  });

  it('sanitizes plate/channel/import values and preserves only contracted extensions', () => {
    const design = parsed(
      designJson({
        futureTopLevel: 'discarded',
        plate: {
          futurePlateKey: 'discarded',
          hCoolant: 'bad',
          TcoolantMode: 'future-mode',
          floodVaporH: -5,
          load: {
            futureLoadPolicy: 'preserved',
            sources: [
              {
                x: 1,
                y: 2,
                w: 3,
                d: 4,
                power: 5,
                futureSourceKey: 'preserved',
              },
            ],
          },
          channels: {
            enabled: true,
            source: 'manual',
            refrigerantManual: 'R290',
            mdotManual: -1,
            inletPressureManual: 3e5,
            inletQualityManual: 2,
            inlet: { shape: 'box', min: [0, 0, 0], max: [1, 1, 1] },
            outlet: { shape: 'sphere', center: [2, 2, 2], radius: 0.1 },
            correlation: 'kandlikar',
          },
          meshImport: {
            loadFace: '+x',
            center: true,
            hiddenBodies: [0, -1, 2.5, 'x', 3],
          },
        },
      }),
    );

    expect(design.plate.values.hCoolant).toBeUndefined();
    expect(design.plate.values.TcoolantMode).toBe('fromCycle');
    expect(design.plate.values.floodVaporH).toBe(0);
    expect(design.plate.values.load).toEqual({
      futureLoadPolicy: 'preserved',
      sources: [
        {
          x: 1,
          y: 2,
          w: 3,
          d: 4,
          power: 5,
          futureSourceKey: 'preserved',
        },
      ],
    });
    expect('futurePlateKey' in design.plate.values).toBe(false);
    expect(design.plate.channels).toMatchObject({
      present: true,
      value: {
        enabled: true,
        source: 'manual',
        refrigerantManual: 'R290',
        mdotManual: 0.005,
        inletPressureManual: 3e5,
        inletQualityManual: 0.2,
        correlation: 'kandlikar',
      },
    });
    expect(design.plate.meshImport).toEqual({
      present: true,
      value: { loadFace: '+x', center: true, hiddenBodies: [0, 3] },
    });
  });

  it('E8/α: ihsBlock round-trips as a modeled field; tim splits ride raw with finite validation', () => {
    const slab = { x: 0.01, y: 0.01, w: 0.04, d: 0.04, thicknessMm: 3 };
    const snap = saveSnapshot({
      plate: {
        ...saveSnapshot().plate,
        ihsBlock: slab,
        load: { sources: [{ x: 0.025, y: 0.025, w: 0.01, d: 0.01, power: 200, label: 'die', tim1R: 5, tim2R: 3 }] },
      },
    });
    const json = serializeDesignFile(snap);
    const design = parsed(json);
    // Modeled ihsBlock is adopted; tim splits survive on the raw load subtree.
    expect(design.plate.values.ihsBlock).toEqual(slab);
    expect(design.plate.values.load!.sources[0]).toMatchObject({ tim1R: 5, tim2R: 3 });
    // save → load → save is byte-identical (adoption spreads values back).
    const rebuilt = { ...snap, plate: { ...snap.plate, ...design.plate.values } };
    expect(serializeDesignFile(rebuilt)).toBe(json);
    // A malformed split is rejected (the whole load-map field is ignored), and a malformed slab
    // stays absent — never reaching the engine unguarded.
    const badSplit = parsed(
      designJson({ plate: { load: { sources: [{ x: 0, y: 0, w: 1, d: 1, power: 1, tim1R: 'bad' }] } } }),
    );
    expect('load' in badSplit.plate.values).toBe(false);
    const badSlab = parsed(designJson({ plate: { ihsBlock: { x: 0, y: 0, w: 1, d: 1, thicknessMm: 'bad' } } }));
    expect('ihsBlock' in badSlab.plate.values).toBe(false);
  });

  it('E8/α: absent ihsBlock ⇒ no key emitted (pre-E8 designs stay byte-identical)', () => {
    const json = serializeDesignFile(saveSnapshot());
    expect(json.includes('ihsBlock')).toBe(false);
    expect('ihsBlock' in parsed(json).plate.values).toBe(false);
  });

  it('E9/α (D-E9-7): the opaque transient block + per-source powerProfile round-trip preserve-but-ignore', () => {
    // An arbitrary native-authored subtree, incl. an unknown key the web must NOT interpret away.
    const transientBlock = {
      spec: {
        durationS: 30,
        step: { dtMaxS: 0.5, maxSteps: 200 },
        frames: { budgetBytes: 536870912, keyframeStride: 8, keepPeak: true },
        junctionLimitK: 358.15,
      },
      futureKnob: 'preserved',
    };
    const powerProfile = {
      pts: [
        { t: 0, powerW: 0 },
        { t: 5, powerW: 2000 },
        { t: 30, powerW: 2000 },
      ],
    };
    // `powerProfile` is native-authored and web-UNKNOWN by design: D-E9-7 deliberately keeps it OFF
    // `HeatSourceRect` so the web never interprets it. Stating the extra key as an intersection is
    // what lets the fixture typecheck — a bare literal trips the excess-property check, and widening
    // `HeatSourceRect` to admit the field would erase the very property under test.
    // Sources: docs/PLAN-E9-transient.md:33 ("the native-only `HeatSourceRect.powerProfile?`
    // needs NO web change") and native/libs/app/src/app_state.cpp:280, where native reads
    // sj["powerProfile"] straight off the raw source. Do NOT widen HeatSourceRect.
    const dieWithProfile: HeatSourceRect & { powerProfile: typeof powerProfile } = {
      x: 0.015,
      y: 0.015,
      w: 0.03,
      d: 0.03,
      power: 400,
      label: 'die',
      powerProfile,
    };
    // Pins the premise: if HeatSourceRect ever gains `powerProfile`, the intersection above
    // silently degenerates to a no-op and this case stops proving anything. This fails to
    // compile the day that happens.
    type UnmodeledOnHeatSource<K extends string> = K extends keyof HeatSourceRect ? never : true;
    const powerProfileIsUnmodeled: UnmodeledOnHeatSource<'powerProfile'> = true;
    expect(powerProfileIsUnmodeled).toBe(true); // compile-time claim; the assert just uses the binding
    const base = saveSnapshot();
    const snap = saveSnapshot({
      plate: {
        ...base.plate,
        transientRaw: transientBlock,
        load: { sources: [dieWithProfile] },
      },
    });
    const json = serializeDesignFile(snap);
    const design = parsed(json);
    // Opaque block captured VERBATIM (the unknown key survives — the web never interprets it); the
    // per-source powerProfile rides the raw load subtree with no web change (sanitizeLoadMap spread).
    expect(design.plate.transientRaw).toEqual(transientBlock);
    expect(design.plate.values.load!.sources[0]).toMatchObject({ powerProfile });
    // Emitted at the native writer's key position — after `load`, before `meshName`.
    expect(json.indexOf('"transient"')).toBeGreaterThan(json.indexOf('"load"'));
    expect(json.indexOf('"transient"')).toBeLessThan(json.indexOf('"meshName"'));
    // save → load → save is byte-identical. NOTE the reassembly below MODELS what adoption does
    // (spread `values`, then thread `transientRaw` explicitly) rather than calling it — this is a
    // serializer test and has no store harness. The real writer, designAdoption.ts's explicit
    // `transientRaw` assignment, is covered by designAdoption.test.ts
    // ('is load-authoritative for the opaque transient block ...'); do not read this case as
    // gating that line.
    const rebuilt = {
      ...snap,
      plate: { ...snap.plate, ...design.plate.values, transientRaw: design.plate.transientRaw },
    };
    expect(serializeDesignFile(rebuilt)).toBe(json);
  });

  it('E9/α (D-E9-7): absent transient ⇒ no key emitted (pre-E9 designs stay byte-identical)', () => {
    const json = serializeDesignFile(saveSnapshot());
    expect(json.includes('"transient"')).toBe(false);
    expect(parsed(json).plate.transientRaw).toBeUndefined();
  });

  it('E13 (D-E13-19): sourceBodies / interfaces / loop round-trip preserve-but-ignore in the writer slot', () => {
    // An inlined copy of the two-die P1 design fixture's `sourceBodies` + `interfaces` arrays (the
    // native app authors and executes these; the web only carries them), plus a
    // loop-of-plates card and an UNKNOWN key inside a body that the web must NOT interpret away.
    const sourceBodies = [
      {
        id: 'gpu-0',
        x: 0.012,
        y: 0.015,
        w: 0.016,
        d: 0.03,
        h: 0.002,
        power: 100,
        material: { name: 'silicon', k: 150 },
      },
      {
        id: 'gpu-1',
        x: 0.032,
        y: 0.015,
        w: 0.016,
        d: 0.03,
        h: 0.002,
        power: 100,
        material: { name: 'silicon', k: 150 },
        futureKnob: 'preserved',
      },
    ];
    const interfaces = [
      { a: 'gpu-0', b: 'plate', resistance: 5, timThicknessMm: 0.05, timK: 4 },
      { a: 'gpu-1', b: 'plate', resistance: 5, timThicknessMm: 0.2, timK: 4 },
    ];
    const loop = {
      enabled: true,
      branches: 2,
      stationsPerBranch: 2,
      inlet: {
        source: 'manual',
        fluid: 'R134a',
        phase: 'twoPhase',
        mdotTotal: 0.02,
        pressure: 300000,
        quality: 0.2,
        temperature: 250,
      },
      powerScales: [1, 1, 1.5, 1.5],
    };
    // Parse from raw JSON first (not via the serializer): capture is VERBATIM regardless of shape
    // — JSON.parse preserves key order and the web never sanitizes these subtrees.
    const raw = parsed(designJson({ plate: { sourceBodies, interfaces, loop } }));
    expect(raw.plate.sourceBodiesRaw).toEqual(sourceBodies);
    expect(raw.plate.interfacesRaw).toEqual(interfaces);
    expect(raw.plate.loopRaw).toEqual(loop);
    expect((raw.plate.sourceBodiesRaw as typeof sourceBodies)[1]).toMatchObject({ futureKnob: 'preserved' });
    // None of the three leak into the modeled `values` patch.
    expect('sourceBodies' in raw.plate.values).toBe(false);
    expect('interfaces' in raw.plate.values).toBe(false);
    expect('loop' in raw.plate.values).toBe(false);

    const base = saveSnapshot();
    const snap = saveSnapshot({
      plate: {
        ...base.plate,
        ihsBlock: { x: 0.01, y: 0.01, w: 0.04, d: 0.04, thicknessMm: 3 },
        sourceBodiesRaw: sourceBodies,
        interfacesRaw: interfaces,
        loopRaw: loop,
        transientRaw: { spec: { durationS: 30 } },
      },
    });
    const json = serializeDesignFile(snap);
    const design = parsed(json);
    expect(design.plate.sourceBodiesRaw).toEqual(sourceBodies);
    expect(design.plate.interfacesRaw).toEqual(interfaces);
    expect(design.plate.loopRaw).toEqual(loop);
    // Emitted in the native app's writer order: after `ihsBlock` (itself after
    // `load`), then sourceBodies → interfaces → loop, before `transient` and before `meshName`.
    const at = (key: string) => json.indexOf(`"${key}"`);
    expect(at('sourceBodies')).toBeGreaterThan(at('ihsBlock'));
    expect(at('sourceBodies')).toBeGreaterThan(at('load'));
    expect(at('interfaces')).toBeGreaterThan(at('sourceBodies'));
    expect(at('loop')).toBeGreaterThan(at('interfaces'));
    expect(at('loop')).toBeLessThan(at('transient'));
    expect(at('loop')).toBeLessThan(at('meshName'));
    expect(Object.keys((JSON.parse(json) as { plate: Record<string, unknown> }).plate)).toEqual([
      'material',
      'hCoolant',
      'TcoolantMode',
      'TcoolantManual',
      'wettedMode',
      'floodLevel',
      'voxelSize',
      'load',
      'ihsBlock',
      'sourceBodies',
      'interfaces',
      'loop',
      'transient',
      'meshName',
      'meshImport',
      'channels',
    ]);
    // save → load → save is byte-identical. As with the transient case above, the reassembly MODELS
    // what adoption does (spread `values`, then thread the four raw siblings explicitly); the real
    // writer is designAdoption.ts's explicit assignments, covered by designAdoption.test.ts.
    const rebuilt = {
      ...snap,
      plate: {
        ...snap.plate,
        ...design.plate.values,
        transientRaw: design.plate.transientRaw,
        sourceBodiesRaw: design.plate.sourceBodiesRaw,
        interfacesRaw: design.plate.interfacesRaw,
        loopRaw: design.plate.loopRaw,
      },
    };
    expect(serializeDesignFile(rebuilt)).toBe(json);
  });

  it('E13 (D-E13-19): absent sourceBodies / interfaces / loop ⇒ no keys emitted (pre-E13 designs stay byte-identical)', () => {
    const json = serializeDesignFile(saveSnapshot());
    expect(json.includes('"sourceBodies"')).toBe(false);
    expect(json.includes('"interfaces"')).toBe(false);
    expect(json.includes('"loop"')).toBe(false);
    const design = parsed(json);
    expect(design.plate.sourceBodiesRaw).toBeUndefined();
    expect(design.plate.interfacesRaw).toBeUndefined();
    expect(design.plate.loopRaw).toBeUndefined();
    // Present-IFF-the-key-existed is per key: one block alone does not conjure the other two.
    const only = parsed(designJson({ plate: { interfaces: [] } }));
    expect(only.plate.interfacesRaw).toEqual([]);
    expect(only.plate.sourceBodiesRaw).toBeUndefined();
    expect(only.plate.loopRaw).toBeUndefined();
  });

  it('E9/α (D-E9-6): material density/cp round-trip as modeled optionals riding the material object', () => {
    const base = saveSnapshot();
    const snap = saveSnapshot({
      plate: { ...base.plate, material: { name: 'Copper', k: 390, density: 8960, cp: 385 } },
    });
    const json = serializeDesignFile(snap);
    const design = parsed(json);
    expect(design.plate.values.material).toEqual({
      name: 'Copper',
      k: 390,
      density: 8960,
      cp: 385,
    });
    // save → load → save is byte-identical (adoption spreads values back) — the fields the
    // pre-E9 sanitizer silently rebuilt away now survive the web round-trip.
    const rebuilt = { ...snap, plate: { ...snap.plate, ...design.plate.values } };
    expect(serializeDesignFile(rebuilt)).toBe(json);
  });

  it('E9/α (D-E9-6): a density/cp-free material emits no new keys (pre-E9 designs stay byte-identical)', () => {
    const json = serializeDesignFile(saveSnapshot());
    expect(json.includes('"density"')).toBe(false);
    expect(json.includes('"cp"')).toBe(false);
    const legacy = parsed(json).plate.values.material!;
    expect(legacy).toEqual({ name: 'Copper', k: 390 });
    expect('density' in legacy).toBe(false);
    expect('cp' in legacy).toBe(false);
  });

  it('D-V4-2: maxTotalCells round-trips as a modeled optional; preserved above the web clamp; floored; invalid ⇒ absent', () => {
    const snap = saveSnapshot({ plate: { ...saveSnapshot().plate, maxTotalCells: 8_000_000 } });
    const json = serializeDesignFile(snap);
    const design = parsed(json);
    expect(design.plate.values.maxTotalCells).toBe(8_000_000);
    // save → load → save is byte-identical (adoption spreads values back).
    const rebuilt = { ...snap, plate: { ...snap.plate, ...design.plate.values } };
    expect(serializeDesignFile(rebuilt)).toBe(json);
    // Preserved above the web UI field clamp (8M) so a native-authored design still loads/runs on web.
    expect(parsed(designJson({ plate: { maxTotalCells: 20_000_000 } })).plate.values.maxTotalCells).toBe(
      20_000_000,
    );
    // A finite value ≥ 1 is FLOORED to an integer.
    expect(parsed(designJson({ plate: { maxTotalCells: 1_234_567.9 } })).plate.values.maxTotalCells).toBe(
      1_234_567,
    );
    // 0 / negative / fractional-below-1 / non-number ⇒ absent (the default 2.5M cap applies).
    for (const bad of [0, -5, 0.5, 'x', null]) {
      expect(
        'maxTotalCells' in parsed(designJson({ plate: { maxTotalCells: bad } })).plate.values,
      ).toBe(false);
    }
  });

  // ------------------------------------------------------------------------------------------
  // E12beta (D-E12-3): the `plate.jet` block. The web twin of the native `plate.jet` section —
  // same key name, same key ORDER, same minimal-validation rules — so a design authored in either
  // product opens in the other with the same array.
  // ------------------------------------------------------------------------------------------

  it('E12beta: the jet block round-trips, in the canonical key order, between the pool keys', () => {
    const base = saveSnapshot();
    const snap = saveSnapshot({
      plate: {
        ...base.plate,
        wettedMode: 'floodedPool',
        floodVaporH: 40,
        jet: {
          jets: 36,
          nozzleDiameter: 2e-3,
          pitch: 10e-3,
          standoff: 8e-3,
          target: { x: 0, y: 0, w: 0.06, d: 0.06 },
          drive: 'nozzleVelocity',
          nozzleVelocity: 1,
          volumetricFlow: 1e-5,
        },
      },
    });
    const json = serializeDesignFile(snap);
    // KEY ORDER: the canonical input dump's order, and the block sits with the other pool keys
    // (after floodVaporH, before voxelSize) — the native writer's position.
    const keys = Object.keys(
      (JSON.parse(json) as { plate: { jet: Record<string, unknown> } }).plate.jet,
    );
    expect(keys).toEqual([
      'jets',
      'nozzleDiameter',
      'pitch',
      'standoff',
      'target',
      'nozzleVelocity',
    ]);
    expect(json.indexOf('"floodVaporH"')).toBeLessThan(json.indexOf('"jet"'));
    expect(json.indexOf('"jet"')).toBeLessThan(json.indexOf('"voxelSize"'));

    // ROUND-TRIP: author → save → reload → identical array (the UNSELECTED drive number is not
    // persisted, so it comes back as the UI default — that is the drive XOR, not a loss).
    const design = parsed(json);
    expect(design.plate.values.jet).toEqual({
      jets: 36,
      nozzleDiameter: 2e-3,
      pitch: 10e-3,
      standoff: 8e-3,
      target: { x: 0, y: 0, w: 0.06, d: 0.06 },
      drive: 'nozzleVelocity',
      nozzleVelocity: 1,
      volumetricFlow: 1e-5,
    });
    // save → load → save is byte-identical (adoption spreads values back).
    const rebuilt = { ...snap, plate: { ...snap.plate, ...design.plate.values } };
    expect(serializeDesignFile(rebuilt)).toBe(json);
  });

  it('E12beta: the drive is EXCLUSIVE on the wire and the escape hatch rides present-IFF-authored', () => {
    const base = saveSnapshot();
    const byFlow = serializeDesignFile(
      saveSnapshot({
        plate: {
          ...base.plate,
          jet: {
            jets: 4,
            nozzleDiameter: 1e-3,
            pitch: 5e-3,
            standoff: 4e-3,
            target: { x: 0, y: 0, w: 0.02, d: 0.02 },
            drive: 'volumetricFlow',
            nozzleVelocity: 1,
            volumetricFlow: 2.5e-5,
            chfMultiplier: 2.25,
          },
        },
      }),
    );
    const wire = (JSON.parse(byFlow) as { plate: { jet: Record<string, unknown> } }).plate.jet;
    expect(wire.volumetricFlow).toBe(2.5e-5);
    expect('nozzleVelocity' in wire).toBe(false);
    expect(byFlow.includes('"nozzleVelocity"')).toBe(false);
    const back = parsed(byFlow).plate.values.jet!;
    expect(back.drive).toBe('volumetricFlow');
    expect(back.volumetricFlow).toBe(2.5e-5);
    expect(back.chfMultiplier).toBe(2.25);
    // Absent hatch ⇒ absent key ⇒ absent field (the correlation path).
    const plain = parsed(
      serializeDesignFile(
        saveSnapshot({
          plate: {
            ...base.plate,
            jet: {
              jets: 4,
              nozzleDiameter: 1e-3,
              pitch: 5e-3,
              standoff: 4e-3,
              target: { x: 0, y: 0, w: 0.02, d: 0.02 },
              drive: 'nozzleVelocity',
              nozzleVelocity: 1,
              volumetricFlow: 1e-5,
            },
          },
        }),
      ),
    ).plate.values.jet!;
    expect('chfMultiplier' in plain).toBe(false);
  });

  it('E12beta BACK-COMPAT: no authored array ⇒ no key emitted (pre-E12beta designs byte-identical)', () => {
    const json = serializeDesignFile(saveSnapshot());
    expect(json.includes('"jet"')).toBe(false);
    expect('jet' in parsed(json).plate.values).toBe(false);
  });

  it('E12beta: a MALFORMED jet block stays absent (the ihsBlock/transient rule), never partly adopted', () => {
    const ok = {
      jets: 9,
      nozzleDiameter: 1e-3,
      pitch: 5e-3,
      standoff: 4e-3,
      target: { x: 0, y: 0, w: 0.06, d: 0.06 },
      nozzleVelocity: 1,
    };
    // The same block on the E12γ third drive — the base every from-cycle row varies.
    const { nozzleVelocity: _drop, ...cycleBase } = ok;
    const cycleOk = { ...cycleBase, fromCycle: true };
    const upper = parsed(
      designJson({ plate: { jet: { ...ok, jets: FLOODED_JET_COUNT_MAX } } }),
    ).plate.values.jet;
    expect(upper?.jets).toBe(FLOODED_JET_COUNT_MAX);

    // The SAME malformed cases the two native readers' tables run (app_state_test.cpp's
    // parseJetConfig table and design_lower_jet_test.cpp's two-reader-equality table), so a
    // one-sided edit to any of the three readers shows up as a table that no longer matches —
    // plus two web-only cases the native tables get for free from C++'s typing (review A8), and
    // then the NINE E12γ from-cycle rows.
    // CROSS-NUMBERING: rows 1-11 are the shared set, IN THIS ORDER, in all three tables; the
    // web-only rows come last. E12ε moved the old zero-extent row OUT of this table (it is now
    // PRESERVED — see the round-trip test below, F7) and added rows 3, 10 and 11.
    //
    // SCOPE OF THE E12γ FROM-CYCLE BLOCK, stated honestly (E12γ review, lens 2 §2.8): the
    // positional correspondence of the from-cycle rows is with app_state_test.cpp ONLY.
    // design_lower_jet_test.cpp's parity table is the third reader's and is deliberately NOT
    // numbered against these two on that block — THIRTEEN E12γ rows rather than nine (it adds the
    // four CR-range rows that are the lowering reader's own). Its coverage is a strict superset,
    // so nothing is missed; what is not true is that a reader can line the three from-cycle
    // blocks up by index.
    const bad: Record<string, unknown>[] = [
      { ...ok, volumetricFlow: 1e-5 }, // 1. BOTH drives ⇒ the D-E12-5 XOR is violated
      { jets: 9, nozzleDiameter: 1e-3, pitch: 5e-3, standoff: 4e-3, target: ok.target }, // 2. NEITHER
      { ...ok, nozzleVelocity: 0, volumetricFlow: 1e-5 }, // 3. E12ε F6: TWO SUPPLIED drives — a
      // zero velocity is still a SUPPLIED velocity, so this is the same XOR violation as row 1.
      // The old positivity test could not see it and laundered it into a valid flow drive.
      { ...ok, jets: 0 }, // 4. N < 1
      { ...ok, jets: 1.5 }, // 5. fractional counts must not be truncated
      { ...ok, jets: FLOODED_JET_COUNT_MAX + 1 }, // 6. outside the shared signed-32-bit domain
      { ...ok, nozzleDiameter: 0 }, // 7. non-positive diameter
      { ...ok, standoff: -1e-3 }, // 8. negative standoff
      { jets: 9, nozzleDiameter: 1e-3, pitch: 5e-3, standoff: 4e-3, nozzleVelocity: 1 }, // 9. NO target
      { ...ok, nozzleVelocity: '1' }, // 10. E12ε: a drive present but NOT a number cannot be
      // preserved, so it rejects the whole block (the spec's reject arm) rather than reading as
      // an absent drive and letting some other key become the authority.
      { ...ok, chfMultiplier: '2.5' }, // 11. E12ε F5: same, for the escape hatch
      { ...ok, pitch: -1 }, // web-only: non-positive pitch
      { ...ok, nozzleDiameter: Number.NaN }, // web-only: non-finite
      // ---- E12γ (R7) from-cycle rows, numbered against app_state_test.cpp's table ----
      { ...ok, fromCycle: true }, // 1/9 fromCycle + velocity (two of three drives)
      { ...cycleOk, volumetricFlow: 1e-5 }, // 2/9 fromCycle + flow
      { ...cycleOk, nozzleVelocity: 1, volumetricFlow: 1e-5 }, // 3/9 all three drives
      { ...cycleOk, fromCycle: false }, // 4/9 `false` is not a drive ⇒ neither drive
      { ...cycleOk, fromCycle: 'yes' }, // 5/9 non-boolean is not a drive
      { ...cycleOk, circulationRatio: 10.0001 }, // 6/9 CR just past the ceiling
      { ...cycleOk, circulationRatio: 0.999 }, // 7/9 CR just under the floor
      { ...ok, circulationRatio: 2 }, // 8/9 CR on a non-from-cycle drive
      { ...cycleOk, circulationRatio: 'lots' }, // 9/9 non-numeric CR
    ];
    for (const jet of bad) {
      expect('jet' in parsed(designJson({ plate: { jet } })).plate.values).toBe(false);
    }
    // JSON.parse accepts the numeric grammar even when the result overflows binary64. Preserve
    // must never retain Infinity: JSON.stringify would turn it into null, then a later reload
    // would erase the override and silently restore correlation credit.
    const overflowedOverride = designJson({
      plate: { jet: { ...ok, chfMultiplier: 1 } },
    }).replace('"chfMultiplier":1', '"chfMultiplier":1e400');
    expect('jet' in parsed(overflowedOverride).plate.values).toBe(false);

    // `null` reads as ABSENT for an optional key (the E9/α density/cp house rule), so a null
    // escape hatch loads the array on the correlation path — it does not reject the block.
    const nulled = parsed(designJson({ plate: { jet: { ...ok, chfMultiplier: null } } })).plate.values.jet!;
    expect(nulled.jets).toBe(9);
    expect('chfMultiplier' in nulled).toBe(false);
    // E12γ: the CLOSED range is closed at BOTH ends — the endpoints are ACCEPTED verbatim, so a
    // reader that turned the range into an open one, or clamped instead of refusing, fails here
    // rather than passing the malformed table by rejecting everything.
    for (const cr of [1, 10, 3.5]) {
      const got = parsed(designJson({ plate: { jet: { ...cycleOk, circulationRatio: cr } } }))
        .plate.values.jet!;
      expect(got.drive).toBe('fromCycle');
      expect(got.circulationRatio).toBe(cr);
    }
    // …and a bare from-cycle block keeps CR ABSENT (the 1.0 floor is the resolver's).
    const bare = parsed(designJson({ plate: { jet: cycleOk } })).plate.values.jet!;
    expect(bare.drive).toBe('fromCycle');
    expect('circulationRatio' in bare).toBe(false);
  });

  it('E12gamma (R7): the from-cycle drive persists and round-trips, byte-stable', () => {
    const base = saveSnapshot();
    const jetOf = (extra: Record<string, unknown>) => ({
      jets: 4,
      nozzleDiameter: 1e-3,
      pitch: 5e-3,
      standoff: 4e-3,
      target: { x: 0, y: 0, w: 0.02, d: 0.02 },
      drive: 'fromCycle' as const,
      nozzleVelocity: 1,
      volumetricFlow: 1e-5,
      ...extra,
    });
    const json = serializeDesignFile(
      saveSnapshot({ plate: { ...base.plate, jet: jetOf({ circulationRatio: 2.5 }) } }),
    );
    const wire = (JSON.parse(json) as { plate: { jet: Record<string, unknown> } }).plate.jet;
    // Present-IFF-ENGAGED, and NO authored drive key alongside it — the exclusivity every reader
    // enforces, written by the writer rather than merely tolerated by the reader.
    expect(wire.fromCycle).toBe(true);
    expect('nozzleVelocity' in wire).toBe(false);
    expect('volumetricFlow' in wire).toBe(false);
    expect(wire.circulationRatio).toBe(2.5);
    // Canonical key order: the drive key, then circulationRatio, then chfMultiplier — the order
    // plate_cli_json.cpp dumps and app_state.cpp's jetToOjson writes.
    expect(Object.keys(wire)).toEqual([
      'jets',
      'nozzleDiameter',
      'pitch',
      'standoff',
      'target',
      'fromCycle',
      'circulationRatio',
    ]);
    const back = parsed(json).plate.values.jet!;
    expect(back.drive).toBe('fromCycle');
    expect(back.circulationRatio).toBe(2.5);
    // Re-serializing the parsed values reproduces the SAME bytes (the round-trip gate).
    expect(
      serializeDesignFile(saveSnapshot({ plate: { ...base.plate, ...parsed(json).plate.values } })),
    ).toBe(json);
    // Switching the drive AWAY erases BOTH keys — a stale circulationRatio on a velocity-driven
    // block is malformed to all three readers, so leaving one behind would corrupt the document.
    const away = serializeDesignFile(
      saveSnapshot({
        plate: {
          ...base.plate,
          jet: { ...jetOf({ circulationRatio: 2.5 }), drive: 'nozzleVelocity' as const },
        },
      }),
    );
    // (the whole-file string cannot be searched for "fromCycle" — plate.channels.source spells the
    // pool source that way too, so the assertion reads the jet block itself.)
    const awayWire = (JSON.parse(away) as { plate: { jet: Record<string, unknown> } }).plate.jet;
    expect(Object.keys(awayWire)).toEqual([
      'jets',
      'nozzleDiameter',
      'pitch',
      'standoff',
      'target',
      'nozzleVelocity',
    ]);
    // BACK-COMPAT: a velocity-driven design emits neither key, so every pre-E12γ file is
    // byte-identical to what this writer produces for it.
    const velocity = serializeDesignFile(
      saveSnapshot({ plate: { ...base.plate, jet: { ...jetOf({}), drive: 'nozzleVelocity' as const } } }),
    );
    const velWire = (JSON.parse(velocity) as { plate: { jet: Record<string, unknown> } }).plate.jet;
    expect('fromCycle' in velWire).toBe(false);
    expect('circulationRatio' in velWire).toBe(false);
  });

  it('E12eps F5/F6/F7: structurally sound but engine-invalid values are PRESERVED, never silently omitted', () => {
    // THE DECISION, ONCE, FOR ALL THREE READERS (this one, cryo::app::parseJetConfig and
    // cryo::plate::carryJetSpec): PRESERVE. Structure is the reader's, value is the ENGINE's.
    // Dropping an authored value is not "no opinion" — it is a different and MORE GENEROUS one:
    // a dropped chfMultiplier promotes the spec onto the correlation path (up to 3.00×), a
    // dropped zero velocity hands authority to the other drive, and a dropped zero-extent target
    // deletes an array the panel itself authors and merely warns about.
    const ok = {
      jets: 9,
      nozzleDiameter: 1e-3,
      pitch: 5e-3,
      standoff: 4e-3,
      target: { x: 0, y: 0, w: 0.06, d: 0.06 },
      nozzleVelocity: 1,
    };
    // F5 — a zero (or negative) override survives the read VERBATIM.
    const zero = parsed(designJson({ plate: { jet: { ...ok, chfMultiplier: 0 } } })).plate.values.jet!;
    expect(zero.chfMultiplier).toBe(0);
    const neg = parsed(designJson({ plate: { jet: { ...ok, chfMultiplier: -1 } } })).plate.values.jet!;
    expect(neg.chfMultiplier).toBe(-1);
    // F7 — a zero-extent (and a negative-extent) footprint survives the read VERBATIM, array intact.
    const flat = parsed(
      designJson({ plate: { jet: { ...ok, target: { x: 0, y: 0, w: 0, d: 0.06 } } } }),
    ).plate.values.jet!;
    expect(flat.jets).toBe(9);
    expect(flat.target).toEqual({ x: 0, y: 0, w: 0, d: 0.06 });
    const empty = parsed(
      designJson({ plate: { jet: { ...ok, target: { x: 0, y: 0, w: 0, d: 0 } } } }),
    ).plate.values.jet!;
    expect(empty.target).toEqual({ x: 0, y: 0, w: 0, d: 0 });
    const back = parsed(
      designJson({ plate: { jet: { ...ok, target: { x: 0, y: 0, w: -0.06, d: 0.06 } } } }),
    ).plate.values.jet!;
    expect(back.target.w).toBe(-0.06);
    // F6 — a SOLE zero drive is one supplied drive: it loads, on that drive, at that value.
    const zeroU = parsed(designJson({ plate: { jet: { ...ok, nozzleVelocity: 0 } } })).plate.values.jet!;
    expect(zeroU.drive).toBe('nozzleVelocity');
    expect(zeroU.nozzleVelocity).toBe(0);
    const zeroQ = parsed(
      designJson({
        plate: { jet: { jets: 9, nozzleDiameter: 1e-3, pitch: 5e-3, standoff: 4e-3, target: ok.target, volumetricFlow: 0 } },
      }),
    ).plate.values.jet!;
    expect(zeroQ.drive).toBe('volumetricFlow');
    expect(zeroQ.volumetricFlow).toBe(0);
  });

  it('E12eps F5/F7 FULL ROUND-TRIP: author → save → reload → the ENGINE hard-drops, with NO correlation credit', () => {
    // The whole point of PRESERVE. The rig below is deliberately one that EARNS a large credit on
    // the correlation path, so "the engine hard-drops it" is a claim with something at stake: if
    // any reader silently omitted the authored value, this test would see an applied multiplier.
    const sat = { rhoF: 1205.8, rhoG: 32.58, hfg: 177600, sigma: 0.008 };
    const base = saveSnapshot();
    const authored: PlateJetUI = {
      jets: 36,
      nozzleDiameter: 2e-3,
      pitch: 10e-3,
      standoff: 8e-3,
      target: { x: 0, y: 0, w: 0.06, d: 0.06 },
      drive: 'nozzleVelocity',
      nozzleVelocity: 1,
      volumetricFlow: 1e-5,
    };
    // CONTROL: the same array with NO override and a real footprint applies, and applies BIG.
    const control = jetChfMultiplier(lowerJetUi(authored)!, sat);
    expect(control.applied).toBe(true);
    expect(control.multiplier).toBeCloseTo(1.4537865387004887, 12); // the credit at stake

    // F5 — the panel authors a 0× override (the native override field's min is 0.0), it is saved,
    // it is read back VERBATIM, and the engine refuses it. No correlation credit, no `applied`.
    const savedZero = serializeDesignFile(
      saveSnapshot({ plate: { ...base.plate, jet: { ...authored, chfMultiplier: 0 } } }),
    );
    expect(JSON.parse(savedZero).plate.jet.chfMultiplier).toBe(0);
    const reloadedZero = parsed(savedZero).plate.values.jet!;
    expect(reloadedZero.chfMultiplier).toBe(0); // survived the round trip
    const verdictZero = jetChfMultiplier(lowerJetUi(reloadedZero)!, sat);
    expect(verdictZero.applied).toBe(false);
    expect(verdictZero.multiplier).toBe(1); // NO correlation credit — the ceiling stays plain Zuber
    expect(verdictZero.capped).toBe(false);
    expect(verdictZero.floored).toBe(false);
    expect(verdictZero.reasons).toContain('specInvalid');
    // and it is NOT the floor: 0 is refused outright, never quietly raised to 1.0× and applied.
    expect(verdictZero.reasons).not.toContain('floored');
    expect(verdictZero.reasons).not.toContain('override');
    // save → load → save is byte-identical, so the refusal is STABLE across sessions rather than
    // decaying into a credit on the second load.
    const rebuiltZero = serializeDesignFile({
      ...saveSnapshot(),
      plate: { ...saveSnapshot().plate, ...parsed(savedZero).plate.values },
    });
    expect(rebuiltZero).toBe(savedZero);

    // F7 — the panel authors a zero-extent footprint (warning-only in the panel, see
    // platePanelModel.jetFootprintNote), it is saved, it reloads to the SAME state, and the
    // engine hard-drops it as targetRange with the array itself intact.
    const savedFlat = serializeDesignFile(
      saveSnapshot({
        plate: { ...base.plate, jet: { ...authored, target: { x: 0, y: 0, w: 0, d: 0 } } },
      }),
    );
    const reloadedFlat = parsed(savedFlat).plate.values.jet!;
    expect(reloadedFlat).toEqual({ ...authored, target: { x: 0, y: 0, w: 0, d: 0 } });
    const verdictFlat = jetChfMultiplier(lowerJetUi(reloadedFlat)!, sat);
    expect(verdictFlat.applied).toBe(false);
    expect(verdictFlat.multiplier).toBe(1);
    expect(verdictFlat.reasons).toContain('targetRange');
    const rebuiltFlat = serializeDesignFile({
      ...saveSnapshot(),
      plate: { ...saveSnapshot().plate, ...parsed(savedFlat).plate.values },
    });
    expect(rebuiltFlat).toBe(savedFlat);

    // F6 — a sole zero drive round-trips and the engine refuses it for the RIGHT reason
    // (specInvalid via resolveDrive), again with no correlation credit.
    const savedZeroU = serializeDesignFile(
      saveSnapshot({ plate: { ...base.plate, jet: { ...authored, nozzleVelocity: 0 } } }),
    );
    const reloadedZeroU = parsed(savedZeroU).plate.values.jet!;
    expect(reloadedZeroU.nozzleVelocity).toBe(0);
    expect(reloadedZeroU.drive).toBe('nozzleVelocity');
    const verdictZeroU = jetChfMultiplier(lowerJetUi(reloadedZeroU)!, sat);
    expect(verdictZeroU.applied).toBe(false);
    expect(verdictZeroU.multiplier).toBe(1);
    expect(verdictZeroU.reasons).toContain('specInvalid');
  });

  it('D-V4-2: absent maxTotalCells ⇒ no key emitted (pre-V4 designs stay byte-identical)', () => {
    const json = serializeDesignFile(saveSnapshot());
    expect(json.includes('maxTotalCells')).toBe(false);
    expect('maxTotalCells' in parsed(json).plate.values).toBe(false);
  });

  it('D-V4-7: maxSolidCells round-trips as a modeled optional; preserved above the web clamp; floored; invalid ⇒ absent', () => {
    const snap = saveSnapshot({ plate: { ...saveSnapshot().plate, maxSolidCells: 2_000_000 } });
    const json = serializeDesignFile(snap);
    const design = parsed(json);
    expect(design.plate.values.maxSolidCells).toBe(2_000_000);
    // save → load → save is byte-identical (adoption spreads values back).
    const rebuilt = { ...snap, plate: { ...snap.plate, ...design.plate.values } };
    expect(serializeDesignFile(rebuilt)).toBe(json);
    // Preserved above the web UI field clamp (2M) so a native-authored design still loads/runs on web.
    expect(parsed(designJson({ plate: { maxSolidCells: 5_000_000 } })).plate.values.maxSolidCells).toBe(
      5_000_000,
    );
    // A finite value ≥ 1 is FLOORED to an integer.
    expect(parsed(designJson({ plate: { maxSolidCells: 1_234_567.9 } })).plate.values.maxSolidCells).toBe(
      1_234_567,
    );
    // 0 / negative / fractional-below-1 / non-number ⇒ absent (the default 600k cap applies).
    for (const bad of [0, -5, 0.5, 'x', null]) {
      expect(
        'maxSolidCells' in parsed(designJson({ plate: { maxSolidCells: bad } })).plate.values,
      ).toBe(false);
    }
  });

  it('D-V4-7: absent maxSolidCells ⇒ no key emitted (pre-V4.1 designs stay byte-identical)', () => {
    const json = serializeDesignFile(saveSnapshot());
    expect(json.includes('maxSolidCells')).toBe(false);
    expect('maxSolidCells' in parsed(json).plate.values).toBe(false);
  });

  it('returns only independently plausible ambient fields', () => {
    expect(
      parsed(designJson({ ambient: { T: 310, relHumidity: 2 } })).ambientPatch,
    ).toEqual({ T: 310 });
    expect(
      parsed(designJson({ ambient: { T: 200, relHumidity: 0.6 } })).ambientPatch,
    ).toEqual({ relHumidity: 0.6 });
    expect(
      parsed(designJson({ ambient: { T: 350, relHumidity: -0.1 } })).ambientPatch,
    ).toEqual({});
  });

  it('sanitizes workshop state against the final surviving graph without seeding defaults', () => {
    const design = parsed(
      designJson({
        nodes: [rawNode('compressor', 'a'), rawNode('condenser', 'b')],
        edges: [{ id: 'e1', source: 'a', target: 'b' }],
        workshop: {
          transforms: {
            a: { position: [1, 2, 3], rotationY: 0.25, future: true },
            b: { position: [1, 2, 'bad'], rotationY: 0 },
            ghost: { position: [0, 0, 0], rotationY: 0 },
          },
          routes: {
            e1: { waypoints: [[0, 0, 0]], gaugeId: '1/4' },
            ghost: { waypoints: [], gaugeId: '1/4', autoRouted: true },
          },
        },
      }),
    );

    expect(design.workshop).toEqual({
      transforms: { a: { position: [1, 2, 3], rotationY: 0.25 } },
      routes: {
        e1: { waypoints: [[0, 0, 0]], gaugeId: '1/4', autoRouted: false },
      },
    });
    expect(design.workshop.transforms.b).toBeUndefined();
  });
});

describe('serializeDesignFile canonical bytes', () => {
  it('emits the exact canonical wrapper and persisted plate key order', () => {
    const snapshot = saveSnapshot();
    const expected = JSON.stringify(
      {
        version: 5,
        app: 'cryo-studio',
        nodes: [],
        edges: [],
        ambient: { T: 298.15, relHumidity: 0.45 },
        workshop: { transforms: {}, routes: {} },
        plate: {
          material: { name: 'Copper', k: 390 },
          hCoolant: 6000,
          TcoolantMode: 'fromCycle',
          TcoolantManual: 253.15,
          wettedMode: 'internalChannels',
          floodLevel: 0.5,
          voxelSize: 0.001,
          load: {
            sources: [
              { x: 0.015, y: 0.015, w: 0.03, d: 0.03, power: 400, label: 'die' },
            ],
          },
          meshName: null,
          meshImport: { loadFace: '-z', center: false, hiddenBodies: [] },
          channels: {
            enabled: false,
            source: 'fromCycle',
            refrigerantManual: null,
            mdotManual: 0.005,
            inletPressureManual: 200000,
            inletQualityManual: 0.2,
            inlet: null,
            outlet: null,
            correlation: 'gungorWinterton',
          },
        },
      },
      null,
      2,
    );
    const actual = serializeDesignFile(snapshot);

    expect(actual).toBe(expected);
    expect(actual.endsWith('\n')).toBe(false);
    const document = JSON.parse(actual) as Record<string, unknown> & {
      plate: Record<string, unknown>;
    };
    expect(Object.keys(document)).toEqual([
      'version',
      'app',
      'nodes',
      'edges',
      'ambient',
      'workshop',
      'plate',
    ]);
    expect(Object.keys(document.plate)).toEqual([
      'material',
      'hCoolant',
      'TcoolantMode',
      'TcoolantManual',
      'wettedMode',
      'floodLevel',
      'voxelSize',
      'load',
      'meshName',
      'meshImport',
      'channels',
    ]);
  });

  it('emits floodVaporH iff positive in its pinned location', () => {
    const withValue = JSON.parse(
      serializeDesignFile(
        saveSnapshot({ plate: { ...saveSnapshot().plate, floodVaporH: 40 } }),
      ),
    ) as { plate: Record<string, unknown> };
    const keys = Object.keys(withValue.plate);
    expect(withValue.plate.floodVaporH).toBe(40);
    expect(keys.indexOf('floodVaporH')).toBe(keys.indexOf('floodLevel') + 1);
    expect(keys.indexOf('voxelSize')).toBe(keys.indexOf('floodVaporH') + 1);

    for (const value of [0, -1, Number.NaN]) {
      const without = JSON.parse(
        serializeDesignFile(
          saveSnapshot({ plate: { ...saveSnapshot().plate, floodVaporH: value } }),
        ),
      ) as { plate: Record<string, unknown> };
      expect('floodVaporH' in without.plate).toBe(false);
    }
  });

  it('scopes Infinity encoding to mediumFlowCapacity and is byte-idempotent', () => {
    const condenser = rawNode('condenser', 'condenser-1', {
      mediumFlowCapacity: Number.POSITIVE_INFINITY,
    }) as unknown as PartNode;
    const snapshot = saveSnapshot({
      nodes: [condenser],
      plate: {
        ...saveSnapshot().plate,
        load: {
          sources: [
            {
              x: 0,
              y: 0,
              w: 1,
              d: 1,
              power: 1,
              label: 'Infinity',
            },
          ],
        },
      },
    });
    const first = serializeDesignFile(snapshot);
    const raw = JSON.parse(first) as {
      nodes: Array<{ data: Record<string, unknown> }>;
      plate: { load: { sources: Array<{ label: string }> } };
    };
    expect(raw.nodes[0].data.mediumFlowCapacity).toBe('Infinity');
    expect(raw.plate.load.sources[0].label).toBe('Infinity');

    const opened = parsed(first);
    expect(opened.plate.channels.present).toBe(true);
    expect(opened.plate.meshImport.present).toBe(true);
    const second = serializeDesignFile({
      nodes: opened.nodes,
      edges: opened.edges,
      ambient: {
        T: opened.ambientPatch.T!,
        relHumidity: opened.ambientPatch.relHumidity!,
      },
      workshop: opened.workshop,
      plate: {
        material: opened.plate.values.material!,
        hCoolant: opened.plate.values.hCoolant!,
        TcoolantMode: opened.plate.values.TcoolantMode!,
        TcoolantManual: opened.plate.values.TcoolantManual!,
        wettedMode: opened.plate.values.wettedMode!,
        floodLevel: opened.plate.values.floodLevel!,
        floodVaporH: opened.plate.values.floodVaporH!,
        voxelSize: opened.plate.values.voxelSize!,
        load: opened.plate.values.load!,
        meshName: opened.plate.meshName,
        meshImport: opened.plate.meshImport.present
          ? opened.plate.meshImport.value
          : defaultMeshImportSettings(),
        channels: opened.plate.channels.present
          ? opened.plate.channels.value
          : defaultPlateChannelsUI(),
      },
    });
    expect(second).toBe(first);
  });
});

describe('E7δ bath UI-key persistence (design v5, additive optionals)', () => {
  const bathChannels = () => ({
    ...defaultPlateChannelsUI(),
    bathFamily: 'naturalConvection' as const,
    bathFluid: 'IPA',
    bathPressure: 90000,
    bathTemp: 210,
    bathPouredBasis: 'mass' as const,
    bathPouredValue: 0.006,
    bathSeal: {
      shape: 'box' as const,
      min: [0.006, 0.006, 0.0225] as [number, number, number],
      max: [0.034, 0.034, 0.05] as [number, number, number],
    },
  });

  it('round-trips every bath UI key and wettedMode "bath" (save → parse → identical)', () => {
    const snapshot = saveSnapshot({
      plate: {
        ...saveSnapshot().plate,
        wettedMode: 'bath',
        channels: bathChannels(),
      },
    });
    const opened = parsed(serializeDesignFile(snapshot));
    expect(opened.plate.values.wettedMode).toBe('bath');
    expect(opened.plate.channels).toEqual({ present: true, value: bathChannels() });
  });

  it('defaults bath keys for old v5 channels sections that omit them', () => {
    const legacyChannels = {
      enabled: true,
      source: 'manual',
      refrigerantManual: 'R290',
      mdotManual: 0.005,
      inletPressureManual: 3e5,
      inletQualityManual: 0.2,
      inlet: null,
      outlet: null,
      correlation: 'gungorWinterton',
    };
    const opened = parsed(designJson({ plate: { channels: legacyChannels } }));
    expect(opened.plate.channels.present).toBe(true);
    const value = opened.plate.channels.present ? opened.plate.channels.value : null;
    const defaults = defaultPlateChannelsUI();
    expect(value).toMatchObject({
      bathFamily: defaults.bathFamily,
      bathFluid: defaults.bathFluid,
      bathPressure: defaults.bathPressure,
      bathTemp: defaults.bathTemp,
      bathPouredBasis: defaults.bathPouredBasis,
      bathPouredValue: defaults.bathPouredValue,
      bathSeal: defaults.bathSeal,
    });
  });

  it('sanitizes malformed bath keys to defaults (fixed field set)', () => {
    const opened = parsed(
      designJson({
        plate: {
          channels: {
            ...defaultPlateChannelsUI(),
            bathFamily: 'bogus',
            bathFluid: '',
            bathPressure: 'x',
            bathTemp: Number.NaN,
            bathPouredBasis: 'liters',
            bathPouredValue: -1,
            bathSeal: { shape: 'box', min: [0, 0, 0] },
          },
        },
      }),
    );
    const defaults = defaultPlateChannelsUI();
    expect(opened.plate.channels.present ? opened.plate.channels.value : null).toMatchObject({
      bathFamily: 'nucleatePool',
      bathFluid: defaults.bathFluid,
      bathPressure: defaults.bathPressure,
      bathTemp: defaults.bathTemp,
      bathPouredBasis: 'volume',
      bathPouredValue: defaults.bathPouredValue,
      bathSeal: null,
    });
  });

  it('is byte-idempotent through a bath save → parse → save', () => {
    const snapshot = saveSnapshot({
      plate: { ...saveSnapshot().plate, wettedMode: 'bath', channels: bathChannels() },
    });
    const first = serializeDesignFile(snapshot);
    const opened = parsed(first);
    const second = serializeDesignFile({
      nodes: opened.nodes,
      edges: opened.edges,
      ambient: { T: opened.ambientPatch.T!, relHumidity: opened.ambientPatch.relHumidity! },
      workshop: opened.workshop,
      plate: {
        material: opened.plate.values.material!,
        hCoolant: opened.plate.values.hCoolant!,
        TcoolantMode: opened.plate.values.TcoolantMode!,
        TcoolantManual: opened.plate.values.TcoolantManual!,
        wettedMode: opened.plate.values.wettedMode!,
        floodLevel: opened.plate.values.floodLevel!,
        floodVaporH: opened.plate.values.floodVaporH!,
        voxelSize: opened.plate.values.voxelSize!,
        load: opened.plate.values.load!,
        meshName: opened.plate.meshName,
        meshImport: opened.plate.meshImport.present
          ? opened.plate.meshImport.value
          : defaultMeshImportSettings(),
        channels: opened.plate.channels.present
          ? opened.plate.channels.value
          : defaultPlateChannelsUI(),
      },
    });
    expect(second).toBe(first);
  });
});

describe('E7δ.0 single-phase + ε.4 loop channel-UI persistence (design v5, additive optionals)', () => {
  it('round-trips phase + inletTemperature when single-phase (save → parse → identical)', () => {
    const channels = {
      ...defaultPlateChannelsUI(),
      phase: 'singlePhase' as const,
      inletTemperature: 293.15,
    };
    const opened = parsed(serializeDesignFile(saveSnapshot({
      plate: { ...saveSnapshot().plate, channels },
    })));
    expect(opened.plate.channels).toEqual({ present: true, value: channels });
  });

  it('omits phase + inletTemperature bytes when two-phase (pre-δ designs byte-identical)', () => {
    const withDefault = serializeDesignFile(saveSnapshot());
    expect(withDefault).not.toContain('"phase"');
    expect(withDefault).not.toContain('"inletTemperature"');
    // A single-phase design DOES carry them.
    const sp = serializeDesignFile(saveSnapshot({
      plate: {
        ...saveSnapshot().plate,
        channels: { ...defaultPlateChannelsUI(), phase: 'singlePhase' },
      },
    }));
    expect(sp).toContain('"phase": "singlePhase"');
    expect(sp).toContain('"inletTemperature"');
  });

  it('defaults phase to twoPhase for old v5 channels sections that omit it', () => {
    const opened = parsed(designJson({ plate: { channels: { enabled: false, source: 'fromCycle' } } }));
    const value = opened.plate.channels.present ? opened.plate.channels.value : null;
    expect(value).toMatchObject({ phase: 'twoPhase', inletTemperature: 300, bathLoop: 'open' });
  });

  // Integration Part 3 (E7ζ): 'supercritical' rides the same emit-gated phase key.
  it('round-trips phase + inletTemperature when supercritical (save → parse → identical)', () => {
    const channels = {
      ...defaultPlateChannelsUI(),
      phase: 'supercritical' as const,
      inletTemperature: 305,
    };
    const opened = parsed(serializeDesignFile(saveSnapshot({
      plate: { ...saveSnapshot().plate, channels },
    })));
    expect(opened.plate.channels).toEqual({ present: true, value: channels });
    const sc = serializeDesignFile(saveSnapshot({
      plate: { ...saveSnapshot().plate, channels },
    }));
    expect(sc).toContain('"phase": "supercritical"');
  });

  it('coerces an unknown persisted phase to twoPhase (the 3-way whitelist)', () => {
    const opened = parsed(designJson({
      plate: { channels: { enabled: false, source: 'fromCycle', phase: 'plasma' } },
    }));
    const value = opened.plate.channels.present ? opened.plate.channels.value : null;
    expect(value).toMatchObject({ phase: 'twoPhase' });
  });

  it('round-trips bathLoop "closed" as part of the non-default bath block', () => {
    const channels = {
      ...defaultPlateChannelsUI(),
      bathFamily: 'nucleatePool' as const,
      bathFluid: 'Water',
      bathLoop: 'closed' as const,
      bathSeal: {
        shape: 'box' as const,
        min: [0.006, 0.006, 0.0225] as [number, number, number],
        max: [0.034, 0.034, 0.05] as [number, number, number],
      },
    };
    const json = serializeDesignFile(saveSnapshot({
      plate: { ...saveSnapshot().plate, wettedMode: 'bath', channels },
    }));
    expect(json).toContain('"bathLoop": "closed"');
    const opened = parsed(json);
    expect(opened.plate.channels).toEqual({ present: true, value: channels });
  });

  it('does NOT insert bathLoop:"open" — a pre-δ-final non-default-bath design re-saves byte-identically (persist F3)', () => {
    // A pre-δ-final-shaped bath block: a non-default fluid (Novec649) makes the bath config
    // non-default (so the block is emitted), but the loop is the DEFAULT (open). Pre-δ-final designs
    // had no bathLoop key at all, so re-saving one must NOT insert bathLoop:"open" between
    // bathPouredValue and bathSeal — the loop key is strictly default⇒absent (open = default = absent).
    const channels = {
      ...defaultPlateChannelsUI(),
      bathFamily: 'nucleatePool' as const,
      bathFluid: 'Novec649',
      bathSeal: {
        shape: 'box' as const,
        min: [0.006, 0.006, 0.0225] as [number, number, number],
        max: [0.034, 0.034, 0.05] as [number, number, number],
      },
    };
    expect(channels.bathLoop).toBe('open'); // the default (guards this test's premise)
    const json = serializeDesignFile(saveSnapshot({
      plate: { ...saveSnapshot().plate, wettedMode: 'bath', channels },
    }));
    // The open loop is canonical-absent: no bathLoop token anywhere in the serialized design.
    expect(json).not.toContain('bathLoop');
    // Byte-pin the exact bath block ordering — bathPouredValue is directly followed by bathSeal, the
    // pre-δ-final (ε base) layout, with no bathLoop key inserted between them.
    const channelsObj = (JSON.parse(json) as { plate: { channels: Record<string, unknown> } }).plate
      .channels;
    expect(Object.keys(channelsObj)).toEqual([
      'enabled',
      'source',
      'refrigerantManual',
      'mdotManual',
      'inletPressureManual',
      'inletQualityManual',
      'inlet',
      'outlet',
      'correlation',
      'bathFamily',
      'bathFluid',
      'bathPressure',
      'bathTemp',
      'bathPouredBasis',
      'bathPouredValue',
      'bathSeal',
    ]);
    // Lossless + idempotent: the open loop reloads as open, so a re-save is byte-identical.
    const reopened = parsed(json);
    expect(reopened.plate.channels).toEqual({ present: true, value: channels });
  });

  it('coerces a persisted naturalConvection + closed loop → open on load (ui#2 loads runnable)', () => {
    // A naturalConvection (slurry) bath has no vapor loop to close and the loop selector is not even
    // rendered for it, so a persisted bathLoop:"closed" there is a refused dead-end. The sanitizer
    // coerces it to "open" at the store boundary so the design loads runnable (the engine refusal is
    // the defensive backstop only).
    const dryice = parsed(
      designJson({
        plate: { channels: { bathFamily: 'naturalConvection', bathFluid: 'IPA', bathLoop: 'closed' } },
      }),
    );
    const dv = dryice.plate.channels.present ? dryice.plate.channels.value : null;
    expect(dv?.bathFamily).toBe('naturalConvection');
    expect(dv?.bathLoop).toBe('open');
    // A nucleatePool bath keeps its persisted closed loop (the vapor loop is meaningful there).
    const pool = parsed(
      designJson({ plate: { channels: { bathFamily: 'nucleatePool', bathLoop: 'closed' } } }),
    );
    const pv = pool.plate.channels.present ? pool.plate.channels.value : null;
    expect(pv?.bathLoop).toBe('closed');
  });

  it('TEC rides the raw load section (D-E7-11) — HeatSourceRect.tec round-trips untouched', () => {
    const tec = { qMax: 57, dtMax: 66, iMax: 6.4, vMax: 14.4, thRef: 300, current: 3, modules: 2 };
    const snapshot = saveSnapshot({
      plate: {
        ...saveSnapshot().plate,
        load: { sources: [{ x: 0.015, y: 0.015, w: 0.03, d: 0.03, power: 20, label: 'die', tec }] },
      },
    });
    const json = serializeDesignFile(snapshot);
    expect(json).toContain('"tec"');
    const opened = parsed(json);
    // sanitizePersistedPlate must NOT reconstruct/drop the nested tec sub-object.
    const source = (opened.plate.values.load!.sources[0]) as unknown as { tec?: typeof tec };
    expect(source.tec).toEqual(tec);
  });
});


describe('E16 discretization preservation', () => {
  it.each([
    null, [], 'future',
    { version: 1, mode: 'uniform' },
    { version: 1, mode: 'adaptive', adaptive: { minCellSize: 0.0002, maxCellSize: 0.004,
      maxCells: 600000, maxRefinementPasses: 4, temperatureTolerance: 0.2 }, future: { keep: [1, 2] } },
    { version: 12, mode: 'future', unknown: true },
  ])('preserves raw authored content %j without normalizing it', (raw) => {
    const loaded = parsed(designJson({ plate: { discretization: raw } }));
    expect(loaded.plate.discretizationRaw).toEqual(raw);
    const snapshot = saveSnapshot();
    snapshot.plate.discretizationRaw = loaded.plate.discretizationRaw;
    const saved = serializeDesignFile(snapshot);
    expect(JSON.parse(saved).plate.discretization).toEqual(raw);
    expect(parsed(saved).plate.discretizationRaw).toEqual(raw);
  });

  it('absent raw block keeps the exact legacy save bytes', () => {
    const snapshot = saveSnapshot();
    const legacy = serializeDesignFile(snapshot);
    snapshot.plate.discretizationRaw = undefined;
    expect(serializeDesignFile(snapshot)).toBe(legacy);
    expect(JSON.parse(legacy).plate).not.toHaveProperty('discretization');
  });
});
