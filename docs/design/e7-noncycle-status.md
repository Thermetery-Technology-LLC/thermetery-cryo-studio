# E7 — Non-cycle Plate Lab cooling modes: status

Records the state of E7 (α: bath family — LN2 pot + dry-ice bath; β: single-phase
waterblock; γ: TEC-composed stages; δ: store/UI/presets). Plan of record:
[PLAN-E7-kickoff.md](../PLAN-E7-kickoff.md), adopted 2026-07-15. Branch: `e7/beta`.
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
| γ — TEC stages | **DONE** | see [Status — γ](#status--γ-tec--peltier-stage) below |
| δ — store / UI / presets | **BATH SLICE DONE** | δ.0–δ.3 for the bath family — see the δ (bath slice) section below (placed after Integration β+γ, chronological). Single-phase UI / TEC panel / waterblock preset / demos (δ.4) wait on β/γ. |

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

## Status — β (single-phase waterblock)

Branch `e7/beta` off `e7/alpha` @ `67c82c7`. Single-phase is a discriminant on `ChannelFlowSpec`
(`phase: 'singlePhase'`), reusing the E1 hydraulics/geometry and NEVER calling the boiling closure
(D-E7-8). Absent `phase` ⇒ two-phase exactly (the three `plate-e1-*` goldens byte-frozen).

| Item | State | Evidence |
|---|---|---|
| β.0 [F] contracts (both sides) | **DONE** (`2d83c17`) | `ChannelFlowSpec.phase?`/`inletTemperature?` (inletEnthalpy STAYS required — review contracts#10); `ChannelResult.phase?`; `PlateChannelsResult.phase?`+`mixedExitTemperature?` (post-assigned); new `LiquidPropTable` (SatTable-shaped twin, keyed on T — D-E7-9); `E7_SP_ENGINE_VERSION='e7-sp-0.1.0'` into `result.provenance` only, wired into `currentProvenanceVersions` (goldens:gen provenance gate); codes `SP_PROPS_RANGE`/`SP_BOILING_ONSET`/`SP_HIGH_EXIT_DT` (web factories + native `warnings_registry.cpp`); native twins (`ChannelPhase` enum, struct fields, `json_adapters`). Absent ⇒ byte-identical. Gate: web 1234/1234 (1232 + 2 determinism-guard tests for new sp sources), 18/18 goldens byte-identical, native 133/133. |
| β.1 [F] engine (web) | **DONE** (`c3b7ac3`) | `channels/singlePhase/`: `liquidTable.ts` (`buildLiquidPropTable` + C¹ Fritsch–Carlson interp reused from `satTable.ts` — `atT`/`TfromH`/`atH`; SatTable liquid side REJECTED), `march.ts` (sensible: `h_out=h_in+Q/ṁ` the state, local `T=T(h)` off the inverted h column, `dT=q/(ṁ·cp)` a DIAGNOSTIC — review physics#8; no quality), `hField.ts` (`h=singlePhaseNu(Re,Pr)·k/Dh`, wall-independent), `couple.ts` (orchestrator reusing `splitFlow`+`geodesic`+`label`+the damped-Picard outer loop; boiling closure never reached; `SP_BOILING_ONSET` when peak `T_w>Tsat`; `SP_HIGH_EXIT_DT`; `LEDINEGG_RISK` NOT emitted — review physics#9). `flowSplit.ts` generalized type-only (byte-neutral, `MarchResult` default). Dispatch seam in `plate/index.ts` (phase branch). 33 web unit tests. Gate: web 1270/1270, 18/18 byte-identical. |
| β.2 [O] props prep (worker) | **DONE** (`567e1b9`) | `prepareSinglePhaseRun` (`channelsPrep.ts`): builds the LiquidPropTable over `[T_in, T_in+ΔT_max]` at operating P via CoolProp Water (ΔT_max = 1.5·Σpower/(ṁ·cp) floored at 10 K; `buildLiquidPropTable` clamps the top below `Tsat`), resolves `inletTemperature→inletEnthalpy` off the low knot (copy, never mutates), build failure ⇒ `SP_PROPS_RANGE` + uniform-h fallback (D-E7-9). Worker dispatch routes `phase==='singlePhase'` to the sp prep + `runPlateSim`'s liquidTable slot. 4 prep tests + 1 real-CoolProp e2e smoke (Water: mixedExitT 302.4K, Tmax 367.2K, Rjc 0.324, dP 29.1Pa, duty 200W — energy closes). Gate: web 1275/1275, 18/18. |
| β.3 [O] native port (1:1) | **DONE** (`8806bf8`) | `native/libs/plate/src/channels/singlePhase/*`: liquidTable (LiquidInterp reusing `fcTangents`/`hermite`), march, hField, flowSplit (specialized — deviation below), warnings (byte-pinned `toFixed(2)`), couple. `simulate.{hpp,cpp}` liquidTable param + phase dispatch. `plate::singlephase_unit` (interp round-trip, march enthalpy invariant + T-from-h + determinism, byte-pinned SP messages). Determinism guard (GLOB_RECURSE) covers the new sources. Gate: native ctest `-E gpu` **134/134** (133 + singlephase_unit), two-phase goldens byte-identical; web untouched. |
| β.4 [S] golden | **DONE** (`fcd9840`) | `plate-sp-waterblock` case (Water, `samplePlate`, fixed inlet T=300K + ṁ=0.02 kg/s, 200 W); `caseRunner` `liquidTableBuild` + `materializePlate` builds the LiquidPropTable + resolves inletEnthalpy; `goldens:gen` wrote **ONLY** `plate-sp-waterblock` (18 skipped); count guard 18→19; ownership entry (kind `plate-sp`, delegated `plate::singlephase_golden_test`) + `golden.cpp` gate lists (`kKnownNativeGates`+`kDelegatedGatesByKind`); native `singlephase_golden_test.cpp` (CoolProp Water build + result-check vs the web oracle). Gate: web 1277/1277, 19/19 (18 byte-untouched vs `67c82c7`); native **135/135** incl. `plate::singlephase_golden_test` parity + `cryoparity` ownership validation. |
| **Gate β (final)** | **PASSED** (Gate β commit) | web vitest **1278/1278** (+1 NTU check), tsc clean, lint 0-new, module goldens 55/55; 19/19 goldens (`git diff 67c82c7 -- validation/golden/expected` = only the new sp fixture). Native ninja green, ctest `-E gpu` **135/135**. Independent analytic ε-NTU check (below). |
| **β review — commit 1 (numeric fixes)** | **DONE** (commit 1, see `git log`) | One `E7_SP_ENGINE_VERSION` bump `e7-sp-0.1.0`→`0.2.0` (both engines: `version.ts`, `types.hpp`, `couple.hpp`). **physics#2**: `mixedExitTemperature = interp.TfromH(mixedExitEnthalpy)` — enthalpy-conserving stream mixing, not the flow-weighted exit-T mean; web `couple.ts` + native `couple.cpp`, identical shape, the `mt` accumulation dropped. **physics#1 + parity#4**: the sp orchestrator now reads `interp.clampedLow/High` and emits one `SP_PROPS_RANGE` (info, `spPropsRangeClamp`) when any march lookup clamps, mirroring the two-phase `PROPS_TABLE_CLAMP` line — web + native byte-pinned factory. **contracts#1**: the prep-failure double-emit deduped — `prepareSinglePhaseRun` no longer surfaces the terminal `SP_PROPS_RANGE`; the engine dispatch (`index.ts:668`) is the sole emitter (one code per cause). Fixture regenerated through the provenance gate (log line: `plate-sp-waterblock: wrote`; the 18 others `skipped`). `plate-sp-waterblock`: **mixedExitTemperature 302.39233680952776→302.3923367900877** (Δ≈1.9e-8 K, still 302.39 K — 5 identical channels ⇒ enthalpy mix ≡ flow-weighted T mean to ~ULP), `engineVersion e7-sp-0.1.0→0.2.0`; every other field byte-unchanged, `warnings:[]`. Gate: web vitest 1278/1278, tsc clean, lint 0-new, module goldens 55/55; `git diff d21d725 -- validation/golden/expected` = ONLY `plate-sp-waterblock.json`; native ninja green, ctest `-E gpu` **135/135**. |
| **β review — commit 2 (gate holes)** | **DONE** (commit 2, see `git log`) | No numeric change (goldens 19/19 byte-unchanged from commit 1). **contracts#2**: exhaustive phase dispatch at the three solve/prep sites — web `index.ts` + `engine.worker.ts` normalize `phase ?? 'twoPhase'` and route an unknown phase to `assertNever` (compile + runtime fail-closed); native `simulate.cpp` guards with a no-default `switch(phase)` (the `-Werror=switch` wettedMode precedent at `:247`). A future ζ `'supercritical'` fails closed instead of silently running two-phase. Full ζ.0 site list recorded below. **parity#1/#2 + contracts#1/#3 + parity#5 coverage** (native `singlephase_unit_test.cpp`, CoolProp-free via a synthetic fixture + `simulatePlate`): a HOT couple case firing `SP_BOILING_ONSET`+`SP_HIGH_EXIT_DT` (parity#1); a distinct-Tcoolant (280≠inlet 300) Rjc case pinning `TfluidRef=inletTemperature` (parity#2, mirrored web `couple.test.ts`); an executing `SP_PROPS_RANGE` emission test (null table ⇒ one critical + E0, contracts#3) + a clamp-form emission test (one info); a `LiquidInterp` clamp/sticky-flag micro-check + `spPropsRangeClamp` byte-pinned message (parity#5). Web `couple.test.ts`: distinct-Tcoolant Rjc, prep-failure e2e (exactly one `SP_PROPS_RANGE` + `ok:true` E0), clamp emission. **parity#3**: native golden `buildLiquidTable` lossy mirror pinned with a comment + a `runSpCase` guard (case band = worker RANGE policy `Tin+max(10,1.5·ΔT)`, full 64-point band, no clamp trim) — recorded why it cannot diverge on this fixture. **contracts#5**: status doc header `e7/alpha`→`e7/beta`, "two `plate-e1-*`"→"three". Review-disposition block appended (16/16 FOLDED or RECORDED). Gate: web vitest **1281/1281** (+3), tsc clean, lint 0-new, module goldens 55/55, goldens 19/19 byte-unchanged; native ninja green, ctest `-E gpu` **135/135** (`plate::singlephase_unit` now 12 checks incl. the couple predicates). |

### Waterblock golden headline (`plate-sp-waterblock`, wasm-cpu)

Inlet **300 K** / ṁ **0.02 kg/s** / 200 W over the 5-bore sample plate at 2 bar. **Mixed exit T
302.39 K** (= 300 + 200/(ṁ·cp), energy closes to `relErr 2.2e-8`), **ΔP 29.11 Pa**, **peak T_w
(Tmax) 367.20 K** (26 K below `Tsat(2 bar)≈393 K` — no boiling), per-channel **hMean ≈ 628.5
W/(m²·K)** (= the fully-developed laminar `Nu=4.36` — the recorded conservative fidelity limit),
duty 200 W, symmetric split (all ṁ=0.004, Σ exact), converged in 2 outer evals. **Warnings: none.**
`provenance.engineVersion=e7-sp-0.2.0` (bumped in the β numeric-review commit — enthalpy-conserving
mixed exit T + clamp/dedup honesty); the shared `engine` block stays frozen at `{cycle, e1}`.

### Independent analytic ε-NTU check (review F7)

`march.test.ts` drives the sensible march to a CONSTANT imposed wall-temperature fixed point with
per-bin duties from Newton's cooling law `Q_j = h·A_bin·(Tw − T_j)`, then checks the exit T against
the closed-form single-channel effectiveness `ε = 1 − exp(−NTU)`, `NTU = h·A_wet/(ṁ·cp)` computed
OUTSIDE the march — NOT the march's own `Σ Q_bin = ṁ·cp·ΔT` identity (which telescopes and catches
only a summation bug). At NTU=2.503 (ε=0.918): analytic exit 336.73 K vs march 336.78 K — margin
**0.051 K = 0.13% of the 40 K span** (the explicit-Euler discretization, N=200 bins; gate < 1%).

### Boiling-closure-never-reached coverage

`couple.test.ts` asserts NO two-phase code (`DRYOUT_RISK`/`LEDINEGG_RISK`/`CORRELATION_RANGE`/
`KANDLIKAR_FFL_FALLBACK`) ever appears on the single-phase path, on both the nominal and hot-block
cases; the single-phase orchestrator imports NONE of `gungorWinterton`/`kandlikar`/`cooperPoolH`/
`zuberCHF`/`wallFlux`. The hot-block case (low fixture `Tsat`) fires `SP_BOILING_ONSET` AND
`SP_HIGH_EXIT_DT` while `exitQuality` stays `null` and `phase='singlePhase'` — h reported honestly.

### Warning-code coverage (β — 3 codes, all EMITTED by a test)

| Code | Web test | Native test |
|---|---|---|
| `SP_PROPS_RANGE` | `singlePhasePrep.test.ts` (build fail / missing inlet-T) + `liquidTable.test.ts` | emission site `simulate.cpp` + `spPropsRange` factory (by-inspection) |
| `SP_BOILING_ONSET` | `couple.test.ts` (hot block) | `singlephase_unit_test.cpp` (byte-pinned message) |
| `SP_HIGH_EXIT_DT` | `couple.test.ts` (hot block) | `singlephase_unit_test.cpp` (byte-pinned message) |

## Recorded, accepted (deviations — β)

- **`LiquidPropTable` is a NEW SatTable-shaped twin, NOT a reuse of `ipaProps.ts`'s `BathLiquidProps`
  accessor.** D-E7-9 mandates a `SatTable`-shaped `Float64Array` twin keyed on TEMPERATURE, C¹
  Fritsch–Carlson interpolated (reusing `satTable.ts`). `ipaProps.ts` is a hardcoded static IPA table
  with a `.at(T)` accessor and LINEAR interpolation — a different shape. Following the spec, the
  single-phase table is the SatTable-shaped twin (`types.ts` `LiquidPropTable` + `makeLiquidInterp`),
  not a generalization of the ipaProps accessor. This is the spec's design (not a conflict); recorded
  per the α.0 STOP-condition on the ipaProps generalization.

- **`flowSplit` reuse differs by engine.** The web generalizes `splitFlow` type-only (`<M extends
  {dP}>`, `MarchResult` default — byte-neutral, two-phase callers untouched, goldens byte-identical).
  The native mirror uses a SPECIALIZED `splitFlowSinglePhase`/`SinglePhaseSplitResult` copy because
  C++ template deduction over the frozen lambda call site in the two-phase `couple.cpp` would force
  editing that byte-frozen file; the algorithm and arithmetic are byte-for-byte identical (same
  damping/FD/clamp/floor/cap/negative-slope surrogate), so the single-phase golden's native-vs-web
  parity holds. Byte-freeze safety over DRY.

- **Native single-phase `couple.cpp` re-expresses the geometry scaffolding** (classify/faces/label/
  ports/geoms) rather than sharing the two-phase `couple.cpp` — the two-phase file is byte-frozen
  (the three `plate-e1-*` goldens gate it). Byte-freeze safety over DRY (same stance as the web
  orchestrator's duplication).

- **Dedicated `singlephase_golden_test.cpp`** (the α `bath_golden_test` CoolProp-isolation precedent,
  α.4 deviation) rather than extending the CoolProp-free `system_test.cpp`: single-phase needs a
  CoolProp Water `LiquidPropTable`. The whole test is `CRYO_BUILD_COOLPROP`-gated (the simple case)
  but the ctest is registered UNCONDITIONALLY so the cryoparity delegated-owner→registered-ctest gate
  is satisfied; a CoolProp-off build skips the body.

- **`ChannelResult.x` (quality) is filled with zeros on the single-phase path.** Quality is
  meaningless without saturation props; `exitQuality=null` + `phase='singlePhase'` are the contract
  signals (D-E7-10). The `x` profile is a vestigial zero array (deterministic, byte-stable).

- **`SP_BOILING_ONSET` Tsat reference is the operating (build) pressure's `Tsat`,** not the local
  marched pressure's. The LiquidPropTable is built at one operating pressure (liquid props are
  ~P-independent; a waterblock ΔP is bar-scale-small vs the ~bar absolute), so `table.Tsat` is the
  fixed reference. Documented simplification; consistent with the fixed-P table (D-E7-9).

- **Entrance-region under-prediction** (`singlePhaseNu` returns the fully-developed laminar `Nu=4.36`)
  is the recorded, ACCEPTED single-phase fidelity limitation (D-E7-8, review physics#8) — a
  conservative (die-temp-over-predicting) but real limit; the user-frozen scope pins the closure to
  the shipped `singlePhaseNu` (no Hausen entrance-length Nu). Visible in the golden's `hMean≈628.5 =
  4.36·k/Dh` and the honestly-hot `Tmax=367.20 K`.

- **`SP_BOILING_ONSET` fixed-P `Tsat` is directionally NON-conservative, magnitude negligible
  (physics#4 — wording).** Onset fires when `peakWallT > table.Tsat` at the INLET pressure; the true
  local `Tsat` falls as P drops downstream, so real onset is slightly EARLIER than the fixed-P test
  flags it — the simplification under-warns, the opposite of "conservative." Magnitude ≈ 5 mK
  (`dTsat/dP ≈ 1.6e-4 K/Pa × 29 Pa ΔP`), negligible for liquid ΔP and offset by the ONB criterion
  carrying no nucleation-superheat allowance. Characterized here as "negligible," not "conservative."

- **`ChannelResult.Tf[last]` is the last-bin START temperature (~0.14 K below the true channel exit),
  so D-E7-10's "the exit T is `Tf[last]`" is imprecise (physics#5 — wording).** `Tf = m.T` is the
  bin-start profile; the true exit is `exit.T` and the reported `mixedExitTemperature` is built from
  it (now enthalpy-conserving, commit 1). Energy is conserved exactly (per-channel ΔH = 10000 J/kg,
  duty 199.99999 W); only the plan phrasing was loose. The authoritative single-phase exit reading is
  `mixedExitTemperature`; `Tf` is a bin-start profile. Mirrors the two-phase bin-start convention.

## Review disposition — β (16 findings, all MINOR/NOTE; no BLOCKER/MAJOR)

The pre-Gate-β adversarial review (parity/physics/contracts lenses) raised 16 findings. All are
FOLDED (fixed in the two review commits) or RECORDED (accepted, with reason). No blockers/majors.

| # | Finding | Disposition | Reason |
|---|---|---|---|
| physics#1 | SP orchestrator never reads the table clamp flags (silent out-of-band props) | **FOLDED** (c1) | Both engines now emit `SP_PROPS_RANGE` (info, `spPropsRangeClamp`) when `interp.clampedLow/High`; native+web tests. |
| physics#2 | `mixedExitTemperature` is a flow-weighted T mean, not enthalpy-consistent | **FOLDED** (c1) | `= interp.TfromH(mixedExitEnthalpy)` both engines; fixture regenerated (302.39233680952776→302.3923367900877). |
| physics#3 | The independent NTU/ε gate runs at constant cp | **RECORDED** | The ε-NTU check is genuinely independent of the telescoping identity; water cp varies <0.5% over the band; a cp(T)-curved reference check is deferred. |
| physics#4 | `SP_BOILING_ONSET` fixed-P `Tsat` is directionally non-conservative | **RECORDED** | ≈5 mK, negligible; re-worded "negligible" not "conservative" (deviations §). |
| physics#5 | `Tf[last]` is bin-start; D-E7-10 "exit T is `Tf[last]`" imprecise | **RECORDED** | Energy conserved; `mixedExitTemperature` is the exit reading; `Tf` a bin-start profile (deviations §). |
| parity#1 | Native SP honesty-warning predicates never exercised end-to-end | **FOLDED** (c2) | Native `testCoupleHotBlock` fires `SP_BOILING_ONSET`+`SP_HIGH_EXIT_DT` via `simulatePlate`. |
| parity#2 | Rjc `TfluidRef=inletTemperature` unexercised (golden coincides Tcoolant==Tin) | **FOLDED** (c2) | Distinct-Tcoolant (280≠300) Rjc test, web `couple.test.ts` + native `testRjcInletReference`. |
| parity#3 | Native golden `buildLiquidTable` is a lossy mirror of `buildLiquidPropTable` | **FOLDED** (c2) | Comment + `runSpCase` guard pin the case band = worker RANGE policy, full 64-point band, no clamp trim; recorded why it cannot diverge on this fixture. |
| parity#4 | Warning-multiset parity fragility (no tolerance band on props-derived predicates) | **RECORDED** | Matches the two-phase/bath dryout-onset precedent; the golden is far from both thresholds; forward-looking authoring guidance kept. The clamp flag (physics#1) emits identically on both engines. |
| parity#5 | Native unit coverage a strict subset of the web SP suites | **FOLDED** (c2, partial) | Added native `LiquidInterp` clamp/sticky-flag micro-check + the couple/Rjc/props-range tests; the remaining per-module micro-covers (hField memo, dTdiag, pressure-floor) stay covered by the system golden parity gate (delegated-owner pattern). |
| parity#6 | SP inherits the ISOLATED_SOLID / NO_CONVERGENCE message divergence | **RECORDED** | Codes gated, messages never; matches the E0/E1/bath native convention; pre-existing. |
| contracts#1 | SP build-failure double-emits `SP_PROPS_RANGE`; fallback untested | **FOLDED** (c1+c2) | Prep drops the terminal code, dispatch is sole emitter; web prep-failure e2e asserts exactly one + `ok:true` E0. |
| contracts#2 | Phase dispatch is defaulting-if/else, not exhaustive | **FOLDED** (c2) | Exhaustiveness guard at the 3 solve/prep sites (assertNever web, no-default switch native); ζ.0 site list below. |
| contracts#3 | Native `SP_PROPS_RANGE` has no executing test (by-inspection only) | **FOLDED** (c2) | Native `testSpPropsRangeEmission` drives `simulatePlate`+null table ⇒ one critical + E0. |
| contracts#4 | Full-plate exit-T only parity/telescoping-anchored (single-channel NTU only) | **RECORDED** | Gate β asks for a single-channel NTU result (met); the golden's duty closes to relErr 2.2e-8; a coarse independent full-plate energy cross-check deferred. |
| contracts#5 | Status doc header + E1-golden phrasing stale | **FOLDED** (c2) | Header `e7/alpha`→`e7/beta`; "two `plate-e1-*`"→"three". |

(c1 = β review commit 1 numeric fixes; c2 = β review commit 2 gate holes.)

## Phase-dispatch site list (for the γ/δ/ε/ζ integrator)

`ChannelPhase` is a two-value discriminant (`twoPhase`/`singlePhase`) today. When ζ adds
`'supercritical'`, EVERY site below must route it or fail closed. Commit 2 added an exhaustiveness
guard at the three **solve/prep dispatch** sites (marked ✅ — a missing case there is now a compile
error): a future value cannot silently run two-phase through them. The remaining sites are NOT yet
guarded and are the ζ.0 checklist:

- ✅ **web solve dispatch** — `src/engine/plate/index.ts` (`phase ?? 'twoPhase'` + `assertNever`).
- ✅ **native solve dispatch** — `native/libs/plate/src/simulate.cpp` (no-default `switch(phase)`).
- ✅ **web prep dispatch** — `src/engine/worker/engine.worker.ts` (`assertNever`).
- ☐ **web prep guard** — `src/engine/worker/channelsPrep.ts` (`phase !== 'singlePhase'` pass-through).
- ☐ **golden materialize** — `src/engine/validation/caseRunner.ts` (`phase === 'singlePhase'`).
- ☐ **discriminant** — `src/engine/types.ts` `ChannelPhase` + `native/.../types.hpp` `ChannelPhase`.
- ☐ **native json adapters** — `parseChannelPhase`/`toString` in `json_adapters.cpp`.
- ☐ **provenance versions** — `currentProvenanceVersions()` (`caseRunner.ts`) + a new
  `E7_*_ENGINE_VERSION`.
- ☐ **native gate lists** — `golden.cpp` `kKnownNativeGates`+`kDelegatedGatesByKind`,
  `native-ownership.json`, `warnings_registry.cpp`, `CMakeLists.txt` ctest.

## Status — γ (TEC / Peltier stage)

Branch `e7/gamma` off `67c82c7` (E7α-closed). TEC is a per-`HeatSourceRect` `tec?: TecStageSpec`
(persists by placement, D-E7-11); it CHANGES the solve — the rect applies `Qh` (die power +
electrical) instead of `power`, with the die junction at the cold-side `Tc` below the plate base.

| Item | State | Evidence |
|---|---|---|
| γ.0 [F] contracts (both sides) | **DONE** (`819077a`) | `HeatSourceRect.tec?: TecStageSpec` (after `contactResistance`); `PlateSimResult.tecStages?: TecStageResult[]` (present-IFF a TEC solve ran); `ResultProvenance.tecEngineVersion?` (D-E7-15/contracts#7); `E7_TEC_ENGINE_VERSION='e7-tec-0.1.0'` (web+native); the six warning codes (byte-pinned web factories + `warnings_registry.cpp`); native structs/adapters (`TecStageSpec` ADL adapter + `HeatSourceRect.tec` read/write; `tecStages` present-IFF in `plate_cli_json.cpp`); the goldens:gen provenance gate already keyed `tecEngineVersion` — extended `currentProvenanceVersions()`. Absent `tec` byte-identical. |
| γ.1 [F] engine | **DONE** (`8223046`) | `plate/tec/{model,couple,fold,warnings,version}.ts` — D-E7-12 datasheet to (alpha,R,K) + qMax cross-check; affine cold-side solve; the **DIRECT** affine base-temp solve `(I-A*diagC)*Th=A*d+b` (no-pivot Gaussian; a non-positive pivot IS the `1-A*C<=0` runaway signature, D-E7-20); E0 exact via `n_tec+1` linearized probe solves; the folded nonlinear seam (bath). TEC-aware `contactSources` anchor on `Tc` (D-E7-13/contracts#5). 13 web unit tests (derivation vs hand-computed, cold-side energy balance, runaway sign analysis, E0 self-consistency, current-sweep monotonicity, **folded bath converges deterministically**). |
| γ.2 [O] outputs + warnings + native port | **DONE** (`dc3af50`) | 1:1 `native/libs/plate/src/tec.{hpp,cpp}` (model + `runTecE0` + `TecFold` + byte-pinned warning factories, `toFixed` mirror); `simulate.cpp` seams (load-loop tecTracks + nonTecNeumann, E0 intercept, TEC-aware `finalizeResult`, bath fold, Qh-based applied power, `tecStages`/provenance post-assign); `bath.{cpp,hpp}` additive `TecFold*` seam; `plate::tec_unit` pins native-vs-web PARITY (1e-9). |
| γ.3 [S] goldens | **DONE** (`e47988d`) | three tec goldens (`plate-tec-e0` + contact, `plate-tec-flooded` folded bath, `plate-tec-runaway`); ownership delegated `plate::tec_golden_test`; `golden.cpp` gate lists extended; count guard 18 to **21**; `tec_golden_test.cpp` field-by-field parity + first-law hand-check + Tc-anchor + runaway assertion. |
| Gate γ | **PASSED** (`e47988d`) | web vitest 1259/1259, goldens 43/43 (21 cases; byte-freeze intact — `git diff 67c82c7 -- validation/golden/expected` shows only the 3 new fixtures), goldens:modules 55/55, tsc/lint clean; native ninja + ctest `-E gpu` **135/135**. |

### Derivation (γ fixture) — TEC1-12706 @ `thRef=300 K`

Datasheet maxima Qmax=57 W, dTmax=66 K, Imax=6.4 A, Vmax=14.4 V invert (D-E7-12) to
**alpha = 0.048 V/K, R = 1.755 Ohm, K = 0.5445818181818183 W/K** (hand-verified in `engine.test.ts` /
`tec_unit_test.cpp`). Datasheet cross-check: implied `qMax = alpha*Imax*Th - 0.5*Imax^2*R = 56.2176 W`
vs the datasheet 57 W (1.4% — within the 15% pin, no `TEC_DATASHEET_INCONSISTENT`).

### Golden headline numbers (command-verified)

- **`plate-tec-e0`** (E0 uniform-h, die 20 W @ 3 A, +`contactResistance` 15 K*mm2/W): I=3 A,
  **Tc=280.626 K, Th=303.602 K** (lift 22.98 K, cooling), Qc=20 W, Qh=39.104 W, P_elec=19.104 W,
  **COP=1.047**, no TEC warnings. Both-fields: `contactSources` **TbaseAvg=280.626 (=Tc)**,
  junctionTemp=281.376 — anchored off the COLD side, NOT the hot Th=303.602 (D-E7-13). Energy
  balance closes to 1.8e-8 (`Qin=Qout=39.104 W`).
- **`plate-tec-flooded`** (TEC folded into the dry-ice/IPA natural-convection bath, die 4 W @ 2 A):
  I=2 A, **Tc=216.358 K, Th=240.708 K** (lift 24.35 K, cooling), Qc=4 W, Qh=13.358 W, **COP=0.427**;
  provenance `engineVersion=e7-bath-0.2.0` + `tecEngineVersion=e7-tec-0.1.0`; warnings
  `[BATH_SLURRY_UNCERTAINTY]`.
- **`plate-tec-runaway`** (E0, h=30, TEC1-12706 x3 modules @ 6 A): **`TEC_THERMAL_RUNAWAY`** (critical,
  algebraic — a non-positive Gaussian pivot; NOT `TEC_NOT_CONVERGED`), **no `tecStages`** (no steady
  state), sane degraded field (die at raw Q_die, TbaseAvg=431.47 K).

### Folded-mode convergence (the plan's flagged residual risk, F9) — OBSERVED WELL-BEHAVED

The nonlinear composition (`makeTecFold` — a relaxed, omega=0.5, one-loop Qh lag folded into the
bath outer Picard, D-E7-13) **converged deterministically** on the dry-ice bath: the base dry-ice
outer-CHT loop runs 8 iterations without TEC; with the folded TEC load it settles in **11/12**
(converged, resid 0.0159 < tol), the die pumps its 4 W with Tc<Th, the energy balance closes to
8.7e-4 (< 1%, no `ENERGY_IMBALANCE`), and a double-solve is byte-identical (web `engine.test.ts` +
native `tec_unit_test.cpp` parity to 1e-9). **`plate-tec-flooded` was NOT descoped** — the stop-rule
descope path (ship E0 + runaway + both-fields only) was available but unneeded.

### Recorded, accepted (deviations)

- **TEC composition scoped to E0 (exact) + bath (folded); E1 channels and E4 flooded folding
  DEFERRED.** All four γ.3 deliverables (e0, folded-nonlinear, runaway, both-tec-and-contact) are
  satisfied by E0 + the dry-ice bath, and the required γ.1 unit test names the bath fixture. E4
  flooded immerses the whole plate in a pool, so a die + TEC on it would be SUBMERGED
  (geometrically degenerate) — bath is the sensible nonlinear sink (chose bath for
  `plate-tec-flooded`, recorded in the commit). E1 folding is a clean analog of the (generic)
  `TecFold` seam left to a follow-up. On E1/E4 a `tec` rect is applied as its plain die load and
  emits no `tecStages` (contract-consistent: present-IFF a TEC solve ran); documented at the
  `tecTracks` collection site in `index.ts` / `simulate.cpp`. **(rev. 2026-07-16 post-γ-review —
  BLOCKER 1):** the *deferral* stands, but the *silence* did not: E1/E4 + `tec` now emits a critical
  `TEC_UNSUPPORTED_MODE` naming the mode (the 7th D-E7-14 code) so the ignored cooler is signalled,
  and the E5 contactSources decoration for that rect stays plain-anchored. See the γ disposition below.

- **The Gate-γ energy-balance formula `Qh = Qc + I^2*R` (plan text) omits the Peltier work term.**
  The complete first law is `Qh = Qc + P_elec` with `P_elec = V*I = alpha*I*(Th-Tc) + I^2*R`; the
  plan's literal `Qc + I^2*R` drops the `alpha*I*(Th-Tc)` Seebeck/Peltier term and only holds at
  `Th = Tc`. The tests hand-check the RIGOROUS identity: `engine.test.ts` verifies `P_elec = V*I` and
  `Qh - Qc = P_elec`; `tec_golden_test.cpp` re-derives `Qh - Qc = P_elec`. On `plate-tec-e0`:
  `Qh-Qc = 19.104 W = P_elec`, of which `I^2*R = 15.795 W` (Joule) + `alpha*I*(Th-Tc) = 3.309 W`
  (Peltier work). The gate's intent (energy conservation, hand-computed, not read from an
  accumulator) is met.

- **`TEC_NO_COOLING` fires on the cooling-lift sign (`Th - Tc <= 0`), realizing D-E7-14's "Qc <= 0".**
  D-E7-13 FIXES `Qc = Q_die >= 0` and solves for `Tc`, so a literal `Qc <= 0` is unreachable. The
  physically-meaningful "the stage heats the die" state is `Tc >= Th` (die not below the plate),
  which captures BOTH the under-driven (I to 0 gives `Tc = Th + Q_die/K`) and over-driven
  (Joule-dominated) regimes. `TEC_DELTA_T_EXCEEDED` fires at >=0.9*dTmax (warn) / >=dTmax (crit,
  "meets or exceeds"). **(rev. 2026-07-16 post-γ-review — math F4):** the firing condition is
  unchanged, but the MESSAGE now reports the lift `Th - Tc` (≤ 0), not `Qc` — the earlier text
  interpolated `Qc = Q_die ≥ 0` yet claimed "≤ 0", a self-contradictory diagnostic.

- **The ideal single-stage model uses constant `(alpha,R,K)` derived at `thRef=300 K`, applied at the
  operating temperature (down to ~216 K in the dry-ice case).** A real TEC's Seebeck/resistance/
  conductance are temperature-dependent; composing a room-temperature-datasheet module with a cryo
  bath is an extrapolation. The goldens are a MODEL demonstration of the coupling, not a cryo-TEC
  accuracy claim; a temperature-dependent property model is out of scope (v1, single-stage only).

- **TEC provenance on an E0 base sets `backend` to `wasm-cpu` (web) / `Native` (native), not
  parity-gated.** Consistent with the alpha bath / E1 precedent: `tec_golden_test` gates physics
  readouts + warning codes; `canonicalPlateResultJson` does not serialize provenance. `engineVersion`
  names the algorithm (same string both engines); `backend` names the implementation.

### γ adversarial-review disposition (2026-07-16 — post-Gate-γ)

Three-lens review (TEC mathematics/physics · transliteration/determinism parity · contracts/spec).
All findings FOLDED (fixed) or RECORDED. Two commits off `ee1c28a`: **Commit 1** (`ce976a4`,
correctness) and **Commit 2** (gate/test hygiene, no numerics). Gate after both: web vitest
**1273→**+ (all green), goldens **21/21**, modules 55/55, tsc/lint clean; native ninja + ctest
`-E gpu` **135/135**.

| Finding (lens) | Severity | Disposition |
|---|---|---|
| math F1 — E0 A-extraction subtracts `Tcoolant`, not the zero-load field | MAJOR | **FIXED** (C1): A is now a difference of two solves (baseline vs baseline+probe), exact under any Robin set incl. ambient. Web+native; regression units (ambient self-consistency + plain-load superposition). |
| contracts BLOCKER 1 / math F3 / parity #3 — `tec` on E1/E4 silently applied as plain load | BLOCKER | **FIXED** (C1): new critical `TEC_UNSUPPORTED_MODE` (7th code, D-E7-14 rev.) naming the mode; no `tecStages`; contactSources plain-anchored. Registered web+native; emitting tests both engines. |
| math F2 / parity #1 / contracts #4 — n≥2 direct-solve path + M-matrix guard untested; runaway message misreports gain | MAJOR | **FIXED** (C1): 2-rect assembly hand-check + off-diagonal runaway on both engines; the n≥2 runaway message now reports the failing Gaussian pivot + rect index, not the max diagonal gain. |
| contracts MAJOR 2 vs math NOTE 5 — folded-bath exit soundness | MAJOR/NOTE | **RECONCILED → COVERAGE** (C1). See verdict below. Added a stiff LN2-Cooper+folded-TEC converging fixture + an explicit bounded-Qh-lag assertion at exit. |
| contracts MINOR 3 — `TEC_NOT_CONVERGED` registered but unemittable dead code | MINOR | **FIXED** (C1): `runBath` emits it (per folded rect) when the outer loop caps with a `tecFold` present, beside `BATH_OUTER_NOT_CONVERGED`. Emitting tests (small-ω fold caps deterministically) both engines. |
| math F4 — `TEC_NO_COOLING` message says "Qc … ≤ 0" but reports Qc = Q_die ≥ 0 | MINOR | **FIXED** (C1): message reports the cooling lift `Th − Tc ≤ 0`. Byte-pinned web+native. |
| parity #2 — `tec_unit` 1e-9 gate over-tight on solve-derived / transcendental values | MINOR | **FIXED** (C2): solve-derived E0 + folded-bath checks relaxed to the golden (NATIVE_GATES) tolerance (Tc/Th abs 1e-3, Qh/P_elec rel 5e-4/abs 1e-4); closed-form algebra stays byte-strict. |
| contracts NOTE 6 — `TEC_OVERCURRENT` / `TEC_DATASHEET_INCONSISTENT` never positively asserted | NOTE | **FIXED** (C2): emitting tests through `runPlateSim`/`simulatePlate` both engines; γ warning-code audit table added (below). |
| parity NOTE 7 / contracts NOTE 7 — runaway stamps provenance while `tecStages` absent | NOTE | **PINNED** (C2): `tec_golden_test` runaway branch now asserts provenance present (engineVersion=E7_TEC); web unit test pins the same divergence. |
| contracts MINOR 5 — `tecStages` "present IFF rect carries tec" comment inaccurate | MINOR | **FIXED** (C2): `types.ts` + native comment corrected to "present IFF a TEC solve produced valid stages" (absent on runaway / unusable datasheet / E1-E4). |
| parity #4 — `plate-tec-flooded` is a bath, not flooded (misleading name) | NOTE | **RECORDED**, not renamed: the case name predates γ and a rename is a validation-ledger churn deferred to δ; the case IS the folded **bath** sink (dry-ice/IPA naturalConvection) — documented here and in the golden headline above. |
| math F5 self-flag 1 (1 W probe f64-safe), plausibility checks | — | **VERIFIED clean** by the reviewer; no action. |
| contracts NOTE 7 — degraded runaway field looks like a valid steady state | NOTE | **RECORDED** (see degraded-field note below); δ UI to render it as "TEC removed — no steady state". |
| contracts NOTE 8 — TecFold seam edits the bath outer-loop closure (ε merge overlap) | NOTE | **RECORDED for the integrator** (see integrator note below). |

**Folded-exit reconciliation verdict — math's lens is right, the exit is SOUND (branch A = coverage).**
The contracts-lens claim ("the exit criterion is the wall `fNorm` only") is factually incomplete: the
`runBath` outer-loop exit gate is `ev.fNorm < W_TOL_K && ev.qRes < Q_TOL_REL` (`bath/couple.ts:470`,
`bath.cpp:687`) — BOTH conjuncts. The `qRes` conjunct is exactly the load-convergence guard math#F5
identifies: because the pot exterior is adiabatic, at field steady-state the pool duty
`Q = Σ h·A·(w−Tf)` equals the applied Neumann `nonTec + ΣQh` (energy conservation), so `qRes` bounds
the per-iterate Qh step — a converged exit therefore cannot be Qh-lagged beyond `≈ Q_TOL_REL` of the
duty. The observed reported-vs-applied Qh gap on the new LN2 fixture is **0.92 %** of duty (nonzero,
so contracts#2's "a lag exists" is honest, but bounded, so math#F5's "the exit is sound" is decisive);
it does not trip `ENERGY_IMBALANCE`. Fix taken = **coverage** (a stiff nucleatePool+folded-TEC
converging fixture with an explicit `|poolDuty − appliedPower|/appliedPower < Q_TOL_REL` assertion),
NOT a change to the exit criterion. `TEC_NOT_CONVERGED` (MINOR 3) fires only on the *capped* path,
which the `qRes` gate never admits as converged.

**Engine-version bump (Commit 1).** `E7_TEC_ENGINE_VERSION 0.1.0 → 0.2.0`: F1 changes
`plate-tec-e0` bytes (the now-honest subtraction of the baseline field `b[r]` vs the exact `Tcoolant`
constant — pure solver-residual, ~5.6e-15 on `Rjc`; `Tc/Th` shift ~1e-9 K). Regen headline (old→new):
`plate-tec-e0` `Tc 280.62579636619546→280.6257963660526`, `Th 303.6023524299063→303.6023524297257`,
`Rjc 0.09212329762904667→0.09212329762905223` (+ `engineVersion`). `plate-tec-flooded` and
`plate-tec-runaway`: **numerics byte-identical**, only the version key moved (`tecEngineVersion` /
`engineVersion` → 0.2.0). The provenance-gate regenerated ONLY these 3 tec fixtures and **refused all
18 pre-γ fixtures** (byte-freeze intact: `git diff ee1c28a -- validation/golden/expected` = 3 files).

**Degraded runaway-field representation (RECORDED, contracts NOTE 7 / self-flag #4).** On thermal
runaway `runTecE0` returns the plate solved at raw `Q_die` (TEC bypassed) with critical
`TEC_THERMAL_RUNAWAY` and no `tecStages`, but a finite field (e.g. `TbaseAvg=431.47 K` on
`plate-tec-runaway`). This is the honest "no steady state" fallback, discriminated by the critical
warning + the absent `tecStages` (now pinned by a gate assertion); a consumer that ignores warnings
reads a finite answer for a state that has none. Kept as-is; the δ UI must render the runaway field
explicitly as "TEC removed — no steady state", not as a normal operating point.

**Integrator note — ε (two-phase immersion) merge overlap (contracts NOTE 8).** The γ TecFold seam
edits `bath/couple.ts` at the outer-loop core: the `solve` closure's load is swapped
`neumann → tecNeumann` (`couple.ts:380`, `bath.cpp:578`) and `evalG` gained a fold-advance line
(`couple.ts:417`, `bath.cpp:620`); the cap now also emits `TEC_NOT_CONVERGED` (`couple.ts:487` /
`bath.cpp:706`). These are additive and byte-safe in isolation (absent `tecFold` ⇒ `tecNeumann ===
args.neumann`, bath goldens byte-frozen). **E7ε also edits `bath/couple.ts`; if it touches the same
outer Picard / `solve` closure it will conflict on exactly these lines** — the `tecNeumann` swap, the
`evalG` fold-advance, and the cap-emission block are the physical overlap points.

### γ warning-code coverage audit (mirrors the α table)

Every registered TEC code has ≥1 positively-asserting test on each engine (the α discipline the γ
status doc previously lacked — contracts #3/NOTE 6).

| Code | Web test | Native test |
|---|---|---|
| `TEC_OVERCURRENT` | `engine.test.ts` (I=8 > iMax) | `tec_unit_test.cpp` testWarningEmission |
| `TEC_DELTA_T_EXCEEDED` | `engine.test.ts` round-trip (warn@4A / crit@6A) | golden path + factory 1:1 (by-inspection) |
| `TEC_NO_COOLING` | `engine.test.ts` round-trip (I=0) | `tec_unit_test.cpp` testWarningFactories (F4 message byte-pin) |
| `TEC_THERMAL_RUNAWAY` | golden `plate-tec-runaway` + `engine.test.ts` runaway | golden `plate-tec-runaway` + `tec_unit_test.cpp` (scalar+matrix) |
| `TEC_DATASHEET_INCONSISTENT` | `engine.test.ts` (mistyped qMax) | `tec_unit_test.cpp` testWarningEmission |
| `TEC_NOT_CONVERGED` | `bath/engine.test.ts` (small-ω folded cap) | `tec_unit_test.cpp` testFoldedCapEmitsNotConverged + factory pin |
| `TEC_UNSUPPORTED_MODE` (new) | `engine.test.ts` (E1 + E4 + sp — β+γ integration) | `tec_unit_test.cpp` testUnsupportedModeE1E4 + testUnsupportedModeSinglePhase + factory pin |

## Status — Integration β+γ (`e7/integration`)

Branch `e7/integration` off `e7/beta` @ `ba71723`; merged `e7/gamma` @ `210452f` (both lanes closed
off `67c82c7`, E7α). UNION semantics everywhere — both features coexist; **no fixture regenerated,
no numerics touched** (goldens byte-frozen through the merge: `git diff e7/beta -- validation/golden/expected`
= only the 3 tec fixtures added; `git diff e7/gamma -- …` = only the 1 sp fixture added; all 18
pre-E7β/γ fixtures byte-identical to BOTH parents).

Seven conflicted seams, all resolved as unions: count guard 19/21→**22** (`goldens.test.ts`),
`currentProvenanceVersions` = {E1, E7_BATH, E7_SP, E7_TEC} (`caseRunner.ts`), `E7_SP_ENGINE_VERSION`
+ `E7_TEC_ENGINE_VERSION` (`types.hpp`), SP_*(3) + TEC_*(7) registry blocks (`warnings_registry.cpp`),
sp + tec gate lists (`golden.cpp` `kKnownNativeGates`/`kDelegatedGatesByKind`), sp + tec ownership
entries (`native-ownership.json`), both status sections chronological (this doc). Auto-merged seams
verified to carry both lanes: `plate/index.ts` + `simulate.cpp` (β phase dispatch + exhaustive-phase
guards AND γ tecTracks/E0 intercept/bath fold), `types.ts` + `json_adapters.{cpp,hpp}`,
`plate/CMakeLists.txt`, `plate_cli_json.cpp`, `PLAN-E7-kickoff.md` (γ's D-E7-14 rev preserved).

**Integration decision (D-E7-14 rev. scope extension): sp-mode plates treat `tec` like E1/E4.**
Cross-feature interaction check: a usable `tec` rect on a `phase:'singlePhase'` channel plate — a
combination NEITHER lane could exercise (β predates tec; γ predates sp) — was applied as its plain
die load **silently** on the sp-SUCCESS path (E1/E4 fire `TEC_UNSUPPORTED_MODE`; the sp branch,
born in β, had no such seam). Landed the MINIMAL consistent extension: the sp success branch emits
critical `TEC_UNSUPPORTED_MODE` per rect (mode string `single-phase channels (E7β)`), no
`tecStages`, plain-anchored `contactSources` — the third deferred composition beside E1/E4; the
fatal-sp fall-through to E0 still runs the full TEC solve. Web `index.ts` + native `simulate.cpp`
(same seam position as E1), tests both engines (`tec/engine.test.ts` sp case;
`tec_unit_test.cpp` `testUnsupportedModeSinglePhase`, CoolProp-free constant-cp LiquidPropTable).
No golden exercises sp+tec ⇒ all 22 fixtures byte-unchanged by the fix.

| Item | State | Evidence |
|---|---|---|
| Merge β+γ (union, no regeneration) | **DONE** (merge commit, 2 parents `ba71723`+`210452f`) | Byte-freeze verified vs BOTH parents (above). Gate (merged tree, pre-fix): web vitest **1325/1325**, tsc clean, lint 0 first-party, goldens **22/22**, modules 55/55; native ninja green, ctest `-E gpu` **137/137** (β's 135 + `plate::tec_unit` + `plate::tec_golden_test`). |
| sp+tec interaction fix | **DONE** (fix commit) | Gate (fixed tree): web vitest **1326/1326** (+1 sp+tec case), tsc clean, lint 0 first-party, goldens **22/22** byte-unchanged, modules 55/55; native ninja green, ctest `-E gpu` **137/137** (new check inside `plate::tec_unit`). |

**Integrator note — δ-bath / ε merges.** (1) The sp+tec seam added here sits in the sp-SUCCESS
branch of `index.ts`/`simulate.cpp` — ε's supercritical phase (ζ per plan) or any new channel mode
must decide its own tec composition explicitly (the exhaustive-phase guards force the decision at
compile time). (2) γ's contracts NOTE 8 (above) still stands for ε: the TecFold seam lines in
`bath/couple.ts:380,417,487` / `bath.cpp:578,620,706` are the physical overlap points. (3) The
warning-registry TEC block comment now reads "tec on E1/sp/E4"; keep it in sync if δ/ε change the
deferred set.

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
