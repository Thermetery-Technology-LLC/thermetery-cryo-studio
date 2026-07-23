import { readFileSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { describe, expect, it } from 'vitest';

import {
  PLATE_MATERIAL_PRESETS,
  plateMaterialForKind,
  plateMaterialKind,
} from './materialPresets';

const HERE = path.dirname(fileURLToPath(import.meta.url));

/** E9/α (D-E9-6) shared provenance manifest — the same file app::plate_material gates natively. */
interface PlateMaterialManifest {
  _comment: string;
  materials: Array<{
    kind: 'copper' | 'aluminum';
    name: string;
    kWmK: number;
    densityKgM3: number;
    cpJPerKgK: number;
    provenance: {
      sourceUrl: string;
      datasheetTitle: string;
      retrievedAt: string;
      license: string;
      confidence: 'datasheet' | 'derived' | 'estimated';
    };
  }>;
}

const manifest = JSON.parse(
  readFileSync(path.join(HERE, 'plateMaterials.parity.json'), 'utf8'),
) as PlateMaterialManifest;

describe('plate material presets', () => {
  it('pins the mirrored material names, conductivities, and E9 density/cp', () => {
    expect(PLATE_MATERIAL_PRESETS).toEqual({
      copper: { name: 'Copper', k: 390, density: 8960, cp: 385 },
      aluminum: { name: 'Aluminum 6061', k: 167, density: 2700, cp: 896 },
    });
  });

  it('requires both name and conductivity to identify a preset (density/cp NOT consulted)', () => {
    expect(plateMaterialKind({ name: 'Copper', k: 390 })).toBe('copper');
    expect(plateMaterialKind({ name: 'Aluminum 6061', k: 167 })).toBe('aluminum');
    expect(plateMaterialKind({ name: 'Copper', k: 391 })).toBe('custom');
    expect(plateMaterialKind({ name: 'Custom', k: 390 })).toBe('custom');
    // A density/cp-free legacy material (pre-E9 design file) still identifies the preset.
    expect(plateMaterialKind({ name: 'Copper', k: 390, density: 8960, cp: 385 })).toBe('copper');
  });

  it('returns fresh preset values and preserves conductivity when switching to custom', () => {
    const copper = plateMaterialForKind('copper', 12);
    expect(copper).toEqual({ name: 'Copper', k: 390, density: 8960, cp: 385 });
    expect(copper).not.toBe(PLATE_MATERIAL_PRESETS.copper);
    expect(plateMaterialForKind('aluminum', 12)).toEqual({
      name: 'Aluminum 6061',
      k: 167,
      density: 2700,
      cp: 896,
    });
    // Custom carries NO density/cp (steady-only until the user provides them).
    expect(plateMaterialForKind('custom', 222.5)).toEqual({ name: 'Custom', k: 222.5 });
  });
});

describe('plate materials — cross-engine data parity (shared manifest, D-E9-6)', () => {
  it('the compiled presets deep-equal the manifest (name, k, density, cp — exact doubles)', () => {
    const fromManifest = Object.fromEntries(
      manifest.materials.map((m) => [
        m.kind,
        { name: m.name, k: m.kWmK, density: m.densityKgM3, cp: m.cpJPerKgK },
      ]),
    );
    expect({ ...PLATE_MATERIAL_PRESETS }).toEqual(fromManifest);
  });

  it('every entry cites a source (no blank provenance fields, valid confidence tier)', () => {
    expect(manifest.materials).toHaveLength(2);
    for (const m of manifest.materials) {
      expect(m.provenance.sourceUrl.startsWith('https://')).toBe(true);
      expect(m.provenance.datasheetTitle.trim()).not.toBe('');
      expect(m.provenance.retrievedAt).toMatch(/^\d{4}-\d{2}-\d{2}$/);
      expect(m.provenance.license.trim()).not.toBe('');
      expect(['datasheet', 'derived', 'estimated']).toContain(m.provenance.confidence);
    }
  });

  it('records the 300 K-constant cp caveat + the cp(T) follow-up (design risk #1)', () => {
    expect(manifest._comment).toContain('300 K');
    expect(manifest._comment).toContain('cp(T)');
  });
});
