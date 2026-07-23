/** Plate-material catalog and editor transitions shared by every presentation surface. */
import type { PlateMaterial } from '../../engine/types';

export type PlateMaterialKind = 'copper' | 'aluminum' | 'custom';

/**
 * E9/α (D-E9-6): presets carry 300 K reference density (kg/m³) and cp (J/(kg·K)) so a preset
 * pick is transient-capable (ρcp = density·cp feeds the D-E9-3 mass term). The values are
 * provenance-gated by `plateMaterials.parity.json` beside this file (both engines machine-
 * verify their compiled table against it — see the manifest's _comment for sources and the
 * 300 K-constant cp caveat). Custom materials carry NO density/cp (steady-only) until the
 * user provides them. Store DEFAULTS remain `{name:'Copper', k:390}` without density/cp in
 * both engines, so new-design documents stay byte-identical to pre-E9.
 */
export const PLATE_MATERIAL_PRESETS = {
  copper: { name: 'Copper', k: 390, density: 8960, cp: 385 },
  aluminum: { name: 'Aluminum 6061', k: 167, density: 2700, cp: 896 },
} as const satisfies Record<Exclude<PlateMaterialKind, 'custom'>, PlateMaterial>;

/** Presets match by name and conductivity; edited values are intentionally custom. */
export function plateMaterialKind(material: PlateMaterial): PlateMaterialKind {
  if (
    material.name === PLATE_MATERIAL_PRESETS.copper.name &&
    material.k === PLATE_MATERIAL_PRESETS.copper.k
  ) {
    return 'copper';
  }
  if (
    material.name === PLATE_MATERIAL_PRESETS.aluminum.name &&
    material.k === PLATE_MATERIAL_PRESETS.aluminum.k
  ) {
    return 'aluminum';
  }
  return 'custom';
}

export function plateMaterialForKind(
  kind: PlateMaterialKind,
  currentConductivity: number,
): PlateMaterial {
  if (kind === 'custom') return { name: 'Custom', k: currentConductivity };
  return { ...PLATE_MATERIAL_PRESETS[kind] };
}
