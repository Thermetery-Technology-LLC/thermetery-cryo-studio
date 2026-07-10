# Cryo Studio — E5 Kickoff: Contact Resistance — IHS + TIM (α–β–γ)

Status: DRAFT — proposed 2026-07-10, pending user sign-off on the decisions below. Engine-only
addition; no dependency on E1–E4 (all closed) beyond building on the existing plate/coldplate
contracts.

**Naming note.** Phase tags use Greek letters — **α, β, γ** (ASCII `alpha`/`beta`/`gamma` in
branch/commit names, e.g. `e5/alpha`) — instead of another Latin letter. A survey of this repo's
docs (2026-07-10) found every Latin letter A–W already claimed by an existing scheme: `D-*`
decisions, `M`/`N` milestones, `P` phases (E4), `C` gate audits, `R` risks, `Q` open questions,
`S` scenarios, `T`/`V`/`W` lane/wave labels. Only X/Y/Z were untouched, and minting yet another
single Latin letter just moves the same collision risk to E6/E7. Greek sidesteps it cleanly (24
fresh symbols) and fits the domain — not to be confused with the **F0–F3** fidelity ladder or the
**E1–E4** execution epics (see `PLAN-v2.md`'s "North Star" naming note, added 2026-07-10 for
exactly this reason).

## What E5 is

Every load the plate solver applies today (`HeatSourceRect.power`, a Neumann flux spread over a
rectangle on the plate's bottom face) is injected as if the die were soldered directly to the
coldplate. Real hardware never is: an integrated heat spreader (IHS — usually nickel-plated
copper) and one or two thermal interface materials (TIM — paste, pad, liquid metal, or solder)
sit between the die and whatever the coldplate actually sees, and each adds real thermal
resistance. That resistance doesn't change how much heat flows (power is the fixed/known
quantity in every validation scenario this tool targets), but it changes what temperature the
actual die reaches for a given coldplate performance — exactly the number a real thermal
validation cares about. The two existing realistic load presets, `buildThreadripper` and
`buildA100` (`src/engine/plate/presets.ts`, native `libs/plate/src/presets.cpp`), both model real
parts that ship with a real IHS+TIM stack, so this closes a genuine accuracy gap in the tool's
own flagship scenarios, not a hypothetical one.

## Decisions of record (proposed — need your sign-off)

- **D-E5-1 Decoration-time-only for v1, no solver changes.** Since load power is fixed/Neumann,
  the coldplate's own solved temperature field doesn't depend on anything upstream of it — contact
  resistance only determines what temperature exists *above* the flux boundary. So α/β ship as a
  pure reporting addition: given the already-solved per-source base temperature and the known
  heat flux, compute an implied junction/case temperature. Zero changes to the FDM assembly,
  voxelizer, or Robin-BC machinery. This is the biggest scope-reduction in this plan — flag if you
  want it re-examined. A feedback-coupled (temperature-driven) mode is γ, explicitly a stretch.
- **D-E5-2 One R'' number is the contract, not four.** Rather than requiring TIM1 (k, bond-line
  thickness) + IHS (thickness, k) + TIM2 (k, bond-line thickness) as separate inputs, the
  persisted/solver-facing field is a single `contactResistance` (R″, K·mm²/W per source) —
  exactly what TIM vendors and cooler reviewers already publish and compare. A "stack calculator"
  UI widget (β) computes and writes that single number from a materials pick + geometry, as a
  convenience layer, not a new persisted contract.
- **D-E5-3 Small, provenanced materials table — not a general TIM database.** Ship ~6–10 common
  TIM entries (generic paste, high-k paste, liquid metal, phase-change pad, solder-TIM for
  reference) each carrying a `provenance` field (source/datasheet/confidence — same shape as the
  Parts-DB schema, `PLAN-v2.md` §M5). No fabricated numbers; expand later from real bench data.
- **D-E5-4 Per-source, not global.** Each `HeatSourceRect` gets its own optional
  `contactResistance` (a CPU's IO die and CCDs can genuinely carry different TIM; users may want
  to compare products on the same plate). This is the real engineering work in α: it requires a
  NEW per-rectangle base-temperature computation — today only the aggregate `TbaseAvg` exists
  (see verified fact #2).
- **D-E5-5 Delegation tiers**: as D-E3-6/D-E4-6 ([S]/[O]/[F], stuck-report rule, adversarial
  review before every [F] gate).

## Corrections of record / verified facts

1. `HeatSourceRect` (`src/engine/types.ts:412-419`, native `cryo::HeatSourceRect`) is Neumann-only
   — power spread uniformly over the rectangle, no existing temperature/resistance concept.
   `PlateMaterial` (`types.ts:425-428`) is a single material for the WHOLE plate — there is no
   multi-material/zoned-k support anywhere in the FDM path today. This confirms a spatially
   meshed IHS block is real scope (out of scope here, see below), while D-E5-1's decoration-only
   approach needs none of that.
2. `TbaseAvg`/`Rjc` (`types.ts:536,545-548`; computed `src/engine/plate/index.ts:125-137`, native
   `simulate.cpp:97-106`) are GLOBAL, aggregated over ALL heated base cells via a deduped
   `loadedCellPower: Map<cell, power>`. No existing per-`HeatSourceRect` breakdown exists — that's
   the net-new computation D-E5-4 needs. Today's "Rjc" name is honest but incomplete (it measures
   plate-base-to-coolant resistance only); E5 is what finally lets a per-source metric include
   what's *above* the plate too.
3. `hAmbient`/`Tambient` (`types.ts:491-493`) is the closest existing precedent for "a coefficient
   relates a flux to a temperature difference" already living in this exact struct — an R″-like
   field is an idiomatic addition here, not a new architectural pattern.
4. UI touch points: `src/ui/platelab/LoadMapEditor.tsx` — its own file header says the side list
   "edits label + power" today; that's where a per-rectangle R″ field slots in. Native mirror:
   `apps/cryostudio/ui/platelab/loadmap_editor.cpp`.

## Milestones

### α — Effective contact resistance, decoration-only (~4–5 agent-days)

- **[F] contracts**: `HeatSourceRect.contactResistance?: number` (K·mm²/W; absent ⇒
  byte-identical to today — the standard fast-path discipline this codebase uses everywhere).
  New per-rectangle base-temperature tracking alongside (not instead of) the existing
  `loadedCellPower` dedup, both sides. New result field on `PlateSimResult`:
  `contactSources?: { label, TbaseAvg, appliedPower, contactResistance, junctionTemp }[]`
  (present iff any source specifies `contactResistance` — the `channels`/`flooded` presence rule).
- **[O] engine + tests**: `junctionTemp = TbaseAvg_source + (power/area)·R″·1e-6` (R″ in K·mm²/W;
  the `1e-6` is the mm²→m² conversion, same unit-conversion-at-the-boundary discipline as
  `src/ui/units.ts`). Byte-identical regression when `contactResistance` is absent; multi-source
  plate with mixed resistance/no-resistance rectangles.
- **[S] web UI**: `LoadMapEditor.tsx` side-list gets an optional "R″ contact" field per rectangle
  (mm²·K/W, vendor-datasheet units) + a read-only implied junction/case ΔT readout once solved.
- **[O] native port**: `simulate.cpp` mirror; `loadmap_editor.cpp` panel field.
- **Gate α**: web vitest + native ctest parity within NATIVE_GATES; all pre-existing goldens
  byte-untouched (absent `contactResistance` ⇒ old behavior exactly); a new golden case on the
  A100 preset with a plausible R″ pins the new per-source fields.

### β — TIM/IHS materials table + stack calculator (~4–5 agent-days)

- **[F] schema**: small `ContactMaterial[]` table (TIM entries: `{name, kWmK, provenance}`,
  mirroring the Parts-DB provenance shape) + `IhsSpec {thicknessMm, kWmK}` for the analytic slab
  term `R″_IHS = thickness/k` (per unit area).
- **[O] stack calculator UI** (both sides): TIM pick + bond-line thickness + optional IHS
  thickness/material → computes and writes the single `contactResistance` field (D-E5-2) — a
  helper, not a new persisted contract.
- **[S] realistic defaults** wired onto `buildThreadripper`/`buildA100` (solder-TIM1 + IHS +
  paste-TIM2 stacks), clearly labeled approximate/public-datasheet-derived — matching the presets
  file's existing "geometry is approximate" disclaimer.
- **Gate β**: every materials-table entry cites a source (D-E5-3); calculator's written R″
  round-trips through α's solve; preset defaults produce plausible junction temperatures against
  known TDPs (sanity, not a validation claim).

### γ — Temperature-driven / outer-coupled sources (sketch; decide at β exit)

Only relevant if a user wants to specify a max junction temperature and solve for allowable power
(or the reverse: what power keeps Tj under a limit given coolant conditions) — a real outer
iteration feeding contact resistance back into the solve, unlike α/β's decoration-only approach.
**Default: not in scope for E5** unless a real validation need surfaces at β's exit review — every
load source in this engine is specified as fixed power today, and α/β fully cover that case.

## Out of scope (explicitly, indefinitely)

Spatially-resolved, meshed IHS/TIM geometry — asperity/void-level contact modeling,
pressure-dependent bond-line thickness, TIM pump-out over thermal cycling. This would need
multi-material FDM support that doesn't exist anywhere in the plate solver today (verified fact
#1) and is research-grade scope for a tool whose value here is the lumped R″ number TIM vendors
already publish and validate against. Revisit only if a specific campaign needs it.

## Risks (mitigations of record)

| Risk | Mitigation |
|---|---|
| Per-source base-temp tracking doubles cell-walk cost on large plates | second map is O(loaded cells), same order as the existing dedup map it walks alongside — not O(grid) |
| Users conflate R″ (area-specific, K·mm²/W) with a bare thermal resistance (K/W) | field label + units always "K·mm²/W" in both UIs; stack calculator shows the per-area math explicitly |
| Materials-table numbers get treated as authoritative without real bench validation | `provenance` field mandatory (D-E5-3); no entry ships without a cited source, matching Parts-DB discipline |
| Scope creep into first-principles contact physics | explicitly out of scope (above); γ requires a real surfaced need before starting, not default |
