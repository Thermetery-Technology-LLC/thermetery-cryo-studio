# Cryo Studio — E11 Kickoff: "Cryo Works" — Parts Catalog, Compatibility, Scenario Mode (α–δ)

> **Historical scope note.** Exclusions and deferrals below describe this plan at adoption,
> not the current roadmap. See [Scope status](SCOPE-STATUS.md) for their present disposition.
> **Repealed 2026-08-04.** Cross-engine mirror and parity decisions below — web-first
> physics, 1:1 transliteration into `native/libs/`, byte-verbatim UI twins, twin commits, and
> any requirement that one engine or one machine reproduce another's bytes — were
> permanently REPEALED and survive here only as the record of what was decided at adoption
> time; see `CLAUDE.md` § "Open core / closed native" and `docs/PLAN-v2.md` Amendment
> 2026-08-04.

Status: PROPOSED 2026-08-04 (drafted alongside PLAN-v2 Amendment 2026-08-04, the open-core /
closed-native decision this epic is the first citizen of). Adoption gate: merge of the policy
PR carrying that amendment. The product finally grows its game layer — the README's own framing
("PC Building Simulator for HVAC / phase-change") and the user's original PC-Part-Picker intent —
**native app first**, per user decision of this date.

## Why

The engine is in good shape (E1–E10 closed) and a 3D interactive workshop already ships on both
platforms (web R3F bench; native `workshop_renderer` Vulkan pipeline) with port-click wiring, a
physics-coupled tube router, and live solved-state visualization. What is missing is everything
around it that makes a game: a parts catalog with records (`src/data/partsdb/schema.ts` has zero
records and zero consumers), compatibility guidance, scenarios/objectives/scoring, and a cost
model. Prior art of record: `docs/research/3d-stack-2026.md` §6 — PC Building Simulator's
engagement engine is the job loop, not the sandbox; "loop-completion as the 'does it POST'
moment (= solver converges)"; "scenario/job mode as v3 wrapper"; fictional brands.

**NVIDIA ov\* disposition (recorded, rejected).** The SIGGRAPH-2026 Omniverse libraries
(ovstage/ovrtx/ovui/ovstream) were evaluated as a possible game substrate and rejected:
NVIDIA-proprietary license (source-available pre-release, AS-IS — not open source), RTX-class
GPU lean, no fit with the w64devkit GCC toolchain of record, and no help with the actual gaps
(data, rules, loop). OpenUSD *the format* (Apache-style license) is kept as a cheap one-way
export in δ, taking zero NVIDIA dependencies and leaving the Omniverse/SimReady door open.

## Decisions of record (proposed)

- **D-E11-1 Native-first, no exception paperwork.** Under the open-core/closed-native policy the
  entire game layer (catalog UI, advisor, scenarios, scoring, BOM, usda export) is native code
  with no web twin and no "native-only exception" record. The web core is untouched except
  D-E11-5's one-line key preserve.
- **D-E11-2 Zero engine-numerics changes.** No `CYCLE_ENGINE_VERSION`/`E1_ENGINE_VERSION` bump,
  no golden regeneration, no new engine warning codes. Everything sits in data files, `libs/app`,
  and app UI. Prices, tiers, scores, and objectives never enter residual evaluation.
- **D-E11-3 Game content lives native-side.** Catalog records at `native/data/catalog.json`,
  scenario specs at `native/data/scenarios/*.json` — so the imminent OSS cut of `src/` does not
  drag proprietary game content. The *schema* stays in the open core
  (`src/data/partsdb/schema.ts`) as the interchange contract; the additive extension (below) is
  the only web-file change beyond D-E11-5.
- **D-E11-4 Parametric tiers, fictional brands.** 21 records = 7 `PartKind`s × tiers A/B/C,
  anchored on `defaultPartData()` (`src/store/graphTypes.ts`) as the mid tier;
  `confidence: 'estimated'`; tier derivations documented in `docs/parts-db/parametric-tiers.md`;
  no real manufacturer names, logos, or datasheet numbers (`docs/legal/parts-data-legality.md`
  governs; flag the provenance-semantics stretch — `sourceUrl` pointing at a repo doc — to that
  memo's next revision). Schema remains real-SKU-compatible for a later data epic.
- **D-E11-5 `catalogId` is the one wire key.** Optional `catalogId?: string` on graph nodes.
  Native: `readOpt`/`writeOpt` + `loadMapToOjson` learns the key explicitly; canonical-absent;
  absent ⇒ byte-identical. Web: one-line `sanitizeNode` adoption so the open core *preserves*
  the key on resave (compat courtesy, no web UI).
- **D-E11-6 Compatibility = app-tier advisory, not engine warnings.** Rules in
  `native/libs/app/src/catalog_advisor.cpp` with their own `ADV_*` code table (initial set:
  cap-tube bore vs compressor displacement mismatch; condenser UA undersized for rejected heat;
  cross-tier hints). Rationale: rules compare catalog facts the engine must never see; no parity
  or goldens exposure; "solver knowledge never in UI files" holds because rules live in
  `libs/app`, not in panel .cpp files.
- **D-E11-7 Scenario specs are data, never design-file state.** JSON, `scenarioVersion: 1`,
  strict SI. Objectives reference a fixed fail-closed metric registry: `netCapacity`,
  `systemCOP`, `Te`, `dischargeT`, `chargeTotal`, `bomCost`, `pulldownTimeTo` (E9 transient).
  Unknown metric ⇒ hard error. No scenario/progression state is ever written into v5 design
  files (no design-file version bump this epic).
- **D-E11-8 Scoring is a pure function.** `native/libs/app/src/scenario_score.cpp`:
  (SystemResult / transient outputs + scenario spec) → score. The determinism grep guard
  (no `chrono`/`rand`) extends to the new `libs/app` game sources. Canned-SystemResult scoring
  fixtures keep scores stable across future engine epics.
- **D-E11-9 `--run-scenario` is the ctest surface.** Headless, fail-closed (the
  `transient_cli.cpp` pattern), registered before any window exists. Reference designs +
  fixtures live under `docs/design/e11-scenarios/` — deliberately outside additive-only
  `validation/`.
- **D-E11-10 Catalog solvability sweep gates α.** Every same-tier loop (A/A/A/A, B/B/B/B,
  C/C/C/C × txv|captube) must solve without engine warnings of the fatal class. Guards against
  invented tier numbers that don't converge.
- **D-E11-11 BOM/cost is app-tier.** `native/libs/app/src/bom.cpp` rollup (`catalogId` → price),
  fictional currency ("credits"), native formatters only; `src/ui/units.ts` untouched.
- **D-E11-12 usda export is hand-authored ASCII, outside all parity surfaces.** `--dump-usda`
  writes a flat stage (one `Xform` per part + `Mesh` from the existing `libs/app` tessellators +
  `BasisCurves` per tube route) with no USD library dependency; gated only by its own double-run
  byte-determinism ctest; consumed by usdview/Omniverse/Blender out-of-band.

## Milestones

### α — "Catalog on the bench" (demoable first: browse, insert, solve, price)

- [O] Additive schema extension in `src/data/partsdb/schema.ts`: categories `txv` + `cascadehx`
  (closes the 5-category vs 7-`PartKind` gap); optional `displayName`, `tier`, `price`, `blurb`.
- [O] `native/data/catalog.json` (21 records per D-E11-4) + `docs/parts-db/parametric-tiers.md`
  (every tier number derived from `defaultPartData` with the scaling rationale stated).
- [S] Web-side validation vitest `src/data/partsdb/catalog.test.ts` (validates the native-side
  JSON via schema import: all records pass, unique ids, count guard).
- [O] Native reader `native/libs/app/{include/cryo/app/parts_catalog.hpp,src/parts_catalog.cpp}`
  (nlohmann) + fail-closed validation ctest (ENVIRONMENT fixture-path pattern,
  `native/apps/cryostudio/CMakeLists.txt` `CRYO_SLICE_PARITY_FIXTURE` precedent) +
  `configure_file` embed (`font_data.hpp` pattern) so the packaged exe is self-contained.
- [F] Catalog panel v1 `native/apps/cryostudio/ui/catalog/catalog_panel.{hpp,cpp}` (card style
  from `builder_palette.cpp`; insert routes through the existing builder add-part path) + BOM
  readout (D-E11-11).
- Gate: native ctest battery green; `gates:web` green; solvability sweep (D-E11-10);
  adversarial review of tier numbers + panel.

### β — "Compatibility"

- [F] `catalogId` wire key on both engines (D-E11-5) + round-trip tests (absent ⇒ byte-identical
  design file on both sides; `--save-roundtrip` self-test extended).
- [O] `catalog_advisor.cpp` + `ADV_*` table + unit tests (canned graphs/results per rule).
- [S] Badges in the catalog panel + a compare view (two records side-by-side).
- Gate: ctest battery + design-file round-trip proofs; adversarial review of rule physics.

### γ — "Scenarios"

- [F] Scenario spec loader + metric registry + pure scoring (D-E11-7/8) + `--run-scenario`
  (D-E11-9); determinism grep guard extended.
- [O] Four authored scenarios under `native/data/scenarios/`: budget build; "hold −30 °C at
  25 °C ambient under 400 credits"; COP chase; pulldown race (E9 transient,
  `pulldownTimeTo`). Reference designs + canned scoring fixtures in `docs/design/e11-scenarios/`.
- [F] Scenario picker + objective HUD overlay + score screen in the native app.
- Gate: per-scenario `--run-scenario` ctests green against reference designs; fixture-pinned
  scores; adversarial review of objective balance.

### δ — "Ship + USD touchpoint"

- [O] `--dump-usda` (D-E11-12) + double-run determinism ctest; manual usdview open recorded in
  the status table (off-box).
- [S] Polish pass (panel copy, HUD layout), `docs/design/e11-cryoworks-status.md` status table
  with command-verified evidence rows.
- [F] PLAN-v2 closing amendment; local release via `scripts/native/release.ps1`.
- Gate: full local battery incl. gpu label; adversarial review precedes the [F] close
  (D-E3-6 lineage).

## Epic boundary at adoption

Out of scope (recorded): real manufacturer SKUs or datasheet data; any ov\*/Omniverse/Kit
dependency or RTX requirement; a third renderer; web game UI (adoptable later as its own epic);
scenario/progression state in design files; multiplayer/leaderboards/cloud anything; economy
beyond static prices (delivery delays, reputation — the full PCBS job loop is a later epic);
authored glTF/USD art assets (the `parts/registry.ts` swap boundary stays procedural this epic).

## Risks (mitigations of record)

- **Invented tier numbers break solves** → D-E11-10 sweep gates α; tiers anchored on
  `defaultPartData`, which the golden cases already exercise.
- **Provenance semantics stretch** (`estimated` records with a repo-doc `sourceUrl`) → flagged
  to the legality-memo owner; records carry `derivation` notes in `parametric-tiers.md`.
- **Advisor rules drift into solver knowledge** → rules may consume engine *outputs* and catalog
  facts only; any new correlation belongs in the engine, not the advisor (D-E11-6).
- **Scenario scoring churns with engine evolution** → canned-SystemResult fixtures (D-E11-8)
  decouple scoring tests from live solves; live `--run-scenario` ctests pin end-to-end behavior
  separately.
- **usda export becomes a parity surface by accident** → D-E11-12 keeps it out of every gate
  except its own determinism check; no golden, no ownership entry.

## References

- `docs/PLAN-v2.md` Amendment 2026-08-04 (open core / closed native; ov\* rejection record).
- `docs/research/3d-stack-2026.md` §6 (prior art: PCBS job loop, Interplay Learning, fictional
  brands; §4 asset-pipeline research the δ usda work deliberately does not depend on).
- `docs/legal/parts-data-legality.md`; `docs/parts-db/schema.md`.
- `src/data/partsdb/schema.ts`; `src/store/graphTypes.ts` (`defaultPartData`, `PART_PORTS`).
- Patterns reused: `native/apps/cryostudio/transient_cli.cpp` (fail-closed CLI gate);
  `builder_palette.cpp` (card UI); `font_data.hpp`/`credits_manifest.hpp.in` (embed);
  `CRYO_SLICE_PARITY_FIXTURE` (fixture-path ctest ENVIRONMENT).
