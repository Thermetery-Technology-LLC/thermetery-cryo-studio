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
import { classifyVoidsSealed, labelComponents } from '../../engine/plate/channels/label';
import { generateBathPotMesh, generateWaterblockMesh } from '../../engine/plate/sample';
import { VOID_INTERNAL, VOID_OUTSIDE, voxelize } from '../../engine/plate/voxelize';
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
  /**
   * E7ε vapor-loop discriminant (nucleatePool only). 'closed' seeds channels.bathLoop = 'closed'
   * so the store re-derives BathSpec.loop = 'closed' (an ideal condenser returns the condensate —
   * BATH_CONDENSER_ASSUMED). Absent ⇒ open (byte-identical to every pre-ε bath preset).
   */
  loop?: 'closed';
  seal: PortRegion;
}

/**
 * The persisted channels-UI single-phase keys a waterblock preset seeds (E7β; mirror of the
 * PlateChannelsUI single-phase keys the store re-derives a ChannelFlowSpec from). The fluid is
 * fixed Water (R718); the two ports feed the enclosed channel.
 */
export interface PlateDesignPresetChannels {
  /**
   * E7β single-phase waterblock (default, fixed Water) or E7ζ supercritical sCO₂ march
   * (EXPERIMENTAL, fixed R744 — the derive hardcodes the fluid per phase). Absent ⇒ singlePhase,
   * byte-identical to the shipped waterblock. A supercritical preset carries an above-critical
   * `inletPressure` (the derive/prep refuses a sub-Pcrit spec before the solve).
   */
  phase?: 'singlePhase' | 'supercritical';
  inletTemperature: number; // K
  mdot: number; // kg/s
  inletPressure: number; // Pa
  inlet: PortRegion;
  outlet: PortRegion;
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
  bath?: PlateDesignPresetBath;
  /** Present for the single-phase waterblock (E7β). */
  channels?: PlateDesignPresetChannels;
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

// Waterblock: 60×20×8 mm copper slab with ONE 5×4 mm channel bored along x (inset 2 mm from each
// end so it is fully enclosed), z ∈ [2, 6] mm; ports band the two channel ends. Same channel
// cross-section as the sp golden's sample plate so a fresh single-phase solve tracks its physics.
const WB_X = 0.06;
const WB_Y = 0.02;
const WB_Z = 0.008;
const WB_CH_W = 0.005;
const WB_CH_X0 = 0.002;
const WB_CH_X1 = 0.058;
const WB_CH_Z0 = 0.002;
const WB_CH_Z1 = 0.006;
/** Inlet/outlet PortRegions band the two enclosed-channel ends (full y/z, the sp-golden port style). */
const WB_INLET: PortRegion = { shape: 'box', min: [0.0015, 0, 0], max: [0.004, WB_Y, WB_Z] };
const WB_OUTLET: PortRegion = { shape: 'box', min: [0.056, 0, 0], max: [0.0585, WB_Y, WB_Z] };

/**
 * The (seal, seal) pair a preset presents to classifyVoidsSealed: a bath pot seals its rim with the
 * single top-seal in both slots; a waterblock seals its enclosed channel with the two ports. null
 * when a preset carries neither (not a sealed-cavity design).
 */
function presetSealPair(preset: PlateDesignPreset): [PortRegion, PortRegion] | null {
  if (preset.bath) return [preset.bath.seal, preset.bath.seal];
  if (preset.channels) return [preset.channels.inlet, preset.channels.outlet];
  return null;
}

/**
 * F10 void-classification invariant for a preset's mesh at a voxel size (regress#3 / D-E7-18),
 * enforced in the LOAD path before any solve. Faithful, per-family replica of the invariant the
 * designPresets.test.ts / native design_presets_test.cpp gates assert:
 *  - a bath pot must classify EXACTLY one enclosed cavity (count === 1), with interior cells present
 *    and NO reachable exterior void (a sealed pot) — the seal leaks exterior void in at dx ≳ 2.5 mm,
 *    the documented discretization knife-edge (see bathPotSeal);
 *  - a waterblock is an open slab, so it legitimately carries exterior void — only count === 1 with
 *    interior cells is required.
 * Every shipped preset satisfies this at dx ≤ 2 mm (the SUPPORTED range). false when the preset has
 * no seal pair or voxelization fails. The store's loadPlateDesignPreset refuses loudly when this is
 * false, so a wrong/empty wetted set never silently solves.
 */
export function presetVoidClassificationHolds(
  preset: PlateDesignPreset,
  mesh: TriangleMesh,
  voxelSize: number,
): boolean {
  const pair = presetSealPair(preset);
  if (!pair) return false;
  const vox = voxelize(mesh, voxelSize);
  if (!vox.ok) return false;
  const cls = classifyVoidsSealed(vox.grid, pair[0], pair[1]);
  let internal = 0;
  let outside = 0;
  for (const c of cls) {
    if (c === VOID_INTERNAL) internal += 1;
    else if (c === VOID_OUTSIDE) outside += 1;
  }
  const { count } = labelComponents(vox.grid, cls);
  if (count !== 1 || internal === 0) return false;
  // Bath pots must have NO reachable exterior void (sealed); the open-slab waterblock legitimately does.
  return preset.bath ? outside === 0 : true;
}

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
  {
    id: 'waterblock',
    name: 'Waterblock',
    description:
      'A 60 × 20 × 8 mm copper waterblock with a single straight through-channel: water is pumped ' +
      'through the sealed internal channel and carries the die heat away as a sensible temperature ' +
      'rise (single-phase — no boiling).',
    meshName: 'Waterblock (procedural)',
    buildMesh: () =>
      generateWaterblockMesh(WB_X, WB_Y, WB_Z, WB_CH_W, WB_CH_X0, WB_CH_X1, WB_CH_Z0, WB_CH_Z1),
    material: COPPER,
    wettedMode: 'internalChannels',
    load: { sources: [{ x: 0.024, y: 0.005, w: 0.012, d: 0.01, power: 200, label: 'die' }] },
    channels: {
      inletTemperature: 300,
      mdot: 0.02,
      inletPressure: 2e5,
      inlet: WB_INLET,
      outlet: WB_OUTLET,
    },
  },
  // -------------------------------------------------------------------------------------------
  // E7 mode-showcase presets (this lane). Physics parameters are sourced from the VALIDATED
  // golden case inputs under validation/golden/cases/ — reused, not invented. All three bath
  // presets reuse the 40×40×24 mm LN2-pot geometry (their golden seals are the LN2-pot seal).
  // -------------------------------------------------------------------------------------------
  {
    // sources validation/golden/cases/plate-bath-novec-closed.json
    id: 'novec-immersion',
    name: 'Novec immersion',
    description:
      'The LN2-pot copper cavity filled with Novec 649 as a closed-loop nucleate-pool bath: an ' +
      'ideal condenser returns the condensate, so the pool boil-off is reported as a vapor-' +
      'generation rate rather than consumed (nothing dries out).',
    meshName: 'LN2 pot (procedural)',
    buildMesh: () => generateBathPotMesh(LN2_PX, LN2_PY, LN2_PZ, LN2_WALL, LN2_FLOOR),
    material: COPPER,
    wettedMode: 'bath',
    load: { sources: [{ x: 0.014, y: 0.014, w: 0.012, d: 0.012, power: 20, label: 'die' }] },
    bath: {
      family: 'nucleatePool',
      fluid: 'Novec649',
      pressure: 101325,
      bathTemp: 194.7,
      pouredBasis: 'mass',
      pouredValue: 0.012,
      loop: 'closed',
      seal: bathPotSeal(LN2_PX, LN2_PY, LN2_PZ, LN2_WALL),
    },
  },
  {
    // sources validation/golden/cases/plate-bath-water-vac.json
    id: 'water-vacuum-bath',
    name: 'Water vacuum bath',
    description:
      'The LN2-pot copper cavity holding water pumped down to ≈ 5 kPa: the pool boils sub-ambient ' +
      '(Tsat ≈ 33 °C). The low-pressure Cooper correlation extrapolation is flagged ' +
      '(BATH_LOWPR_COOPER) — an accepted caveat of the sub-atmospheric showcase.',
    meshName: 'LN2 pot (procedural)',
    buildMesh: () => generateBathPotMesh(LN2_PX, LN2_PY, LN2_PZ, LN2_WALL, LN2_FLOOR),
    material: COPPER,
    wettedMode: 'bath',
    load: { sources: [{ x: 0.014, y: 0.014, w: 0.012, d: 0.012, power: 40, label: 'die' }] },
    bath: {
      family: 'nucleatePool',
      fluid: 'Water',
      pressure: 5000,
      bathTemp: 194.7,
      pouredBasis: 'mass',
      pouredValue: 0.007,
      seal: bathPotSeal(LN2_PX, LN2_PY, LN2_PZ, LN2_WALL),
    },
  },
  {
    // sources validation/golden/cases/plate-tec-flooded.json (TEC composes with a bath — the E0
    // alternative has no sealed cavity for the preset void-classification guard).
    id: 'tec-cold-plate',
    name: 'TEC cold plate',
    description:
      'A thermoelectric (Peltier) stage under the die, pumping its heat into the LN2-pot copper ' +
      'plate cooled by a dry-ice/IPA natural-convection bath (≈ −78.5 °C). The die junction sits ' +
      'below the plate base at the TEC cold-side temperature.',
    meshName: 'LN2 pot (procedural)',
    buildMesh: () => generateBathPotMesh(LN2_PX, LN2_PY, LN2_PZ, LN2_WALL, LN2_FLOOR),
    material: COPPER,
    wettedMode: 'bath',
    load: {
      sources: [
        {
          x: 0.014,
          y: 0.014,
          w: 0.012,
          d: 0.012,
          power: 4,
          label: 'die',
          tec: { qMax: 57, dtMax: 66, iMax: 6.4, vMax: 14.4, thRef: 300, current: 2 },
        },
      ],
    },
    bath: {
      family: 'naturalConvection',
      fluid: 'IPA',
      pressure: 101325,
      bathTemp: 194.7,
      pouredBasis: 'volume',
      pouredValue: 7e-6,
      seal: bathPotSeal(LN2_PX, LN2_PY, LN2_PZ, LN2_WALL),
    },
  },
  {
    // sources validation/golden/cases/plate-sc-sco2-mild.json (waterblock-style channel geometry).
    id: 'sco2-block',
    name: 'Supercritical CO₂ block (EXPERIMENTAL)',
    description:
      'The waterblock channel run with supercritical CO₂ (R744) above the critical point: ≈ 32 °C ' +
      'inlet at 80 bar stays a single dense phase (no boiling, no dryout). Uses the EXPERIMENTAL ' +
      'Jackson heat-transfer correlation.',
    meshName: 'Waterblock (procedural)',
    buildMesh: () =>
      generateWaterblockMesh(WB_X, WB_Y, WB_Z, WB_CH_W, WB_CH_X0, WB_CH_X1, WB_CH_Z0, WB_CH_Z1),
    material: COPPER,
    wettedMode: 'internalChannels',
    load: { sources: [{ x: 0.024, y: 0.005, w: 0.012, d: 0.01, power: 200, label: 'die' }] },
    channels: {
      phase: 'supercritical',
      inletTemperature: 305,
      mdot: 0.06, // the ζ golden's mdotTotal — cleanest solve on the waterblock channel
      inletPressure: 8e6,
      inlet: WB_INLET,
      outlet: WB_OUTLET,
    },
  },
];
