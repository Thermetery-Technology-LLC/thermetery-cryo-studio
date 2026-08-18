/** Pure imported-mesh derivation and Plate Lab mesh-state transitions. */
import type {
  BoilingCorrelation,
  HeatSourceRect,
  PlateSimResult,
  TriangleMesh,
} from '../engine/types';
import type { PlateChannelCycleContext } from '../domain/graph/plateChannelContext';
import {
  loadFaceRotation,
  rotateMesh90,
  splitComponents,
  translateMesh,
} from '../engine/plate/stl';
import type { PlateInputState } from './plateInput';
import type { OptionalField } from './optionalField';

/** Which imported face is rotated onto the solver's z-min load face. */
export type LoadFace = '-z' | '+z' | '-x' | '+x' | '-y' | '+y';

export interface MeshImportSettings {
  loadFace: LoadFace;
  center: boolean;
  hiddenBodies: number[];
}

export interface PlateResultPresentationProvenance {
  loadSources: HeatSourceRect[];
  channelsCorrelation: BoilingCorrelation | null;
  /** From-cycle loop/TXV context captured by the accepted Plate solve. */
  channelCycleContext: PlateChannelCycleContext | null;
  /** E7ε: the bath fluid this solve ran, so the result titles honestly (null ⇒ not a bath solve). */
  bathFluid: string | null;
  /**
   * D-V4-8 (0.4.2 review MAJOR-1): true IFF this solve's POOL state came From cycle — a
   * floodedPool run whose pool spec RESOLVED off the cycle loop (wettedMode 'floodedPool' +
   * channels.source 'fromCycle' + input.flooded present, which on that source branch requires a
   * solved loop). This is the signal the solve-for plate-local advisory keys on; the
   * channels-only `channelCycleContext` is mutually exclusive with a pool run and must NOT be
   * used for it. A bath's pool state (bathPressure/bathTemp UI keys) NEVER comes from the cycle
   * — and channels.source defaults to 'fromCycle' — so a bath solve is always false here.
   */
  poolFromCycle: boolean;
  /**
   * E12β (D-E12-3): true IFF the pool spec this solve ran with CARRIED a jet array. The readout
   * needs the INPUT-side fact, the D-V4-8 `poolFromCycle` way: a result alone cannot tell "no jet
   * authored" from "jet authored and DROPPED" (both leave the credit unapplied), and the dropped
   * case is precisely the one a reader must not miss.
   */
  jetRequested: boolean;
  /**
   * E12β (D-E12-6): the chfMultiplier the accepted run's array AUTHORED, or null on the
   * correlation path. On an override that neither the cap nor the floor bound, this value IS the
   * effective ceiling multiple by definition, so the readout can state it without asking the
   * engine for a number it does not publish.
   */
  jetOverride: number | null;
}

/** Session/derivation fields layered around the solve-facing PlateInputState. */
export interface PlateMeshSessionState {
  meshName: string | null;
  meshTriangles: number;
  meshBounds: [[number, number, number], [number, number, number]] | null;
  result: PlateSimResult | null;
  /** Input snapshot paired with `result`; presentation must never mix in later edits. */
  resultPresentationProvenance: PlateResultPresentationProvenance | null;
  expectedMeshName: string | null;
  meshImport: MeshImportSettings;
  rawImport: TriangleMesh | null;
  bodies: TriangleMesh[] | null;
}

export type PlateMeshTransitionState = PlateInputState & PlateMeshSessionState;
type TransitionResult<T extends PlateMeshTransitionState> =
  Omit<T, keyof PlateMeshTransitionState> & PlateMeshTransitionState;

const LOAD_FACES: readonly LoadFace[] = ['-z', '+z', '-x', '+x', '-y', '+y'];

export function defaultMeshImportSettings(): MeshImportSettings {
  return { loadFace: '-z', center: false, hiddenBodies: [] };
}

function sameMeshImportSettings(a: MeshImportSettings, b: MeshImportSettings): boolean {
  return (
    a.loadFace === b.loadFace &&
    a.center === b.center &&
    a.hiddenBodies.length === b.hiddenBodies.length &&
    a.hiddenBodies.every((value, index) => value === b.hiddenBodies[index])
  );
}

/** Sanitize persisted or UI-patched transform parameters field by field. */
export function sanitizeMeshImport(value: unknown): MeshImportSettings {
  const defaults = defaultMeshImportSettings();
  if (value === null || typeof value !== 'object') return defaults;
  const candidate = value as Record<string, unknown>;
  return {
    loadFace: (LOAD_FACES as readonly string[]).includes(candidate.loadFace as string)
      ? (candidate.loadFace as LoadFace)
      : defaults.loadFace,
    center: candidate.center === true,
    hiddenBodies: Array.isArray(candidate.hiddenBodies)
      ? candidate.hiddenBodies.filter(
          (index): index is number =>
            typeof index === 'number' &&
            Number.isInteger(index) &&
            index >= 0 &&
            index < 10000,
        )
      : defaults.hiddenBodies,
  };
}

export function meshBoundsOf(
  mesh: TriangleMesh,
): [[number, number, number], [number, number, number]] {
  const min: [number, number, number] = [Infinity, Infinity, Infinity];
  const max: [number, number, number] = [-Infinity, -Infinity, -Infinity];
  for (let i = 0; i < mesh.positions.length; i += 3) {
    for (let axis = 0; axis < 3; axis++) {
      const value = mesh.positions[i + axis];
      if (value < min[axis]) min[axis] = value;
      if (value > max[axis]) max[axis] = value;
    }
  }
  return [min, max];
}

/**
 * Re-derive the imported-mesh pipeline in pinned order: rotate, split, filter
 * visible bodies, optionally center the visible bounds, then merge in stable
 * component order. Hidden bodies receive the same translation for ghosting.
 */
export function deriveImportedMesh(
  raw: TriangleMesh,
  settings: MeshImportSettings,
): { bodies: TriangleMesh[]; merged: TriangleMesh | null } {
  const rotation = loadFaceRotation(settings.loadFace);
  const rotated = rotateMesh90(raw, rotation.axis, rotation.turns);
  const components = splitComponents(rotated);
  const hidden = new Set(settings.hiddenBodies);
  const isVisible = (index: number): boolean => !hidden.has(index);

  let dx = 0;
  let dy = 0;
  let dz = 0;
  if (settings.center) {
    const min: [number, number, number] = [Infinity, Infinity, Infinity];
    const max: [number, number, number] = [-Infinity, -Infinity, -Infinity];
    let any = false;
    for (let i = 0; i < components.length; i++) {
      if (!isVisible(i)) continue;
      any = true;
      const positions = components[i].positions;
      for (let j = 0; j < positions.length; j += 3) {
        for (let axis = 0; axis < 3; axis++) {
          const value = positions[j + axis];
          if (value < min[axis]) min[axis] = value;
          if (value > max[axis]) max[axis] = value;
        }
      }
    }
    if (any) {
      dx = -(min[0] + max[0]) / 2;
      dy = -(min[1] + max[1]) / 2;
      dz = -min[2];
    }
  }

  const bodies =
    dx !== 0 || dy !== 0 || dz !== 0
      ? components.map((component) => translateMesh(component, dx, dy, dz))
      : components;

  let total = 0;
  for (let i = 0; i < bodies.length; i++) {
    if (isVisible(i)) total += bodies[i].positions.length;
  }
  let merged: TriangleMesh | null = null;
  if (total > 0) {
    const positions = new Float32Array(total);
    let write = 0;
    for (let i = 0; i < bodies.length; i++) {
      if (!isVisible(i)) continue;
      positions.set(bodies[i].positions, write);
      write += bodies[i].positions.length;
    }
    merged = { positions };
  }
  return { bodies, merged };
}

/** Adopt non-import geometry and clear import-only derivation state. */
export function replacePlateMesh<T extends PlateMeshTransitionState>(
  state: T,
  mesh: TriangleMesh | null,
  name: string | null,
): TransitionResult<T> {
  return {
    ...state,
    mesh,
    meshName: name,
    meshTriangles: mesh ? mesh.positions.length / 9 : 0,
    meshBounds: mesh ? meshBoundsOf(mesh) : null,
    result: null,
    resultPresentationProvenance: null,
    rawImport: null,
    bodies: null,
    meshImport: defaultMeshImportSettings(),
    expectedMeshName:
      name !== null && name === state.expectedMeshName ? null : state.expectedMeshName,
  };
}

/** Import an STL, retaining saved transforms only for the expected/current file. */
export function importPlateMeshState<T extends PlateMeshTransitionState>(
  state: T,
  mesh: TriangleMesh,
  name: string,
): TransitionResult<T> {
  const keepSettings = name === state.expectedMeshName || name === state.meshName;
  const meshImport = keepSettings ? state.meshImport : defaultMeshImportSettings();
  const { bodies, merged } = deriveImportedMesh(mesh, meshImport);
  return {
    ...state,
    meshImport,
    rawImport: mesh,
    bodies,
    mesh: merged,
    meshName: name,
    meshTriangles: merged ? merged.positions.length / 9 : 0,
    meshBounds: merged ? meshBoundsOf(merged) : null,
    result: null,
    resultPresentationProvenance: null,
    expectedMeshName: name === state.expectedMeshName ? null : state.expectedMeshName,
  };
}

/** Patch import settings and re-derive live geometry when a raw import exists. */
export function updatePlateMeshImport<T extends PlateMeshTransitionState>(
  state: T,
  patch: Partial<MeshImportSettings>,
): TransitionResult<T> {
  const meshImport = sanitizeMeshImport({ ...state.meshImport, ...patch });
  if (!state.rawImport) return { ...state, meshImport };
  const { bodies, merged } = deriveImportedMesh(state.rawImport, meshImport);
  return {
    ...state,
    meshImport,
    bodies,
    mesh: merged,
    meshTriangles: merged ? merged.positions.length / 9 : 0,
    meshBounds: merged ? meshBoundsOf(merged) : null,
    result: null,
    resultPresentationProvenance: null,
  };
}

/** Apply persisted transform presence while keeping geometry session-owned. */
export function adoptPersistedPlateMesh<T extends PlateMeshTransitionState>(
  state: T,
  persisted: OptionalField<MeshImportSettings>,
  fileMeshName: string | null,
): TransitionResult<T> {
  const meshImport = persisted.present ? persisted.value : state.meshImport;
  const importChanged =
    persisted.present && !sameMeshImportSettings(meshImport, state.meshImport);
  const derived = importChanged && state.rawImport
    ? deriveImportedMesh(state.rawImport, meshImport)
    : null;
  return {
    ...state,
    meshImport,
    mesh: derived ? derived.merged : state.mesh,
    meshName: state.meshName,
    meshTriangles: derived
      ? derived.merged
        ? derived.merged.positions.length / 9
        : 0
      : state.meshTriangles,
    meshBounds: derived
      ? derived.merged
        ? meshBoundsOf(derived.merged)
        : null
      : state.meshBounds,
    bodies: derived ? derived.bodies : state.bodies,
    result: null,
    resultPresentationProvenance: null,
    expectedMeshName:
      fileMeshName !== null && fileMeshName !== state.meshName ? fileMeshName : null,
  };
}
