import { describe, expect, it } from 'vitest';
import type {
  ChannelResult,
  HeatSourceRect,
  PlateChannelsResult,
  PlateSimResult,
  PortRegion,
  TriangleMesh,
} from '../../engine/types';
import { channelColor, qualityColor, tempColor } from './geometry';
import {
  buildCadPlan,
  buildLoadStackPlan,
  buildOverlayColorPlan,
  buildPortGizmoPlan,
  buildSlicePlan,
  buildVoxelPlan,
  cameraFrameForBounds,
  deriveViewportPresentation,
  effectiveOverlayMode,
  type OverlayColorPlan,
  SOURCE_LAYER_THICKNESS_M,
} from './viewportModel';

function makeResult(overrides: Partial<PlateSimResult> = {}): PlateSimResult {
  const base: PlateSimResult = {
    ok: true,
    grid: { nx: 2, ny: 1, nz: 2, dx: 0.01, origin: [0.1, 0.2, 0.3] },
    solid: new Uint8Array([1, 1, 1, 1]),
    T: new Float32Array([250, 260, 270, 280]),
    Tmax: 280,
    TmaxLocation: [0.115, 0.205, 0.315],
    TbaseAvg: 260,
    Rjc: 0.1,
    totalPower: 100,
    wettedArea: 0.01,
    energyBalance: { Qin: 100, Qout: 100, relError: 0 },
    iterations: 12,
    residual: 1e-8,
    warnings: [],
  };
  return { ...base, ...overrides };
}

function makeChannel(id: number, x: number[], h: number[]): ChannelResult {
  const count = Math.max(x.length, h.length);
  return {
    id,
    cellCount: 0,
    length: 0,
    volume: 0,
    avgHydraulicDiameter: 0,
    mdot: 0,
    dP: 0,
    exitQuality: null,
    exitSuperheat: 0,
    dryout: false,
    dryoutS: null,
    dryoutMarginK: 0,
    hMean: 0,
    charge: 0,
    s: new Float64Array(count),
    h: new Float64Array(h),
    x: new Float64Array(x),
    P: new Float64Array(count),
    Tf: new Float64Array(count),
    qpp: new Float64Array(count),
  };
}

function makeChannels(
  channelId: number[] = [-1, 0, 2, 9],
  sBin: number[] = [-1, 1, 0, 0],
): PlateChannelsResult {
  return {
    channels: [makeChannel(0, [0.1, 0.5], [1000, 2000]), makeChannel(2, [0.2, 0.8], [500, 3000])],
    nBins: 2,
    totalDP: 0,
    mixedExitEnthalpy: 0,
    mixedExitSuperheat: 0,
    duty: 0,
    outerIterations: 1,
    converged: true,
    channelId: new Int32Array(channelId),
    sBin: new Int16Array(sBin),
  };
}

function rgb(plan: OverlayColorPlan, instance: number): number[] {
  return Array.from(plan.colors.slice(instance * 3, instance * 3 + 3));
}

function expectRgb(actual: readonly number[], wanted: readonly number[]): void {
  expect(actual).toHaveLength(3);
  for (let i = 0; i < 3; i++) expect(actual[i]).toBeCloseTo(wanted[i], 6);
}

describe('effectiveOverlayMode', () => {
  it('falls every channel-derived request back to temperature when channels are absent', () => {
    expect(effectiveOverlayMode('channels', undefined)).toBe('temperature');
    expect(effectiveOverlayMode('quality', undefined)).toBe('temperature');
    expect(effectiveOverlayMode('h', undefined)).toBe('temperature');
    expect(effectiveOverlayMode('temperature', undefined)).toBe('temperature');
  });

  it('preserves the requested mode when a channel result object exists', () => {
    const channels = makeChannels();
    expect(effectiveOverlayMode('temperature', channels)).toBe('temperature');
    expect(effectiveOverlayMode('channels', channels)).toBe('channels');
    expect(effectiveOverlayMode('quality', channels)).toBe('quality');
    expect(effectiveOverlayMode('h', channels)).toBe('h');
  });
});

describe('buildCadPlan', () => {
  const merged: TriangleMesh = { positions: new Float32Array([0, 0, 0, 1, 0, 0, 0, 1, 0]) };

  it('uses split bodies in input order, skips empty bodies, and marks hidden indices as ghosts', () => {
    const bodies: TriangleMesh[] = [
      { positions: new Float32Array([1, 2, 3]) },
      { positions: new Float32Array() },
      { positions: new Float32Array([4, 5, 6]) },
    ];
    const plan = buildCadPlan(merged, bodies, [0, 1]);
    expect(plan.source).toBe('bodies');
    expect(plan.preferenceIdentity).toBe(bodies);
    expect(plan.surfaces).toHaveLength(2);
    expect(plan.surfaces[0]).toEqual({ positions: bodies[0].positions, ghost: true, bodyIndex: 0 });
    expect(plan.surfaces[0].positions).toBe(bodies[0].positions);
    expect(plan.surfaces[1]).toEqual({ positions: bodies[2].positions, ghost: false, bodyIndex: 2 });
  });

  it('does not fall back to the merged mesh when a non-empty bodies array has no triangles', () => {
    const bodies: TriangleMesh[] = [{ positions: new Float32Array() }];
    const plan = buildCadPlan(merged, bodies, []);
    expect(plan.source).toBe('bodies');
    expect(plan.surfaces).toEqual([]);
  });

  it('uses the merged mesh for null or empty bodies while retaining the existing preference identity', () => {
    const fromNull = buildCadPlan(merged, null, []);
    expect(fromNull.source).toBe('merged');
    expect(fromNull.preferenceIdentity).toBe(merged);
    expect(fromNull.surfaces[0]).toEqual({ positions: merged.positions, ghost: false, bodyIndex: null });

    const emptyBodies: TriangleMesh[] = [];
    const fromEmpty = buildCadPlan(merged, emptyBodies, []);
    expect(fromEmpty.source).toBe('merged');
    expect(fromEmpty.preferenceIdentity).toBe(emptyBodies);
  });

  it('returns no surfaces for absent or empty merged geometry', () => {
    expect(buildCadPlan(null, null, []).source).toBe('none');
    expect(buildCadPlan({ positions: new Float32Array() }, null, []).surfaces).toEqual([]);
  });
});

describe('buildLoadStackPlan', () => {
  const bounds: [[number, number, number], [number, number, number]] = [
    [0.1, -0.2, 0.03],
    [0.16, -0.15, 0.036],
  ];
  const ihs = { x: 0.005, y: 0.005, w: 0.04, d: 0.03, thicknessMm: 2 };
  const sources: HeatSourceRect[] = [
    { x: 0.01, y: 0.01, w: 0.01, d: 0.005, power: 100 },
    { x: 0.05, y: 0.035, w: 0.005, d: 0.005, power: 50 },
  ];

  it('places the IHS against min-z, covered sources below it, and off-slab sources on the plate', () => {
    const plan = buildLoadStackPlan(bounds, sources, ihs);
    expect(plan).toHaveLength(3);
    expect(plan[0]).toMatchObject({
      role: 'ihs',
      sourceIndex: null,
      size: [0.04, 0.03, 0.002],
      colorHex: 0x53d7f0,
      opacity: 0.28,
    });
    expect(plan[0].worldCenter[0]).toBeCloseTo(0.125, 12);
    expect(plan[0].worldCenter[1]).toBeCloseTo(-0.18, 12);
    expect(plan[0].worldCenter[2]).toBeCloseTo(0.029, 12);
    expect(plan[1].role).toBe('source');
    expect(plan[1].sourceIndex).toBe(0);
    expect(plan[1].worldCenter[0]).toBeCloseTo(0.115, 12);
    expect(plan[1].worldCenter[1]).toBeCloseTo(-0.1875, 12);
    expect(plan[1].worldCenter[2]).toBeCloseTo(0.0275, 12);
    expect(plan[1].size).toEqual([0.01, 0.005, SOURCE_LAYER_THICKNESS_M]);
    expect(plan[2].sourceIndex).toBe(1);
    expect(plan[2].worldCenter[2]).toBe(0.0295);
  });

  it('renders source annotations without an IHS and rejects unusable geometry defensively', () => {
    const bare = buildLoadStackPlan(bounds, sources, undefined);
    expect(bare.map((box) => box.role)).toEqual(['source', 'source']);
    expect(bare.every((box) => box.worldCenter[2] === 0.0295)).toBe(true);
    expect(buildLoadStackPlan(null, sources, ihs)).toEqual([]);
    expect(
      buildLoadStackPlan(bounds, [{ ...sources[0], w: 0 }, { ...sources[1], x: NaN }], {
        ...ihs,
        thicknessMm: -1,
      }),
    ).toEqual([]);
  });
});

describe('cameraFrameForBounds', () => {
  it('computes the current target, default position, clip planes, and dolly clamps', () => {
    const frame = cameraFrameForBounds([0.01, -0.02, 0.03], [0.11, 0.02, 0.05]);
    expect(frame.target).toEqual([0.06, 0, 0.04]);
    expect(frame.size).toBeCloseTo(0.1, 12);
    expect(frame.position[0]).toBeCloseTo(0.17, 12);
    expect(frame.position[1]).toBeCloseTo(-0.15, 12);
    expect(frame.position[2]).toBeCloseTo(0.16, 12);
    expect(frame.near).toBeCloseTo(0.001, 12);
    expect(frame.far).toBeCloseTo(10, 12);
    expect(frame.minDistance).toBeCloseTo(0.04, 12);
    expect(frame.maxDistance).toBeCloseTo(1.2, 12);
  });

  it('floors degenerate geometry to a 1 mm framing size', () => {
    const frame = cameraFrameForBounds([2, 3, 4], [2, 3, 4]);
    expect(frame.target).toEqual([2, 3, 4]);
    expect(frame.size).toBe(1e-3);
    expect(frame.near).toBe(1e-5);
    expect(frame.far).toBe(0.1);
  });
});

describe('buildVoxelPlan', () => {
  it('rejects absent, failed, zero-sized, and mismatched solved fields', () => {
    expect(buildVoxelPlan(null)).toBeNull();
    expect(buildVoxelPlan(makeResult({ ok: false }))).toBeNull();
    expect(
      buildVoxelPlan(
        makeResult({
          grid: { nx: 0, ny: 1, nz: 1, dx: 0.01, origin: [0, 0, 0] },
          solid: new Uint8Array(),
          T: new Float32Array(),
        }),
      ),
    ).toBeNull();
    expect(buildVoxelPlan(makeResult({ solid: new Uint8Array(3) }))).toBeNull();
    expect(buildVoxelPlan(makeResult({ T: new Float32Array(3) }))).toBeNull();
  });

  it('rejects fields without a finite solid temperature', () => {
    expect(buildVoxelPlan(makeResult({ T: new Float32Array([NaN, NaN, NaN, NaN]) }))).toBeNull();
    expect(
      buildVoxelPlan(
        makeResult({
          solid: new Uint8Array([0, 0, 0, 0]),
          T: new Float32Array([250, 260, 270, 280]),
        }),
      ),
    ).toBeNull();
  });

  it('emits z-sorted surface indices, exact world centers, colors, layer counts, and marker', () => {
    const plan = buildVoxelPlan(makeResult());
    expect(plan).not.toBeNull();
    expect(plan!.surfaceIndices).toEqual([0, 1, 2, 3]);
    expect(plan!.cumByLayer).toEqual([0, 2, 4]);
    const wantedCenters = [
      0.105, 0.205, 0.305,
      0.115, 0.205, 0.305,
      0.105, 0.205, 0.315,
      0.115, 0.205, 0.315,
    ];
    Array.from(plan!.worldCenters).forEach((value, i) =>
      expect(value).toBeCloseTo(wantedCenters[i], 12),
    );
    expect(plan!.tempRange).toEqual([250, 280]);
    expectRgb(Array.from(plan!.temperatureColors.slice(0, 3)), tempColor(0));
    expectRgb(Array.from(plan!.temperatureColors.slice(9, 12)), tempColor(1));
    expect(plan!.marker!.center).toEqual([0.115, 0.205, 0.315]);
    expect(plan!.marker!.radius).toBeCloseTo(0.011, 12);
  });

  it('uses a unit span for a uniform field and neutral gray for non-finite surface values', () => {
    const uniform = buildVoxelPlan(makeResult({ T: new Float32Array([260, 260, 260, 260]) }));
    expect(uniform).not.toBeNull();
    for (let n = 0; n < 4; n++)
      expectRgb(Array.from(uniform!.temperatureColors.slice(n * 3, n * 3 + 3)), tempColor(0));

    const withNaN = buildVoxelPlan(makeResult({ T: new Float32Array([250, NaN, 270, 280]) }));
    expect(withNaN).not.toBeNull();
    expectRgb(Array.from(withNaN!.temperatureColors.slice(3, 6)), tempColor(NaN));
  });

  it('omits the Tmax marker when any coordinate is non-finite', () => {
    const plan = buildVoxelPlan(makeResult({ TmaxLocation: [0, NaN, 0] }));
    expect(plan?.marker).toBeNull();
  });
});

describe('buildOverlayColorPlan', () => {
  it('rebuilds the temperature buffer and falls channel modes back when channels are absent', () => {
    const result = makeResult();
    const voxels = buildVoxelPlan(result)!;
    const temperature = buildOverlayColorPlan('temperature', result, voxels.surfaceIndices)!;
    const fallback = buildOverlayColorPlan('quality', result, voxels.surfaceIndices)!;
    expect(temperature.mode).toBe('temperature');
    expect(fallback.mode).toBe('temperature');
    expect(fallback.colors).toEqual(temperature.colors);
    expect(temperature.colors).toEqual(voxels.temperatureColors);
  });

  it('maps channel ids in surface-index order, including neutral missing ids', () => {
    const result = makeResult({ channels: makeChannels() });
    const plan = buildOverlayColorPlan('channels', result, [0, 1, 2, 3])!;
    expect(plan.mode).toBe('channels');
    expectRgb(rgb(plan, 0), channelColor(-1));
    expectRgb(rgb(plan, 1), channelColor(0));
    expectRgb(rgb(plan, 2), channelColor(2));
    expectRgb(rgb(plan, 3), channelColor(9));
  });

  it('maps quality through channel id and per-channel bin, with invalid lookups neutral', () => {
    const result = makeResult({ channels: makeChannels() });
    const plan = buildOverlayColorPlan('quality', result, [0, 1, 2, 3])!;
    expect(plan.mode).toBe('quality');
    expectRgb(rgb(plan, 0), qualityColor(NaN));
    expectRgb(rgb(plan, 1), qualityColor(0.5));
    expectRgb(rgb(plan, 2), qualityColor(0.2));
    expectRgb(rgb(plan, 3), qualityColor(NaN));
  });

  it('normalizes h over every finite channel profile value before mapping surface voxels', () => {
    const result = makeResult({ channels: makeChannels() });
    const plan = buildOverlayColorPlan('h', result, [0, 1, 2, 3])!;
    // Global finite range = [500, 3000]. id 0/bin 1 = 2000 -> 0.6.
    expectRgb(rgb(plan, 0), tempColor(NaN));
    expectRgb(rgb(plan, 1), tempColor((2000 - 500) / (3000 - 500)));
    expectRgb(rgb(plan, 2), tempColor(0));
    expectRgb(rgb(plan, 3), tempColor(NaN));
  });

  it('uses neutral colors for all-invalid h profiles and short overlay arrays', () => {
    const channels = makeChannels([0], [0]);
    channels.channels = [makeChannel(0, [0.1], [NaN])];
    const result = makeResult({ channels });
    const h = buildOverlayColorPlan('h', result, [0, 1])!;
    expectRgb(rgb(h, 0), tempColor(NaN));
    expectRgb(rgb(h, 1), tempColor(NaN));
    const ids = buildOverlayColorPlan('channels', result, [0, 1])!;
    expectRgb(rgb(ids, 1), channelColor(-1));
  });

  it('returns null for failed results or temperature fields with no finite solid value', () => {
    expect(buildOverlayColorPlan('temperature', makeResult({ ok: false }), [0])).toBeNull();
    expect(
      buildOverlayColorPlan(
        'temperature',
        makeResult({ T: new Float32Array([NaN, NaN, NaN, NaN]) }),
        [0],
      ),
    ).toBeNull();
  });
});

describe('buildSlicePlan', () => {
  const voxels = buildVoxelPlan(
    makeResult({
      grid: { nx: 1, ny: 1, nz: 3, dx: 0.002, origin: [0, 0, 0.01] },
      solid: new Uint8Array([1, 1, 1]),
      T: new Float32Array([250, 260, 270]),
    }),
  )!;

  it('uses Math.round after percentage scaling and enforces at least one layer', () => {
    expect(buildSlicePlan(voxels, 1)).toEqual({ layers: 1, instanceCount: 1, worldZ: 0.012 });
    expect(buildSlicePlan(voxels, 50)).toEqual({ layers: 2, instanceCount: 2, worldZ: 0.014 });
    expect(buildSlicePlan(voxels, 100)).toEqual({ layers: 3, instanceCount: 3, worldZ: 0.016 });
  });

  it('clamps finite and infinite percentages to the available layer interval', () => {
    expect(buildSlicePlan(voxels, -100)?.layers).toBe(1);
    expect(buildSlicePlan(voxels, 500)?.layers).toBe(3);
    expect(buildSlicePlan(voxels, Infinity)?.layers).toBe(3);
    expect(buildSlicePlan(voxels, -Infinity)?.layers).toBe(1);
  });

  it('returns null without voxels or when a NaN percentage cannot index the cumulative table', () => {
    expect(buildSlicePlan(null, 50)).toBeNull();
    expect(buildSlicePlan(voxels, NaN)).toBeNull();
  });
});

describe('buildPortGizmoPlan', () => {
  const bounds: [[number, number, number], [number, number, number]] = [
    [0.1, 0.2, 0.3],
    [0.5, 0.6, 0.7],
  ];
  const box: PortRegion = { shape: 'box', min: [0.01, 0.02, 0.03], max: [0.04, 0.02, 0.01] };
  const sphere: PortRegion = { shape: 'sphere', center: [0.05, 0.06, 0.07], radius: 0.008 };

  it('converts inlet box and outlet sphere from plate-local to world space in that order', () => {
    const plan = buildPortGizmoPlan(bounds, 'internalChannels', box, sphere);
    expect(plan).toHaveLength(2);
    expect(plan[0]).toEqual({
      shape: 'box',
      role: 'inlet',
      colorHex: 0x35d07f,
      size: [0.03, 1e-4, 1e-4],
      worldCenter: [0.125, 0.22, 0.32],
    });
    expect(plan[1]).toEqual({
      shape: 'sphere',
      role: 'outlet',
      colorHex: 0xff8a2a,
      radius: 0.008,
      worldCenter: [0.15000000000000002, 0.26, 0.37],
    });
  });

  it('supports either single port and preserves a sphere radius verbatim', () => {
    const [only] = buildPortGizmoPlan(bounds, 'allExceptBase', null, {
      shape: 'sphere',
      center: [0, 0, 0],
      radius: 0,
    });
    expect(only.role).toBe('outlet');
    expect(only.shape).toBe('sphere');
    if (only.shape === 'sphere') expect(only.radius).toBe(0);
  });

  it('suppresses every port without bounds or in flooded-pool mode', () => {
    expect(buildPortGizmoPlan(null, 'internalChannels', box, sphere)).toEqual([]);
    expect(buildPortGizmoPlan(bounds, 'floodedPool', box, sphere)).toEqual([]);
    expect(buildPortGizmoPlan(bounds, 'internalChannels', null, null)).toEqual([]);
  });
});

describe('deriveViewportPresentation', () => {
  const emptyMesh: TriangleMesh = { positions: new Float32Array() };

  it('preserves the HUD geometry policy and derives field/range from the validated voxel plan', () => {
    const result = makeResult();
    const voxelPlan = buildVoxelPlan(result);
    const presentation = deriveViewportPresentation({
      mesh: emptyMesh,
      bodies: null,
      result,
      requestedMode: 'quality',
      voxelPlan,
    });
    expect(presentation).toEqual({
      hasGeometry: true,
      hasField: true,
      hasChannels: false,
      effectiveMode: 'temperature',
      tempRange: [250, 280],
    });
  });

  it('counts a non-empty bodies array as geometry and exposes channel overlays only for ok results', () => {
    const channels = makeChannels();
    const ok = makeResult({ channels });
    const bodies = [emptyMesh];
    expect(
      deriveViewportPresentation({
        mesh: null,
        bodies,
        result: ok,
        requestedMode: 'h',
        voxelPlan: null,
      }),
    ).toEqual({
      hasGeometry: true,
      hasField: false,
      hasChannels: true,
      effectiveMode: 'h',
      tempRange: null,
    });

    const failed = makeResult({ ok: false, channels });
    const failedPresentation = deriveViewportPresentation({
      mesh: null,
      bodies: null,
      result: failed,
      requestedMode: 'channels',
      voxelPlan: null,
    });
    expect(failedPresentation.hasGeometry).toBe(false);
    expect(failedPresentation.hasChannels).toBe(false);
    expect(failedPresentation.effectiveMode).toBe('temperature');
  });
});
