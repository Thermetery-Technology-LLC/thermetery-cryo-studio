/** Plate-material catalog and editor transitions shared by every presentation surface. */
import type { PlateMaterial } from '../../engine/types';

export type PlateMaterialKind = 'copper' | 'aluminum' | 'custom';

export const PLATE_MATERIAL_PRESETS = {
  copper: { name: 'Copper', k: 390 },
  aluminum: { name: 'Aluminum 6061', k: 167 },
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
