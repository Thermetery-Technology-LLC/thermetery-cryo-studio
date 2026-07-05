/**
 * Thin compatibility layer over the workshop material factory
 * (../../materials/index.ts) — THE TSL/WebGPU seam. Historically the procedural
 * meshes minted their materials here; that logic now lives in the factory so
 * there is one place materials (and, later, TSL node materials) are created.
 * This module re-exports the factory helpers the meshes import, plus an
 * `emissiveFor` shim, so existing `import { ... } from './materials'` sites keep
 * working while sourcing through the factory. No second source of truth: every
 * function below is either re-exported from or delegates to the factory.
 *
 * New code should import from `../../materials` directly. See
 * `../../materials/README.md`.
 */
import { Color } from 'three';
import {
  cssColor,
  selectionEmissive,
  SELECTED_EMISSIVE_INTENSITY,
} from '../../materials';

export { cssColor, selectionEmissive, SELECTED_EMISSIVE_INTENSITY };

/**
 * Emissive color to assign a MeshStandardMaterial given the selected flag
 * (accent when selected, black otherwise). Kept for the existing per-render
 * `mat.emissive = emissiveFor(selected)` call sites; equivalent to the
 * factory's `applySelection` emissive branch.
 */
export function emissiveFor(selected: boolean | undefined): Color {
  return selected ? selectionEmissive() : new Color(0x000000);
}
