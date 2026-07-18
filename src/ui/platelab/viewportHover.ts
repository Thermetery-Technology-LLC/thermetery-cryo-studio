/**
 * Pure pick→cell→format logic for the 3D surface-voxel hover readout (D-V4-5).
 *
 * The WebGL raycast (three.js Raycaster against the surface-voxel InstancedMesh)
 * lives in viewportRuntime; it yields an `instanceId`. This module owns the
 * WebGL-free remainder — mapping that instance to the owning cell's linear
 * index, reading the solved temperature, and formatting the tooltip. Kept pure
 * so the whole path is unit-testable without a GL context (the repo's
 * model/logic-beside-the-component pattern, as with slice.ts under SliceView).
 *
 * The tooltip string is ASSEMBLED from the byte-pinned fmtMm/fmtT formatters
 * plus separator fragments at render time — the same composed-readout
 * convention the section-slice hover uses (see bathStringParity.json), so it is
 * not a manifest-pinned literal. It mirrors the slice readout byte-for-byte:
 * per-axis world positions (fmtMm, 1 digit) then the temperature (fmtT, 2
 * digits), with the native ImGui tooltip producing the identical string.
 */
import { fmtMm, fmtT } from '../units';

/** The instance-order buffers the raycast maps against (a VoxelPlan subset). */
export interface VoxelHoverSource {
  /** Linear cell index (idx = i + nx*(j + ny*k)) per instance, instance order. */
  surfaceIndices: readonly number[];
  /** Flat world-meter xyz triples in the SAME instance order. */
  worldCenters: Float64Array;
}

export interface VoxelHoverReadout {
  /** Owning cell's linear index into the solved T field. */
  cellIndex: number;
  /** Solved temperature at the cell, K (finite by construction). */
  tempK: number;
  /** Voxel-center world position, meters. */
  world: [number, number, number];
  /** Tooltip text, byte-identical to the native ImGui tooltip. */
  label: string;
}

/**
 * Resolve a raycast hit on the surface-voxel mesh to a formatted temperature
 * readout. Returns null when the instance is out of range (stale mesh / no hit)
 * or the cell's temperature is non-finite — mirroring SliceView.onMove, which
 * drops non-finite cells so voids never show a tooltip.
 */
export function voxelHoverReadout(
  instanceId: number,
  source: VoxelHoverSource,
  temperatures: Float32Array,
): VoxelHoverReadout | null {
  if (
    !Number.isInteger(instanceId) ||
    instanceId < 0 ||
    instanceId >= source.surfaceIndices.length
  ) {
    return null;
  }
  const cellIndex = source.surfaceIndices[instanceId];
  const tempK = temperatures[cellIndex];
  if (!Number.isFinite(tempK)) return null;

  const offset = instanceId * 3;
  const world: [number, number, number] = [
    source.worldCenters[offset],
    source.worldCenters[offset + 1],
    source.worldCenters[offset + 2],
  ];
  const label =
    `x ${fmtMm(world[0], 1)}, y ${fmtMm(world[1], 1)}, z ${fmtMm(world[2], 1)} → ` +
    fmtT(tempK, 2);
  return { cellIndex, tempK, world, label };
}
