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
| α.1 [F] engine | **DONE** (`fc6011f`) | `bath/{fill,closures,couple}.ts` — cavity-restricted fill (`VOID_INTERNAL` only), closure-pluggable damped-Picard outer loop (`\omega=0.4` nucleate / 1.0 natural, SAFEGUARD 0.25), Cooper + Churchill-Chu/McAdams closures, `BATH_NO_INTERIOR_VOID` refuse. |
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
| β.2 [O] props prep (worker) | **DONE** (`567e1b9`) | `prepareSinglePhaseRun` (`channelsPrep.ts`): builds the LiquidPropTable over `[T_in, T_in+ΔT_max]` at operating P via CoolProp Water (`\Delta T_{max} = 1.5 \cdot \Sigma power/(\dot{m} \cdot cp)` floored at 10 K; `buildLiquidPropTable` clamps the top below `Tsat`), resolves `inletTemperature→inletEnthalpy` off the low knot (copy, never mutates), build failure ⇒ `SP_PROPS_RANGE` + uniform-h fallback (D-E7-9). Worker dispatch routes `phase==='singlePhase'` to the sp prep + `runPlateSim`'s liquidTable slot. 4 prep tests + 1 real-CoolProp e2e smoke (Water: mixedExitT 302.4K, Tmax 367.2K, Rjc 0.324, dP 29.1Pa, duty 200W — energy closes). Gate: web 1275/1275, 18/18. |
| β.3 [O] native port (1:1) | **DONE** (`8806bf8`) | `native/libs/plate/src/channels/singlePhase/*`: liquidTable (LiquidInterp reusing `fcTangents`/`hermite`), march, hField, flowSplit (specialized — deviation below), warnings (byte-pinned `toFixed(2)`), couple. `simulate.{hpp,cpp}` liquidTable param + phase dispatch. `plate::singlephase_unit` (interp round-trip, march enthalpy invariant + T-from-h + determinism, byte-pinned SP messages). Determinism guard (GLOB_RECURSE) covers the new sources. Gate: native ctest `-E gpu` **134/134** (133 + singlephase_unit), two-phase goldens byte-identical; web untouched. |
| β.4 [S] golden | **DONE** (`fcd9840`) | `plate-sp-waterblock` case (Water, `samplePlate`, fixed inlet T=300K + ṁ=0.02 kg/s, 200 W); `caseRunner` `liquidTableBuild` + `materializePlate` builds the LiquidPropTable + resolves inletEnthalpy; `goldens:gen` wrote **ONLY** `plate-sp-waterblock` (18 skipped); count guard 18→19; ownership entry (kind `plate-sp`, delegated `plate::singlephase_golden_test`) + `golden.cpp` gate lists (`kKnownNativeGates`+`kDelegatedGatesByKind`); native `singlephase_golden_test.cpp` (CoolProp Water build + result-check vs the web oracle). Gate: web 1277/1277, 19/19 (18 byte-untouched vs `67c82c7`); native **135/135** incl. `plate::singlephase_golden_test` parity + `cryoparity` ownership validation. |
| **Gate β (final)** | **PASSED** (Gate β commit) | web vitest **1278/1278** (+1 NTU check), tsc clean, lint 0-new, module goldens 55/55; 19/19 goldens (`git diff 67c82c7 -- validation/golden/expected` = only the new sp fixture). Native ninja green, ctest `-E gpu` **135/135**. Independent analytic ε-NTU check (below). |
| **β review — commit 1 (numeric fixes)** | **DONE** (commit 1, see `git log`) | One `E7_SP_ENGINE_VERSION` bump `e7-sp-0.1.0`→`0.2.0` (both engines: `version.ts`, `types.hpp`, `couple.hpp`). **physics#2**: `mixedExitTemperature = interp.TfromH(mixedExitEnthalpy)` — enthalpy-conserving stream mixing, not the flow-weighted exit-T mean; web `couple.ts` + native `couple.cpp`, identical shape, the `mt` accumulation dropped. **physics#1 + parity#4**: the sp orchestrator now reads `interp.clampedLow/High` and emits one `SP_PROPS_RANGE` (info, `spPropsRangeClamp`) when any march lookup clamps, mirroring the two-phase `PROPS_TABLE_CLAMP` line — web + native byte-pinned factory. **contracts#1**: the prep-failure double-emit deduped — `prepareSinglePhaseRun` no longer surfaces the terminal `SP_PROPS_RANGE`; the engine dispatch (`index.ts:668`) is the sole emitter (one code per cause). Fixture regenerated through the provenance gate (log line: `plate-sp-waterblock: wrote`; the 18 others `skipped`). `plate-sp-waterblock`: **mixedExitTemperature 302.39233680952776→302.3923367900877** (Δ≈1.9e-8 K, still 302.39 K — 5 identical channels ⇒ enthalpy mix ≡ flow-weighted T mean to ~ULP), `engineVersion e7-sp-0.1.0→0.2.0`; every other field byte-unchanged, `warnings:[]`. Gate: web vitest 1278/1278, tsc clean, lint 0-new, module goldens 55/55; `git diff d21d725 -- validation/golden/expected` = ONLY `plate-sp-waterblock.json`; native ninja green, ctest `-E gpu` **135/135**. |
| **β review — commit 2 (gate holes)** | **DONE** (commit 2, see `git log`) | No numeric change (goldens 19/19 byte-unchanged from commit 1). **contracts#2**: exhaustive phase dispatch at the three solve/prep sites — web `index.ts` + `engine.worker.ts` normalize `phase ?? 'twoPhase'` and route an unknown phase to `assertNever` (compile + runtime fail-closed); native `simulate.cpp` guards with a no-default `switch(phase)` (the `-Werror=switch` wettedMode precedent at `:247`). A future ζ `'supercritical'` fails closed instead of silently running two-phase. Full ζ.0 site list recorded below. **parity#1/#2 + contracts#1/#3 + parity#5 coverage** (native `singlephase_unit_test.cpp`, CoolProp-free via a synthetic fixture + `simulatePlate`): a HOT couple case firing `SP_BOILING_ONSET`+`SP_HIGH_EXIT_DT` (parity#1); a distinct-Tcoolant (280≠inlet 300) Rjc case pinning `TfluidRef=inletTemperature` (parity#2, mirrored web `couple.test.ts`); an executing `SP_PROPS_RANGE` emission test (null table ⇒ one critical + E0, contracts#3) + a clamp-form emission test (one info); a `LiquidInterp` clamp/sticky-flag micro-check + `spPropsRangeClamp` byte-pinned message (parity#5). Web `couple.test.ts`: distinct-Tcoolant Rjc, prep-failure e2e (exactly one `SP_PROPS_RANGE` + `ok:true` E0), clamp emission. **parity#3**: native golden `buildLiquidTable` lossy mirror pinned with a comment + a `runSpCase` guard (case band = worker RANGE policy `Tin+max(10,1.5·ΔT)`, full 64-point band, no clamp trim) — recorded why it cannot diverge on this fixture. **contracts#5**: status doc header `e7/alpha`→`e7/beta`, "two `plate-e1-*`"→"three". Review-disposition block appended (16/16 FOLDED or RECORDED). Gate: web vitest **1281/1281** (+3), tsc clean, lint 0-new, module goldens 55/55, goldens 19/19 byte-unchanged; native ninja green, ctest `-E gpu` **135/135** (`plate::singlephase_unit` now 12 checks incl. the couple predicates). |

### Waterblock golden headline (`plate-sp-waterblock`, wasm-cpu)

Inlet **300 K** / ṁ **0.02 kg/s** / 200 W over the 5-bore sample plate at 2 bar. **Mixed exit T
302.39 K** (`= 300 + 200/(\dot{m} \cdot cp)`, energy closes to `relErr 2.2e-8`), **ΔP 29.11 Pa**, **peak T_w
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

`ChannelPhase` now has THREE values (`twoPhase`/`singlePhase`/`supercritical`). EVERY site below
routes it or fails closed. ζ.0 delivered the remaining checklist and the ζ gate-remediation added the
last uncovered seam (the native APP worker, review contracts#1); all boxes are now ✅. A missing case
at the exhaustive-switch sites is a compile error, so a future 4th value cannot silently run
two-phase through them:

- ✅ **web solve dispatch** — `src/engine/plate/index.ts` (`phase ?? 'twoPhase'` + `assertNever`).
- ✅ **native solve dispatch** — `native/libs/plate/src/simulate.cpp` (no-default `switch(phase)`).
- ✅ **web prep dispatch** — `src/engine/worker/engine.worker.ts` (`assertNever`).
- ✅ **native APP prep dispatch** — `native/apps/cryostudio/solver_thread.cpp` `preparePlateRun`
  (exhaustive no-default `switch(phase)`; supercritical → the native `prepareSupercriticalRun`).
  Both app seams (`SolverThread::doAuto`, `plate_e2e_cli`) route through it. **Delivered in the ζ
  gate remediation — review contracts#1** (this seam previously ignored `phase` and silently E0'd a
  supercritical spec). NOTE: `singlePhase` here routes through the two-phase prep (no ported
  `buildLiquidPropTable` in the app → SP_PROPS_RANGE + E0), a deferred β app-wiring slice.
- ✅ **web prep guard** — `src/engine/worker/channelsPrep.ts` (`prepareSupercriticalRun`).
- ✅ **golden materialize** — `src/engine/validation/caseRunner.ts` (`phase === 'supercritical'`).
- ✅ **discriminant** — `src/engine/types.ts` `ChannelPhase` + `native/.../types.hpp` `ChannelPhase`
  (native `toString` is now an exhaustive no-default `switch`, review contracts#7).
- ✅ **native json adapters** — `parseChannelPhase`/`toString` in `json_adapters.cpp`.
- ✅ **provenance versions** — `currentProvenanceVersions()` (`caseRunner.ts`) + `E7_SC_ENGINE_VERSION`.
- ✅ **native gate lists** — `golden.cpp` `kKnownNativeGates`+`kDelegatedGatesByKind`,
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
| `bathPotSeal` magic z-constants tuned to the shipped pots / tested voxel sizes | regress#6 · NOTE / ui F6 · NOTE | **RECORDED + FOLDED** — z-offsets documented as empirically tuned (both engines). dx=3 mm is a genuine FP knife-edge: **VERIFIED** both pots fail the one-cavity invariant at `dx \in \{2.5, 2.9, 3.0\}` mm, so the case is NOT added; instead the **supported voxel range dx ≤ 2 mm** (loud `BATH_NO_INTERIOR_VOID` beyond) is documented on `bathPotSeal` + the invariant tests (ui F6 option b). |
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
| Gate ε (engine-portion) | **PASSED** (`700f412`) | Web: tsc clean, vitest **1259/1259**, lint 0 (src), goldens **20/20** byte-match, module goldens **55/55**. Native: ninja clean, ctest `-E gpu` **133/133** (`bath_golden_test` now gates 5 bath cases; `bath_unit` covers the ε matrix/refusals; cryoparity owner gate green for the 2 new delegated cases). `git diff 5980d4a -- validation/golden/expected` shows ONLY the 2 new fixtures (pre-ε goldens byte-frozen). LN2 goldens' authored `pressure \in [95,110]` kPa asserted (`gate-eps.test.ts` — band-constant freeze-guard). Water Tsat(5 kPa)=306 K + hfg≈2423 kJ/kg vs published steam-table (independent). Determinism double-solve per case (existing goldens.test framework). |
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

## Status — Integration δ-bath + ε (`e7/integration`)

Two sequential union merges into `e7/integration` (which already carried β+γ):
`e7/delta-bath` @ `269b3f5` (merge commit `1f9c29f`), then `e7/epsilon` @ `cc7681a`.
Both lanes off `67c82c7` (ε off `5980d4a` = `67c82c7` + the ε/ζ plan amendment, so this merge also
brought the PLAN-E7-kickoff ε/ζ sections + the PLAN-v2 amendment into integration; γ's D-E7-14 rev
line AND the ε/ζ amendment both survive in the merged plan).

**δ-bath merge (`1f9c29f`).** One conflict (this doc — dual append; δ's sections relocated after
Integration β+γ, chronological). `bath.hpp` auto-merged (γ TecFold seam + δ bath_outputs.hpp
single-sourcing, non-overlapping). No goldens, no codes, no fixture bytes.

**ε merge.** Ten conflicts, all unions: count guard 22/20 → **24**; `currentProvenanceVersions` =
{E1, e7-bath-**0.3.0**, e7-sp-0.2.0, e7-tec-0.2.0}; types.hpp (bath 0.3.0 bump + sp/tec constants);
warnings_registry (ε's 7 bath codes + SP 3 + TEC 7); plate CMakeLists (bath_fluids/bath_sat_table +
tec.cpp); bath.hpp (δ's CHF single-sourcing KEPT — re-declaring `BATH_CHF_WARN_RATIO` would collide
with the included `bath_outputs.hpp` — + ε's per-fluid film-boiling docstring); `bath/couple.ts`
(γ TecFold import + ε fluids imports; the solve-closure/evalG/cap TecFold lines and ε's loop/floor
refusals live in different regions, both verified present both engines); `bath/outputs.ts` (δ's
`BATH_CHF_CRIT_RATIO` export + ε's rewritten matrix); native-ownership (ε's 2 bath + sp + 3 tec);
this doc (ε section appended chronologically). Auto-merged seams verified: `simulate.cpp` +
`index.ts` carry γ's TEC dispatch AND ε's embedded-BathSatTable override in the same bath branch;
`channelsPrep.ts` carries β's sp prep AND ε's embedded-table early-return; `plate_cli_json.cpp`
carries γ's tecStages + ε's `loop` echo.

**Cross-lane reconciliations (mechanical, in the merge commit):**
- `caseRunner.ts` — ε's embedded-table materialization return gained β's required
  `liquidTable: null` member (tsc caught the shape drift).
- `tec/engine.test.ts` — γ's folded-bath provenance pin updated `e7-bath-0.2.0` → `0.3.0` (ε's
  bump; ε had already self-updated its own `bath/engine.test.ts` pin).

**Sanctioned provenance regen (the ONE fixture write).** γ's `plate-tec-flooded` embeds the bath
`provenance.engineVersion`; after ε's bump its stored `e7-bath-0.2.0` is stale vs
`currentProvenanceVersions`, so the goldens:gen provenance gate regenerated EXACTLY it
(log: `plate-tec-flooded: wrote (75 ms)`; 23 skipped). Verified **provenance-only**: a structural
diff shows ONE leaf — `result.provenance.engineVersion e7-bath-0.2.0 → e7-bath-0.3.0` (the dry-ice
naturalConvection path ε left numerically untouched; `tecEngineVersion` + every numeric byte
unchanged). ε's 3 α-bath fixture rewrites verified the same way (one leaf each). The native
`tec_golden_test` pins no bath version string — no native change needed.

**ε.4 TODO (recorded):** δ's `design_lower.cpp` BathSpec re-derivation does NOT set ε's new
`BathSpec.loop` (δ's persisted-key set has no loop key yet — absent ⇒ 'open', correct for every
pre-ε design). When ε.4 lands the bath-loop UI + persistence, `design_lower.cpp` and the
`app_state.cpp` writer must learn the `loop` key together (the δ review's design_lower mirror rule).

| Item | State | Evidence |
|---|---|---|
| Merge δ-bath (no goldens/codes) | **DONE** (`1f9c29f`) | Byte-freeze: vs pre-merge integration `git diff -- validation/` EMPTY; vs `e7/delta-bath` only the 4 sp/tec additions (A, no M). Gate: web vitest **1376/1376** (+50), tsc clean, lint 0 first-party, goldens **22/22**, modules 55/55; native ninja green, ctest `-E gpu` **140/140** (+`cryostudio::{design_presets,design_lower_bath,bath_string_parity}`). |
| Merge ε (bath 0.3.0, count 24) | **DONE** (merge commit, 2 parents `1f9c29f`+`cc7681a`) | Byte-freeze: vs `1f9c29f` M = ONLY the 4 provenance-only fixtures above + ownership, A = ε's 2 cases; vs `e7/delta-bath` M = only the 3 α-bath (0.3.0); vs `e7/epsilon` NO M at all (only the 4 sp/tec additions); the 15 non-bath pre-E7 fixtures byte-identical to ALL THREE parents. Gate: web vitest **1408/1408** (+32 from ε), tsc clean, lint 0 first-party, goldens **24/24**, modules 55/55; native ninja green, ctest `-E gpu` **140/140** (ε's 2 cases ride inside `plate::bath_golden_test` via the ownership ledger; no new registrations). |

## Status — ζ (supercritical sCO2 channels, EXPERIMENTAL)

Branch `e7/zeta` off the ε/ζ-amended merge `508b264` (= remediated β head `ba71723` + the reviewed
plan amendment). Supercritical is the third `ChannelFlowSpec.phase` value (D-E7-25), riding the β
enthalpy-state march with a dense deterministic CO2 property table (D-E7-26 rev) and the Jackson
property-ratio Nusselt closure (D-E7-27). Ships loudly EXPERIMENTAL (`SC_EXPERIMENTAL` on every
result a supercritical solve produced — D-E7-28/29). Absent `phase` ⇒ two-phase exactly (the three
`plate-e1-*` goldens + the β sp golden byte-frozen).

### ζ.0 scout pins (plan-required rows)

| Pin | Value | Source |
|---|---|---|
| Acceleration-ΔP form | `ΔP_acc = Δ(G²/ρ)` per bin — the E1 two-phase march's form (`channels/march.ts:153`, homogeneous ρ) **verified transferable**: the β sensible march already re-expresses it single-phase (`singlePhase/march.ts:119`, local ρ); the ζ march reuses it VERBATIM at the local supercritical ρ. For constant channel area this is `G²·Δ(1/ρ)`, the D-E7-27 form. | Standard variable-density momentum-integral term (Todreas & Kazimi, *Nuclear Systems I*, §11); form already shipped in both frozen marches. |
| CO2 deterioration criterion | **Supercritical boiling number** `SBO = q″_w/(G·i_pc)`, onset `SBO_cr = 5.126e-4` for CO2 (`SC_DETERIORATION_RISK` when peak face SBO exceeds it). `i_pc = h(Tpc, P)` from CoolProp, carried on the table (`SupercriticalPropTable.ipc`; 341,327 J/kg at 8 MPa, command-verified). NOT the supercritical-water `0.2·G^1.2` form (D-E7-28 rev). | Zhu, Xu, Sun, Yang, Yan, "Supercritical 'boiling' number, a new parameter to distinguish two regimes of carbon dioxide heat transfer in tubes," *Int. J. Thermal Sciences* 136 (2019) 254-266 (`q_CHF = 5.126e-4·G·i_pc`); onset confirmed in the companion critical-SBO study (*Solar Energy*, 2019). |
| Jackson closure | `Nu = 0.0183·Re_b^0.82·Pr̄_b^0.5·(ρ_w/ρ_b)^0.3·(c̄p/cp_b)^n`, `c̄p = (h_w−h_b)/(T_w−T_b)`, `Pr̄_b = c̄p·μ_b/k_b`, three-branch n keyed on `(T_b, T_w)` vs Tpc — transcribed verbatim, NOT tuned. | J.D. Jackson (2002), heated-wall supercritical form; property-ratio structure Krasnoshchekov–Protopopov (1966). |
| Tpc / cp anchors (8 MPa) | `Tpc = 307.820 K`, `cp_max = 35,266 J/(kg·K)` (≈9× the 300 K far-field 3,932), `Pcrit = 7.3773 MPa`, `i_pc = 341,327 J/kg` — all command-verified against CoolProp R744 directly (fine 4096-point scan). | CoolProp v6.6 (R744), this repo's WASM + native builds. |

| Item | State | Evidence |
|---|---|---|
| ζ.0 [F] scout + contracts (web) | see commit log | `ChannelPhase` gains `'supercritical'`; `SupercriticalPropTable` (T-keyed, non-uniform: uniform base + accuracy-based deterministic Tpc-interval bisection, ≥90% cp-capture assertion — D-E7-26 rev); the six SC codes (web factories); `E7_SC_ENGINE_VERSION='e7-sc-0.1.0'` + `currentProvenanceVersions()`; `SC_SUBCRITICAL_PRESSURE` refusal in `prepareSupercriticalRun` (P ≤ Pcrit ⇒ bare result, no e7-sc provenance, no SC_EXPERIMENTAL); dispatch routed at all three guarded sites + the unguarded β checklist (channelsPrep, caseRunner materialize + provenance, worker). |
| ζ.1 [F] engine (web) | see commit log | `channels/supercritical/`: `propTable.ts` (build + refinement + capture assertion + C¹ interp), `jackson.ts` (pure closure + three-branch n), `march.ts` (enthalpy state, `\Delta(G^2/\rho)` acceleration, Tmin/Tmax + dPacc reporting), `hField.ts` (WALL-DEPENDENT Jackson field, Re<4000 laminar fallback), `couple.ts` (β-pattern damped-Picard orchestrator + the five SC honesty warnings), `version.ts`, `warnings.ts`. Unit tests: published-datapoint Jackson check, n-branch table, refinement determinism ×2, cp-capture, crossing, low-Re fallback, subcritical refusal, clamp-consistency regression. |
| ζ.2 [O] native port (1:1) + native contracts | see commit log | `native/libs/plate/{include/cryo/plate,src}/channels/supercritical/*`: scTable (EXACT build mirror with injected `ScPropsSource` — NOT a lossy test-side re-expression, the β parity#3 lesson — + `SupercriticalInterp`), jackson, march, hField (clamp-consistent wall state), flowSplit (specialized copy, the sp recorded deviation), warnings (byte-pinned toFixed/toExponential), couple. Contracts: `ChannelPhase::Supercritical` + toString/parse, `SupercriticalPropTable` struct, `E7_SC_ENGINE_VERSION`, the six codes in `warnings_registry.cpp`, `simulatePlate` scTable param + no-default-switch dispatch case. `plate::supercritical_unit` (CoolProp-free synthetic-spike fixture): build refinement/determinism/orderings, Jackson datapoint literals + n-branches + c̄p limit, hField dispatch + CLAMP-CONSISTENCY regression, march invariants, couple badges + refusal-bare-result, byte-pinned messages. Gate: native ctest `-E gpu` **136/136**; web battery **1308/1308**, tsc clean, goldens **19/19** byte-identical. |

| ζ.3 [S] golden | see commit log | `plate-sc-sco2` (R744 @ 8 MPa, T_in 305 K, ṁ 0.015 kg/s, 900 W, samplePlate — every face turbulent Jackson, bulk crossing at s = 42.5 mm of 54 mm); goldens:gen log `plate-sc-sco2: wrote` with all 19 others `skipped`; count guard 19→20; ownership `plate-sc → plate::supercritical_golden_test` (+ `golden.cpp` kKnownNativeGates/kDelegatedGatesByKind); native `supercritical_golden_test.cpp` (EXACT table-build mirror via injected CoolProp ScPropsSource, band=worker-policy provenance guard, independent Tpc argmax cross-check, cp-capture, SC_EXPERIMENTAL-present, NATIVE_GATES result-check); deterioration-risk unit fixture both engines (web smoke asserts SC_DETERIORATION_RISK on real CoolProp; native `testCoupleDispatchAndBadges`). |
| **Gate ζ (final)** | **PASSED** | Web vitest full battery + tsc clean + lint 0-new + goldens **20/20** byte (19 pre-ζ byte-frozen) + module goldens 55/55; `git diff 508b264 -- validation/golden/expected` = ONLY `plate-sc-sco2.json`; native ninja green + ctest `-E gpu` **137/137** (incl. `plate::supercritical_golden_test` parity + `cryoparity` fail-closed ownership). **Closure-SENSITIVE check** (`gate.test.ts`): engine local Jackson Nu through the REAL table vs a CoolProp-DIRECT hand evaluation at 2 stations — straddling (T_b 306 < Tpc < T_w 315): **0.101%**; below-Tpc flank (305.5/307): **0.007%** (gate < 1%). Tpc(8 MPa) pinned vs independent CoolProp argmax scans in BOTH engines' gate tests (307.82 K). cp-capture ≥ 90% asserted in-build + re-checked in the native golden test. SC_EXPERIMENTAL present on the golden, ABSENT on the SC_SUBCRITICAL_PRESSURE refusal (web smoke + native unit). Determinism double-solve = goldens:gen(write) + goldens:check(re-solve byte-compare) + the table-determinism ×2 unit tests. |

### ζ golden headline (`plate-sc-sco2`, wasm-cpu — EXPERIMENTAL)

8 MPa CO2 (P/Pcrit = 1.084), inlet **305 K** / ṁ **0.015 kg/s** / **900 W** on the 5-bore sample
plate. **Mixed exit T 308.258 K** — the bulk CROSSES Tpc = 307.83 K at **s = 42.5 mm of 54 mm**
(78.7% along each channel); energy closes (duty 900.00 W). **ΔP 29.46 Pa**, of which the
acceleration term `\Delta(G^2/\rho)` contributes ≈ **17.5 Pa (~60%)** (G = 145 kg/m²·s, ρ 656.8 → ≈424 across
the crossing — the sCO2-large term, estimated from the golden's exit state). **Peak T_w (Tmax)
1058.9 K** — the case sits ≈ 4.6× ABOVE the Zhu SBO deterioration onset (intrinsic to crossing Tpc
within 54 mm: `q''/G = \Delta h_{cross} \cdot Dh/4L`), so the wall runs deterioration-hot with the Jackson h
clamp-pinned at the band edge (the honest backstop); per-bin h spans **169–339 W/(m²·K)**
(Nu ≈ 10–19 at Dh = 4.37 mm), 5 symmetric channels (ṁ = 0.003006 each), converged in 12 outer
evals. **Warnings: SC_EXPERIMENTAL + SC_PSEUDOCRITICAL_CROSSED + SC_DETERIORATION_RISK +
SC_PROPS_RANGE(info clamp)** — all four honest and load-bearing. `provenance.engineVersion =
e7-sc-0.1.0`; the shared `engine` block stays frozen at `{cycle, e1}`. Table: 48 base + full-band
refined nodes over [305, 410.37] K (the worker RANGE policy band), cp-capture ≥ 99%.

### ζ in-band golden headline (`plate-sc-sco2-mild`, wasm-cpu — EXPERIMENTAL, review physics#1)

The honest-regime companion to the deterioration-hot flagship: **300 W** / ṁ **0.06 kg/s** (1/3 the
power, 4× the flow) on the same 5-bore sample plate at 8 MPa CO2. **Peak T_w (Tmax) 323.56 K** — well
INSIDE the property band (top 405.89 K), so the Jackson closure runs UN-CLAMPED through the full
conduction/flow-split solve. **Mixed exit 305.62 K** — the BULK stays below Tpc (307.82 K), but the
WALL rises past it (305 → 323.6 K), so the property-ratio `(ρ_w/ρ_b)`, `(c̄p/cp_b)` is exercised
across the pseudo-critical line on the wall side. Energy closes (duty 300.0 W). **ΔP 253.7 Pa.**
Converged in 6 outer evals; 65 refined nodes. **Warnings: `SC_EXPERIMENTAL` ONLY** — NO
`SC_PROPS_RANGE` (clamp-free), NO `SC_DETERIORATION_RISK` (below onset), NO `SC_PSEUDOCRITICAL_CROSSED`
(bulk sub-Tpc). This is the golden that proves the coupled supercritical solve is sane at a physical
operating point (the flagship pins the clamp arithmetic + honesty bookkeeping; this pins the
correlation). Count guard 20 → 21; the flagship + all pre-ζ fixtures byte-frozen.

### Warning-code coverage (ζ — 6 codes, all EMITTED by a test)

| Code | Web test | Native test |
|---|---|---|
| `SC_EXPERIMENTAL` | `smoke.e2e.test.ts` (present) + refusal (absent) | `supercritical_unit_test.cpp` + golden multiset |
| `SC_SUBCRITICAL_PRESSURE` | `smoke.e2e.test.ts` (P=6 MPa refusal, critical) | `supercritical_unit_test.cpp` (byte-pinned message; refusal bare-result path) |
| `SC_DETERIORATION_RISK` | `smoke.e2e.test.ts` (asserted) | `supercritical_unit_test.cpp` `testCoupleDispatchAndBadges` + golden multiset |
| `SC_PSEUDOCRITICAL_CROSSED` | `smoke.e2e.test.ts` + golden | `supercritical_unit_test.cpp` + golden multiset |
| `SC_PROPS_RANGE` | `propTable.test.ts` (critical build-fail) + golden (info clamp) | `supercritical_unit_test.cpp` (build-fail) + golden multiset (clamp) |
| `SC_LOW_RE` | `hField.test.ts` (lowRe/reMin) + `smoke.e2e.test.ts` | `supercritical_unit_test.cpp` (hField dispatch + byte-pinned message) |

### Recorded, accepted (deviations — ζ, running list)

- **The refinement stop rule is midpoint-error AND capture-driven (`CP_REFINE_CAPTURE = 0.95`),
  not the plan's literal midpoint-error-only wording (D-E7-26 rev).** The native port's test band
  ([300, 400] K, 32 base nodes, synthetic spike) exposed a false-stop: the FIRST bisection
  midpoint's spike value coincidentally matches the linear average within ~1% while the peak
  between the nodes sits at 82% capture — the exact review-physics#3 miss the ≥90% assertion
  exists to catch. Rather than letting valid inputs FAIL the assertion, the loop now also
  requires the tabulated peak to reach 95% of the scanned maximum before stopping (deterministic,
  (P, band)-only, bounded by the same depth budget). Regression-tested on BOTH engines
  (`propTable.test.ts` "[300,400]/32" case; `supercritical_unit_test.cpp` `buildFixture(300,400,32)`).
  Plan-consistent in spirit: it guarantees the plan's own assertion by construction.

- **Clamp-consistent Jackson wall state (found at ζ.1, regression-tested).** The wall lookups
  clamp to the tabulated band, so the `T_w` fed to the Jackson c̄p denominator must be the CLAMPED
  temperature: feeding the raw `T_w` with a band-clamped `h_w` collapses `c̄p = (h_w − h_b)/(T_w −
  T_b) → 0` as the wall overshoots the band — Jackson h → 0, the wall runs hotter, and the outer
  loop CONVERGES to a spurious ~5000 K fixed point. With the clamp-consistent closure the band
  edge acts as a finite deterministic backstop and the sticky `SC_PROPS_RANGE` (info) flags that
  the band was left. Web `hField.ts` + native `hField.cpp`, identical; `hField.test.ts` +
  `supercritical_unit_test.cpp` reproduce the collapse arithmetic.

- **The SC no-table warnings are emitted by the PREP, not the engine dispatch (vs the β
  dispatch-is-sole-emitter rule).** The P > Pcrit refusal needs `Pcrit` from CoolProp and the
  plate module is CoolProp-free, so `prepareSupercriticalRun` owns BOTH `SC_SUBCRITICAL_PRESSURE`
  (refusal) and the critical `SC_PROPS_RANGE` (build failure); the dispatch falls through to the
  bare E0 result silently on a null table. One emitter per cause either way (no double-emit).
  Native mirror: the caller/test attaches the refusal warning (the worker-equivalent layer).

- **Native contract twins landed with the ζ.2 port commit, not the ζ.0 commit** (coordinator
  budget directive; between the two commits `parseChannelPhase` threw on "supercritical" — the
  fail-closed posture — and no sc golden existed, so no gate hole was open).

- **The deterioration-hot golden regime is intrinsic, not a tuning accident.** Crossing Tpc from
  305 K within a 60 mm plate requires `q″/G ≈ Δh_crossing·Dh/(4L) ≈ 4-6×` the Zhu onset — a real
  6 cm sCO2 waterblock crossing the pseudo-critical line WOULD deteriorate. `SC_DETERIORATION_RISK`
  firing alongside `SC_PSEUDOCRITICAL_CROSSED` on crossing cases is the honest signal (the
  smoke pins it; the ζ.3 golden will carry it).

### ζ gate-review disposition (2026-07-16)

The pre-gate adversarial review (physics/numerics, transliteration/determinism, contracts/coverage)
raised no BLOCKER. Every finding is FOLDED (fixed in code) or RECORDED (documented as intentional),
across two commits. Commit 1 fixes were all byte-neutral on the committed goldens (no
`E7_SC_ENGINE_VERSION` bump); commit 2 added the in-band golden `plate-sc-sco2-mild` (count 20→21)
and coverage. All pre-ζ fixtures + the flagship `plate-sc-sco2` fixture stay byte-frozen.

| Finding | Disposition |
|---|---|
| **physics#1 / parity F3** — no in-band system golden (whole surface is clamp/deterioration-hot) | FOLDED — added `plate-sc-sco2-mild` (300 W / 0.06 kg/s): Tmax 323.6 K well INSIDE the band (405.9 K), warnings `[SC_EXPERIMENTAL]` only (NO clamp, NO deterioration). The wall crosses Tpc while the bulk stays below, exercising the un-clamped Jackson property-ratio through a real coupled solve. Native gate + web byte-gate cover it; asserts pin clamp-free + deterioration-free. |
| **physics#2 / contracts#6** — SBO i_pc reference-convention dependence | FOLDED — confirmed against Zhu 2019 that `SBO = q/(G·i_pc)` uses the ABSOLUTE `h(Tpc,P)` (not a difference); CoolProp HEOS R744 shares Zhu's Span–Wagner reference. Kept absolute i_pc; replaced the reference-fragile `ipc>0` guard with a finite-check; documented the derivation; PINNED the R744 reference state on both engines (fixed-T anchors, ±2 kJ/kg). No version bump (byte-neutral). |
| **physics#3 / parity F2** — refinement node-set flip risk at the cross-engine tolerance gate | FOLDED — added a node-set PARITY PIN: both golden bands' deterministic refined node count (65) is pinned in each case JSON (`scTableBuild.expectedNodes`) and asserted on BOTH engines (native golden test + web propTable test), so a WASM-vs-native node-set divergence fails loudly. Predicate unchanged (no fixture regen). |
| **physics#4** — PLOS datapoint not apples-to-apples | FOLDED — the cited PLOS One pone.0159602 (Yang) is a COOLING gas-cooler study (heated-wall n-branch N/A), tube D 0.7/1.4/2.16 mm (the test's 1 mm is representative in-range, not matched). Re-framed the h check as an ORDER-OF-MAGNITUDE sanity (2–8 kW/m²K), documented the mismatch, kept the exact-Nu arithmetic check as the load-bearing content. Both engines. |
| **physics#5** — refinement stop metric (linear) ≠ query interpolant (FC cubic) | RECORDED — documented the linear proxy as an INTENTIONAL conservative bound on the cubic error near the cp peak (FC flattens at a local max), backstopped by the ≥90% cp-capture assertion + the dense full-band refinement. Both engines' `CP_REFINE_TOL` comment. |
| **physics#6** — jacksonN branch-3 applied to cooled-wall iterates | FOLDED — guarded the branch-3 fall-through on `T_b < T_w` (cooled-wall iterate ⇒ reference n = 0.4). Byte-neutral on the golden (verified via goldens:check; the wall is heated at convergence, bootstrap has c̄p=cp_b). Both engines. |
| **physics#7** — SC_WALL_ALLOWANCE (100 K) vs the 648 K excursion | RECORDED — the hot golden's clamp is deterministic policy (accepted). The new in-band mild golden (physics#1) is the answer: it DEMONSTRATES a physically-sensible un-clamped supercritical cold plate on the sample geometry, closing the "cannot demonstrate un-clamped" concern. |
| **physics#8** — reported dPacc signed-sum vs pressure floor | FOLDED — dPacc accumulation stops once the pressure floors, staying consistent with the floored dP. Un-floored marches (the goldens) unchanged; dPacc is not serialized. Both engines. |
| **parity F1** — native CHANNEL_SPEC_INVALID drops the `Tin=` field | FOLDED — appended the `Tin=… K` term (fatal() text is not byte-gated across engines, only the code). |
| **contracts#1** — native APP layer ignores `phase` (silent E0 for supercritical) | FOLDED — added native-app `prepareSupercriticalRun` + `preparePlateRun` exhaustive dispatcher; both app seams route through it and pass `scTable` into `simulatePlate`. Test: app path solves supercritical byte-identically to the engine path (SC_EXPERIMENTAL + e7-sc provenance) and the sub-Pcrit refusal surfaces + bare-E0s via the app path. |
| **contracts#2** — SC_LOW_RE never asserted EMITTED on the web | FOLDED — added a laminar (low-ṁ) real-CoolProp e2e test asserting the `SC_LOW_RE` code is emitted through the couple. |
| **contracts#3** — TEC×supercritical seam absent on this branch | FLAGGED for the integrator (see below) — no on-branch defect; an integration-time reconciliation. |
| **contracts#4** — stale phase-dispatch checklist | FOLDED — ticked the six delivered sites + added the native-worker prep row (see the list below). |
| **contracts#5** — symmetric-bore golden leaves sc flowSplit asymmetric-split ungated | FOLDED — added a native sc `splitFlowSupercritical` unit fixture over unequal bores (`\dot{m} \propto \sqrt{A}` discrimination + equalized common ΔP) + a symmetric control; recorded the note. |
| **contracts#7** — native toString(ChannelPhase) defaulting ternary | FOLDED — converted to an exhaustive no-default `switch` (a future 4th phase fails to compile, not mislabels). |

### Integrator flags (at-merge reconciliation — MUST address)

1. **TEC × supercritical seam (contracts#3).** This branch (off `508b264`) predates the integration's
   `TEC_UNSUPPORTED_MODE` seam (added for E1/sp/E4 composition under TEC). At merge with the E7γ TEC
   lane, add `'supercritical'` to whichever composition guard rejects sp/E4 under TEC (BOTH engines) +
   a test — otherwise a `tec` rect on a supercritical plate silently composes an undefined TEC stage
   over the Jackson solve. Integration-time only; no on-branch fix possible (no TEC types here).
2. ~~**Native single-phase APP prep is deferred.**~~ **RESOLVED at integration Part 2** (the
   δ-final BLOCKER wiring — see the strike-through note in the δ-final section): `preparePlateRun`
   now routes `channels.phase == 'singlePhase'` through the ported native `prepareSinglePhaseRun`
   (app-side LiquidPropTable build) and a native app-path sp spec genuinely solves the sensible
   march. Historical record: on this branch it routed through the two-phase prep and degraded to
   the uniform-h solve emitting `SP_PROPS_RANGE` — the then-accepted β app-wiring gap, NOT a
   silent E0; the supercritical path was fully wired from the start.

## Status — Integration ζ (`e7/integration`)

Union merge of `e7/zeta` @ `d6c76d8` (off `508b264` = remediated β + the ε/ζ plan amendment) into
`e7/integration` (post δ+ε). Merge commit `51ec74e` + one follow-up (the tec×sc seam, the `93ca32f`
pattern). Seven conflicts, all unions: count guard 24/21 → **26**; `currentProvenanceVersions` =
{E1, e7-bath-0.3.0, e7-sp-0.2.0, e7-tec-0.2.0, **e7-sc-0.1.0**}; types.hpp (E7_SC + tec constants);
registry (6 SC codes beside the bath/sp/tec sets); golden.cpp gate lists + ownership (2 `plate-sc`
delegated to `plate::supercritical_golden_test`); index.ts type-import union. One cross-lane
mechanical reconciliation: ε's embedded-table materializer return in `caseRunner.ts` gained ζ's
required `scTable: null` (tsc-caught — the mirrored twin of the ε-merge's `liquidTable` fix).
β's exhaustive phase guards remain exhaustive WITH the third phase on both engines (web
`assertNever` chain, native no-default `switch` — verified post-merge); the worker + channelsPrep +
native-app `preparePlateRun` dispatch all three phases. ζ's sc fixtures embed `e7-sc-0.1.0` ONLY
(verified pre-merge) — NO provenance regen was needed; goldens 26/26 byte-match directly.

**Integration decision (D-E7-14 rev. scope extension #2): supercritical joins the TEC deferred
set.** Same gap class as the β+γ integration: a usable `tec` rect on a `phase:'supercritical'`
plate was silently applied as its plain die load on the sc-SUCCESS path (ζ predates the TEC lane).
Landed the minimal extension: the sc success branch emits critical `TEC_UNSUPPORTED_MODE` per rect
(mode string `supercritical channels (E7ζ)`), no `tecStages`, plain-anchored `contactSources`; the
fatal-sc fall-through to E0 still runs the full TEC solve. Web `index.ts` + native `simulate.cpp`
at the same seam position as E1/sp; emitting tests both engines (`tec/engine.test.ts` sc case with
an inlined constant-props SupercriticalPropTable; `tec_unit_test.cpp`
`testUnsupportedModeSupercritical`, CoolProp-free) — both also pin `SC_EXPERIMENTAL` on the same
run, proving the sc branch (not the E0 fall-through) executed. The deferred set is now
**E1/sp/sc/E4** (registry comment updated). No golden exercises sc+tec ⇒ all 26 fixtures
byte-unchanged by the fix.

**ζ's recorded-accepted β gap stands (not new):** the native APP `preparePlateRun` routes
`singlePhase` through the two-phase prep (degrades to E0 + `SP_PROPS_RANGE`, never silent); the
supercritical app path is fully wired.

| Item | State | Evidence |
|---|---|---|
| Merge ζ (sc channels, count 26) | **DONE** (`51ec74e`, 2 parents `591912a`+`d6c76d8`) | Byte-freeze: vs `591912a` only the 2 sc cases + 2 sc fixtures added (A, no fixture M); vs `e7/zeta` M = only the 3 α-bath fixtures (ε's 0.3.0 provenance rewrites ζ predates); 0 unexpected diffs. Gate: web vitest **1443/1443** (112 files; one flaky timeout under CPU contention with the concurrent native battery, two sequential reruns clean), tsc clean, lint 0 first-party, goldens **26/26**, modules 55/55; native ninja green (334 targets), ctest `-E gpu` **142/142** (+`plate::supercritical_unit` #53, +`plate::supercritical_golden_test` #58). |
| tec×sc seam (fix commit) | **DONE** (fix commit) | Gate (fixed tree): web vitest **1444/1444** (+1 sc+tec case), tsc clean, lint 0 first-party, goldens **26/26** byte-unchanged, modules 55/55; native ninja green, ctest `-E gpu` **142/142** (new check inside `plate::tec_unit`). |
## Status — δ-final (`e7/delta-final`): δ-remainder (sp UI + TEC panel + waterblock) + ε.4 UI/persistence

Branch `e7/delta-final` off the `e7/integration` head `591912a`. The δ-remainder + ε.4 lane: the
single-phase-waterblock UI, the per-source TEC stage panel, the waterblock preset, and the ε.4 bath
loop/fluid UI + persistence. **NO goldens added, NO engine-numeric change — 24/24 byte-identical
throughout; the four commits are UI/store/preset/test only.** Five items, four commits (δ.4 demos
skipped — the optional [S] pairing; recorded below).

| Item | State | Evidence |
|---|---|---|
| δ.0-remainder + ε.4 persistence (`1c88d37`) | **DONE** | Single-phase `phase`+`inletTemperature` and ε.4 `bathLoop` ride `PlateChannelsUI` (web + native struct + `ChannelsUIView`); all three store-selector mirrors re-derive them (`selectEffectiveChannelSpec`/`effectiveChannelSpec`/`lowerDesign` build a fixed-Water sp spec; `selectEffectiveBathSpec`/`effectiveBathSpec`/`lowerDesign` post-assign `loop=closed`). Emit-gated so pre-δ two-phase/open designs stay byte-identical (`serializeChannelsSection`/`channelsToOjson`). TEC persistence (D-E7-11): the **native `loadMapToOjson` nested `tec` writer** was the only real gap — the ADL read path (`json_adapters` `from_json(HeatSourceRect)` via `design_file`'s `get<LoadMap>`) was already complete at γ.0; the web `load` key rides `tec` raw. **STOP-condition check: TEC via the raw `load` key is NOT lossy** — full round-trip verified both engines. Tests: web `designFile`/`plateInput` round-trips + native `design_lower_bath_test` extended (closed-loop, single-phase, TEC raw-load — app-path == lowerDesign byte-identical). Gate: web **1417/1417**, goldens 24/24, native ctest `-E gpu` **140/140**. |
| δ.1-remainder + ε.4 web UI (`79ee950`) | **DONE** | ChannelsCard Coolant-phase selector + single-phase fields (Water R718 / inlet T / ṁ / P; two-phase source/correlation/quality hidden); ResultsPanel sp channels (mixed exit T, temperature exit column, sp accuracy). Per-source TEC block (LoadMapEditor) seeded from a TEC1-12706 domain default (`tecDefaults.ts`); results TEC section (Tc/Th/lift/Qc/Qh/COP) with the "TEC removed — no steady state" runaway framing. ε.4: `BATH_SELECTIONS` Water+Novec rows (dropdown auto-widens), Vapor-loop selector, per-fluid pressure-floor advisory (`bathPressureFloorNote`, engine registry), closed-loop relabel (Vapor generation + Condenser duty ≡ poolDuty). Provenance gains `bathFluid` for the honest bath title. Verified live in-browser (7 fluid rows, sp fields, loop selector, no console errors). Gate: web **1434/1434**, tsc/lint clean, goldens 24/24. |
| δ.2-remainder native UI mirror (`0d4fbcf`) | **DONE** | Byte-verbatim ImGui mirror of δ.1; shared `bathSelections()`/`bathSelectionLabel()` seam; `bath_fluids.hpp` floor helpers reached via a new `libs/plate/src` PRIVATE include (the `libs/core/src` idiom — no solver code edited). String manifest GENERALIZED (below). Native panel-model tests extended. Gate: native ctest `-E gpu` **140/140**; web **1460/1460** (+26 manifest strings), goldens 24/24. |
| δ.3-remainder waterblock preset (`8848d74`) | **DONE** | `generateWaterblockMesh` (web+native byte-identical) — single straight-through-channel, Q-E7-3 v1; `waterblock` preset both engines; F10 ported-channel invariant + mesh-pin + store-seeding + fresh sp-solve tests both engines; Load-preset dropdown auto-surfaces it. Verified live (dropdown → seeds single-phase). Gate: web **1464/1464**, native **140/140**, goldens 24/24. |
| δ.4 demos | **SKIPPED (recorded)** | The optional [S] chiller-fed-waterblock demo pairing was skipped per the plan's "skip if it drags" — the waterblock preset + fresh sp-solve already exercise the end-to-end sp path; a cross-cycle demo adds no coverage the gate needs. |
| **Gate δ (final)** | **PASSED** (`8848d74`) | Full web **1464/1464**, tsc clean, oxlint src rc=0, goldens **24/24 byte-identical** (`git diff 591912a -- validation/` EMPTY), module goldens 55/55; native ninja green, ctest `-E gpu` **140/140**. String-parity gates green both engines (47 strings). No-solver-constant-in-UI grep clean (only a qualitative accuracy tooltip — no numbers/formulas; the engine constants BATH_CHF_*/floors/labels/Nu are IMPORTED, not inlined). Design-file round-trip of every new control (phase/inletTemperature/bathLoop/tec) both engines. All three presets load → solve → sane (LN2 pot the α golden; dry-ice natural-convection; waterblock fresh sp-solve, mixed exit T ≈ 302.4 K). **Row caveat resolved at integration:** on this branch the waterblock's "solves" was ENGINE-path only (the deferred BLOCKER below); the native APP path was wired at integration (see the strike-through note in the DEFERRED block + the Integration δ-final/close rows) — the preset now genuinely sp-solves through `AppState::plateInput → preparePlateRun → simulatePlate` on both engines. **Second row caveat (capstone review, MAJOR 1):** the LN2 pot's "solves" was likewise ENGINE/golden-path only on the native side — the native app path built no nucleatePool SatTable (every app/CLI seam hit `BATH_TABLE_MISSING`); fixed at the capstone remediation (native `prepareBathRun` + dispatcher/gates + the golden-pinned `checkBathAppPath`), see the Capstone review section. |

### Recorded, accepted (δ-final deviations / decisions)

- **String-parity manifest GENERALIZED, not renamed (δ.2 decision — the task's "your call, record it").**
  `bathStringParity.json` now covers the β single-phase, γ TEC, and ε loop/fluid mirrored strings
  (47 total), and its source lists gained `LoadMapEditor.tsx` + `loadmap_editor.cpp`. The FILE name
  is kept (renaming it would churn the two gate imports — `bathStringParity.test.ts` and the
  `cryostudio::bath_string_parity` ctest env wiring) so ONE mechanism covers all Plate-Lab mirrored
  strings; the `_comment` records the generalized scope. Only strings that are LITERALS on both
  sides are listed (composed-with-variable readouts — e.g. the runaway note built with `kEmDash`, or
  `"cm"+kSuperscriptTwo` — stay out of the substring gate, as before).

- **TEC persistence rides the raw `load` key with NO lossiness (the D-E7-11 STOP-condition, cleared).**
  Web `sanitizeLoadMap`'s `{...source}` spread preserves the nested `tec`; native `loadMapToOjson`
  gained the explicit nested writer (the only gap — the ADL reader was γ.0's). Round-trip verified
  byte-identical both engines; no design conflict, no escalation needed.

- **The `bath_fluids.hpp` floor helpers reach the native UI via a `libs/plate/src` PRIVATE include
  on the app + panel-model tests**, the same idiom the app already uses for `libs/core/src`
  (`design_file.hpp`). No solver code is edited — the pressure-floor advisory is single-sourced from
  the engine `BATH_FLUIDS` registry rather than duplicating floor constants into the UI.

- **The waterblock preset is a SINGLE straight-through-channel (Q-E7-3 v1), a new `generateWaterblockMesh`
  generator** (the `sample.*` generators are in scope), not a reuse of the 5-bore `generateSamplePlate`.
  Its fresh sp-solve tracks the `plate-sp-waterblock` golden's physics (mixed exit T = inlet + Q/(ṁ·cp),
  geometry-independent) without being a byte claim — the golden uses the 5-bore plate; the preset is
  1-bore. `PlateDesignPreset.bath` became optional + a `channels` (single-phase) config was added.

- **δ.4 demo pairing skipped** (optional [S], plan's "skip if it drags") — recorded above.

### For the FINAL epic adversarial review to scrutinize

1. **The nested-`tec` native writer vs. the ADL writer** (`loadMapToOjson` in `app_state.cpp` vs
   `to_json(HeatSourceRect)` in `json_adapters.cpp`) — two hand-rolled tec serializers that must
   agree on field order/encoding; `design_lower_bath_test`'s TEC case pins app-path == lowerDesign,
   but a cross-check that both writers emit byte-identical `tec` JSON would be stronger.
2. **The single-phase native CLI SOLVE path** (`plate_e2e_cli.cpp`) still routes
   `input->channels.has_value()` to `prepareChannelsRun` (two-phase SatTable prep) — the sp *input
   parity* (`--check-input-vs-lower`) is correct, but a single-phase design solved through the CLI
   would build the wrong table. The sp SOLVE is covered by the golden test + the native preset test
   (synthetic table); wiring a `prepareSinglePhaseRun` into the CLI is deferred (out of δ scope, no
   gate depends on it) — flag if the epic wants CLI sp-solve.
3. **The bath result title now depends on `provenance.bathFluid`** (a new provenance field) — a bath
   solved via a path that forgets to populate it falls back to the family title ("LN2 pot" for any
   nucleatePool), which is wrong for Water/Novec. The interactive + CLI paths both set it; verify no
   third path solves a bath without provenance.
4. **`bathPressureFloorNote` / the closed-loop relabel are keyed on runtime signals** (the engine
   floor verdict; the `BATH_CONDENSER_ASSUMED` warning code) — confirm the warning code is the
   canonical closed-loop signal and cannot be suppressed while the loop is still closed.
5. **The waterblock voxelization** at the shipped dims (60×20×8 mm, dx ≤ 2 mm) classifies exactly one
   ported channel — like the pots, coarser voxels are a discretization knife-edge; the invariant test
   pins `dx \in \{1,2\}` mm only. Confirm the supported-range framing is adequate for a shipped preset.
6. **The generalized string manifest** — 47 strings, but exhaustiveness is NOT enforced (the gate
   checks listed strings appear, not that every mirrored string is listed). A newly-added mirrored
   string that a lane forgets to list ships un-gated. Consider an exhaustiveness pass at the epic gate.

### δ-final adversarial review — disposition (E7δ-final remediation)

Three lens reviews ran against `591912a..e8de223` (persistence/round-trip/byte-stability; UI mirror +
rendering semantics; regressions + spec compliance + epic-gate readiness). Remediation landed in two
commits off `e8de223`: **commit 1 `f1c9ccd`** (persistence + correctness) and **commit 2** (this doc's
commit: manifest + rendering hygiene). Engine solver sources were NOT touched; NO goldens/validation
changes (`git diff e8de223 -- validation/` empty throughout); 24/24 goldens byte-identical. Every
finding is dispositioned below.

**FOLDED (fixed this milestone):**
- **persist F3 / regress byte-stability — `bathLoop:"open"` inserted on re-save.** The loop key now
  emits strictly default⇒absent (open = default = absent), both engines (`serializeChannelsSection` /
  `channelsToOjson`); `isDefaultBathConfig` still gates the block on the loop so a closed loop persists.
  Byte-stability regression added web (`designFile.test.ts`: pre-δ-final non-default-bath OPEN design
  re-saves with no `bathLoop` key, exact bath-block key order pinned) + native (`app_state_test.cpp`).
- **ui#2 — naturalConvection + persisted `bathLoop:'closed'` refused-solve dead-end.** Coerced
  loop→open for naturalConvection at the store boundary: both sanitizers (`sanitizeChannelsUI` +
  `design_file.cpp`) AND all three derivation sites (`selectEffectiveBathSpec` / `effectiveBathSpec` /
  `design_lower`), lockstep, so the design loads runnable. Engine refusal (`BATH_LOOP_INVALID`) kept as
  the defensive backstop. Tested both engines.
- **ui#4 / regress#2 — bath title "LN2 pot" fallback mislabels Water/Novec.** The fallback is now
  FAMILY-GENERIC ("Nucleate pool" for nucleatePool; "Dry-ice bath" for naturalConvection, already
  generic), never a fluid-specific guess (`bathTitle` / `bathSelectionLabel`). New string "Nucleate
  pool" added to the string-parity manifest. Tested both engines.
- **persist F2 / regress NOTE 5 — the two native tec serializers not byte-cross-checked.**
  `design_lower_bath_test.cpp` now cross-checks `loadMapToOjson`'s nested tec bytes against the ADL
  `to_json` for a maximal `TecStageSpec`: byte-identical after canonical (sorted) ordering (a name/
  presence/value drift fails), AND the app-path insertion order is pinned (an alphabetize-regression
  that would diverge the design file from the web is caught). The two writers legitimately differ only
  in key ORDER (insertion `ojson` vs sorted `json`), each matching its own web consumer.
- **ui#3 — native `defaultTecStageSpec` hand-duplicated + un-pinned.** Moved out of the ImGui editor
  into the pure `plate_panel_model` and pinned by `plate_panel_model_test.cpp` against the web
  `tecDefaults.ts` seed `{57,66,6.4,14.4,300,3}` (a native-only edit fails loudly).
- **regress#3 — the F10 void-classification invariant was gate-test-only.** Now enforced in the PRESET
  LOAD path (`loadPlateDesignPreset`, both engines) via `presetVoidClassificationHolds` — a faithful
  per-family replica of the test invariant (bath: exactly one enclosed cavity, interior cells present,
  NO reachable exterior void; waterblock open slab: count 1 + interior cells). A preset that fails at
  the current voxel size (the pots leak exterior void at dx ≳ 2.5 mm) refuses LOUDLY with a failed
  result instead of silently seeding a wrong wetted set. Tested both engines (fails at 3 mm; clean at
  the 1 mm default).
- **ui MAJOR 1 / regress NOTE 4 — string-parity gate non-exhaustive (TEC grid + COP un-gated).** The
  7 TEC datasheet labels (`Qmax` `ΔTmax` `Imax` `Vmax` `Th_ref` `I drive` `modules`) + the `COP`
  readout added to `bathStringParity.json`. Both gate halves green. Exhaustiveness remains not
  machine-enforced — recorded as a residual limitation (below).
- **ui NOTE 5 — `TEC_UNSUPPORTED_MODE` had no results-panel framing.** A parallel note "TEC not
  applied in this cooling mode" now renders (byte-verbatim both engines, in the manifest) so a
  configured TEC on a channels/single-phase/bath plate does not silently vanish.
- **ui NOTE 6 — native TEC panel omitted the web's 8 per-field datasheet tooltips.** All 8 added to
  `loadmap_editor.cpp` byte-verbatim from `LoadMapEditor.tsx` and gated in the manifest (now mirrored
  literals on both sides).
- **ui NOTE 7 — UI keyed on hardcoded warning-code strings.** The closed-relabel / runaway /
  unsupported keys now bind to code constants: web imports `BATH_WARNING_CODES` / `TEC_WARNING_CODES`
  from the engine warnings modules; native uses `plate_warning_codes.hpp` (the engine's own code
  constants are file-static in the solver sources, unreachable from the UI) with a `results_panel_model`
  cross-check asserting each is a REGISTERED code — a rename that misses the UI fails loudly.

**RECORDED (accepted, no code change):**
- **persist NOTE F4 — native design files render integer-valued doubles as `N.0`; web writes `N`.**
  Pre-existing (already true of `power:200`, geometry) and NON-gating: within-engine save is
  idempotent, cross-engine SEMANTIC round-trip holds, and design files are not cross-engine byte-gated
  (the goldens are RESULT dumps, which carry no integer-valued doubles). δ-final adds new integer
  design-file fields (tec/sp) that inherit the asymmetry; accepted. If cross-engine design-file
  byte-identity is ever wanted, route `DesignFile::save()` through a shared JS-number dumper.
- **String-manifest exhaustiveness is still not machine-enforced.** The gate checks that each LISTED
  string appears in both engines, not that every mirrored literal is listed. The known-new δ-final gap
  (TEC grid + COP + tooltips + the two new notes) is now closed, but a future mirrored string a lane
  forgets to list still ships un-gated. An extract-and-diff exhaustiveness lint remains a candidate for
  the epic gate.

**DEFERRED-TO-INTEGRATION (not this branch's to fix — the ζ-lane dependency):**

> **✔ RESOLVED AT INTEGRATION (Part 2 of the close-out, commit after the δ-final merge).** Native
> `prepareSinglePhaseRun` ported 1:1 (solver_thread.{hpp,cpp} — INCLUDING the builder guards the
> golden-test mirror omits: range refusal, per-point row-drop, ≥4-valid floor; the contracts#1
> dedup preserved: the prep never emits SP_PROPS_RANGE); wired into `preparePlateRun`'s exhaustive
> switch (`SinglePhase → prepareSinglePhaseRun`); `PlatePrepResult` gained the `liquidTable` slot,
> plumbed through `SolverThread::doAuto` and `plate_e2e_cli.cpp` into `simulatePlate`'s 5th arg
> (the legacy explicit-SatTable `submit()` mailbox is untouched — its one caller,
> `legacy_plate_cli`, is the byte-pinned pre-sp gate and never carries an sp spec). Test per the
> plan (`solver_thread_test.cpp` `checkSinglePhaseAppPath`): the waterblock preset through the
> REAL app assembly (`AppState::loadPlateDesignPreset → plateInput → preparePlateRun →
> simulatePlate`) solves single-phase — phase singlePhase, e7-sp provenance, NO SP_PROPS_RANGE,
> mixed exit T within 0.1 K of inlet + Q/(ṁ·cp(Tin)) and within 0.5 K of the 302.4 K golden
> headline; the fallback is unchanged (unreadable fluid ⇒ null table, prep emits nothing, the
> solve degrades to E0 with EXACTLY one critical SP_PROPS_RANGE, no channels result). The block
> below is retained as the historical record.

- ~~**BLOCKER (persist F1 / regress#1) — native single-phase (waterblock) SOLVE is unwired; every native
  app/CLI path silently degrades to E0 with a critical `SP_PROPS_RANGE`.**~~ (resolved above) `SolverThread::doAuto`
  (`solver_thread.cpp:462`) and `plate_e2e_cli.cpp:173` dispatch on channels-present only, never on
  phase, and build a two-phase `SatTable`; with `phase==SinglePhase` and `liquidTable` absent,
  `simulatePlate` falls through to the E0 uniform-h solve. The web (`engine.worker.ts:46-51`) routes
  `singlePhase` to `prepareSinglePhaseRun` + a `LiquidPropTable` and is correct. **Not fixable on
  `e7/delta-final`:** the fix belongs in the native prep DISPATCHER (`preparePlateRun`), which exists
  only on `e7/zeta`/`e7/integration`, not here. Engine physics is correct and parity-gated; only the
  native app/CLI wiring is missing (a reviewer accepting web-only single-phase for this release could
  downgrade to MAJOR — the plan's mirror LAW and the Gate-δ "waterblock loads→solves→sane" row do not).
  **Resolution plan (integration-time):** port `prepareSinglePhaseRun` natively and wire it into ζ's
  `preparePlateRun` dispatcher (`channels->phase == SinglePhase ? prepareSinglePhaseRun :
  prepareChannelsRun`), building the Water `LiquidPropTable` and plumbing it through the mailbox/
  `submit` to `simulatePlate`'s 5th arg (mirror of `engine.worker.ts`). **Test:** a native app-path
  single-phase solve of the waterblock preset matches the engine-path golden physics (mixed exit
  T ≈ 302.4 K) — the ζ supercritical precedent (drive the same solve through the app path, not a
  hand-built `LiquidPropTable`). If the epic instead intends to defer native single-phase past the
  gate, δ.1/δ.2 must HIDE the native single-phase phase-selector option + the waterblock preset and the
  Gate-δ evidence row must be corrected — the gate cannot close with the row as written.

### Integration-time checklist handed to the integrator (E7δ-final → ζ/integration)

1. **BLOCKER wiring (above).** Port native `prepareSinglePhaseRun` into ζ's `preparePlateRun` 3-way
   dispatch + `LiquidPropTable` plumbing through the mailbox/`submit`/`simulatePlate` 5th arg; add the
   native app-path sp-solve test (waterblock preset ⇒ mixed exit T ≈ 302.4 K). Sites: `solver_thread.cpp`
   (`doAuto` + `doPlate`, the 4-arg `simulatePlate` calls), `plate_e2e_cli.cpp:173` (`--run-plate`),
   `solver_thread.hpp` mailbox (`std::optional<SatTable>` has no `LiquidPropTable` slot today).
2. **regress NOTE 6 — ζ `ChannelPhase 'supercritical'` merge seams.** δ-final adds these UI/store/prep
   registry-style sites the ζ supercritical value must be threaded through (none fail closed today —
   `ChannelPhase` is treated as a 2-value string/enum with `else` branches, not exhaustive):
   - **Phase-selector options (2→3):** `ChannelsCard.tsx` (`<select id="pl-ch-phase">`) + native
     `controls_panel.cpp` (the `BeginCombo("##c")` phase combo).
   - **Card field-visibility branching:** `channelsCardPresentation` `isSinglePhase`/
     `showTwoPhaseSourceFields` in `platePanelModel.ts` + `plate_panel_model.{cpp,hpp}` — supercritical
     needs its own field set (fluid = CO₂, inlet-T/P), not the two-phase `else`.
   - **Results presentation:** `channelsPresentation`/`channelTableRow` `isSinglePhase` in
     `resultsPanelModel.ts` + `results_panel_model.cpp` — supercritical exit readout.
   - **Store spec assembly:** `selectEffectiveChannelSpec` (`plateInput.ts`), native
     `effectiveChannelSpec` (`app_state.cpp`), and `lowerDesign` (`design_lower.cpp`) — all branch on
     `phase==='singlePhase'`; add the supercritical branch.
   - **String manifest:** `bathStringParity.json` (new supercritical strings).
   - **NATIVE prep dispatch (same site as the BLOCKER):** the 2-way
     `channels ? prepareChannelsRun : prepareFloodedRun` becomes 3-way
     (`prepareSinglePhaseRun` now, `prepareSupercriticalRun` at ζ) with the `LiquidPropTable`/property-
     table plumbing built for the BLOCKER.

## E7 epic close (`e7/integration`)

All six milestones (α β γ δ ε ζ) and five integration merges are on `e7/integration`; every gate
of record is green on the final tree. The native app binary is
`native/build/dev-w64devkit-full/apps/cryostudio/cryostudio.exe` (self-contained; rebuilt at the
close — not launched from the integration session).

### Final gate battery (the close tree)

| Gate | Result |
|---|---|
| web `npm test` | **1539/1539** (112 files) |
| `npx tsc -b` | clean |
| `npm run lint` | 0 first-party findings (only vendored CoolProp-submodule noise) |
| `npm run goldens:check` | **26/26** byte-match |
| `npm run goldens:modules:check` | **55/55** |
| native `ninja` (dev-w64devkit-full) | green |
| native `ctest -E gpu` | **142/142** |
| string-parity gates (web + native) | green (73-string manifest) |
| Presets/app-path sweep (named) | 9/9 — `cryostudio::{design_presets, design_lower_bath, solver_thread}` + `plate::{singlephase,supercritical}_unit` + the four family golden gates |

Preset verification: LN2 pot / dry-ice pot / waterblock load → solve → sane through the
F10-invariant-guarded load path (`cryostudio::design_presets` + the web designPresets/plateSlice
suites); the waterblock also solves single-phase through the REAL native APP path
(`checkSinglePhaseAppPath`, mixed exit T ≈ 302.4 K). Supercritical: manual sc config solved
end-to-end in the WEB app UI (waterblock geometry, phase → supercritical, 32 °C / 80 bar: solve
converged, Mixed exit T 33.1 °C, temperature exit column, EXPERIMENTAL Jackson badge + the three
SC_* warnings rendered) and through the NATIVE app path (`checkSupercriticalAppPath`, app == engine
byte-identical).

### Milestone → commit map

| Milestone | Lane head | Landed via |
|---|---|---|
| α (bath family) | `67c82c7` (post-review close) | base of every lane |
| β (single-phase waterblock) | `ba71723` | trunk of `e7/integration` |
| γ (TEC stage) | `210452f` | merge `acbd62f` + fix `93ca32f` (sp+tec seam) |
| δ-bath (store/UI/presets slice) | `269b3f5` | merge `1f9c29f` |
| ε (two-phase immersion baths) | `cc7681a` | merge `591912a` (bath 0.3.0; sanctioned provenance-only regen of `plate-tec-flooded`) |
| ζ (supercritical channels, EXPERIMENTAL) | `d6c76d8` | merge `51ec74e` + fix `63a9933` (tec×sc seam) |
| δ-final (sp UI + TEC panel + waterblock + ε.4) | `931e687` | merge `386c5af` |
| Integration Part 2 (native sp app path — the δ-final BLOCKER) | — | `faa2356` |
| Integration Part 3 (supercritical UI row) | — | `334e617` |

### Residual recorded items surviving the epic (accepted, not regressions)

- **FC-72 descoped** (ε, D-E7-23 rev.) — the dielectric registry ships Novec 649 (embedded cited
  table) + Water; FC-72 (a Fluorinert mixture, not pure n-C6F14) needs a vetted table first.
- **Q-E7-2/4/5 residuals** — per the plan's deferred-questions ledger (multi-fluid loop coupling,
  bath transient dry-out dynamics, preset asset pipeline); Q-E7-3 shipped as v1 (single-channel
  waterblock preset); Q-E7-6 shipped as pots-only (both bath geometries interior-cavity pots).
- **String-manifest non-exhaustiveness** (δ-final NOTE) — the gate proves every LISTED string
  byte-matches; an extract-and-diff exhaustiveness lint remains a candidate follow-up.
- **Native design-file number-formatting byte parity ungated** (δ regress#7 NOTE) — functional
  round-trip gated; byte-exact `JSON.stringify` vs nlohmann formatting out of scope.
- **TEC deferred compositions** — `tec` on E1/sp/sc/E4 emits critical `TEC_UNSUPPORTED_MODE`
  (composes fully on E0 + bath); the generic fold is a follow-up.
- **ε.4 `BathSpec.loop` UI reachability** *(corrected at the capstone review — the previous ledger
  entry was STALE: it claimed design_lower/app_state "does NOT yet" carry the loop key, but δ-final
  commit `1c88d37` already landed `spec.loop = Closed` in all three mirrors
  (`plateInput.ts`/`app_state.cpp`/`design_lower.cpp`), unit-tested incl. the design_lower
  closed-loop case — this doc's own δ-final row says so)*. The genuine remaining gap is UI-surface
  only: no shipping preset (and no controls-panel default) SETS a closed loop, so the implemented,
  tested carry-through is reachable only from a hand-edited design or the loop selector.
- **ζ EXPERIMENTAL framing** — supercritical stays loudly badged (SC_EXPERIMENTAL + the UI label +
  accuracy hint); Jackson deterioration is WARNED, not modeled.
- ~~sp CLI/app two-phase-prep routing~~ — **struck**: resolved at integration Part 2 (native
  `prepareSinglePhaseRun` wired; see the ζ-section strike-through).

## Capstone review (integration-authored code) — disposition

Three max-effort adversarial lenses over the integration-authored commits (`93ca32f`, `63a9933`,
`386c5af`, `faa2356`, `334e617`, `607518b`): the native-sp-port lens, the cross-feature-seams +
final-merge lens, and the supercritical-UI/store lens. **Zero findings against the merge/seam work
and the sp transliteration itself** (every refutation attempt failed — see the review records).
Findings and dispositions:

| Finding | Sev | Disposition |
|---|---|---|
| Native app path never builds the nucleatePool bath SatTable — the LN2 pot preset (and any CoolProp-fluid pot) hit critical `BATH_TABLE_MISSING` on every native app/CLI seam while web solves it (PRE-EXISTING, adjacent to the `faa2356` dispatcher) | **MAJOR** | **FIXED** (capstone commit 1): native `prepareBathRun` 1:1 port + `preparePlateRun` bath branch + `needsBathPrep` at both seams (deliberately narrow — naturalConvection/embedded fluids stay props-less so CoolProp-off dry-ice/Novec pots keep solving); repro-first (`checkBathAppPath` run against the unfixed dispatcher: 8 FAILs incl. "app prep builds the Nitrogen pool SatTable"); the fix pins the LN2 app solve COLUMN-WISE against the α golden (Tmax/TbaseAvg ±0.001 K, Rjc rel 5e-4, poolDuty/levelFraction rel 1e-3, boiloffLh/chfRatio/timeToDryS rel 5e-3) + the failure leg (exactly one `BATH_TABLE_MISSING`, no bath readouts). The Gate-δ row's "LN2 pot solves" claim is annotated (it was engine/golden-path only). |
| `buildAppLiquidPropTable` had no per-column oracle (only the exit-T headline was asserted — a μ/k column corruption would pass every gate) | MINOR | **FIXED** (capstone commit 1): `checkSinglePhaseAppPath` now drives the `plate-sp-waterblock` golden INPUT through the app prep + solve and pins Tmax/TbaseAvg (±0.001 K), Rjc/totalDP (rel 5e-4), mixedExitT (±0.001 K), and per-channel mdot/dP/**hMean** (rel 5e-4, all 5 channels) against the committed expected. Passed pre-fix (the builder is column-faithful). The bath app-path test shipped with the same discipline from the start. |
| sc accuracy tooltip + "Mass flow ṁ" label mirrored but unlisted in the string manifest | MINOR | **FIXED** (capstone commit 2): "Mass flow ṁ" added (74 strings). The sc accuracy tooltip stays OUT **as designed** — natively it is composed with `kEmDash`, and composed-with-constant strings are scoped out of the substring gate (the manifest's own header rule). |
| Epic-close residual ledger claimed design_lower/app_state "does NOT yet" carry `BathSpec.loop` — stale (δ-final `1c88d37` landed it in all three mirrors, unit-tested) | NOTE | **FIXED** (capstone commit 2): ledger entry corrected — the genuine residual is UI-surface reachability only (no shipping preset/panel default sets a closed loop). |
| Mirrored comment said `TEC_UNSUPPORTED_MODE` fires on "bath" (bath is the ONE fully-composed non-E0 mode, via TecFold) and omitted sc/E4 | NOTE | **FIXED** (capstone commit 2): all three mirrored comment sites corrected to the authoritative deferred set (E1 / single-phase / supercritical channels / E4 flooded pool) — `plate_warning_codes.hpp`, `results_panel_model.cpp`, `resultsPanelModel.ts`, same commit. |
| CLAUDE.md warning-parity bullet reads as "messages never gated" — but web golden fixtures byte-serialize message text (a message reword byte-breaks `goldens:check`); the ambiguity misled agents during the epic | NOTE | **FIXED** (capstone commit 2): the bullet now distinguishes the cross-engine parity gate (code multisets) from the web byte-goldens (full warning objects); CLAUDE.md + AGENTS.md twins, bodies verified byte-identical below the header. |
| Native prep catches `std::exception` where web distinguishes `PropsError` | NOTE | **RECORDED, accepted** — the native CoolProp backend converts every failure to `cryo::PropsError` and throws nothing else, so the divergence is unreachable; flagged for mirror-faithfulness only. |
| Native results presentation keys off the AGGREGATE `channels.phase`; web keys per-channel rows off each `channel.phase` | NOTE | **RECORDED, accepted** — benign under the uniform-phase invariant (a solve's channels all share the phase); no mixed-phase result is constructible. |
| Unknown `phase` string: design-file path coerces to twoPhase, but the PlateSimInput ADL path throws | NOTE | **RECORDED, accepted** — the ADL path is unreachable from a design load (the sanitizer coerces first); it guards hand-authored case JSON where fail-loud is correct. |

Gates after both capstone commits: web vitest full battery green, tsc clean, lint 0 first-party,
goldens **26/26** (`validation/` untouched), module goldens 55/55; native ninja green (exe
rebuilt), ctest `-E gpu` **142/142** (the bath + column-pin checks ride inside
`cryostudio::solver_thread`).

## Phase 2 (post-epic): native viz parity + demos/presets (`e7/integration`)

Two lane merges into `e7/integration` (post-capstone `92e8085`): `fix/native-platelab-viz`
(@ `f16bb61`, merge `1345373`) and `feat/demos-presets` (@ `ce62225` = `70f52a6` + `ce62225`,
merge `62c3e2e`). One conflict across both merges — `bathStringParity.json`, resolved as the
ordered UNION (**79 strings** = 74 base + lane 1's "CAD surface" + lane 2's four preset labels
with the sCO₂ U+2082 byte-preserved; webSources 8 = base ∪ {ViewportHud.tsx, designPresets.ts};
nativeSources 7 = base ∪ {plate_viewport.cpp, the `CRYO_NATIVE_UI_DIR`-relative `app_state.cpp`
escape}; lane 2's clarified `_comment` kept — the manifest-path clarification of record). Every
entry of both lanes verified byte-present; both parity gates green post-merge. Watch-items held:
the native CMakeLists carries lane 1's `cad_plan.cpp` + `cryostudio::render3d` registration
untouched by lane 2; `solver_thread_test.cpp` carries lane 2's `checkShowcasePresetAppPaths`
untouched by lane 1. `validation/` untouched by the whole phase.

**Lane 1 — native Plate Lab CAD preview + below-plate orbit.** The imported/procedural CAD surface
now renders in the native viewport (new `cad_plan.{cpp,hpp}`, `render3d` extensions,
`plate_viewport*` + `window_app` wiring) and the orbit is no longer clamped above the plate.
Recorded deviations (accepted): hidden bodies render GHOSTED, mirroring the web treatment;
orbit elevation clamps at ±88/89° vs the web's ~±90° (gimbal guard); the native-only pre-solve
viewport caption is UNGATED by the string-parity manifest (no web twin exists to mirror).

**Lane 2 — Thermetery demos + four mode-showcase presets.** Two user-authored cycle demos
registered both engines (`src/store/demos.ts` ↔ `native/libs/app/src/demos.cpp`, numbers
byte-preserved) and four design presets exercising every E7 mode family end-to-end
(`novec-immersion`, `water-vacuum-bath`, `tec-cold-plate`, `sco2-block`) in
`designPresets.ts` ↔ `app_state.cpp`, F10-guarded load paths, app-path solve tests
(`checkShowcasePresetAppPaths`) + preset/store tests both sides. Recorded deviations (accepted):
the single-stage demo carries a `HIGH_PRESSURE_RATIO` caveat (a faithful reproduction of the
user-authored operating point, not a solver defect); the TEC preset mirrors the
`plate-tec-flooded` composition, NOT `plate-tec-e0` (the e0 golden's bare box fails the
one-cavity void guard the preset load path enforces); the sCO₂ preset ships `mdot = 0.06 kg/s`
(picked by sweep so the flagship deterioration-warned regime stays demonstrable without tripping
`NO_CONVERGENCE`); lane 2 also fixed a `bathLoop` stale-carry leak in `plateSlice.ts`: the loop
key was previously NOT seeded at all by `loadPlateDesignPreset`, so a stale `'closed'` from a
previously-loaded bath design/preset carried over into the next bath preset — the fix ADDS an
unconditional `bathLoop` seed inside the bath branch of the preset load (both engines, lockstep;
sentence corrected at the demos-lens review, NOTE 4 — the earlier changelog wording described a
non-existent "re-seeded on every load" prior state).

| Item | State | Evidence |
|---|---|---|
| Merge lane 1 (`1345373`) + lane 2 (`62c3e2e`) | **DONE** | Full battery on the merged tree: web vitest **1566/1566** (lane-2's measured 1565 + the merged 79th manifest string's dynamic parity test), tsc clean, lint 0 first-party, goldens **26/26**, module goldens **55/55**, `git diff 92e8085..HEAD -- validation/` EMPTY; native ninja green (running exe killed per convention, rebuilt — not launched), ctest `-E gpu` **143/143** (142 + `cryostudio::render3d`). |

### Phase-2 viz review — disposition (1 MAJOR, 4 NOTEs)

| Finding | Sev | Disposition |
|---|---|---|
| Render key used `bodies.data()` as mesh identity — a Load-face / Center-on-origin re-derive copy-assigns into the REUSED vector buffer (empirically confirmed on w64devkit), so with surfaceCount/mode/camera/hidden unchanged pre-solve the key never changed and the CAD preview showed the STALE orientation (same-body-count re-import likewise showed the old mesh) until an orbit drag or solve | **MAJOR** | **FIXED**: `plateInputRevision` (bumped by AppState on every mesh mutation — it covers every derive path) is threaded through `PlateViewportGeometry` into the key as the CONTENT identity beside the pointer identity. `makeRenderKey` moved out of `plate_viewport.cpp`'s anonymous namespace into the ImGui-free model layer (`makePlateRenderKey`, `plate_viewport_model.{hpp,cpp}`) so the previously-untested key is now regression-pinned in `plate_viewport_model_test`: the exact defect path (same buffer + same shape + bumped revision ⇒ key changes) plus every other key member (equal-inputs identity, orbit both axes, mode, showCad, result arrival, slice, cutoff, hidden set, surface count, empty-bodies merged-mesh fallback). |
| No native `notePlateMesh` mirror (web sets `plateShowCad=true` on a NEW mesh identity); currently invisible behind three independent conditions | NOTE | **RECORDED (known parity gap, not mirrored)** — a faithful mirror needs mesh-identity tracking in the shell frame loop, which interacts with exactly the masking it is hidden behind; not the one-line twin that would justify it. The three masking conditions of record: (a) import/re-derive resets `plate.result` so post-import mode is the pre-solve preview; (b) the mode-4 preview ignores `showCad`; (c) the "CAD surface" checkbox draws only post-solve. If ANY of the three changes, add the `notePlateMesh` mirror in the same change. |
| The `--dump-3d` gate is determinism + BMP-contract only (no golden pixels) — it cannot catch splat-math reorders, and its `--cam 42 -10` silently changed effective elevation (+2 → −10) when the clamp widened, staying green | NOTE | **RECORDED + smallest honest change**: the gate's camera is now pinned to the explicitly in-range `--cam 42 33` so its rendering no longer depends on clamp semantics; the splat math itself was verified faithful by inspection (reviewer). A checked-in golden BMP/pixel-hash remains a candidate if the splat is ever meant to be byte-GATED rather than inspected. |
| DoubleSide inclusive edge rule double-blends shared triangle edges (faint deterministic seams vs three.js's fill rule) | NOTE | **RECORDED, accepted** — over-coverage only (no holes/z-fighting), deterministic; the UI is not byte-gated. |
| Overlay occlusion depth is screen-space affine (not perspective-correct), safe only at the fixed dolly | NOTE | **RECORDED, accepted** — absorbed by the depth bias at the fixed orbit distance; if dolly/zoom ever lands, both the near-plane skip and the affine depth need reworking in the same change. |

### Phase-2 demos/presets review — disposition (CLEAN: 0 BLOCKER/MAJOR/MINOR, 5 NOTEs)

The lens byte/value-verified both Thermetery demo payloads against the user's source JSONs on both
engines (0 mismatches, em-dash and field order included), confirmed the bathLoop fix correct and
lockstep-mirrored, reconstructed the manifest union against both merge parents (exact ordered
union, 79 strings, U+2082 byte-identical everywhere), and confirmed fixture neutrality. All five
NOTEs recorded-accepted:

| Finding | Sev | Disposition |
|---|---|---|
| `demos.ts` ↔ `demos.cpp` payload parity is convention-only, not machine-gated (a one-sided numeric edit inside the web test's tolerance windows would ship green) | NOTE | **RECORDED, accepted** — verified byte-identical today (field-by-field, 0 mismatches). Candidate follow-up: a cross-engine payload-parity gate or a shared fixture the native test reads. |
| Native `demos_test` pins a DUPLICATED copy of the numbers rather than referencing a shared source (a consistent-but-wrong transcription in both would pass) | NOTE | **RECORDED, accepted** — every literal verified correct against the user's source JSONs; inherent to the native half of the mirror absent a shared fixture (same candidate as above). |
| The two Thermetery cycle demos are SOLVE-gated web-side only; the `HIGH_PRESSURE_RATIO` caveat on the single-stage demo is web-asserted only (the native test validates payload, never solves) | NOTE | **RECORDED, accepted** — consistent with the pre-existing demos-1/2 pattern; the four PRESETS are solved on both engines (`checkShowcasePresetAppPaths`), so the incremental exposure is small. Candidate: a native cycle-solve smoke for the two demos asserting the same caveat. |
| The Phase-2 changelog mischaracterized the bathLoop fix ("re-seeded on every load" — a non-existent prior state; the actual prior behavior was NO seeding, with a stale `'closed'` carrying over) | NOTE | **FIXED in this docs commit** — the Lane-2 deviation sentence above now states the prior behavior accurately. |
| A bath→channels preset sequence (novec-immersion → sco2-block) serializes a stale bath block incl. `bathLoop:"closed"` into an `internalChannels` design | NOTE | **RECORDED, accepted** — benign (the effective-spec assembly gates bath keys on wettedMode+family, so the stale block is ignored on reload), symmetric across engines (no parity break), and the underlying "a channels preset doesn't reset bath keys" is pre-existing (the waterblock preset already leaves bathFamily/bathSeal set); lane 2 only adds one more ignored key. Optional follow-up: reset the other mode's keys on preset loads so a saved design carries only its own mode's block. |

### Phase-2 review verdicts — summary

Viz lens: **1 MAJOR** (stale-preview render key — **fixed** at `089964d`) + 4 NOTEs (dispositions
above). Demos/presets lens: **CLEAN** (0 BLOCKER/MAJOR/MINOR) + 5 NOTEs (dispositions above; one
was this doc's own changelog wording, corrected in this commit).

## Phase 3 (post-E5β): section-slice viewer + heat-flux streamlines (`feat/section-slice`)

Lane base `a712e7c` (e7/integration after the E5β merge; predates the γ merge — goldens gate at
26/26 on this base). Four feature commits: `a18bcd5` (web section-slice port of the user-supplied
cowork patch — `slice.ts`/`slice.test.ts` landed as-is after verifying main's
`i + nx*(j + ny*k)` contract unchanged; `SliceView.tsx` adapted; the patch's hardcoded
`.slice-grad` CSS gradient replaced with a tempColor-derived legend; the patch's `shot_slice.mjs`
verification scratch deliberately NOT landed), `01f8303` (native parity: axis selector
X · side / Y · front / Z · plan byte-verbatim + gated, pure extraction twins in
`plate_viewport_model`, same position-readout format, per-voxel hover, voids-recede; the native
slice already normalized to the whole-result range — verified, no fix needed), `61204e5` + `966c929`
(heat-flux streamline overlay both engines: pure deterministic module, `q = -k \cdot \nabla T` central/one-sided
differences, RK2 step 0.5 cell from a fixed seed lattice `\approx \min(cols,rows)/8 \geq 2`, toggle
"Heat flux streamlines" default OFF, gated). String-parity manifest 110 → 114 entries.

Recorded deviations (accepted): native panel PLACEMENT is a viewport mode, not a separate panel
(the E3 GUI-parity precedent); native default section axis is Z (plan — preserves the historical
native slice) vs web Y (front) — session-local on both sides, axis selection itself is full
parity; the old native `(i,j,k)`/`probePoint` hover readout and its deliberately-unclamped
`plateViewportProbeIndex` helper were REPLACED by the bounds-checked web-mirroring per-voxel
readout (review confirmed the removed helper had no other consumer and no data is lost); web-only
panel chrome (`Section slice` heading, pre-solve hint, range footer) and the native-only
`temperature section (blue=cool -> red=hot)` caption are ungated (no twin exists — the
viewport-mode divergence); the native overlay recomputes per frame vs the web's memoization
(efficiency only, stale-free confirmed).

### Section-slice review — disposition (0 BLOCKER, 0 MAJOR, 6 MINOR, 4 NOTE across two lenses)

| Finding | Sev | Disposition |
|---|---|---|
| math MINOR-1 — the relative `1e-6·peak` magnitude floor cannot suppress f32 storage quantization: on a near-isothermal section the peak &#124;q&#124; is itself quantization noise, so a 64×64 section isothermal to ~61 µK rendered 60 confident noise-derived streamlines | MINOR | **FIXED** (`bc24193`): absolute noise floor `STREAM_MIN_SPREAD_K` / `kStreamMinSpreadK` = **1 mK** — a section whose finite temperature spread is below it renders no streamlines at all (magRange stays measured; drawing suppressed). Rationale in both module docstrings: 1 mK ≈ 33× the f32 ULP at 300 K (3.05e-5 K), unreachable by a few-ULP noise pattern, yet below any real thermal-measurement resolution. Twin tests both engines: the reviewer's exact µK-noise scenario → 0 lines (spread asserted 0 < s < 1e-4), and a legitimately-small-but-real 10 mK gradient still renders. |
| math MINOR-2 — `materialK` is geometrically inert (`direction = -\nabla T/\lvert\nabla T\rvert`, k cancels; thresholds peak-relative; rendered intensity normalizes k away) while the docs presented it as load-bearing | MINOR | **FIXED** (`bc24193`) — decision of record: **KEEP the parameter, document honestly**. seedMag/magRange stay in true W/m² so a future magnitude readout can surface them; both docstrings now state k is geometrically inert and why. Dropping the parameter was rejected (would churn both call boundaries only to lose the honest SI magnitudes). |
| math MINOR-3 — the new pure presentation-math modules sat outside BOTH determinism grep-guard trees | MINOR | **FIXED** (`67f7cda`): web `determinismGuard.test.ts` now scans `slice.ts` + `streamlines.ts` (file-scoped — .tsx components legitimately touch browser APIs) with an existence check so a rename cannot silently drop coverage; native gains `cryostudio::determinism_guard` (reuses `DeterminismGuard.cmake` over the whole `apps/cryostudio/ui/platelab` — currently token-clean, adapters included; split to a file list if an adapter ever legitimately needs a time primitive). |
| ui MINOR-2 (+ the math lens's same gap) — no cross-engine byte gate for the hand-mirrored twins; "byte-gated later" was deferred | MINOR | **FIXED** (`67f7cda`) — later is now: shared fixture `src/ui/platelab/sliceStreamlines.parity.json` (generated from the WEB modules, the source of truth: 10×8×5 radial-hot-spot grid with f32-exact T + void wall, expected `extractSlice` output for one case per axis, expected streamline field on the y@2 section at k=390). Both engines exact-compare every number — `sliceStreamlines.parity.test.ts` (web) and `cryostudio::slice_streamlines_parity` (native, `CRYO_SLICE_PARITY_FIXTURE` env, the contactMaterials convention). Verified non-vacuous: native passes against the web-generated fixture as-is, fails on a missing fixture, and fails loudly on a 1e-13 perturbation of a single vertex. |
| ui MINOR-1 — the viewport section colorizer forked off the golden-pinned CLI `colorizePlateSlice` (different image by design: flip + void alpha) and was itself unpinned — a dropped row-flip would have shipped green | MINOR | **FIXED** (this commit): `colorizeSliceData` moved out of `plate_viewport.cpp`'s anonymous namespace into `plate_visualization.{hpp,cpp}` beside the CLI renderer and byte-pinned in `plate_visualization_test` (row flip, exact ramp bytes, void gray {89,89,102} @ alpha 90, absent-range fallback, empty-section case). The CLI divergence is recorded in the header: `colorizePlateSlice` = legacy CLI/artifact path ONLY (no flip, opaque voids), no longer representative of the viewport; NOT unified (its test pins its bytes; no golden regenerated). |
| ui MINOR-3 — the mirrored position/hover readout FORMATS (`"X = 12.5 mm · 7/20"`, `"x …, z … → …"`) are assembled from formatters + separators and structurally cannot ride the substring manifest | MINOR | **RECORDED, accepted** (this commit): the composed-readout exemption in the `bathStringParity.json` `_comment` now names these two readouts explicitly — the candidate fragments (`" = "`, `" · "`, `", "`, `" → "`) would match arbitrary code and gate nothing. Verified byte-in-parity today (od, both engines). |
| math NOTE-1 — native `clampPlateSliceIndex` comment said "Clamp+round"; the int parameter never rounds | NOTE | **FIXED** (this commit) — comment corrected, with the web-vs-native rounding difference explained (web rounds fractional input; the native type cannot carry one). |
| math NOTE-2 — the 16-stop legend gradient aliased the tempColor knots at t = 1/3, 2/3 (apex cyan/yellow muddied ≈ 0.04 on the legend bar only) | NOTE | **FIXED** (this commit) — `SLICE_GRAD_STOPS` = 24 (multiple of 3 ⇒ knots land exactly on stops; tempColor is linear between knots, so the legend now reproduces the ramp exactly). The native mode-1 slice legend remains the pre-existing `drawPlateLegend` (different implementation, knot-sampled; legends are presentation, not parity-gated — recorded). |
| ui NOTE-1 — `viz::probePoint` orphaned (last production caller was the replaced probe path); still unit-tested | NOTE | **REMOVED at `95497bd`** (user-initiated follow-up, same integration round): definition (viz.cpp), declaration (viz.hpp), and its unit-test block (viz_test.cpp — 5 checks) deleted; zero production callers coordinator-grep-verified post-merge; no web twin. Removal over keep-with-comment per coordinator decision — git history + this row are the record. Ctest suite count unchanged (viz_test is one registration). |
| ui NOTE-2 — native recomputes `extractPlateSlice` (≤3×/frame) + `computeStreamlines` per frame while the toggle is on; web memoizes | NOTE | **RECORDED, accepted** — efficiency only; the reviewer confirmed correct + stale-free (live result each frame, overlay cleared on toggle/result change). Candidate: cache keyed on (result, axis, index, k) if profiling ever cares. |

### Section-slice review verdicts — summary

Math/determinism lens: **0 BLOCKER / 0 MAJOR / 3 MINOR / 2 NOTE** — arithmetic mirror verified
expression-identical (slice walk, RK2 ladder, `floor(x+0.5)` parity choice incl. negatives,
`Math.round`≡`lround` on the non-negative seed-spacing domain, f32→double promotion, fp-contract
OFF both gated targets). UI-parity lens: **0 BLOCKER / 0 MAJOR / 3 MINOR / 2 NOTE** — all shared
literals od-verified byte-identical, provenance/hygiene clean, removed probe helper confirmed
consumer-free. All six MINORs fixed except ui MINOR-3, which is a structural manifest limitation
recorded per the review's own recommendation; remediation commits `bc24193`, `67f7cda`, plus the
FIX-4/smalls/docs commit carrying this table.
