# E8 — Meshed IHS (spreading-resolved contact stacks): status

Records the state of E8 (α: engine + contracts + persistence, both engines; β: UI + presets +
calculator mode). Plan of record: [PLAN-E8-kickoff.md](../PLAN-E8-kickoff.md) (adopted + Revision 1,
2026-07-17); precision reference [e5-contact-precision-memo.md](../research/e5-contact-precision-memo.md).
Branch: `e8/alpha` (off `b47ebca` = e7/integration HEAD). Local vitest/goldens + the vendored
w64devkit `ctest` are the gates of record. α and β are strictly SEQUENTIAL (D-E8-9); β rebases over
α's merged contracts.

## Status — α (engine + contracts + persistence)

| Item | State | Evidence |
|---|---|---|
| α [F] contracts (both engines) | **DONE** | Web `types.ts`: `IhsBlockSpec {x,y,w,d (m), thicknessMm}`; `HeatSourceRect.tim1R?/tim2R?` (K·mm²/W, declared AFTER `tec`); `PlateSimInput.ihsBlock?`; `ContactSourceResult` gains presence-gated `onIhs?/spreadRatio?/tim1R?/tim2R?` (post-assigned). Native `types.hpp` mirrors 1:1 (`IhsBlockSpec` struct; `tim1R{}/tim2R{}` DMIs after `tec` — the E5α arity-stability rule; `ContactSourceResult` optionals). ADL `to_json/from_json(IhsBlockSpec)` + `tim1R/tim2R` on the HeatSourceRect adapter (`json_adapters.cpp`). Four warnings registered BOTH engines with the D-E8-2/3 cardinalities: `IHS_WETTED_MODE_UNSUPPORTED` (crit, once/solve), `IHS_PARTIAL_OVERLAP` (crit, once/offending source, refuses), `IHS_TIM_SPLIT_IGNORED` (warn, once/offending source), `IHS_THIN_GRID` (warn, once/solve) — web `ihs/warnings.ts`, native `warnings_registry.cpp`; `cpu::warnings_registry_test` green. Provenance `e8-ihs-0.1.0` = the SIXTH entry in `caseRunner.ts currentProvenanceVersions()` + native `E8_IHS_ENGINE_VERSION`. |
| α [O] web engine + tests | **DONE** | `voxelize.ts`: `augmentGridForIhs` (extend nz by `ceil(t/dx)`, shift `origin.z` down, lift the solid mask, fill the footprint with a STRICT center-inside rule), `rectSlabCoverage` (dedicated pre-placement check), `ihsSpreadRatio` (clamped 45°-cone, meters). `index.ts`: the D-E8-2 mode/coverage/thin guards before classification; the load-loop split-TIM placement (D-E8-3, never mix per source); `finalizeResult` split-TIM decoration `Tj = anchor + q″·tim1R·1e-6 + (q″/spreadRatio)·tim2R·1e-6` (D-E8-4); `measureJunction` junction-bearing ⇔ lumped R″ OR on-slab (D-E8-7); E0-base `e8-ihs-0.1.0` provenance. NEW `ihs.test.ts` — 16 tests: grid/origin/landing, absent⇒byte-identical, mode/partial/thin guards, split-TIM ignore multiset, clamped-cone spreadRatio (centered/edge-adjacent/cone>lid), bare-die exactness, D-E8-5 thickness non-monotonicity (underside U-shape + junction turn), meshed solveFor round-trip. All 16 green; `contact.test.ts`/`voxelize.test.ts`/`solveFor.test.ts` unaffected (39 green). |
| α [O] persistence (web) | **DONE** | `PersistedPlatePatch.ihsBlock` + a validating branch in `sanitizePersistedPlate` (finite x/y/w/d/thicknessMm else absent); `tim1R/tim2R` ride the raw `load` subtree with finite validation mirroring `contactResistance` (`designValidation.ts`). `DesignSavePlate.ihsBlock?` + the plate object in `serializeDesignFile` (present-IFF-set, `designFile.ts`). `PlateInputState.ihsBlock?` state slot; `derivePlateInput` post-assigns `input.ihsBlock`; `planDesignAdoption` assigns the parsed value (load authoritative — clears a stale slab). NEW `designFile.test.ts` round-trip: ihsBlock + tim splits survive save→load→save BYTE-IDENTICAL; malformed split/slab rejected; absent slab emits no key. 100 store persistence tests green. |
| α [O] persistence (native) | **DONE** | `PlateLabState.ihsBlock` + `DesignFile::PlateView.ihsBlock` + the `design_file.cpp` plate reader (finite-validated, mirror of `sanitizePersistedPlate`); the PlateView→PlateLabState mapping (load authoritative); `plateSectionToOjson` emits `ihsBlock` after `load` (present-IFF-set, the web key order); `loadMapToOjson` emits `tim1R/tim2R` on the raw source (struct order); `AppState::plateInput()` post-assigns `in.ihsBlock`. |
| α [O] native port | **DONE** | `simulate.cpp`: `simulatePlateForward` augments after voxelize (zero-copy when no slab), the mode/coverage/thin guards, the load-loop split-TIM logic, the `finalizeResult` meshed decoration (`MeshedContact`), the `measureJunction` predicate, the E0-base provenance — all 1:1, same arithmetic expressions. `voxelize.cpp`: `augmentGridForIhs`/`rectSlabCoverage`/`ihsSpreadRatio` mirror the web. `plate_cli_json.cpp`: the contactSources canonical dump emits `onIhs/spreadRatio/tim1R/tim2R` present-IFF-set. NEW `generateThreadripperPlate` (`sample.ts` ↔ `sample.cpp`, the 88×72 6-channel memo rig). `system_test.cpp buildInput` learns `threadripperPlate`, `tim1R/tim2R`, `ihsBlock`; the contactSources gate adds e8-field assertions. `ninja` clean; `plate::system` / `plate::voxelize` / `plate::solvefor` / `cryoparity::smoke` green. |
| Gate α (validation anchor) | **PASSED** | TWO goldens restate the memo §2.3 rig EXACTLY: `plate-e8-threadripper-ihs` (88×72 plate, 1411.76 W, 76×59×3 mm slab) and `plate-e8-a100-lidded-ihs` (60×60 sample plate, 400 W, 55×45×2 mm slab), dx=1 mm, h=10000, Tc=300. **Engine ΔTj_pre agrees with the memo's verified table ≤0.05 K** — Threadripper byte-identical to the memo's STL composite ⇒ ΔTj_pre EXACT (worst CCD 15.7074 K, IO 4.1388 K, 0.0000 K vs memo); A100 worst \|Δ\| 0.0417 K (edge-aligned footprint boundary cells, within the dx-noise budget). Both `ledgerMode: delegated → plate::system` (kind `plate-e8` registered in `kDelegatedGatesByKind`) with e8-field assertions; two `native-ownership.json` entries. Count guard 28→30; the 28 existing fixtures byte-untouched (`goldens:check` 30/30). |
| α gate battery | **IN PROGRESS** | Web: `npx tsc -b` clean; `goldens:check` 30/30 (28 byte-untouched, git-verified); `ihs.test` 16 + validation 70 + persistence 100 green. Native: `ninja` clean; `plate::system`/`warnings_registry`/`voxelize`/`solvefor`/`cryoparity` green. Full `npm test` + lint + `goldens:modules:check` + full `ctest -E gpu` + string-parity: pending (see below). Adversarial review per D-E8-9: pending. |

## Baseline (pre-α reference)

- Web (`b47ebca`): 28 goldens byte-match; validation suite green.
- Native (same): full `ctest -E gpu` green on `dev-w64devkit-full`.

## Recorded decisions / accepted deviations

- **Augmentation ≡ composite via a STRICT center-inside fill.** The plan asserts "voxel-inject ≡
  composite for axis-aligned slabs." The memo's fused-slab ray-cast excludes footprint columns whose
  center lies exactly on a slab edge (a grazing ray); a naive eps-inclusive fill (findLoadedCells)
  adds those edge rows, shifting ΔTj_pre by ~0.1 K on the edge-aligned memo geometries. The strict
  rule (center strictly inside, eps-exclusive) reproduces the Threadripper composite BYTE-IDENTICALLY
  (diff 0 cells; ΔTj_pre exact) and lands A100 within 0.0417 K ≤ 0.05 K. The residual A100 difference
  is the ray-cast's jitter-asymmetric treatment of the four edge-aligned sides — irreducible at
  dx=1 mm and inside the plan's budget; the golden is MY engine's output, native byte-matches it.
- **IHS-on-non-E0 base provenance** rides the base engine version (E1/bath stamp their own; the E0
  base creates the `e8-ihs-0.1.0` block — the TEC-on-E0 precedent). α goldens are E0 internalChannels.
- **Preset carrier / migration is β** (D-E8-6): no α preset carries an `ihsBlock`, so the preset-apply
  path seeds none yet; the persistence plumbing (state slot + serialize + adopt) is in place for β.
