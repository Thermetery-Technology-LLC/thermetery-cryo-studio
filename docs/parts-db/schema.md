# Parts-DB Schema

**Status: SCHEMA + VALIDATORS ONLY. No real manufacturer data ships in this
repo.** This document specifies the shape of a parts-DB record, the mandatory
provenance discipline, and the legality guardrails that govern any future data.
The normative source of truth is `src/data/partsdb/schema.ts`; the legal basis
is `docs/legal/parts-data-legality.md` (research memo, not legal advice).

Units are **strict SI** everywhere, identical to the engine
(`src/engine/types.ts`): m, m², m³, kg/s, W, W/K, K, rev/s, and dimensionless
efficiencies in `(0..1]`. Display conversion happens only in the UI
(`src/ui/units.ts`). The schema imports engine types **type-only** and has no
runtime dependency on the engine.

## Record shape

```ts
type PartRecord = {
  id: string;                 // our own stable key, not a manufacturer's
  category: PartCategory;     // discriminant
  manufacturer?: string;      // text mark only (nominative use) — never a logo
  model?: string;             // text designation only
  params: PartParamsByCategory[category];  // discriminated on category
  provenance: Provenance;     // MANDATORY on every record
};
```

`category` is one of `compressor | condenser | evaporator | captube |
coldplate`, and `params` is exactly the params shape for that category — the
record is a discriminated union, so a compressor record cannot carry
condenser-shaped params at the type level, and the validator enforces the same
at runtime.

### params by category (mirrors the engine)

The `params` shapes mirror the corresponding engine parameter types so a
validated record can seed a builder node without translation. Only the fields
that are genuine **part facts** are required; operating-point choices
(`mediumInletT`, `mediumFlowCapacity`, `subcooling`) are optional in the DB and
picked by the user at build time.

| category | mirrors | required fields | optional | internalVolume |
|---|---|---|---|---|
| `compressor` | `CompressorParams` | `displacement`, `speed`, `etaVolumetric`, `etaIsentropic`, `heatLossFraction` | `etaVolSlope` | optional (m³) |
| `condenser` | `CondenserParams` (UA-based) | `UA` (W/K) | `mediumInletT`, `mediumFlowCapacity` (may be `Infinity`), `subcooling` | optional (m³) |
| `evaporator` | `EvaporatorSpec` `'thermal'` branch (UA-based) | `UA` (W/K) | `mediumInletT`, `mediumFlowCapacity` (may be `Infinity`) | optional (m³) |
| `captube` | `ExpansionSpec` `'captube'` branch (geometry) | `diameter` (m), `length` (m) | — | optional (m³) |
| `coldplate` | `PlateSimInput` coolant side | `internalVolume` (m³) | `hCoolant` (W/(m²·K)) | **required** (m³) |

`internalVolume` (refrigerant/coolant-side wetted volume, m³) feeds the v2
charge-inventory model (`ComponentVolumes` in the engine). It is optional for
most categories (a cycle solve does not require it) and **required** for a cold
plate, where the wetted volume is the defining coolant-side fact.

Notes on what is deliberately **not** represented:

- The evaporator `imposedLoad` branch is an operating scenario, not a part
  fact, so the DB stores only the UA-based `'thermal'` shape.
- A cold plate's full geometry is mesh-driven in the engine (`PlateSimInput`);
  the DB captures only the coolant-side scalars relevant to cycle + charge.

## Provenance discipline (mandatory)

Every record carries a `Provenance` object — the validator rejects a record
without one. Provenance is the legal spine: it documents that each value is a
**hand-compiled fact** transcribed from a freely published source, which is the
low-risk posture under *Feist* (facts are not copyrightable) and the EU
"insubstantial parts" analysis (see legality memo §1–2, §7).

```ts
interface Provenance {
  sourceUrl: string;       // freely published source the fact came from
  datasheetTitle: string;  // human-readable title (text only, no graphics)
  retrievedAt: string;     // ISO-8601 access date, e.g. '2026-07-04'
  license: string;         // usage basis, free text — never blank
  confidence: 'datasheet' | 'derived' | 'estimated';
}
```

- `confidence` grades the value: `'datasheet'` = transcribed directly from a
  published datasheet (strongest); `'derived'` = computed/fitted from published
  data (e.g. UA back-solved from rated capacity + LMTD); `'estimated'` = an
  engineering estimate where no published value exists.
- All string fields must be non-empty. `retrievedAt` records the access date so
  the paper trail per source is auditable.

## Legality guardrails

These are enforced by discipline (and, where possible, by the schema/validator).
Full analysis and citations live in `docs/legal/parts-data-legality.md`.

1. **Hand-compiled facts only.** Spec values are transcribed by hand from
   freely published datasheets into our own schema — copying unprotected facts,
   not the datasheet document. Never bundle or reproduce datasheet PDFs, prose,
   layout, or chart images. Take only insubstantial parts from any single
   source (many datasheets, few values each).
2. **Text marks only — no logos.** `manufacturer` and `model` are plain-string
   nominative references (the PCPartPicker/iFixit pattern under *New Kids*). No
   logos, no brand liveries, no UI presentation implying endorsement. The app
   must carry the standard non-affiliation disclaimer.
3. **Own model numbers.** `id` is our own stable key. Manufacturer part/model
   numbers, when stored in `model`, are non-copyrightable facts (*Southco*,
   *ATC*) used for identification only.
4. **No scraped / licensed-bulk data in the repo.** No AHRI bulk data, no
   selection-tool coefficient dumps behind EULAs, no automated scraping output.
   Bulk/licensed data (AHRI subscription, Danfoss Product Data Tool) is out of
   scope for this schema-only milestone and, if ever added, must respect its own
   license terms — never committed as though it were free.
5. **No redistributed CAD.** 3D assets are generic self-modeled lookalikes or
   CC0 only (see PLAN-v2 and legality memo §6); this schema stores no geometry.
6. **Provenance is mandatory.** A record with missing or empty provenance is
   invalid — the validator enforces it, so untraceable data cannot enter the DB.

## Validation

`validatePartRecord(record: unknown): ValidationResult` is hand-rolled — **no
external dependencies, no zod.** It returns `{ ok, errors }` where each error is
typed:

```ts
interface ValidationError {
  path: string;   // dotted path, e.g. 'params.UA', 'provenance.sourceUrl'
  code: 'MISSING' | 'WRONG_TYPE' | 'NOT_FINITE' | 'OUT_OF_RANGE'
      | 'UNKNOWN_CATEGORY' | 'WRONG_CATEGORY_PARAMS' | 'EMPTY_STRING';
  message: string;
}
```

Rules enforced:

- `id` present and non-empty; `manufacturer`/`model`, if present, are strings.
- `category` is a known `PartCategory`, else `UNKNOWN_CATEGORY`.
- `params` is validated **against the declared category's schema** — a record
  tagged `compressor` but carrying condenser-shaped params fails because the
  compressor-required fields are absent (wrong-category params are rejected).
- Every required numeric param is a **finite** number (rejects `NaN` and, where
  a finite value is required, `±Infinity`); range checks (`> 0`, `>= 0`) apply
  where physical. `mediumFlowCapacity` is the one field permitted to be
  `Infinity` (fixed-temperature reservoir) but never `NaN`.
- Optional numeric params are validated **only when present**, with the same
  finiteness/range rules.
- `provenance` is present, an object, with all string fields non-empty and a
  `confidence` in the allowed set.

`isPartRecord(record): record is PartRecord` is a convenience type guard built
on `validatePartRecord`.
