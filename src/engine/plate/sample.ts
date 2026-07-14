/**
 * Procedural sample cold plate (copper, all coordinates in METERS).
 *
 * Geometry: outer block 60 × 60 × 8 mm with five internal coolant channels,
 * each 5 mm wide (y) × 4 mm tall (z), running along x, floor thickness 2 mm,
 * evenly spaced across y (12 mm pitch, channel y-starts at 4 mm).
 *
 * The channels are inset 2 mm from each x end (they run x ∈ [2, 58] mm) so the
 * cavities are fully ENCLOSED: a channel that broke through the end faces
 * would be flood-fill-connected to the domain boundary during void
 * classification and would NOT be detected as an internal channel. The 2 mm
 * end walls stand in for the inlet/outlet manifold of a real plate.
 *
 * Construction — extrusion of a 2D (y,z) profile (outer rectangle minus five
 * rectangular holes) along x:
 *  - walls: one quad along x per profile edge (outer edges span the full
 *    60 mm; hole edges span the channel length),
 *  - side caps at x = 0 / 60 mm: the section there is solid, decomposed into
 *    axis-aligned rectangle strips (below / beside–between / above the holes),
 *    2 triangles per rectangle,
 *  - channel end caps at x = 2 / 58 mm: one rectangle per hole.
 * Every face is emitted with outward-facing winding (outward from the solid).
 * The mesh is watertight; a test verifies via voxelization that all five
 * channels classify as internal voids in 'internalChannels' mode.
 */
import type { TriangleMesh } from '../types';

const X = 0.06; // m
const Y = 0.06;
const Z = 0.008;
const CH_X0 = 0.002;
const CH_X1 = 0.058;
const CH_Z0 = 0.002; // floor thickness
const CH_Z1 = 0.006; // floor + channel height
const CH_W = 0.005;
/** Channel y-start positions (12 mm pitch). */
const CH_Y0 = [0.004, 0.016, 0.028, 0.04, 0.052];

type V3 = [number, number, number];

/** Push a quad as two triangles; (a,b,c,d) counter-clockwise seen from outside. */
function quad(out: number[], a: V3, b: V3, c: V3, d: V3): void {
  out.push(...a, ...b, ...c, ...a, ...c, ...d);
}

export function generateSamplePlate(): TriangleMesh {
  const t: number[] = [];

  // --- extruded walls from the outer profile edges (full length in x) --------
  // bottom (z=0), outward normal -z
  quad(t, [0, 0, 0], [0, Y, 0], [X, Y, 0], [X, 0, 0]);
  // top (z=Z), +z
  quad(t, [0, 0, Z], [X, 0, Z], [X, Y, Z], [0, Y, Z]);
  // y=0 wall, -y
  quad(t, [0, 0, 0], [X, 0, 0], [X, 0, Z], [0, 0, Z]);
  // y=Y wall, +y
  quad(t, [0, Y, 0], [0, Y, Z], [X, Y, Z], [X, Y, 0]);

  // --- side caps at x = 0 and x = X (solid sections; strip decomposition) ----
  // Strips echo the profile decomposition: below the holes, the hole band
  // (solid at the cap plane), and above the holes.
  const capStrips: Array<[number, number]> = [
    [0, CH_Z0],
    [CH_Z0, CH_Z1],
    [CH_Z1, Z],
  ];
  for (const [z0, z1] of capStrips) {
    // x = 0 cap, -x
    quad(t, [0, 0, z0], [0, 0, z1], [0, Y, z1], [0, Y, z0]);
    // x = X cap, +x
    quad(t, [X, 0, z0], [X, Y, z0], [X, Y, z1], [X, 0, z1]);
  }

  // --- per-channel surfaces (walls from hole edges + end caps) ---------------
  for (const y0 of CH_Y0) {
    const y1 = y0 + CH_W;
    // floor of channel (solid below → outward normal +z, into the channel)
    quad(t, [CH_X0, y0, CH_Z0], [CH_X1, y0, CH_Z0], [CH_X1, y1, CH_Z0], [CH_X0, y1, CH_Z0]);
    // roof of channel (solid above → -z)
    quad(t, [CH_X0, y0, CH_Z1], [CH_X0, y1, CH_Z1], [CH_X1, y1, CH_Z1], [CH_X1, y0, CH_Z1]);
    // side wall y = y0 (solid at y < y0 → +y)
    quad(t, [CH_X0, y0, CH_Z0], [CH_X0, y0, CH_Z1], [CH_X1, y0, CH_Z1], [CH_X1, y0, CH_Z0]);
    // side wall y = y1 (solid at y > y1 → -y)
    quad(t, [CH_X0, y1, CH_Z0], [CH_X1, y1, CH_Z0], [CH_X1, y1, CH_Z1], [CH_X0, y1, CH_Z1]);
    // end cap x = CH_X0 (solid at x < CH_X0 → +x)
    quad(t, [CH_X0, y0, CH_Z0], [CH_X0, y1, CH_Z0], [CH_X0, y1, CH_Z1], [CH_X0, y0, CH_Z1]);
    // end cap x = CH_X1 (solid at x > CH_X1 → -x)
    quad(t, [CH_X1, y0, CH_Z0], [CH_X1, y0, CH_Z1], [CH_X1, y1, CH_Z1], [CH_X1, y1, CH_Z0]);
  }

  return { positions: new Float32Array(t) };
}

/**
 * Axis-aligned box mesh (12 triangles, outward winding). Handy for tests and
 * simple synthetic plates.
 */
export function makeBoxMesh(min: V3, max: V3): TriangleMesh {
  const [x0, y0, z0] = min;
  const [x1, y1, z1] = max;
  const t: number[] = [];
  quad(t, [x0, y0, z0], [x0, y1, z0], [x1, y1, z0], [x1, y0, z0]); // -z
  quad(t, [x0, y0, z1], [x1, y0, z1], [x1, y1, z1], [x0, y1, z1]); // +z
  quad(t, [x0, y0, z0], [x1, y0, z0], [x1, y0, z1], [x0, y0, z1]); // -y
  quad(t, [x0, y1, z0], [x0, y1, z1], [x1, y1, z1], [x1, y1, z0]); // +y
  quad(t, [x0, y0, z0], [x0, y0, z1], [x0, y1, z1], [x0, y1, z0]); // -x
  quad(t, [x1, y0, z0], [x1, y1, z0], [x1, y1, z1], [x1, y0, z1]); // +x
  return { positions: new Float32Array(t) };
}

/**
 * The sample plate PLUS a fully detached solid island — the sample plate's
 * triangle soup concatenated with a standalone 10 × 10 × 8 mm box at
 * x ∈ [65, 75] mm (a 5 mm void gap past the plate's x = 60 mm end face). The
 * island shares no solid voxel face with the plate and, in `internalChannels`
 * mode, has no wetted face of its own, so its connected component carries no
 * Robin coupling and is excluded from the conduction solve (fdm.ts) — any heat
 * load landing on it is reported back as `excludedPower`. This is the reachable-
 * from-CAD topology that exercises the ISOLATED_SOLID / POWER_DROPPED path on
 * the E1 coupled-channels branch (validation case plate-e1-detached-solid).
 */
export function generateSamplePlateDetached(): TriangleMesh {
  const plate = generateSamplePlate();
  const island = makeBoxMesh([0.065, 0.025, 0], [0.075, 0.035, 0.008]);
  const positions = new Float32Array(plate.positions.length + island.positions.length);
  positions.set(plate.positions, 0);
  positions.set(island.positions, plate.positions.length);
  return { positions };
}
