/**
 * Parametric plate DESIGN presets (E7δ, D-E7-16) — geometry is procedural, not a bundled STL.
 * Each preset bundles a watertight `buildMesh` generator plus the plate config the store seeds:
 * material, wettedMode, load, and (for the bath family) the persisted channels-UI bath keys the
 * store re-derives the runtime BathSpec from. Two pots ship in v1: an LN2 pot (nucleate pool
 * boiling) and a wider/shallower dry-ice pot (natural convection). Each emits a top-seal
 * PortRegion over its open rim so the interior classifies VOID_INTERNAL (D-E7-18); the outer
 * walls stay VOID_OUTSIDE and carry NO boiling load — the δ.3 void-classification invariant.
 *
 * No solver constants live here — the fluids/pressures/temperatures are the same user-facing
 * defaults the Plate Lab UI seeds; the closures/correlations live in the engine.
 */
import { generateBathPotMesh } from '../../engine/plate/sample';
import type {
  BathFamily,
  LoadMap,
  PlateMaterial,
  PortRegion,
  TriangleMesh,
  WettedMode,
} from '../../engine/types';

/** The persisted channels-UI bath keys a bath preset seeds (mirror of PlateChannelsUI bath keys). */
export interface PlateDesignPresetBath {
  family: BathFamily;
  fluid: string;
  pressure: number; // Pa (nucleatePool)
  bathTemp: number; // K (naturalConvection)
  pouredBasis: 'volume' | 'mass';
  pouredValue: number; // m³ (volume) or kg (mass)
  seal: PortRegion;
}

export interface PlateDesignPreset {
  id: string;
  name: string;
  description: string;
  meshName: string;
  buildMesh: () => TriangleMesh;
  material: PlateMaterial;
  wettedMode: WettedMode;
  load: LoadMap;
  /** Present for the bath family (both pots). */
  bath: PlateDesignPresetBath;
}

/**
 * Top-seal box over a pot's open rim, in plate-local meters (D-E7-18). x/y span the interior cavity
 * footprint [wall, p−wall]; z runs from just under the rim (`pz − 0.0015`) up well above the pot
 * (`pz + 0.026`). The seal makes the interior classify VOID_INTERNAL (never traversed by the outside
 * flood fill), so the bath wets only the cavity, never the outer walls.
 *
 * The two z-offsets are EMPIRICALLY tuned to the shipped pots, not a general voxel-size derivation
 * (regress#6 / ui F6):
 *  - the `−0.0015` floor drops the seal just below the rim so the top interior cell column is capped
 *    by a port cell. This holds for the shipped 24 mm / 16 mm pots at the default + fine voxel sizes
 *    (dx ≤ 2 mm; the default is 1 mm, plateSlice.ts). At dx ≳ 2.5 mm the discretization no longer
 *    lands a capping port cell and the classification leaks — VERIFIED: both pots fail the
 *    one-enclosed-cavity invariant at dx ∈ {2.5, 2.9, 3.0} mm (a genuine FP/discretization
 *    knife-edge, contradicting the "robust at any voxel size" reading). Coarser voxels degrade
 *    LOUDLY — the bath solve refuses with BATH_NO_INTERIOR_VOID (critical, bare grid), never a
 *    silent wrong wetted set — so the SUPPORTED voxel range for the shipped pots is dx ≤ 2 mm.
 *  - the `+0.026` reach clears the tallest pot's rim so no exterior cell above the rim connects down
 *    into the cavity.
 * The 40×40×24 mm LN2 pot reproduces the α golden seal exactly.
 */
export function bathPotSeal(px: number, py: number, pz: number, wall: number): PortRegion {
  return {
    shape: 'box',
    min: [wall, wall, pz - 0.0015],
    max: [px - wall, py - wall, pz + 0.026],
  };
}

const COPPER: PlateMaterial = { name: 'Copper', k: 390 };

// LN2 pot: 40×40×24 mm, 6 mm walls/floor, 12×12 mm die on the exterior base (the α-golden pot).
const LN2_PX = 0.04;
const LN2_PY = 0.04;
const LN2_PZ = 0.024;
const LN2_WALL = 0.006;
const LN2_FLOOR = 0.006;

// Dry-ice pot: wider/shallower — 60×60×16 mm, 6 mm walls/floor, 20×20 mm die on the base.
const DRY_PX = 0.06;
const DRY_PY = 0.06;
const DRY_PZ = 0.016;
const DRY_WALL = 0.006;
const DRY_FLOOR = 0.006;

export const plateDesignPresets: PlateDesignPreset[] = [
  {
    id: 'ln2-pot',
    name: 'LN2 pot',
    description:
      'A 40 × 40 × 24 mm copper pot: liquid nitrogen poured into the interior cavity boils on the ' +
      'inner walls (nucleate pool boiling) while the die is bolted to the exterior base.',
    meshName: 'LN2 pot (procedural)',
    buildMesh: () => generateBathPotMesh(LN2_PX, LN2_PY, LN2_PZ, LN2_WALL, LN2_FLOOR),
    material: COPPER,
    wettedMode: 'bath',
    load: { sources: [{ x: 0.014, y: 0.014, w: 0.012, d: 0.012, power: 40, label: 'die' }] },
    bath: {
      family: 'nucleatePool',
      fluid: 'Nitrogen',
      pressure: 101325,
      bathTemp: 194.7,
      pouredBasis: 'mass',
      pouredValue: 0.006,
      seal: bathPotSeal(LN2_PX, LN2_PY, LN2_PZ, LN2_WALL),
    },
  },
  {
    id: 'dry-ice-pot',
    name: 'Dry-ice bath',
    description:
      'A wider/shallower 60 × 60 × 16 mm copper pot: a dry-ice/IPA slurry poured into the interior ' +
      'cavity cools the inner walls by natural convection while the die is bolted to the base.',
    meshName: 'Dry-ice pot (procedural)',
    buildMesh: () => generateBathPotMesh(DRY_PX, DRY_PY, DRY_PZ, DRY_WALL, DRY_FLOOR),
    material: COPPER,
    wettedMode: 'bath',
    load: { sources: [{ x: 0.02, y: 0.02, w: 0.02, d: 0.02, power: 30, label: 'die' }] },
    bath: {
      family: 'naturalConvection',
      fluid: 'IPA',
      pressure: 101325,
      bathTemp: 194.7,
      pouredBasis: 'volume',
      pouredValue: 1.5e-5,
      seal: bathPotSeal(DRY_PX, DRY_PY, DRY_PZ, DRY_WALL),
    },
  },
];
