/**
 * Port anchors for the 3D workshop (PLAN-v2 §2.4). Anchors live in PART-LOCAL
 * space (world pose = part Matrix4 × local); world pose composition happens in
 * the tube router / PartsLayer, not here.
 *
 * Port id namespace IS the 2D handle namespace (`PART_PORTS` in
 * src/store/graphTypes.ts) — edges bind to these ids without translation, so
 * every id used below must be identical to the corresponding PART_PORTS entry
 * (registry.test.ts enforces this).
 */
import { Vector3 } from 'three';
import type { PartKind } from '../../../store/graphTypes';

/** One port anchor: position + outward-pointing direction, part-local space, meters. */
export interface PortAnchor {
  /** Port id — matches a PART_PORTS input/output id for this PartKind. */
  id: string;
  /** Position relative to the part's local origin, m. */
  pos: Vector3;
  /** Outward-pointing unit direction the tube leaves along, part-local space. */
  dir: Vector3;
}

const X_POS = new Vector3(1, 0, 0);
const X_NEG = new Vector3(-1, 0, 0);

function anchor(id: string, pos: [number, number, number], dir: Vector3): PortAnchor {
  return { id, pos: new Vector3(...pos), dir: dir.clone() };
}

/**
 * PORT_ANCHORS: per PartKind, the full set of port anchors (inputs + outputs
 * combined — anchors are keyed by id, direction not flow-role). Sizes are
 * chosen to sit on the surface of the matching procedural footprint (parts
 * are ~0.1-0.3 m — small compressors/HVAC components).
 */
export const PORT_ANCHORS: Record<PartKind, readonly PortAnchor[]> = {
  // Vertical cylinder + dome, radius 0.09 m, body height 0.22 m: suction low,
  // discharge high on the shell — plausible hermetic-compressor stub layout.
  compressor: [
    anchor('in', [-0.09, 0.06, 0], X_NEG),
    anchor('out', [0.09, 0.15, 0], X_POS),
  ],

  // Finned slab, 0.28 (w) x 0.18 (h) x 0.09 (d): hot vapor in at top, liquid
  // out at bottom — mirrors the real top-in/bottom-out condenser convention.
  condenser: [
    anchor('in', [-0.14, 0.07, 0], X_NEG),
    anchor('out', [0.14, -0.07, 0], X_POS),
  ],

  // Finned coil block, 0.24 (w) x 0.12 (h) x 0.14 (d): two-phase in one end,
  // superheated vapor out the other, both at mid-height.
  evaporator: [
    anchor('in', [-0.12, 0, 0], X_NEG),
    anchor('out', [0.12, 0, 0], X_POS),
  ],

  // Low copper-toned block, 0.16 (w) x 0.02 (h, above the channel grooves) x
  // 0.1 (d): ports on the short ends at grooved-channel height.
  coldplate: [
    anchor('in', [-0.08, 0.01, 0], X_NEG),
    anchor('out', [0.08, 0.01, 0], X_POS),
  ],

  // Small valve body, 0.05 (w) x 0.05 (h) x 0.05 (d): inline, ports on the
  // short axis.
  txv: [
    anchor('in', [-0.025, 0, 0], X_NEG),
    anchor('out', [0.025, 0, 0], X_POS),
  ],

  // Coiled thin tube, nominal coil diameter 0.06 m: both ends of the coil
  // near the bottom, slightly offset in x so leads don't overlap.
  captube: [
    anchor('in', [-0.03, -0.02, 0], X_NEG),
    anchor('out', [0.03, -0.02, 0], X_POS),
  ],

  // Two stacked cores, low-stage (hot) core on the bottom, high-stage (cold)
  // core on top; each core carries one in/out pair on opposing X ends.
  cascadehx: [
    anchor('hot-in', [-0.08, -0.05, 0], X_NEG),
    anchor('hot-out', [0.08, -0.05, 0], X_POS),
    anchor('cold-in', [-0.08, 0.05, 0], X_NEG),
    anchor('cold-out', [0.08, 0.05, 0], X_POS),
  ],
};

/** Convenience lookup: single anchor by (kind, port id), or undefined if unknown. */
export function portAnchor(kind: PartKind, portId: string): PortAnchor | undefined {
  return PORT_ANCHORS[kind].find((a) => a.id === portId);
}
