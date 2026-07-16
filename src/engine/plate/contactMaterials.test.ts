/**
 * E5β contact-materials data-parity gate — WEB half (D-E5-3).
 *
 * Deep-equals the compiled module table against the shared manifest
 * (contactMaterials.parity.json — the same file plate::contact_materials gates the native
 * twin against), asserts the D-E5-3 provenance discipline (every entry cites a source, no
 * blank fields, honest confidence tier), and pins the unit contract of the analytic slab
 * composition: a t-mm slab of conductivity k contributes t/k·1e3 K·mm²/W.
 */
import { readFileSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { describe, expect, it } from 'vitest';
import {
  composeContactResistance,
  contactLayerResistance,
  contactMaterialById,
  contactMaterials,
  defaultIhs,
  type ContactMaterial,
  type IhsSpec,
} from './contactMaterials';

const HERE = path.dirname(fileURLToPath(import.meta.url));

interface Manifest {
  defaultIhs: IhsSpec;
  materials: ContactMaterial[];
}

const manifest = JSON.parse(
  readFileSync(path.join(HERE, 'contactMaterials.parity.json'), 'utf8'),
) as Manifest;

describe('contactMaterials — cross-engine data parity (shared manifest)', () => {
  it('the compiled table deep-equals the manifest (ids, names, k, provenance)', () => {
    // Exact equality including k doubles: the manifest's decimal literals parse to the same
    // doubles as the TS literals, so no tolerance is involved (one-sided edits fail here).
    expect([...contactMaterials]).toEqual(manifest.materials);
  });

  it('defaultIhs matches the manifest', () => {
    expect(defaultIhs).toEqual(manifest.defaultIhs);
  });

  it('table shape: 6–10 entries (D-E5-3), unique ids, lookup works', () => {
    expect(contactMaterials.length).toBeGreaterThanOrEqual(6);
    expect(contactMaterials.length).toBeLessThanOrEqual(10);
    expect(new Set(contactMaterials.map((m) => m.id)).size).toBe(contactMaterials.length);
    for (const m of contactMaterials) {
      expect(contactMaterialById(m.id)).toBe(m);
    }
    expect(contactMaterialById('no-such-material')).toBeUndefined();
  });
});

describe('contactMaterials — D-E5-3 provenance is mandatory and honest', () => {
  it.each(contactMaterials.map((m) => [m.id, m] as const))(
    '%s cites a source (no blank provenance fields, valid confidence tier)',
    (_id, m) => {
      expect(m.name.trim()).not.toBe('');
      expect(m.kWmK).toBeGreaterThan(0);
      expect(Number.isFinite(m.kWmK)).toBe(true);
      expect(m.provenance.sourceUrl.trim()).not.toBe('');
      expect(m.provenance.sourceUrl.startsWith('https://')).toBe(true);
      expect(m.provenance.datasheetTitle.trim()).not.toBe('');
      expect(m.provenance.retrievedAt).toMatch(/^\d{4}-\d{2}-\d{2}$/);
      expect(m.provenance.license.trim()).not.toBe('');
      expect(['datasheet', 'derived', 'estimated']).toContain(m.provenance.confidence);
    },
  );

  it('covers the D-E5-3 classes: generic paste, high-k paste, liquid metal, phase-change, solder-TIM', () => {
    const ids = new Set(contactMaterials.map((m) => m.id));
    expect(ids.has('dowsil-340')).toBe(true); // generic silicone paste
    expect(ids.has('arctic-mx4')).toBe(true); // high-k paste
    expect(ids.has('tg-kryonaut')).toBe(true); // high-k paste (Kryonaut class)
    expect(ids.has('tg-conductonaut')).toBe(true); // liquid metal (Ga-In-Sn class)
    expect(ids.has('honeywell-ptm7950')).toBe(true); // phase-change pad
    expect(ids.has('indium-solder')).toBe(true); // solder-TIM reference
  });
});

describe('contact stack composition — unit contract (K·mm²/W)', () => {
  it('a 3 mm copper slab @ k=390 contributes exactly 3/390·1e3 = 7.6923… K·mm²/W', () => {
    const r = contactLayerResistance({ thicknessMm: 3, kWmK: 390 });
    expect(r).toBe((3 / 390) * 1e3); // exact FP identity — the native twin's expression
    expect(r).toBeCloseTo(7.6923076923076925, 12);
  });

  it('defaultIhs IS that slab (3 mm Cu @ 390)', () => {
    expect(contactLayerResistance(defaultIhs)).toBe((3 / 390) * 1e3);
  });

  it('composeContactResistance is the plain Σ of per-layer t/k·1e3 (order-preserving sum)', () => {
    const layers = [
      { thicknessMm: 0.1, kWmK: 86 }, // indium solder bond line
      { thicknessMm: 3, kWmK: 390 }, // IHS slab
      { thicknessMm: 0.05, kWmK: 12.5 }, // paste bond line
    ];
    const perLayer = layers.map(contactLayerResistance);
    expect(composeContactResistance(layers)).toBe(perLayer[0] + perLayer[1] + perLayer[2]);
    // Magnitude sanity: ≈ 1.163 + 7.692 + 4.0 ≈ 12.86 K·mm²/W.
    expect(composeContactResistance(layers)).toBeCloseTo(12.855, 3);
  });

  it('empty stack composes to 0 (canonical-absent-at-0: the UI writes absent, not 0)', () => {
    expect(composeContactResistance([])).toBe(0);
  });
});
