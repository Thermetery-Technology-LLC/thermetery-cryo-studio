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
| δ — store / UI / presets | NOT STARTED | — |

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

## Baseline (pre-α reference)

- Web (E7 kickoff @ `19a8abd`): vitest 1228 green; tsc clean; 18 goldens byte-match (15 pre-E7 + the
  3 bath cases landed across α.0-α.4).
- Native (`dev-w64devkit-full`, CoolProp ON): full ctest 132/132 green (`-E gpu`).

## Status — ε (two-phase immersion baths: dielectrics + water, closed loop, sub-ambient P)

Branch `e7/epsilon`, from the α-closed base `5980d4a`. ε extends the α bath family with a loop
discriminant, per-fluid property sourcing, and the D-E7-24-rev pressure-semantics warning matrix.
The pool solve (fill → classify → Cooper Picard → Zuber CHF) is REUSED UNCHANGED. Engine portion
(ε.0-ε.3 + Gate ε); ε.4 (UI/persistence) is a separate lane (waits on δ-bath).

| Item | State | Evidence |
|---|---|---|
| ε.0 [F] scout + contracts | **DONE** (`0aabe33`) | Two-part CoolProp audit (below). `BathSpec.loop?: 'open'\|'closed'` (absent ⇒ open); native `BathLoop` enum + `std::optional<BathLoop>` (absent⇔nullopt); `plate_cli_json` echoes `loop` only when present. `bath/fluids.ts` registry (+ `bath_fluids` twin): per-fluid source + triple/band floor; `COOPER_PR_FLOOR=1e-3`, open-atm band [95,110] kPa, near-floor ratio 1.5; `bathPressureFloorVerdict`. `bath/bathSatTable.ts` (+ `bath_sat_table` twin): embedded Novec 649 SatTable (CoolProp 6.6.0 EOS, 101325 Pa an exact node). 7 ε codes + byte-pinned factories, registered in `warnings_registry.cpp`. NO `E7_BATH_ENGINE_VERSION` bump. Gate: web tsc clean, vitest 1240, lint 0 (src), goldens **18/18 byte-identical**; native ninja clean, ctest `-E gpu` **133/133**. |
| ε.1 [F] engine (ε.2 folded) | **DONE** (`8b3cd71`) | `outputs.ts`/`bath.cpp` `decorateBathResult`: the D-E7-24-rev matrix REPLACES the unconditional open-atmosphere emission (one caveat in the α slot; closed ⇒ `BATH_CONDENSER_ASSUMED` + timeToDry ABSENT + boil-off kept as vapor-gen; open+[95,110]kPa ⇒ `BATH_OPEN_ATMOSPHERE`; <95 ⇒ `BATH_SUBAMBIENT_PUMPED`; >110 ⇒ `BATH_PRESSURIZED`; pr<`COOPER_PR_FLOOR` ⇒ `BATH_LOWPR_COOPER`). `couple.ts`/`bath.cpp` `runBath`: refuse `BATH_LOOP_INVALID` (closed+naturalConvection), `BATH_BELOW_FLUID_FLOOR`, `BATH_NEAR_FLUID_FLOOR` caveat; the generic COOPER_RANGE low-pr branch moved to `BATH_LOWPR_COOPER` (high-pr + molar-mass branches stay — the latter is the Novec M≈316 caveat). Per-fluid plumbing (`prepareBathRun`/`caseRunner`/`index.ts` + `simulate.cpp` twin): table-source fluid ⇒ embedded BathSatTable (CoolProp-free, IPA precedent); CoolProp fluid ⇒ live SatTable. **Same-commit native twins for both mirrored files; ε.2 FOLDED** (twins cover the matrix, refusals, readouts, wiring, byte-pinned messages; determinism guard green — no chrono/rand in new sources). Unit tests: `matrix.test.ts` (full matrix, low-pr, closed-loop shape, 3 refusals, Novec vs 3M data, dielectric Cooper h vs published band, water Tsat vs steam table); native `bath_unit` (matrix + byte-pinned parameterized messages + Novec-embedded refusals/condenser). Gate: web vitest 1252, goldens **18/18 byte-identical**; native ctest `-E gpu` **133/133**. |
| ε.3 [S] goldens | **DONE** (`700f412`) | `plate-bath-water-vac` (Water, open @ 5 kPa) + `plate-bath-novec-closed` (Novec 649, closed @ 101325 Pa). `goldens:gen` wrote ONLY these two (log: `plate-bath-{novec-closed,water-vac}: wrote`; 18 others `skipped`, provenance gate refused overwrite, no `--force`). Count guard 18→**20**. Ownership: both → delegated `plate::bath_golden_test`. Native `bath_golden_test`: `buildBathSpec` parses `loop`; CoolProp-source (Water satTableBuild) vs embedded (Novec, no satTableBuild) split; present-IFF verifies the closed case's timeToDry absence; `checkNovecTableParity` pins the embedded arrays value-for-value. `plate-bath-fc72` DESCOPED. |
| Gate ε (engine-portion) | **PASSED** (`700f412`) | Web: tsc clean, vitest **1259/1259**, lint 0 (src), goldens **20/20** byte-match, module goldens **55/55**. Native: ninja clean, ctest `-E gpu` **133/133** (`bath_golden_test` now gates 5 bath cases; `bath_unit` covers the ε matrix/refusals; cryoparity owner gate green for the 2 new delegated cases). `git diff 5980d4a -- validation/golden/expected` shows ONLY the 2 new fixtures (pre-ε goldens byte-frozen). LN2 goldens' authored pressure ∈ [95,110] kPa asserted (`gate-eps.test.ts` — band-constant freeze-guard). Water Tsat(5 kPa)=306 K + hfg≈2423 kJ/kg vs published steam-table (independent). Determinism double-solve per case (existing goldens.test framework). |
| **ε review — commit 1 (MAJOR cluster: message correctness + film-boiling threshold)** | **DONE** (this commit) | One `E7_BATH_ENGINE_VERSION` bump `e7-bath-0.2.0`→`0.3.0` (both engines) — the D-E7-24-rev sanctioned path (physics F2 changes warning EMISSION on the two ε goldens). **physics#1 / parity#1 / contracts#1** (fluid-aware messages): the α factories `bathOpenAtmosphere` / `bathChfMargin` / `bathFilmBoilingRisk` + `bathTableMissing` no longer hardcode "LN2 pot"/"Nitrogen" — they take a per-fluid **vessel label** from `BATH_FLUIDS[fluid].label` (`Nitrogen`→"LN2 pot", `Water`→"water bath", `Novec649`→"Novec 649 bath"; unregistered→"nucleate pool"). Nitrogen's label is "LN2 pot" **by design** so the three α goldens' warning text stays byte-identical (only `provenance.engineVersion` differs). **physics F2** (film-boiling threshold): the LN2-calibrated 10 K constant is now a per-fluid `BATH_FLUIDS[fluid].filmBoilingSuperheatK` (N2 10, Water 30, Novec 25 — literature ceilings, see the deviation below), so `BATH_FILM_BOILING_RISK` no longer false-fires on water@5 kPa (14.0 K < 30) or Novec@1 atm (12.26 K < 25). ln2-overdriven STILL fires it (22.5 K > 10). **physics F3 / parity#3/#4**: `BATH_NEAR_FLUID_FLOOR` branches the "freezing" clause on `usesTable` (table fluids ⇒ "low end of the tabulated band", not "freezing"); the **bath** `COOPER_RANGE` message drops the removed "pr 0.001-" low bound (→ "pr up to 0.9…"); Water floor 611→**611.657 Pa** (triple-point pressure, no sub-triple sliver). Same-commit native twins for every message + the registry. **Regen log** (`npm run goldens:gen`): `plate-bath-{dryice,ln2-overdriven,ln2-pot,novec-closed,water-vac}: wrote`; the 15 non-bath `skipped` (provenance gate refused, no `--force`). **Per-fixture golden deltas** (`git diff f095d29 -- validation/golden/expected` = exactly the 5 bath fixtures, nothing else): ln2-pot / ln2-overdriven / dryice differ **ONLY** in `provenance.engineVersion` (warnings byte-identical, zero numeric drift — verified); water-vac warnings `[SUBAMBIENT_PUMPED, LOWPR_COOPER, FILM_BOILING_RISK]`→`[LOWPR_COOPER, SUBAMBIENT_PUMPED]`; novec-closed `[CONDENSER_ASSUMED, FILM_BOILING_RISK, COOPER_RANGE]`→`[CONDENSER_ASSUMED, COOPER_RANGE]` (+ reworded COOPER_RANGE text). No numeric field changed on any fixture. Gate: web tsc clean, vitest **1263/1263**, lint 0 (src), goldens **20/20**, module goldens **55/55**; native ninja clean, ctest `-E gpu` **133/133**. **Note (correction to a review premise):** the WEB golden byte-surface DOES serialize warning MESSAGES (`result.warnings[].message`, via `buildExpected`→`canonicalize(result)`) — the reviews' "messages not gated / codes-only" holds only for the NATIVE parity gate (`bath_golden_test` compares codes). The per-fluid-label design (Nitrogen="LN2 pot") is what keeps the 3 α fixtures byte-frozen mod `engineVersion` despite the message rewording. |
| **ε review — commit 2 (parity/coverage/reproducibility sweep)** | **DONE** (this commit) | No numeric change (goldens 20/20 byte-unchanged from commit 1). **parity#2**: native `bathSatTableFor` regains the web's `bathFluidUsesTable` registry gate (identical branch structure — the latent one-sided-registry-flip divergence closed). **contracts#2**: native `BATH_NEAR_FLUID_FLOOR` coverage (`bath_unit`: Novec @ 50 kPa ⇒ caveat + solves + byte-pinned table-fluid wording). **contracts#3**: dielectric Cooper-h band anchored to a SPECIFIC cited datapoint (Forrest/Hu/Buongiorno/McKrell 2009 — see the disposition table) — ceiling tightened 8000→6000 W/m²K @ 100 kW/m² + a new assertion at the cited 200 kW/m² CHF flux. **contracts#4**: `coolprop-wasm` pinned EXACTLY (`6.6.0`, caret dropped; lockfile already resolved 6.6.0 — no `npm install` run) + the committed ε.0 audit probe `scripts/audit-bath-fluids.mjs` (verified: AUDIT REPRODUCED). **contracts#5**: `scripts/capture-novec-sat-table.mjs` re-derives the embedded table from the repo's CoolProp WASM, exact-double comparison (verified: PROVENANCE REPRODUCED). **contracts#8**: first-class per-golden warning-code assertions (`gate-eps.test.ts`). **physics F4**: chfRatio-absent-for-Novec explanation (status doc + guard-site comments, both engines). Disposition block added — every ε finding FOLDED/RECORDED incl. physics F6 (the band-constants [F]-review, PASSED — the completed [F] item), physics F5 (saturated-ρ idealization), contracts#7 (ε∩γ integrator seams). Gate: web tsc clean, vitest full battery green, goldens 20/20, module goldens 55/55; native ninja clean, ctest `-E gpu` 133/133. |

### ε.0 two-part CoolProp audit (D-E7-23 rev — the descope pivot)

BOTH engines pinned at **CoolProp 6.6.0** (`coolprop-wasm@6.6.0` WASM / native submodule tag
`v6.6.0`, commit `ba21c74`) ⇒ cross-engine value agreement is STRUCTURAL (same HEOS, same code).
Sampled Tsat/ρf/ρg/hfg/σ at ≥3 band pressures per fluid via a WASM probe; column availability
scanned across the operating band.

| Fluid | Availability (both builds) | Value agreement | Verdict |
|---|---|---|---|
| Nitrogen | full (EOS + transport + σ), all cols 8/8 | same 6.6.0 | **CoolProp-full** (sanity ✓, unchanged α). Floor = triple point 12.52 kPa (ptriple 12519.8 Pa). Tsat(101325)=77.355 K. |
| Water | full, all cols 8/8 over [2,8] kPa incl. σ ⇒ Zuber CHF available | same 6.6.0 | **CoolProp-full**. Floor = triple point 0.611 kPa (ptriple 611.65 Pa). Tsat(5 kPa)=**306.02 K** (published ~306.0), hfg(5 kPa)=**2422.98 kJ/kg** (published ~2423). |
| Novec649 | HEOS EOS present (Tsat/ρf/ρg/hfg/cp/Pcrit 1.869 MPa/M 316 g/mol); `V` (μ), `L` (k), `surface_tension` ALL non-finite ⇒ `buildSatTable` drops every row (0/8) | EOS same 6.6.0 | **Embedded BathSatTable** lifted from CoolProp 6.6.0 EOS (byte-identical, the ipaProps precedent). Cooper needs only pr+M (present) ⇒ boiling physics intact; σ absent ⇒ Zuber CHF omitted (chfRatio absent, D-E7-21). Floor = embedded band low 40.53 kPa. |
| FC72 | ABSENT from CoolProp (perfluorohexane isomer MIXTURE, 3M Fluorinert) | n/a | **DESCOPED** (D-E7-23 rev): no CoolProp EOS; full 3M-cited saturation-band sourcing disproportionate. ε ships {Nitrogen, Water, Novec649} — minimum ship {Novec 649 or Water} met. |

### ε golden headline numbers

| Golden | Tsat/pool | poolDuty | boil-off (vapor-gen) | timeToDry | chfRatio | superheat | warnings |
|---|---|---|---|---|---|---|---|
| `plate-bath-water-vac` | Water, 5 kPa (Tsat≈306 K) | 40.00 W | 1.651e-5 kg/s (0.0597 L/h) | 424.0 s | 0.1254 | 14.00 K | SUBAMBIENT_PUMPED, LOWPR_COOPER (FILM_BOILING_RISK dropped at ε-review — 14.0 K < Water 30 K) |
| `plate-bath-novec-closed` | Novec 649, 101325 Pa, closed | 20.00 W | 2.274e-4 kg/s (0.536 L/h) | ABSENT (closed) | ABSENT (no σ) | 12.26 K | CONDENSER_ASSUMED, COOPER_RANGE (FILM_BOILING_RISK dropped at ε-review — 12.26 K < Novec 25 K) |

### E7ε warning-code coverage (7 new codes, all emitted by a test)

| Code | Web test | Native test |
|---|---|---|
| `BATH_CONDENSER_ASSUMED` | `matrix.test.ts` (closed) | `bath_unit` testMatrixDecoration + golden `plate-bath-novec-closed` |
| `BATH_SUBAMBIENT_PUMPED` | `matrix.test.ts` (P<95 kPa) | `bath_unit` (byte-pinned msg) + golden `plate-bath-water-vac` |
| `BATH_PRESSURIZED` | `matrix.test.ts` (P>110 kPa) | `bath_unit` testMatrixDecoration (byte-pinned msg) |
| `BATH_LOOP_INVALID` | `matrix.test.ts` (closed+naturalConv refuse) | `bath_unit` testEpsilonRefusalsAndCondenser |
| `BATH_LOWPR_COOPER` | `matrix.test.ts` (pr<floor) + golden `water-vac` | `bath_unit` (byte-pinned msg) + golden `water-vac` |
| `BATH_BELOW_FLUID_FLOOR` | `matrix.test.ts` (Nitrogen<12.52 kPa) | `bath_unit` (Novec<40.53 kPa, byte-pinned msg) |
| `BATH_NEAR_FLUID_FLOOR` | `matrix.test.ts` (Nitrogen 15 kPa) | `bath_unit` testEpsilonRefusalsAndCondenser (Novec @ 50 kPa: caveat + solves + byte-pinned table-fluid wording — ε-review contracts#2) |

### ε adversarial-review disposition (Gate ε close-out — all findings FOLDED or RECORDED)

Three review lenses (physics/property-sourcing, transliteration/parity, contracts/coverage), all
verdicts "no BLOCKER". Every finding is either FOLDED into review commits 1–2 or RECORDED here.

| Lens / finding | Severity | Disposition |
|---|---|---|
| physics#1 / parity#1 / contracts#1 — "LN2 pot"/"Nitrogen" hardcoded in the α caveat factories | MAJOR | **FOLDED (commit 1)** — per-fluid `label` in `BATH_FLUIDS`, threaded through `bathOpenAtmosphere`/`bathChfMargin`/`bathFilmBoilingRisk`/`bathTableMissing`; α golden text byte-preserved via Nitrogen="LN2 pot". |
| physics F2 — LN2-calibrated 10 K film-boiling threshold false-fires on Water/Novec | MAJOR | **FOLDED (commit 1)** — per-fluid `filmBoilingSuperheatK` (N2 10 / Water 30 / Novec 25); `E7_BATH_ENGINE_VERSION` 0.2.0→0.3.0 + sanctioned 5-fixture regen. This discharges the D-E7-7 "[F]-reviewable against literature" deferral for the widened fluid set. |
| physics F3 / parity#3 / parity#4 — near-floor "freezing" clause on table fluids; stale COOPER_RANGE "0.001-" bound; water floor rounds into the frozen region | MINOR/NOTE | **FOLDED (commit 1)** — `bathNearFluidFloor(usesTable)` branch; bath COOPER_RANGE reworded; Water floor 611.657 Pa. |
| physics F4 — chfRatio silently absent for Novec (σ unavailable) with no explaining signal | NOTE | **FOLDED (commit 2, comment + doc)** — one-line comments at both engines' chfRatio guards + the explanation below. NO new info code: the bath code set is frozen at α.0 (D-E7-7) and a code-set change is out of ε-review remit — the asymmetry is documented instead. |
| physics F5 — poured→volume and boil-off L/h use saturated-liquid density at pool Tsat | NOTE | **RECORDED** — the boil-off L/h density basis is exactly right (liquid consumed at the saturated pool state); reusing it for the poured-mass→volume conversion understates a room-temperature pour's volume slightly (water ~0.3%, Novec ~4.5% vs ρ at 25 °C). Consistent saturated-pool idealization, `correlation30`-class; on record, not changed. |
| physics F6 — [F]-review of `BATH_NEAR_FLOOR_RATIO = 1.5` and `BATH_OPEN_ATM_P_LO/HI = [95, 110] kPa` | NOTE | **RECORDED — the completed [F] item.** D-E7-24 rev deferred "exact values [F]-reviewed at Gate ε"; the ε physics review performed that review and PASSED both: the 1.5 near-floor ratio is a soft info band needing no physical derivation; [95, 110] kPa is a realistic vented-pot band around 101.325 kPa (110 slightly generous but reasonable). `gate-eps.test.ts` freezes the LN2 goldens inside the band. No change. |
| parity#2 — native `bathSatTableFor` dropped the web's `bathFluidUsesTable` gate (twin not 1:1) | MINOR | **FOLDED (commit 2)** — native gates on `bathFluidUsesTable(fluid)` first, identical branch structure; the latent registry-flip divergence is closed. |
| parity#5 — independent freeze + self-flag verification | NOTE | **RECORDED** — the lens independently verified the 18 pre-ε fixtures byte-frozen at ε.3, the count guard, ownership additivity, and the COOPER_RANGE→LOWPR_COOPER swap inertness. (Superseded arithmetic: commit 1's sanctioned bump re-froze the set at 20 with the 3 α bath fixtures differing only in `provenance.engineVersion`.) |
| contracts#2 — `BATH_NEAR_FLUID_FLOOR` the one matrix row untested natively | MINOR | **FOLDED (commit 2)** — `bath_unit` drives Novec @ 50 kPa end-to-end (caveat emitted, still solves, byte-pinned wording). |
| contracts#3 — dielectric Cooper-h band: generic citation, loose ceiling | MINOR | **FOLDED (commit 2)** — SPECIFIC citation: Forrest E., Hu L.-W., Buongiorno J., McKrell T., "Pool Boiling Performance of Novec 649 Engineered Fluid", ECI Int. Conf. Boiling Heat Transfer, Florianópolis, May 2009 (journal: Heat Transfer Engineering 34(15):1262-1277, 2013) — saturated Novec 649 @ 1 atm, 0.01-in Ni wire: measured CHF 200 kW/m² (σ 0.52%; Zuber ~208), h_eff ≈ 12 kW/m²K @ 100 kW/m², ≈ 15-17 kW/m²K near CHF (Fig. 7). Band tightened 8000→6000 W/m²K at 100 kW/m² (= half the wire h_eff; wire reads high vs the plain faces the engine models) + a NEW datapoint assertion at the cited CHF flux (Cooper h(200 kW/m²) ∈ (3, 15) kW/m²K, below the measured wire value). Their Table 1 independently corroborates the 3M datasheet anchors (bp 49 °C / hfg 88 kJ/kg / ρ 1610). |
| contracts#4 — ε.0 probe not committed; `^6.6.0` caret overstates the pin | NOTE | **FOLDED (commit 2)** — `scripts/audit-bath-fluids.mjs` (below) + `coolprop-wasm` pinned EXACTLY `6.6.0` in package.json (the lockfile already resolved 6.6.0 — verified `packages["node_modules/coolprop-wasm"].version === "6.6.0"`, resolved tarball 6.6.0; no `npm install` run, per the repo rule). |
| contracts#5 — Novec embedded-table provenance cited but not reproducibly evidenced | NOTE | **FOLDED (commit 2)** — `scripts/capture-novec-sat-table.mjs` (below). |
| contracts#6 — film-boiling message asserts a regime its own chfRatio contradicts | NOTE | **FOLDED (commit 1)** — the per-fluid threshold removes the false firing entirely on water-vac/novec (no more 14 K > 10 K contradiction at chfRatio 0.125); when the warning DOES fire it now quotes the fluid's own literature ceiling. |
| contracts#7 — ε ∩ γ integration seams | NOTE | **RECORDED for the integrator** — ε-side regions the γ (TEC) lane also touches, so the merge reconciles rather than clobbers: `src/engine/plate/bath/couple.ts` (ε: loop-invalid refuse ~:226-240; per-fluid floor refuse + near caveat ~:288-305; low-pr COOPER_RANGE narrowing + reworded message ~:352-370; readouts `pressurePa`/`pr`/`loopClosed`/`fluid` ~:560-575; imports ~:45-56 — γ's TecFold edits the same pool-state block + readouts struct); `native/libs/plate/src/simulate.cpp` (ε: embedded-table override dispatch ~:363-371 — γ adds TEC dispatch in the same hunk); `src/engine/plate/bath/outputs.ts` ~:74-100 (ε: the matrix replaced the α unconditional open-atmosphere push; now also the per-fluid label/threshold — flag if γ decorates bath). Single-line seams: count guard `goldens.test.ts:73` = 20; `currentProvenanceVersions()` (caseRunner.ts) now carries `e7-bath-0.3.0` — β/γ/ζ each bump these two, three-way reconcile expected. |
| contracts#8 — per-golden warning assertion only indirect | NOTE | **FOLDED (commit 2)** — `gate-eps.test.ts` asserts the intent-defining codes per ε golden first-class (water-vac: LOWPR_COOPER + SUBAMBIENT_PUMPED, no FILM_BOILING_RISK; novec-closed: CONDENSER_ASSUMED + COOPER_RANGE, no FILM_BOILING_RISK). |

**chfRatio present-vs-absent asymmetry (physics F4, the record).** `chfRatio` appears on the
water-vac golden (0.1254) but not on novec-closed: CoolProp 6.6.0 carries no surface tension for
Novec 649 (σ column unavailable ⇒ embedded table stores σ = 0 ⇒ `zuberCHF` = 0 ⇒ the D-E7-21
guard omits the field — absent, never a 0 sentinel). Water has σ (0.0708 N/m at 5 kPa) so its
Zuber CHF and ratio are real. The asymmetry is the honest representation of the property source,
commented at both engines' guard sites (`outputs.ts` / `bath.cpp`).

**Reproducible provenance scripts (contracts NOTEs #4/#5, committed under `scripts/`).**
- `node scripts/audit-bath-fluids.mjs` — re-runs the ε.0 two-part audit: prints both CoolProp
  pins (WASM `coolprop-wasm@6.6.0` exact + native submodule gitlink `ba21c74…` = tag v6.6.0),
  samples all 9 saturation columns at ≥3 band pressures per fluid, and FAILS unless the recorded
  verdicts reproduce (Nitrogen/Water 9/9; Novec649 6/9 EOS-only with μ/k/σ unavailable; FC72
  absent; Water Tsat(5 kPa) in the published band). Verified: exit 0, "AUDIT REPRODUCED".
- `node scripts/capture-novec-sat-table.mjs` — re-derives every committed Novec 649 node value
  (7 pressures × Tsat/ρf/ρg/hf/hg/cpF + Pcrit/Tcrit/M) from the repo's own CoolProp WASM and
  compares EXACTLY (`===`, identical doubles); also re-verifies μ/k/σ unavailable at every node
  (the zeroed columns are honest). Verified: exit 0, "PROVENANCE REPRODUCED".

### Recorded, accepted (ε deviations)

- **Novec 649 ships as an embedded BathSatTable sourced from CoolProp 6.6.0 EOS (not live CoolProp).**
  The two-part audit found Novec's EOS present but its transport (k, μ) and surface tension absent in
  this build, so `buildSatTable` drops every row. Rather than re-tabulating what CoolProp knows (worse)
  or descoping the required closed-loop dielectric golden, the embedded table captures the CoolProp
  6.6.0 EOS outputs (provenance-cited), byte-identical across engines (the ipaProps precedent) — no
  runtime CoolProp for Novec, no cross-engine tolerance risk. σ absent ⇒ Zuber CHF omitted (honest;
  chfRatio absent on the Novec golden). This is a cited source, NOT invented values; the D-E7-23-rev
  descope rule is not triggered.

- **Film-boiling threshold made per-fluid (ε review — physics F2, SUPERSEDES the α "kept 10 K" record).**
  The ε adversarial physics review [F]-reviewed the LN2-calibrated 10 K constant against literature and
  found it a cross-fluid FALSE POSITIVE: sub-atmospheric water and highly-wetting dielectrics stay in
  valid nucleate boiling far past 10 K. `BATH_FILM_BOILING_SUPERHEAT_K` is now a DEFAULT for
  unregistered fluids; each registered fluid carries its own `filmBoilingSuperheatK` in `BATH_FLUIDS`:
  **Nitrogen 10** (α-[F]-reviewed, ≈ ΔT_CHF on the LN2 boiling curve), **Water 30** (saturated pool
  boiling at 1 atm reaches CHF near ΔT_e ≈ 30 K — the Nukiyama curve, Incropera *Fundamentals of Heat
  and Mass Transfer* §10.3; sub-atmospheric nucleation needs even more superheat, so 30 K is
  conservative for the 5 kPa water bath), **Novec 649 25** (highly-wetting dielectric; nucleate boiling
  / CHF at ΔT ≈ 20–30 K on plain surfaces — the review recommended 20–25). `correlation30`-class: a
  screen, not a solver cutoff. Result: `BATH_FILM_BOILING_RISK` drops off both ε goldens (14.0 K < 30,
  12.26 K < 25) and STILL fires on ln2-overdriven (22.5 K > 10). The α-review note above ("10 K kept")
  is retired by this fix.

- **Molar-mass extrapolation (review physics#4) rides the existing `COOPER_RANGE` info.** Novec 649
  (M≈316 g/mol) exceeds Cooper's ~200 g/mol fit ceiling ~1.6×; the generic COOPER_RANGE advisory fires
  (M-branch retained in `runBath`). At the ε review its message was reworded to drop the removed
  "pr 0.001-" low bound (parity#3 — the low-pr floor is now the separate `BATH_LOWPR_COOPER`). The
  dielectric Cooper h is additionally sanity-banded against a published Novec-649 pool-boiling
  datapoint (`matrix.test.ts` — tightened at ε-review commit 2, contracts#3).

- **Offline toolchain note (not a code change).** This worktree's CoolProp nested submodules
  (`externals/{Eigen,fmtlib,msgpack-c,rapidjson,IF97,REFPROP-headers}`) were copied read-only from the
  main checkout because `git submodule update --init --recursive` timed out (flaky network). oxlint then
  scans the copied Eigen doc `*.js` (they lack the nested-submodule `.git` boundary the reference env
  has) — vendored warnings, exit 0, ZERO findings from `src/`; these files are inside the CoolProp
  submodule boundary and are NOT part of any ε commit.
