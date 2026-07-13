import { describe, expect, it } from 'vitest';
import { Color } from 'three';
import {
  applySelection,
  makePartMaterial,
  makeTubeAlertMaterials,
  selectionEmissive,
  SELECTED_EMISSIVE_INTENSITY,
} from './index';

describe('tube alert material roles', () => {
  it('keeps collision selection mutations isolated from the bend overlay', () => {
    const materials = makeTubeAlertMaterials();
    const overlayEmissive = materials.violationOverlay.emissive.clone();
    const overlayIntensity = materials.violationOverlay.emissiveIntensity;

    expect(materials.collision).not.toBe(materials.violationOverlay);
    materials.collision.emissive = new Color('#53d7f0');
    materials.collision.emissiveIntensity = 0.5;

    expect(materials.violationOverlay.emissive.equals(overlayEmissive)).toBe(true);
    expect(materials.violationOverlay.emissiveIntensity).toBe(overlayIntensity);

    materials.collision.dispose();
    materials.violationOverlay.dispose();
  });
});

describe('applySelection', () => {
  it('sets the accent emissive when selected and clears it when not', () => {
    const accent = selectionEmissive();
    const mat = makePartMaterial({ color: 0x808080 });

    applySelection(mat, true);
    expect(mat.emissive.getHex()).toBe(accent.getHex());
    expect(mat.emissiveIntensity).toBe(SELECTED_EMISSIVE_INTENSITY);

    applySelection(mat, false);
    expect(mat.emissive.getHex()).toBe(0x000000);
    expect(mat.emissiveIntensity).toBe(SELECTED_EMISSIVE_INTENSITY);

    applySelection(mat, undefined);
    expect(mat.emissive.getHex()).toBe(0x000000);

    mat.dispose();
  });

  it('recolors each material in place without sharing an emissive instance', () => {
    // The cached accent is copied into each material's own emissive Color, so
    // mutating one selected material must not bleed into another.
    const a = makePartMaterial({ color: 0x111111 });
    const b = makePartMaterial({ color: 0x222222 });

    applySelection(a, true);
    applySelection(b, true);
    expect(a.emissive).not.toBe(b.emissive);

    a.emissive.setHex(0xff0000);
    expect(b.emissive.getHex()).toBe(selectionEmissive().getHex());

    a.dispose();
    b.dispose();
  });
});
