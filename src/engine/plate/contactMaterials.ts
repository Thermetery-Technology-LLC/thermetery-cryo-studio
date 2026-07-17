/**
 * E5β — TIM/IHS contact-stack materials + analytic slab composition (D-E5-2/D-E5-3).
 *
 * A SMALL provenanced table (~7 common TIM classes), NOT a general TIM database: every entry
 * carries mandatory provenance (the Parts-DB §M5 shape — source/datasheet/confidence) and no
 * number ships without a cited public source. Values are manufacturer datasheet claims
 * hand-compiled per Feist; they are NOT bench-verified by this project and the confidence
 * tier says so honestly (see each entry's `license` note).
 *
 * NOT a persisted contract: per D-E5-2 the single `HeatSourceRect.contactResistance` (R″,
 * K·mm²/W) stays the only persisted/solver-facing field. This module feeds the β stack
 * calculator (UI convenience) and the preset default stacks — which is why it lives in the
 * engine tier (presets.ts composes from it; solver knowledge never lives in UI files) but
 * deliberately NOT in types.ts (no cross-module contract is added).
 *
 * MIRROR + GATE: native twin `native/libs/plate/src/contact_materials.cpp` (1:1, same literal
 * decimals). Both engines machine-verify their compiled table against the shared manifest
 * `contactMaterials.parity.json` — web `contactMaterials.test.ts`, native
 * `plate::contact_materials` — so a one-sided edit cannot ship green (the bathStringParity
 * dynamic-manifest pattern applied to data).
 *
 * UNITS: thickness in mm, k in W/(m·K); a slab contributes R″ = t/k·1e3 K·mm²/W
 * (t·1e-3 [m] / k [W/m·K] = t/k·1e-3 K·m²/W = t/k·1e3 K·mm²/W — 3 mm copper @ 390 ⇒ 7.69…).
 */

/** Mirror of the Parts-DB confidence tiers (src/data/partsdb/schema.ts, PLAN-v2 §M5). */
export type ContactProvenanceConfidence = 'datasheet' | 'derived' | 'estimated';

/** Per-entry provenance, MANDATORY (D-E5-3) — same shape as the Parts-DB `Provenance`. */
export interface ContactProvenance {
  /** URL of the freely published source the value was transcribed from. */
  sourceUrl: string;
  /** Human-readable title of the datasheet/page (text only). */
  datasheetTitle: string;
  /** ISO-8601 date the fact was compiled, e.g. '2026-07-16'. */
  retrievedAt: string;
  /** Usage basis / honesty note, free text — never blank. */
  license: string;
  confidence: ContactProvenanceConfidence;
}

/** One TIM table entry (D-E5-3: {name, kWmK, provenance}). */
export interface ContactMaterial {
  /** Stable id (our own key). */
  id: string;
  /** Display name — renders in both UIs, byte-identical (bathStringParity-gated). */
  name: string;
  /** Through-stack thermal conductivity, W/(m·K) — manufacturer/datasheet value. */
  kWmK: number;
  provenance: ContactProvenance;
}

/** Analytic IHS slab spec (β schema): contributes R″_IHS = thicknessMm/kWmK·1e3 K·mm²/W. */
export interface IhsSpec {
  thicknessMm: number;
  kWmK: number;
}

/** One layer of a contact stack (a TIM bond line or the IHS slab). */
export interface ContactLayer {
  thicknessMm: number;
  kWmK: number;
}

/**
 * The provenanced TIM table. Data is byte-mirrored in contactMaterials.parity.json (the
 * cross-engine gate) — edit BOTH plus the native twin, never one side.
 */
export const contactMaterials: readonly ContactMaterial[] = [
  {
    id: 'dowsil-340',
    name: 'DOWSIL 340 (silicone paste)',
    kWmK: 0.66,
    provenance: {
      sourceUrl: 'https://www.dow.com/en-us/pdp.dowsil-340-heat-sink-compound.01015443z.html',
      datasheetTitle: 'DOWSIL 340 Heat Sink Compound — Technical Data Sheet',
      retrievedAt: '2026-07-16',
      license:
        'freely published datasheet; fact hand-compiled per Feist (manufacturer claim, not bench-verified). Class representative for generic zinc-oxide silicone paste.',
      confidence: 'datasheet',
    },
  },
  {
    id: 'arctic-mx4',
    name: 'ARCTIC MX-4 (paste)',
    kWmK: 8.5,
    provenance: {
      sourceUrl: 'https://www.arctic.de/en/MX-4/',
      datasheetTitle: 'ARCTIC MX-4 — product specification',
      retrievedAt: '2026-07-16',
      license:
        'freely published datasheet; fact hand-compiled per Feist (manufacturer claim, not bench-verified; vendor-quoted bulk k for carbon-filled pastes is widely considered optimistic vs in-situ).',
      confidence: 'datasheet',
    },
  },
  {
    id: 'tg-kryonaut',
    name: 'Thermal Grizzly Kryonaut (paste)',
    kWmK: 12.5,
    provenance: {
      sourceUrl: 'https://www.thermal-grizzly.com/en/products/kryonaut',
      datasheetTitle: 'Thermal Grizzly Kryonaut — product specification',
      retrievedAt: '2026-07-16',
      license:
        'freely published datasheet; fact hand-compiled per Feist (manufacturer claim, not bench-verified; vendor-quoted bulk k for high-k pastes is widely considered optimistic vs in-situ).',
      confidence: 'datasheet',
    },
  },
  {
    id: 'tg-conductonaut',
    name: 'Thermal Grizzly Conductonaut (liquid metal)',
    kWmK: 73,
    provenance: {
      sourceUrl: 'https://www.thermal-grizzly.com/en/products/conductonaut',
      datasheetTitle: 'Thermal Grizzly Conductonaut — product specification',
      retrievedAt: '2026-07-16',
      license:
        'freely published datasheet; fact hand-compiled per Feist (manufacturer claim, not bench-verified). Ga-In-Sn eutectic class.',
      confidence: 'datasheet',
    },
  },
  {
    id: 'honeywell-ptm7950',
    name: 'Honeywell PTM7950 (phase-change)',
    kWmK: 8.5,
    provenance: {
      sourceUrl: 'https://electronicmaterials.honeywell.com/ptm7950',
      datasheetTitle: 'Honeywell PTM7950 — phase-change thermal interface material datasheet',
      retrievedAt: '2026-07-16',
      license:
        'freely published datasheet; fact hand-compiled per Feist (manufacturer claim, not bench-verified).',
      confidence: 'datasheet',
    },
  },
  {
    id: 'indium-solder',
    name: 'Indium solder-TIM (reference)',
    kWmK: 86,
    provenance: {
      sourceUrl: 'https://www.indium.com/products/metals/indium/',
      datasheetTitle: 'Indium Corporation — indium metal properties (bulk thermal conductivity)',
      retrievedAt: '2026-07-16',
      license:
        'bulk-metal physical property, freely published; published values range 81.8–86 W/m·K across references — the Indium Corporation figure (86) is used and the spread is recorded here rather than invented precision.',
      confidence: 'derived',
    },
  },
  {
    id: 'graphite-pad',
    name: 'Graphite pad (through-plane)',
    kWmK: 5,
    provenance: {
      sourceUrl: 'https://www.neograf.com/',
      datasheetTitle:
        'Compressible graphite TIM (eGRAF HITHERM class) — through-plane conductivity',
      retrievedAt: '2026-07-16',
      license:
        'conservative class value: through-plane k of compressible graphite TIM pads is strongly pressure/thickness-dependent and vendor sheets quote ranges; 5 is a low-side midpoint chosen deliberately (confidence: low — no single authoritative number).',
      confidence: 'estimated',
    },
  },
];

/**
 * Default analytic IHS slab: 3 mm copper at k = 390 W/(m·K) (the repo's plate-material
 * constant) ⇒ R″_IHS = 3/390·1e3 = 7.69… K·mm²/W. Thickness AND k stay user-editable in the
 * calculator (nickel plating etc. is folded into the honest "analytic slab" approximation).
 */
export const defaultIhs: IhsSpec = { thicknessMm: 3, kWmK: 390 };

/** Table lookup by stable id; undefined when absent (callers decide the fallback). */
export function contactMaterialById(id: string): ContactMaterial | undefined {
  return contactMaterials.find((m) => m.id === id);
}

/**
 * One slab's areal resistance: t/k·1e3 (mm and W/(m·K) → K·mm²/W). This exact expression is
 * the native twin's too (FP-parity: total = Σ of per-layer values, matching the displayed
 * per-layer breakdown, NOT Σ(t/k)·1e3).
 */
export function contactLayerResistance(layer: ContactLayer): number {
  return (layer.thicknessMm / layer.kWmK) * 1e3;
}

/**
 * Compose the single R″ (K·mm²/W) the calculator writes into
 * `HeatSourceRect.contactResistance` (D-E5-2): Σᵢ tᵢ/kᵢ·1e3 over the stack's layers.
 */
export function composeContactResistance(layers: readonly ContactLayer[]): number {
  let total = 0;
  for (const layer of layers) total += contactLayerResistance(layer);
  return total;
}

// --- E5β stack-calculator model (UI convenience over the table; placement recorded) ----------
// Lives HERE beside the table rather than in loadMapModel.ts/cryo::app::loadmap because it is
// pure table+arithmetic presentation (no interaction transitions) and both UIs must compose
// the SAME per-layer values the engine's composeContactResistance would (total ≡ Σ rows in
// order). Native twin: contact_materials.{hpp,cpp} contactStackBreakdown.

/** Calculator inputs: TIM1 pick + bond line, optional IHS slab, optional TIM2 pick + bond line. */
export interface ContactStackInputs {
  tim1Id: string;
  tim1BltMm: number;
  ihsOn: boolean;
  ihsThicknessMm: number;
  ihsKWmK: number;
  tim2On: boolean;
  tim2Id: string;
  tim2BltMm: number;
}

/** One breakdown row: the layer, its inputs, and its own t/k·1e3 term (K·mm²/W). */
export interface ContactStackRow {
  label: string;
  thicknessMm: number;
  kWmK: number;
  rKmm2W: number;
}

export interface ContactStackBreakdown {
  rows: ContactStackRow[];
  /** Σ of rows[].rKmm2W in order — identical to composeContactResistance over the layers. */
  totalKmm2W: number;
}

/**
 * Per-layer breakdown + total for the stack calculator (risks table: users conflate K·mm²/W
 * with K/W — the UI shows every layer's own term, unit-labeled). Returns null when a material
 * id is unknown (the UI simply renders nothing). k > 0 is the table's/field-min's invariant.
 */
export function contactStackBreakdown(inputs: ContactStackInputs): ContactStackBreakdown | null {
  const tim1 = contactMaterialById(inputs.tim1Id);
  if (!tim1) return null;
  const tim2 = inputs.tim2On ? contactMaterialById(inputs.tim2Id) : undefined;
  if (inputs.tim2On && tim2 === undefined) return null;
  const rows: ContactStackRow[] = [];
  const push = (label: string, thicknessMm: number, kWmK: number): void => {
    rows.push({ label, thicknessMm, kWmK, rKmm2W: contactLayerResistance({ thicknessMm, kWmK }) });
  };
  push('TIM1 — ' + tim1.name, inputs.tim1BltMm, tim1.kWmK);
  if (inputs.ihsOn) push('IHS slab', inputs.ihsThicknessMm, inputs.ihsKWmK);
  if (tim2) push('TIM2 — ' + tim2.name, inputs.tim2BltMm, tim2.kWmK);
  let total = 0;
  for (const row of rows) total += row.rKmm2W;
  return { rows, totalKmm2W: total };
}

/**
 * E8β (D-E8-3) MESHED-mode output of the same calculator inputs: the two TIM bond lines become the
 * per-source split resistances `tim1R`/`tim2R` (K·mm²/W) and the IHS thickness feeds the mesh slab
 * `ihsBlock.thicknessMm` — the IHS is SOLVED in the mesh (single-material, plate k), not a lumped
 * term. `tim2R` is 0 when TIM2 is off (canonical-absent-at-0 on apply). Returns null on an unknown
 * material id (the UI renders nothing). Native twin: contactStackMeshed in contact_materials.cpp.
 */
export interface ContactStackMeshed {
  tim1R: number;
  tim2R: number;
  thicknessMm: number;
}

export function contactStackMeshed(inputs: ContactStackInputs): ContactStackMeshed | null {
  const tim1 = contactMaterialById(inputs.tim1Id);
  if (!tim1) return null;
  const tim2 = inputs.tim2On ? contactMaterialById(inputs.tim2Id) : undefined;
  if (inputs.tim2On && tim2 === undefined) return null;
  return {
    tim1R: contactLayerResistance({ thicknessMm: inputs.tim1BltMm, kWmK: tim1.kWmK }),
    tim2R: tim2 ? contactLayerResistance({ thicknessMm: inputs.tim2BltMm, kWmK: tim2.kWmK }) : 0,
    thicknessMm: inputs.ihsThicknessMm,
  };
}
