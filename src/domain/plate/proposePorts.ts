/**
 * E1 refrigerant-channel port proposal (domain heuristic).
 *
 * Pure geometry — no React, no three.js. Auto-proposes inlet/outlet port
 * regions from a mesh bounding box. Lives in `src/domain` (not the plate-lab UI
 * helpers) because it is solver-facing domain logic, not presentation.
 * SI units (meters).
 */
import type { PortRegion } from '../../engine/types';

/** Fraction of the longest-axis extent used as the auto-proposed port band thickness. */
export const PORT_BAND_FRAC = 0.06;

/**
 * Auto-propose inlet/outlet port regions: two axis-aligned box bands at the two
 * ends of the mesh bounding box's LONGEST HORIZONTAL axis (x or y — z is the
 * thickness axis and never chosen). Each band is `PORT_BAND_FRAC` of that axis'
 * extent thick and spans the full cross-section in the other two axes.
 * Coordinates are PLATE-LOCAL (mesh-bbox min subtracted). Returns null when the
 * bounds are degenerate (no positive horizontal extent).
 */
export function proposePorts(
  boundsMin: [number, number, number],
  boundsMax: [number, number, number],
): { inlet: PortRegion; outlet: PortRegion } | null {
  const ext: [number, number, number] = [
    boundsMax[0] - boundsMin[0],
    boundsMax[1] - boundsMin[1],
    boundsMax[2] - boundsMin[2],
  ];
  if (!(ext[0] > 0) && !(ext[1] > 0)) return null;
  // longest of the two horizontal axes (x=0, y=1); ties resolve to x
  const axis = ext[1] > ext[0] ? 1 : 0;
  if (!(ext[axis] > 0)) return null;
  // plate-local spans the full box from origin to extent on every axis
  const localMin: [number, number, number] = [0, 0, 0];
  const localMax: [number, number, number] = [ext[0], ext[1], ext[2]];
  const band = ext[axis] * PORT_BAND_FRAC;
  const inletMax: [number, number, number] = [...localMax];
  inletMax[axis] = localMin[axis] + band; // low end of the long axis
  const outletMin: [number, number, number] = [...localMin];
  outletMin[axis] = localMax[axis] - band; // high end of the long axis
  return {
    inlet: { shape: 'box', min: [...localMin], max: inletMax },
    outlet: { shape: 'box', min: outletMin, max: [...localMax] },
  };
}
