# E7 — Non-cycle Plate Lab cooling modes: status

Records the state of E7 (α: bath family — LN2 pot + dry-ice bath; β: single-phase
waterblock; γ: TEC-composed stages; δ: store/UI/presets). Plan of record:
[PLAN-E7-kickoff.md](../PLAN-E7-kickoff.md), adopted 2026-07-15. Branch: `e7/alpha`.
Local `ctest` on the vendored w64devkit toolchain plus the web vitest/goldens suites
remain the gates of record.

## Status — α (bath family)

| Item | State | Evidence |
|---|---|---|
| α.0 [F] contracts (both sides) | **DONE** (`0a73175`) | `WettedMode` gains `'bath'`; `BathSpec`/`BathResult`; the 13-code warning set (frozen, D-E7-7); `E7_BATH_ENGINE_VERSION` into `result.provenance` only; `BoundaryFaces.dir` per-face array (web+native+voxelizer); `case Bath → InternalChannels`; `assertNever`; goldens:gen provenance-version classifier (`provenanceVersionBumped`). Absent `bath` ⇒ byte-identical. |
| α.1 [F] engine | **DONE** (`fc6011f`) | `bath/{fill,closures,couple}.ts` — cavity-restricted fill (`VOID_INTERNAL` only), closure-pluggable damped-Picard outer loop (ω=0.4 nucleate / 1.0 natural, SAFEGUARD 0.25), Cooper + Churchill-Chu/McAdams closures, `BATH_NO_INTERIOR_VOID` refuse. |
| α.2 [O] outputs + warnings | **DONE** (`3a459b8`) | boil-off / near-exact time-to-dry / CHF margin / film-boiling caution / open-atmosphere + slurry caveats; finite-guarded post-assigned `BathResult`; byte-pinned `bath/warnings.ts` factories. |
| α.3 [O] props prep + native port | **DONE** (`3316a85`) | `ipaProps.ts` provenance-cited IPA table + `bath_ipa_props.{hpp,cpp}` twin; 1:1 `native/libs/plate/src/bath.cpp` + `correlations.cpp` nat-conv additions; determinism guard; `warnings_registry.cpp`. |
| α.4 [S] goldens | **DONE** (`b1fa8ab`) | THREE bath cases (`plate-bath-ln2-pot` / `-overdriven` / `-dryice`); ownership-ledger entries (delegated `plate::bath_golden_test`); count guard 15→18; native result-check + embedded IPA-table parser (`bath_golden_test.cpp`). |
| Gate α (pre-review) | **PASSED** (`b1fa8ab`) | vitest 1228, goldens 18/18, native ctest 132/132 (`-E gpu`). |
| **α review — commit 1 (numeric fixes)** | **DONE** (`bb39841`) | One `E7_BATH_ENGINE_VERSION` bump `e7-bath-0.1.0`→`0.2.0` (both engines). **physics#1**: vertical Churchill-Chu `L_c` origins at the cavity floor (`kFloorCavity·dx`, the lowest `VOID_INTERNAL` layer) not the pot exterior base (`kminSolid·dx`) — web `couple.ts` + native `bath.cpp`, identical scan. **physics#2**: `horizontalPlateNu` floors `Nu = max(McAdams, 1)` — web `correlations.ts` + native `correlations.cpp`. **physics#3**: IPA cp/cold-k table UNTOUCHED (deviation below). Three bath goldens regenerated through the provenance gate (log: `plate-bath-{dryice,ln2-overdriven,ln2-pot}: wrote`, 15 others `skipped`). `plate-bath-dryice`: **Tmax 215.824→214.666**, **Rjc 5.264→4.974** (both drop as predicted), **poolDuty ≈4.0 W unchanged**, level/area unchanged, **outerCHT 9→8 iters, still `converged:true`** (resid 0.0245<0.05). The two LN2 goldens changed ONLY in `provenance.engineVersion`. D-E7-6 amended (cavity-floor origin). Gate: web vitest 1228/1228, tsc clean, lint 0 new, goldens 18/18, module goldens 55/55; native ninja green, ctest `-E gpu` **132/132**. |
| **α review — commit 2 (gate holes)** | **DONE** (commit 2, see `git log`) | No numeric change (goldens 18/18 byte-unchanged from `bb39841`). **contracts#1**: cryoparity now fail-closes each `delegated` owner against the generated CTest registry (`CTestTestfile.cmake` tree via `CRYO_CTEST_MANIFEST_DIR`) — an unregistered owner is `fail`, not silent `skip` (verified: a manifest omitting `plate::bath_golden_test` → 3 bath cases `fail`, exit 1). **contracts#7**: `bath_golden_test` split — registered UNCONDITIONALLY; `CRYO_BUILD_COOLPROP` gates only the two Nitrogen cases; verified on the CoolProp-off `refactor-coolprop-off` preset (dryice + `checkIpaTableParity` run, the two nucleatePool cases skip, exit 0). **parity F1 / contracts#2/#3/#4**: native nat-conv branch anchors (`correlations_test.cpp`: 0.27 dir-4, 0.15 Ra>1e7, churchill-chu floor, conduction floor, rayleigh); new `plate::bath_unit` (native `BATH_POURED_AMBIGUOUS` two-optionals→volume-wins, `BATH_IPA_PROPS_RANGE` decorate push, `BATH_OUTER_NOT_CONVERGED` byte-pinned message + `toExponential(2)` mirror); web `BATH_IPA_PROPS_RANGE` push+detect, `BATH_OUTER_NOT_CONVERGED` message, physics#2 floor assertions. Gate: web vitest 1232/1232, tsc clean, lint 0 new, goldens 18/18, module goldens 55/55; native ctest `-E gpu` **133/133** (CoolProp-on), CoolProp-off bath tests 2/2. |
| β — single-phase waterblock | NOT STARTED | — |
| γ — TEC stages | NOT STARTED | — |
| δ — store / UI / presets | **BATH SLICE DONE** | δ.0–δ.3 for the bath family — see the δ (bath slice) section below. Single-phase UI / TEC panel / waterblock preset / demos (δ.4) wait on β/γ. |

## Status — δ (bath slice: store / UI / presets for the bath family)

The parts of δ that depend only on the closed α milestone. Single-phase UI, the TEC panel, the
waterblock preset, and the demos (δ.4) are OUT of this slice (they wait on β/γ).

| Item | State | Evidence |
|---|---|---|
| δ.0-bath [F] store + persistence (both sides) | **DONE** (`ae81d87`) | Persisted `PlateChannelsUI` bath keys (`bathFamily`/`bathFluid`/`bathPressure`/`bathTemp`/`bathPouredBasis`/`bathPouredValue`/`bathSeal`) the store re-derives the runtime-only `BathSpec` from (`selectEffectiveBathSpec` post-assigned, absence real). Web: `sanitizeChannelsUI` reconstructs the keys; `sanitizePersistedPlate` accepts `wettedMode 'bath'`; `effectiveBathSpec` store selector; `units.ts` append-only `fmtBoiloff`/`fmtTimeToDry`/`fmtChfRatio`; channels selector excludes bath (like flooded). Native twin: `PlateChannelsUI` struct + `effectiveBathSpec` + `channelsToOjson` writer (`app_state.cpp`) + `ChannelsUIView` + `wettedMode 'bath'` reader + bath-key reader (`design_file`). **Design version stays v5** (pinned below). Round-trip tests both sides. Gate: web vitest 1241/1241, tsc/lint clean, goldens 18/18, modules 55/55; native ctest 133/133 (`-E gpu`). |
| δ.1-bath [O] web UI | **DONE** (`d87634e`) | Wetted-mode selector gains "LN2 pot" / "Dry-ice bath" (`WETTED_SELECT_OPTIONS` + `wettedSelectionValue`/`Intent`); bath controls block (fluid, Pool pressure / Bath temperature, poured amount + volume/mass basis, no-seal warning); `ChannelsCard` bypasses the march in bath mode (`isBath`); `ResultsPanel` bath readouts (`bathPresentation`: boil-off / time-to-dry / CHF margin tone-banded / superheat / bath-T). No solver constants in UI. Component-model tests. Verified in-app (5-entry dropdown, LN2→Nitrogen+Pool-pressure, dry-ice→IPA+Bath-temperature). Gate: web vitest 1248/1248, tsc/lint clean. |
| δ.2-bath [O] native UI | **DONE** (`3c327b9`) | Byte-verbatim ImGui mirror (`controls_panel.cpp` combo + bath block, `plate_panel_model` `isBath`/`defaultPouredValue`, `results_panel` `drawBathResults`, native `fmtBoiloff`/`fmtTimeToDry`/`fmtChfRatio`). Panel-model tests extended both sides. String parity: 26 bath UI strings + 6 non-ASCII chars byte-match web↔native (cross-check script, see deviations). Gate: native ctest 133/133. |
| δ.3-bath [O] preset mechanism + pot presets | **DONE** (`bec42e2`) | `PlateDesignPreset` (D-E7-16, `src/domain/plate/designPresets.ts`) + `bathPotSeal` + LN2 pot (40×40×24 mm, nucleatePool/Nitrogen) + dry-ice pot (60×60×16 mm, naturalConvection/IPA); parametric `generateBathPotMesh` (sample.ts/cpp extension; `generateBathPot` byte-frozen — the LN2 preset mesh is byte-identical to it); `loadPlateDesignPreset` store action + `AppState::loadPlateDesignPreset` twin; "Load design preset" affordance both sides. **Void-classification invariant (F10)** asserted before solve: exactly one enclosed `VOID_INTERNAL` cavity, no reachable exterior void — web `designPresets.test` + native `cryostudio::design_presets`, both voxel sizes. End-to-end: dry-ice pot solves interior-only (COOLPROP-free), pool duty closes on the 30 W die; LN2 pot IS the α `plate-bath-ln2-pot` golden. Gate: web vitest 1256/1256, goldens 18/18 (byte-untouched), modules 55/55, tsc/lint clean; native ctest 134/134 (`-E gpu`). |
| Gate δ (bath slice) | **PASSED** (`bec42e2`) | web vitest 1256/1256, tsc clean, oxlint src rc=0, goldens 18/18, modules 55/55; native ctest **134/134** (`-E gpu`); string byte-parity OK; no-solver-constant-in-UI grep clean; `validation/` and the 18 goldens byte-untouched. |

### Pinned: design-file version stays v5 (δ.0 schema review)

The bath UI keys are **additive optionals with defaults**, so `MIN_DESIGN_VERSION`/
`CURRENT_DESIGN_VERSION` stay at **5** (no bump). To keep every pre-δ v5 design byte-identical
(so the native `serializeDesign == DesignFile::save` round-trip gate holds without touching
`validation/designs`), the bath keys are emitted **iff the bath config is non-default** — the
`floodVaporH` "canonical form of the default is an ABSENT key" pattern (`isDefaultBathConfig`,
both engines). A runnable bath always carries a non-default seal, so its config always persists;
a default (non-bath) channels object emits none of the seven bath keys. Old v5 files without the
keys load with defaults; new files with them degrade gracefully on a pre-δ build (the fixed
`sanitizeChannelsUI` field set drops unknown keys). Round-trip tests pin both directions.

### Recorded, accepted (δ deviations)

- **String byte-parity — RESOLVED to an in-tree gate (ui F2 / regress#8, δ-slice review remediation).**
  Originally checked only by a scratchpad Python cross-check. The remediation landed a permanent
  in-tree gate: a shared manifest (`src/ui/platelab/bathStringParity.json`) of the mirrored bath
  strings, verified byte-identically against the web UI sources by `bathStringParity.test.ts`
  (vitest) and against the `.cpp` twins by `cryostudio::bath_string_parity` (ctest). Both sides
  normalize identically (whitespace-collapse + adjacent-literal concat-join removal), so JSX wraps
  and C++ literal splits are format-agnostic and special chars (U+2248/U+2212/U+00B0/U+2014) pass
  through raw. A one-sided edit to any listed string fails that side's gate — a one-sided edit can
  no longer ship CI-green. (Composed-with-constant readouts like `"cm"`+`kSuperscriptTwo` stay
  out of the substring gate's scope.)
- **`PlateDesignPreset` registry lives in `src/domain/plate/` (web) and `libs/app` (native), not
  `src/engine/plate/designPresets.ts` / `libs/plate/presets.cpp` as D-E7-16 sketches.** The bath
  slice treats `src/engine/plate/**` and `native/libs/plate/**` as read-only except the
  `sample.ts`/`sample.cpp` generator extensions; the preset registry is asset/store glue (no solver
  physics), so it sits in the domain/app layers that already hold the load-map/material presets. The
  generators (`generateBathPotMesh`) are the allowed `sample` extension.
- **The dry-ice pot ships as a `pot` (interior-only wetting), not a submerged plate-in-tub.** Per
  Q-E7-6 (deferred), v1 ships both families as pots. The wider/shallower 60×60×16 mm dry-ice
  geometry is distinct from the LN2 pot but the same interior-cavity contract (D-E7-18).

## Warning-code coverage audit (D-E7-7 — 13 codes, all EMITTED by a test)

Every registered bath code is emitted by at least one test; none is defensive-only.
Native unit coverage was added for the three sharpest transliteration surfaces (review
contracts#2/#3/#4); the six refuse codes are web-unit-tested and their native emission
sites are byte-mirrored factories (`bath.cpp`) exercised by-inspection.

| Code | Web test | Native test |
|---|---|---|
| `BATH_NO_INTERIOR_VOID` | `contracts.test.ts` (no enclosed cavity) | emission site `bath.cpp` (by-inspection) |
| `BATH_POURED_AMBIGUOUS` | `engine.test.ts` (both poured) | **`bath_unit_test.cpp` testPouredAmbiguous** (two-optionals→volume wins) |
| `BATH_EMPTY` | `engine.test.ts` (empty pour) | emission site `bath.cpp` (by-inspection) |
| `BATH_OVERFILLED` | `engine.test.ts` (overfill) | emission site `bath.cpp` (by-inspection) |
| `BATH_NO_SUBMERGED` | `engine.test.ts` (empty pour) | emission site `bath.cpp` (by-inspection) |
| `BATH_OUTER_NOT_CONVERGED` | `engine.test.ts` (message factory) | **`bath_unit_test.cpp` testOuterNotConvergedMessage** (byte-pinned + `toExponential(2)`) |
| `BATH_CHF_MARGIN` | `outputs.test.ts` (≥0.7 warn / ≥1.0 crit) | golden `plate-bath-ln2-overdriven` |
| `BATH_FILM_BOILING_RISK` | `outputs.test.ts` | golden `plate-bath-ln2-overdriven` |
| `BATH_OPEN_ATMOSPHERE` | `outputs.test.ts` | golden `plate-bath-ln2-pot` |
| `BATH_SLURRY_UNCERTAINTY` | `outputs.test.ts` | golden `plate-bath-dryice` + `bath_unit_test.cpp` |
| `BATH_IPA_PROPS_RANGE` | `outputs.test.ts` (push) + `engine.test.ts` (detect) | **`bath_unit_test.cpp` testIpaPropsRangePush** |
| `BATH_TABLE_MISSING` | `engine.test.ts` / `contracts.test.ts` | emission site `bath.cpp` (by-inspection) |
| `BATH_SOURCE_MISSING` | `contracts.test.ts` | dispatch-site `simulate.cpp` (by-inspection) |

## Recorded, accepted (deviations)

- **`bath_golden_test.cpp` in place of extending `system_test.cpp` (α.4 letter; contracts#8(b)).**
  Accepted on the `flooded_coolprop_test` CoolProp-isolation precedent: the nucleatePool cases
  need a CoolProp Nitrogen table (`system_test.cpp` is CoolProp-free by design), and the
  naturalConvection case needs the internal IPA twin. `system_test.cpp`'s `buildInput`/count guard
  are intentionally left unextended; the review-F8 result-check block + embedded IPA-table parser
  live in the dedicated file. **(rev. 2026-07-16)** the file is now split-gated (contracts#7): the
  dry-ice case + `checkIpaTableParity` run WITHOUT CoolProp; only the two Nitrogen cases sit behind
  `CRYO_BUILD_COOLPROP`.

- **`BATH_OVERFILLED` in the code set (contracts NOTE#8(a)).** The review flagged it as a 13th code
  beyond D-E7-7's originally-listed set. Reconciled: D-E7-7 (line 253, as it stands) lists it, and it
  is registered in `warnings_registry.cpp`; overfill (poured amount exceeds interior free volume ⇒
  level pins to 1) is a real, useful caution. Accepted as in-set; the frozen α.0 set is the 13 codes
  in `bath/warnings.ts` `BATH_WARNING_CODES`.

- **The `dir`/`−1` golden requirement (D-E7-19 / α.4) is structurally unsatisfiable for a bath
  (contracts#6).** `internalChannels`-style collection wets a face only when its neighbour is an
  in-grid `VOID_INTERNAL` cell, so a bath-wetted face's `wettedVoid` is never `−1`
  (`voxelize.ts:455-460`). D-E7-19's per-face `dir` array is still justified (orientation cannot be
  derived from `wettedVoid − wetted` otherwise), but the `−1` motivation is moot for bath. The dryice
  golden honestly exercises dir 0-3 (Churchill-Chu vertical) + dir 5 (McAdams hot-face-up); dir-4
  (hot-face-down, `0.27·Ra^¼`) is not reachable by the shipped sealed pot preset and is covered by the
  correlation unit tests on BOTH engines (`engine.test.ts:120` / `correlations_test.cpp`
  `runNativeBranchAsserts`). The α.4 spec bullet is marked reconciled in the plan.

- **Film-boiling 10 K nucleate-validity pin (`BATH_FILM_BOILING_SUPERHEAT_K`, physics NOTE#6) —
  [F]-reviewed, ACCEPTED.** The adversarial physics review independently reproduced `q_CHF(Zuber) ≈
  162 kW/m²` for the golden N₂ state and confirms ≈10 K is where Cooper's nucleate correlation stops
  being valid (past the peak toward CHF/transition) — i.e. ≈ the LN2 `ΔT_CHF`. It is a WARNING, not a
  solver cutoff, so ±2 K only shifts when the caution fires. The nominal pot (peak superheat 6.78 K)
  stays silent; the overdriven pot (22.46 K) fires it with a critical `chfRatio`. Defensible, kept.

- **IPA property-table cold-tail (physics#3 + NOTE#4) — table UNTOUCHED, accepted `correlation30`.**
  physics#3 estimates cp is ~10-15% low and cold-end k ~10% high at 184-230 K, and NOTE#4 notes μ is
  linearly (not log-linearly) interpolated across the VFT curve (biases μ ~10% high near 200 K). None
  of these came with concrete, per-node, sourced replacement values in the findings file, so — per the
  "do NOT invent property values" rule — `bath/ipaProps.ts` (and its `bath_ipa_props.cpp` twin) are
  left byte-identical. The uncertainty is byte-symmetric across engines (not a parity defect) and is
  already carried by `BATH_SLURRY_UNCERTAINTY` + the `correlation30` (±30%) class. A re-anchor to a
  NIST-TRC/DIPPR fit (both engines + golden regen) is deferred to a follow-up; leverage is bounded
  (`h ∝ k^{5/6}·cp^{1/6}`, and the k over-estimate + cp under-estimate partially oppose).

- **`provenance.backend` (`Backend::Native` vs web `wasm-cpu`) is not parity-gated (parity F4/NOTE#4).**
  By design: `bath_golden_test` gates physics readouts + warning codes only, and the native canonical
  dump `canonicalPlateResultJson` does not serialize provenance at all, so there is no cross-engine
  comparison to diverge. `engineVersion` is intentionally the same string on both engines (it names
  the engine ALGORITHM version); `backend` distinguishes the implementation. Consistent with E1.

## E7δ-bath slice gate — adversarial review remediation

Three adversarial reviews (persistence/round-trip; UI mirror parity + presets + void invariant;
regressions/spec-compliance/integration seams) preceded the δ-bath [F] gate. Every finding is
FOLDED (fixed) or RECORDED (accepted/documented) below; the two VERIFIED-CLEAR items are recorded
with no action. Landed as two commits on `e7/delta-bath` over the frozen gate baseline (18 goldens
+ `validation/` byte-untouched):

- **Commit 1 (the three MAJORs).** persist#1/regress#2 — `native/libs/plate/src/design_lower.cpp`
  now re-derives the `BathSpec` from the persisted channels-UI bath keys (1:1 with
  `AppState::effectiveBathSpec`) and excludes the E1 channel march in bath mode, so a saved bath
  design lowers to the same `PlateSimInput` the interactive app path assembles; new
  `cryostudio::design_lower_bath` ctest byte-compares the two paths' `canonicalPlateInputJson`
  (the production `--check-input-vs-lower` comparison), CoolProp-free, over both closures + poured
  bases. ui F1 — CHF tone thresholds single-sourced from the engine layer (web
  `bath/outputs.ts` `BATH_CHF_WARN_RATIO`/`BATH_CHF_CRIT_RATIO`; native public
  `cryo/plate/bath_outputs.hpp`, included by `bath.hpp`), referenced by both results panels.
  regress#1/ui F5 — `generateBathPotMesh(LN2 params)` pinned byte-identical to the frozen
  `generateBathPot()` (web `meshEq` + native `positions ==`) and a fresh LN2-preset solve vs the
  `plate-bath-ln2-pot` golden readouts.
- **Commit 2 (MINOR/NOTE sweep).** ui F2/regress#8 (string-parity gate), persist#2/regress#3
  (`isDefaultBathConfig`), ui F3 (geometry field order), ui F4/regress#4 (exact interior-face-count),
  regress#5 (`wettedSelectionValue` registry), plus the regress#6/#7 + persist#3 + ui F6 notes.

### Review disposition

| Finding | Lens · sev | Disposition |
|---|---|---|
| design_lower never re-derives the bath spec (CLI/lower ≠ app) | persist#1 · MAJOR / regress#2 · MINOR | **FOLDED** — bath re-derivation + `!= Bath` channel gate in `design_lower.cpp`; `cryostudio::design_lower_bath` input-parity ctest. |
| CHF-margin tone thresholds re-hardcoded in both UI panels | ui F1 · MAJOR | **FOLDED** — single-sourced `BATH_CHF_WARN_RATIO`/`BATH_CHF_CRIT_RATIO` (web `outputs.ts`, native public `bath_outputs.hpp`); both panels reference them. |
| LN2 preset golden coverage is an unenforced byte-identity claim; preset never solved | regress#1 · MAJOR / ui F5 · MINOR | **FOLDED** — mesh-pin `generateBathPotMesh(LN2)==generateBathPot()` (both engines) + fresh LN2-preset solve vs the α golden readouts. |
| No in-tree string-parity gate for the mirrored bath UI strings | ui F2 · MINOR / regress#8 | **FOLDED** — shared `bathStringParity.json` manifest + `bathStringParity.test.ts` (web) + `cryostudio::bath_string_parity` (ctest); one-sided edits fail one side. |
| `isDefaultBathConfig` seal `=== null` / native inline literals | persist#2 · MINOR / regress#3 · MINOR | **FOLDED** — seal compares to the single-source default (`samePortRegion(seal, d.bathSeal)` web; default-constructed `PlateChannelsUI{}` + native `samePortRegion` native). |
| Geometry-panel field order (STL error above vs below preset combo) + error-clear mismatch | ui F3 · MINOR | **FOLDED** — native `geoError` renders AFTER the preset combo and no longer clears on preset-load, matching MeshPanel.tsx (web = source of truth). |
| Preset exterior-wetting guard loose (`<0.01`) / tautological `poolDuty≈30` | ui F4 · MINOR / regress#4 · MINOR | **FOLDED** — exact interior-face-count (864 dry-ice / 476 LN2 @ dx=2 mm) both engines; `poolDuty≈30` demoted to a labeled SMOKE (energy-closure) check. |
| `wettedSelectionValue` family→selection hardcoded binary (breaks on ε's 2nd fluid) | regress#5 · MINOR | **FOLDED** — extensible `BATH_SELECTIONS` registry (web) + `kBathSelections` twin (native); lookup keys on (family, fluid) so ε adds a row in one place per engine. |
| `bathPotSeal` magic z-constants tuned to the shipped pots / tested voxel sizes | regress#6 · NOTE / ui F6 · NOTE | **RECORDED + FOLDED** — z-offsets documented as empirically tuned (both engines). dx=3 mm is a genuine FP knife-edge: **VERIFIED** both pots fail the one-cavity invariant at dx ∈ {2.5, 2.9, 3.0} mm, so the case is NOT added; instead the **supported voxel range dx ≤ 2 mm** (loud `BATH_NO_INTERIOR_VOID` beyond) is documented on `bathPotSeal` + the invariant tests (ui F6 option b). |
| `fmtTimeToDry` JSDoc says "'∞'" but the code returns "'—'" | persist#3 · NOTE / regress#7 (unit smell) | **FOLDED** — JSDoc corrected to "'—'" (`src/ui/units.ts`). |
| web↔native design-file byte parity for bath number formatting is ungated | regress#7 · NOTE | **RECORDED (out of scope)** — functional round-trip holds on both engines; `validation/designs` (the only cross-checked design gate) carries no bath keys, and byte-exact number formatting across `JSON.stringify` vs nlohmann is explicitly OUT OF SCOPE for design files this slice (no cross-engine bath design fixture added). |
| emit-gate exact-default collision cannot drop runnable state | persist#4 · NOTE (VERIFIED CLEAR) | **RECORDED — no action.** Verified clear on both engines; the `isDefaultBathConfig` refactor above additionally removes the latent `=== null` trap the finding flagged. |
| web↔native byte-parity, pre-δ idempotency, units append-only, no bypass path | persist#5 · NOTE (VERIFIED CLEAR) | **RECORDED — no action.** Verified clear and unchanged by this remediation (the `units.ts` edit is a JSDoc-only correction; the CHF export is additive). |
| `fromGs`/`toGs` split + naming smell | regress#8 (unit smell) | **RECORDED** — mirrored faithfully (web `fromGs` in platePanelModel, `toGs` in units; native symmetric), parity holds; the split is left as-is (a broader units refactor is out of the slice's scope). |

### Integrator conflict surface (β/γ/ε merges)

Shared/mirrored files this δ-bath slice touches that later lanes will also edit — expect merge
conflicts here (regress#8; **`design_lower.cpp` and the new `bath_outputs.hpp` were NOT on any prior
list — added**):

- `src/store/plateInput.ts` + native `app_state.cpp` — `PlateChannelsUI` + effective* selectors.
- `src/store/designFile.ts` + native `design_file.cpp` — serialize/sanitize + reader (+ the new
  `samePortRegion` / `isDefaultBathConfig` single-sourcing both sides).
- `src/ui/platelab/platePanelModel.ts` + native `plate_panel_model.cpp` + `controls_panel.cpp` —
  the wetted selector; **now the `BATH_SELECTIONS` / `kBathSelections` registry is the ε seam** (add
  a fluid row in one place per engine).
- `src/ui/platelab/{ControlsPanel,ChannelsCard,ResultsPanel,MeshPanel}.tsx` + `resultsPanelModel.ts`
  + native `controls_panel.cpp`/`results_panel_model.cpp`/`geometry_panel.cpp` — readouts + controls.
- `src/ui/units.ts` (append-only) + native `units.cpp` — formatters.
- `src/engine/plate/sample.ts` + native `sample.cpp` — mesh generators (now mesh-pinned to the goldens).
- `src/domain/plate/designPresets.ts` + native `app_state.cpp` preset registry + `bathPotSeal`.
- `src/engine/plate/bath/outputs.ts` + native `cryo/plate/bath_outputs.hpp` (+ `bath.hpp` include) —
  the CHF tone constants (new shared surface).
- `src/ui/platelab/bathStringParity.json` — the mirrored-string manifest **ε extends when it adds
  bath strings** (both the manifest and the two source sides must move together).
- `native/libs/plate/src/design_lower.cpp` — the standalone lowering mirror of the store selectors
  (**the shared mirror the original executor did not flag**; β/γ/ε changes to `effective*Spec` must
  land their `design_lower` twin).
- `appStoreTypes.ts` (PlateSlice).

### Gate (both commits)

- Commit 1: web vitest 1259/1259, tsc `-b` clean, lint rc=0, goldens 18/18, module goldens 55/55;
  native ninja green, ctest `-E gpu` 135/135; `git diff 5ebd8e3 -- validation/` empty.
- Commit 2: web + native batteries green (see the commit's gate line); `validation/` + 18 goldens
  byte-untouched.

## Baseline (pre-α reference)

- Web (E7 kickoff @ `19a8abd`): vitest 1228 green; tsc clean; 18 goldens byte-match (15 pre-E7 + the
  3 bath cases landed across α.0-α.4).
- Native (`dev-w64devkit-full`, CoolProp ON): full ctest 132/132 green (`-E gpu`).
