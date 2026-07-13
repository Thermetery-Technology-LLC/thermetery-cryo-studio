import { describe, expect, it } from 'vitest';
import { Color } from 'three';
import { makeTubeAlertMaterials } from './index';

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
