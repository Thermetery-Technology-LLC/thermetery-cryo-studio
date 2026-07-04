/**
 * STUB — replaced by the plate agent.
 * Contract:
 *   runPlateSim(input, onProgress?) — voxelize mesh + steady FDM conduction solve.
 *   parseSTL(buffer) — binary or ASCII STL → TriangleMesh (units as-authored; caller scales).
 *   scaleMesh(mesh, factor) — returns a new scaled mesh.
 *   generateSamplePlate() — procedural finned copper cold plate (~60×60×15 mm) in meters,
 *     watertight, with internal channels detectable in 'internalChannels' mode.
 *   loadPresets — LoadPreset[] (uniform, Threadripper-style chiplets, A100+HBM).
 */
import type { LoadPreset, PlateSimInput, PlateSimResult, TriangleMesh } from '../types';

export function runPlateSim(
  input: PlateSimInput,
  onProgress?: (pct: number | null, note: string) => void,
): PlateSimResult {
  void input;
  void onProgress;
  throw new Error('plate module not implemented yet');
}

export function parseSTL(buffer: ArrayBuffer): TriangleMesh {
  void buffer;
  throw new Error('plate module not implemented yet');
}

export function scaleMesh(mesh: TriangleMesh, factor: number): TriangleMesh {
  void mesh;
  void factor;
  throw new Error('plate module not implemented yet');
}

export function generateSamplePlate(): TriangleMesh {
  throw new Error('plate module not implemented yet');
}

export const loadPresets: LoadPreset[] = [];
