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
 * E8/α Gate-α rig plate: the memo §2.3 Threadripper cold plate — 88 × 72 × 8 mm copper with SIX
 * internal coolant channels (same 5 mm × 4 mm section, 2 mm floor, 12 mm pitch, 2 mm x-inset),
 * sized to fit the 75.4 × 58.5 mm Threadripper package. Same watertight extrusion topology and
 * emission order as generateSamplePlate — only the outer extent and the sixth channel differ; it
 * reproduces the memo's `generateChanneledPlate(0.088, 0.072, …)` rig byte-for-byte.
 */
export function generateThreadripperPlate(): TriangleMesh {
  const TX = 0.088;
  const TY = 0.072;
  const TZ = 0.008;
  const TCH_X0 = 0.002;
  const TCH_X1 = 0.086; // TX - 0.002
  const TCH_Z0 = 0.002;
  const TCH_Z1 = 0.006;
  const TCH_W = 0.005;
  const TCH_Y0 = [0.004, 0.016, 0.028, 0.04, 0.052, 0.064];
  const t: number[] = [];

  // outer profile walls (full length in x)
  quad(t, [0, 0, 0], [0, TY, 0], [TX, TY, 0], [TX, 0, 0]);
  quad(t, [0, 0, TZ], [TX, 0, TZ], [TX, TY, TZ], [0, TY, TZ]);
  quad(t, [0, 0, 0], [TX, 0, 0], [TX, 0, TZ], [0, 0, TZ]);
  quad(t, [0, TY, 0], [0, TY, TZ], [TX, TY, TZ], [TX, TY, 0]);

  // side caps at x = 0 and x = TX (solid sections; strip decomposition)
  const capStrips: Array<[number, number]> = [
    [0, TCH_Z0],
    [TCH_Z0, TCH_Z1],
    [TCH_Z1, TZ],
  ];
  for (const [z0, z1] of capStrips) {
    quad(t, [0, 0, z0], [0, 0, z1], [0, TY, z1], [0, TY, z0]);
    quad(t, [TX, 0, z0], [TX, TY, z0], [TX, TY, z1], [TX, 0, z1]);
  }

  // per-channel surfaces (walls from hole edges + end caps)
  for (const y0 of TCH_Y0) {
    const y1 = y0 + TCH_W;
    quad(t, [TCH_X0, y0, TCH_Z0], [TCH_X1, y0, TCH_Z0], [TCH_X1, y1, TCH_Z0], [TCH_X0, y1, TCH_Z0]);
    quad(t, [TCH_X0, y0, TCH_Z1], [TCH_X0, y1, TCH_Z1], [TCH_X1, y1, TCH_Z1], [TCH_X1, y0, TCH_Z1]);
    quad(t, [TCH_X0, y0, TCH_Z0], [TCH_X0, y0, TCH_Z1], [TCH_X1, y0, TCH_Z1], [TCH_X1, y0, TCH_Z0]);
    quad(t, [TCH_X0, y1, TCH_Z0], [TCH_X1, y1, TCH_Z0], [TCH_X1, y1, TCH_Z1], [TCH_X0, y1, TCH_Z1]);
    quad(t, [TCH_X0, y0, TCH_Z0], [TCH_X0, y1, TCH_Z0], [TCH_X0, y1, TCH_Z1], [TCH_X0, y0, TCH_Z1]);
    quad(t, [TCH_X1, y0, TCH_Z0], [TCH_X1, y0, TCH_Z1], [TCH_X1, y1, TCH_Z1], [TCH_X1, y1, TCH_Z0]);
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
 * Procedural bath POT for the E7α bath-family goldens (LN2 pot / dry-ice bath).
 *
 * A copper pot: a 40 × 40 × 24 mm block with a 28 × 28 mm rectangular interior cavity carved
 * from the top down to a 6 mm floor (6 mm walls all round). The die is bolted to the EXTERIOR
 * base; the coolant is poured INSIDE the cavity, which is OPEN at the top — so the bath solve
 * seals the rim (BathSpec.seal, D-E7-18) to make the interior classify VOID_INTERNAL. Voxelized
 * at 2 mm this gives a 20 × 20 × 12 grid whose cavity is a 14 × 14 × 9 void (i,j ∈ [3,16], k ∈
 * [3,11]); the k = 11 mouth layer is the seal target.
 *
 * Only the HORIZONTAL faces drive the z-column ray parity (vertical walls project to zero XY
 * area and are skipped, voxelize.ts): outer bottom (−z), the top RIM FRAME (+z, over the wall
 * band only — never over the cavity), and the inner cavity floor (+z). Every column then has
 * exactly two balanced crossings (bottom enter, rim/floor exit). The vertical walls are still
 * emitted so the mesh is a proper watertight manifold for any downstream use.
 */
export function generateBathPot(): TriangleMesh {
  const PX = 0.04; // outer x/y, m
  const PY = 0.04;
  const PZ = 0.024; // outer height, m
  const WALL = 0.006; // wall thickness (x/y), m
  const FLOOR = 0.006; // floor thickness = cavity floor top z, m
  const cx0 = WALL; // cavity x-range [cx0, cx1]
  const cx1 = PX - WALL;
  const cy0 = WALL; // cavity y-range [cy0, cy1]
  const cy1 = PY - WALL;
  const t: number[] = [];

  // --- horizontal faces (drive voxelization) -------------------------------------------------
  // outer bottom z=0, −z
  quad(t, [0, 0, 0], [0, PY, 0], [PX, PY, 0], [PX, 0, 0]);
  // top rim FRAME at z=PZ (+z), outer rect minus the cavity, as four strips (never over cavity)
  quad(t, [0, 0, PZ], [PX, 0, PZ], [PX, cy0, PZ], [0, cy0, PZ]); // front (y < cy0)
  quad(t, [0, cy1, PZ], [PX, cy1, PZ], [PX, PY, PZ], [0, PY, PZ]); // back (y > cy1)
  quad(t, [0, cy0, PZ], [cx0, cy0, PZ], [cx0, cy1, PZ], [0, cy1, PZ]); // left (x < cx0)
  quad(t, [cx1, cy0, PZ], [PX, cy0, PZ], [PX, cy1, PZ], [cx1, cy1, PZ]); // right (x > cx1)
  // inner cavity floor at z=FLOOR (+z, solid below → into the cavity)
  quad(t, [cx0, cy0, FLOOR], [cx1, cy0, FLOOR], [cx1, cy1, FLOOR], [cx0, cy1, FLOOR]);

  // --- vertical faces (skipped by the z-ray; emitted for a watertight manifold) --------------
  // outer side walls, full height
  quad(t, [0, 0, 0], [PX, 0, 0], [PX, 0, PZ], [0, 0, PZ]); // y=0, −y
  quad(t, [0, PY, 0], [0, PY, PZ], [PX, PY, PZ], [PX, PY, 0]); // y=PY, +y
  quad(t, [0, 0, 0], [0, 0, PZ], [0, PY, PZ], [0, PY, 0]); // x=0, −x
  quad(t, [PX, 0, 0], [PX, PY, 0], [PX, PY, PZ], [PX, 0, PZ]); // x=PX, +x
  // inner cavity walls, from the floor up to the rim (normals point into the cavity)
  quad(t, [cx0, cy0, FLOOR], [cx0, cy0, PZ], [cx0, cy1, PZ], [cx0, cy1, FLOOR]); // x=cx0, +x
  quad(t, [cx1, cy0, FLOOR], [cx1, cy1, FLOOR], [cx1, cy1, PZ], [cx1, cy0, PZ]); // x=cx1, −x
  quad(t, [cx0, cy0, FLOOR], [cx1, cy0, FLOOR], [cx1, cy0, PZ], [cx0, cy0, PZ]); // y=cy0, +y
  quad(t, [cx0, cy1, FLOOR], [cx0, cy1, PZ], [cx1, cy1, PZ], [cx1, cy1, FLOOR]); // y=cy1, −y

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
/**
 * Parametric bath POT (E7δ preset generator, D-E7-16). Same construction as generateBathPot
 * (which stays byte-frozen for the α goldens) but with the outer box, wall, and floor as
 * parameters: an outer PX × PY × PZ block with a rectangular interior cavity carved from the top
 * down to a `floor`-thick base, `wall`-thick sides. The die is bolted to the EXTERIOR base; the
 * coolant is poured INSIDE the cavity, which is OPEN at the top — the caller seals the rim
 * (bathPotSeal) so the interior classifies VOID_INTERNAL (D-E7-18). Only the horizontal faces
 * drive the z-column ray parity; the vertical walls are emitted for a watertight manifold.
 */
export function generateBathPotMesh(
  px: number,
  py: number,
  pz: number,
  wall: number,
  floor: number,
): TriangleMesh {
  const cx0 = wall;
  const cx1 = px - wall;
  const cy0 = wall;
  const cy1 = py - wall;
  const t: number[] = [];

  // --- horizontal faces (drive voxelization) -------------------------------------------------
  quad(t, [0, 0, 0], [0, py, 0], [px, py, 0], [px, 0, 0]); // outer bottom, −z
  quad(t, [0, 0, pz], [px, 0, pz], [px, cy0, pz], [0, cy0, pz]); // rim front (y < cy0)
  quad(t, [0, cy1, pz], [px, cy1, pz], [px, py, pz], [0, py, pz]); // rim back (y > cy1)
  quad(t, [0, cy0, pz], [cx0, cy0, pz], [cx0, cy1, pz], [0, cy1, pz]); // rim left (x < cx0)
  quad(t, [cx1, cy0, pz], [px, cy0, pz], [px, cy1, pz], [cx1, cy1, pz]); // rim right (x > cx1)
  quad(t, [cx0, cy0, floor], [cx1, cy0, floor], [cx1, cy1, floor], [cx0, cy1, floor]); // cavity floor

  // --- vertical faces (skipped by the z-ray; emitted for a watertight manifold) --------------
  quad(t, [0, 0, 0], [px, 0, 0], [px, 0, pz], [0, 0, pz]); // y=0, −y
  quad(t, [0, py, 0], [0, py, pz], [px, py, pz], [px, py, 0]); // y=py, +y
  quad(t, [0, 0, 0], [0, 0, pz], [0, py, pz], [0, py, 0]); // x=0, −x
  quad(t, [px, 0, 0], [px, py, 0], [px, py, pz], [px, 0, pz]); // x=px, +x
  quad(t, [cx0, cy0, floor], [cx0, cy0, pz], [cx0, cy1, pz], [cx0, cy1, floor]); // x=cx0, +x
  quad(t, [cx1, cy0, floor], [cx1, cy1, floor], [cx1, cy1, pz], [cx1, cy0, pz]); // x=cx1, −x
  quad(t, [cx0, cy0, floor], [cx1, cy0, floor], [cx1, cy0, pz], [cx0, cy0, pz]); // y=cy0, +y
  quad(t, [cx0, cy1, floor], [cx0, cy1, pz], [cx1, cy1, pz], [cx1, cy1, floor]); // y=cy1, −y

  return { positions: new Float32Array(t) };
}

/**
 * Parametric single straight-through-channel WATERBLOCK (E7δ preset generator, D-E7-16; Q-E7-3 v1
 * — the simplest valid `internalChannels` cavity). An `x`×`y`×`z` copper slab with ONE rectangular
 * channel bored along x, centered in y (width `chW`, z ∈ [chZ0, chZ1]), inset from both x-ends
 * (x ∈ [chX0, chX1], with chX0 > 0 and chX1 < x) so the channel is a fully ENCLOSED void — it
 * classifies VOID_INTERNAL and is fed through two inlet/outlet PortRegions the caller places at its
 * ends (the F10 waterblock invariant: ported channel VOID_INTERNAL). Same proven quad topology as
 * generateSamplePlate (one channel instead of five); the die bolts to the exterior base.
 */
export function generateWaterblockMesh(
  x: number,
  y: number,
  z: number,
  chW: number,
  chX0: number,
  chX1: number,
  chZ0: number,
  chZ1: number,
): TriangleMesh {
  const t: number[] = [];
  const cy0 = (y - chW) / 2; // channel centered in y
  const cy1 = cy0 + chW;

  // --- outer profile walls (full length in x) --------------------------------
  quad(t, [0, 0, 0], [0, y, 0], [x, y, 0], [x, 0, 0]); // bottom, -z
  quad(t, [0, 0, z], [x, 0, z], [x, y, z], [0, y, z]); // top, +z
  quad(t, [0, 0, 0], [x, 0, 0], [x, 0, z], [0, 0, z]); // y=0, -y
  quad(t, [0, y, 0], [0, y, z], [x, y, z], [x, y, 0]); // y=y, +y

  // --- side caps at x = 0 and x = X (solid — the channel is inset) -----------
  quad(t, [0, 0, 0], [0, 0, z], [0, y, z], [0, y, 0]); // x=0, -x
  quad(t, [x, 0, 0], [x, y, 0], [x, y, z], [x, 0, z]); // x=X, +x

  // --- the single enclosed channel (walls from hole edges + end caps) --------
  quad(t, [chX0, cy0, chZ0], [chX1, cy0, chZ0], [chX1, cy1, chZ0], [chX0, cy1, chZ0]); // floor, +z
  quad(t, [chX0, cy0, chZ1], [chX0, cy1, chZ1], [chX1, cy1, chZ1], [chX1, cy0, chZ1]); // roof, -z
  quad(t, [chX0, cy0, chZ0], [chX0, cy0, chZ1], [chX1, cy0, chZ1], [chX1, cy0, chZ0]); // y=cy0, +y
  quad(t, [chX0, cy1, chZ0], [chX1, cy1, chZ0], [chX1, cy1, chZ1], [chX0, cy1, chZ1]); // y=cy1, -y
  quad(t, [chX0, cy0, chZ0], [chX0, cy1, chZ0], [chX0, cy1, chZ1], [chX0, cy0, chZ1]); // x=chX0, +x
  quad(t, [chX1, cy0, chZ0], [chX1, cy0, chZ1], [chX1, cy1, chZ1], [chX1, cy1, chZ0]); // x=chX1, -x

  return { positions: new Float32Array(t) };
}

export function generateSamplePlateDetached(): TriangleMesh {
  const plate = generateSamplePlate();
  const island = makeBoxMesh([0.065, 0.025, 0], [0.075, 0.035, 0.008]);
  const positions = new Float32Array(plate.positions.length + island.positions.length);
  positions.set(plate.positions, 0);
  positions.set(island.positions, plate.positions.length);
  return { positions };
}
