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
| Jackson closure | `Nu = 0.0183·Re_b^0.82·Pr̄_b^0.5·(ρ_w/ρ_b)^0.3·(c̄p/cp_b)^n`, `c̄p = (h_w−h_b)/(T_w−T_b)`, `Pr̄_b = c̄p·μ_b/k_b`, three-branch n keyed on (T_b, T_w) vs Tpc — transcribed verbatim, NOT tuned. | J.D. Jackson (2002), heated-wall supercritical form; property-ratio structure Krasnoshchekov–Protopopov (1966). |
| Tpc / cp anchors (8 MPa) | `Tpc = 307.820 K`, `cp_max = 35,266 J/(kg·K)` (≈9× the 300 K far-field 3,932), `Pcrit = 7.3773 MPa`, `i_pc = 341,327 J/kg` — all command-verified against CoolProp R744 directly (fine 4096-point scan). | CoolProp v6.6 (R744), this repo's WASM + native builds. |

| Item | State | Evidence |
|---|---|---|
| ζ.0 [F] scout + contracts (web) | see commit log | `ChannelPhase` gains `'supercritical'`; `SupercriticalPropTable` (T-keyed, non-uniform: uniform base + accuracy-based deterministic Tpc-interval bisection, ≥90% cp-capture assertion — D-E7-26 rev); the six SC codes (web factories); `E7_SC_ENGINE_VERSION='e7-sc-0.1.0'` + `currentProvenanceVersions()`; `SC_SUBCRITICAL_PRESSURE` refusal in `prepareSupercriticalRun` (P ≤ Pcrit ⇒ bare result, no e7-sc provenance, no SC_EXPERIMENTAL); dispatch routed at all three guarded sites + the unguarded β checklist (channelsPrep, caseRunner materialize + provenance, worker). |
| ζ.1 [F] engine (web) | see commit log | `channels/supercritical/`: `propTable.ts` (build + refinement + capture assertion + C¹ interp), `jackson.ts` (pure closure + three-branch n), `march.ts` (enthalpy state, Δ(G²/ρ) acceleration, Tmin/Tmax + dPacc reporting), `hField.ts` (WALL-DEPENDENT Jackson field, Re<4000 laminar fallback), `couple.ts` (β-pattern damped-Picard orchestrator + the five SC honesty warnings), `version.ts`, `warnings.ts`. Unit tests: published-datapoint Jackson check, n-branch table, refinement determinism ×2, cp-capture, crossing, low-Re fallback, subcritical refusal, clamp-consistency regression. |
| ζ.2 [O] native port (1:1) + native contracts | see commit log | `native/libs/plate/{include/cryo/plate,src}/channels/supercritical/*`: scTable (EXACT build mirror with injected `ScPropsSource` — NOT a lossy test-side re-expression, the β parity#3 lesson — + `SupercriticalInterp`), jackson, march, hField (clamp-consistent wall state), flowSplit (specialized copy, the sp recorded deviation), warnings (byte-pinned toFixed/toExponential), couple. Contracts: `ChannelPhase::Supercritical` + toString/parse, `SupercriticalPropTable` struct, `E7_SC_ENGINE_VERSION`, the six codes in `warnings_registry.cpp`, `simulatePlate` scTable param + no-default-switch dispatch case. `plate::supercritical_unit` (CoolProp-free synthetic-spike fixture): build refinement/determinism/orderings, Jackson datapoint literals + n-branches + c̄p limit, hField dispatch + CLAMP-CONSISTENCY regression, march invariants, couple badges + refusal-bare-result, byte-pinned messages. Gate: native ctest `-E gpu` **136/136**; web battery **1308/1308**, tsc clean, goldens **19/19** byte-identical. |

| ζ.3 [S] golden | see commit log | `plate-sc-sco2` (R744 @ 8 MPa, T_in 305 K, ṁ 0.015 kg/s, 900 W, samplePlate — every face turbulent Jackson, bulk crossing at s = 42.5 mm of 54 mm); goldens:gen log `plate-sc-sco2: wrote` with all 19 others `skipped`; count guard 19→20; ownership `plate-sc → plate::supercritical_golden_test` (+ `golden.cpp` kKnownNativeGates/kDelegatedGatesByKind); native `supercritical_golden_test.cpp` (EXACT table-build mirror via injected CoolProp ScPropsSource, band=worker-policy provenance guard, independent Tpc argmax cross-check, cp-capture, SC_EXPERIMENTAL-present, NATIVE_GATES result-check); deterioration-risk unit fixture both engines (web smoke asserts SC_DETERIORATION_RISK on real CoolProp; native `testCoupleDispatchAndBadges`). |
| **Gate ζ (final)** | **PASSED** | Web vitest full battery + tsc clean + lint 0-new + goldens **20/20** byte (19 pre-ζ byte-frozen) + module goldens 55/55; `git diff 508b264 -- validation/golden/expected` = ONLY `plate-sc-sco2.json`; native ninja green + ctest `-E gpu` **137/137** (incl. `plate::supercritical_golden_test` parity + `cryoparity` fail-closed ownership). **Closure-SENSITIVE check** (`gate.test.ts`): engine local Jackson Nu through the REAL table vs a CoolProp-DIRECT hand evaluation at 2 stations — straddling (T_b 306 < Tpc < T_w 315): **0.101%**; below-Tpc flank (305.5/307): **0.007%** (gate < 1%). Tpc(8 MPa) pinned vs independent CoolProp argmax scans in BOTH engines' gate tests (307.82 K). cp-capture ≥ 90% asserted in-build + re-checked in the native golden test. SC_EXPERIMENTAL present on the golden, ABSENT on the SC_SUBCRITICAL_PRESSURE refusal (web smoke + native unit). Determinism double-solve = goldens:gen(write) + goldens:check(re-solve byte-compare) + the table-determinism ×2 unit tests. |

### ζ golden headline (`plate-sc-sco2`, wasm-cpu — EXPERIMENTAL)

8 MPa CO2 (P/Pcrit = 1.084), inlet **305 K** / ṁ **0.015 kg/s** / **900 W** on the 5-bore sample
plate. **Mixed exit T 308.258 K** — the bulk CROSSES Tpc = 307.83 K at **s = 42.5 mm of 54 mm**
(78.7% along each channel); energy closes (duty 900.00 W). **ΔP 29.46 Pa**, of which the
acceleration term Δ(G²/ρ) contributes ≈ **17.5 Pa (~60%)** (G = 145 kg/m²·s, ρ 656.8 → ≈424 across
the crossing — the sCO2-large term, estimated from the golden's exit state). **Peak T_w (Tmax)
1058.9 K** — the case sits ≈ 4.6× ABOVE the Zhu SBO deterioration onset (intrinsic to crossing Tpc
within 54 mm: q″/G = Δh_cross·Dh/4L), so the wall runs deterioration-hot with the Jackson h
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
| **contracts#5** — symmetric-bore golden leaves sc flowSplit asymmetric-split ungated | FOLDED — added a native sc `splitFlowSupercritical` unit fixture over unequal bores (ṁ ∝ √A discrimination + equalized common ΔP) + a symmetric control; recorded the note. |
| **contracts#7** — native toString(ChannelPhase) defaulting ternary | FOLDED — converted to an exhaustive no-default `switch` (a future 4th phase fails to compile, not mislabels). |

### Integrator flags (at-merge reconciliation — MUST address)

1. **TEC × supercritical seam (contracts#3).** This branch (off `508b264`) predates the integration's
   `TEC_UNSUPPORTED_MODE` seam (added for E1/sp/E4 composition under TEC). At merge with the E7γ TEC
   lane, add `'supercritical'` to whichever composition guard rejects sp/E4 under TEC (BOTH engines) +
   a test — otherwise a `tec` rect on a supercritical plate silently composes an undefined TEC stage
   over the Jackson solve. Integration-time only; no on-branch fix possible (no TEC types here).
2. **Native single-phase APP prep is deferred.** `preparePlateRun` routes `channels.phase ==
   'singlePhase'` through the two-phase prep (no `buildLiquidPropTable` ported to the native app), so a
   single-phase spec via the native app degrades to the uniform-h solve emitting `SP_PROPS_RANGE` — the
   pre-existing accepted β app-wiring gap, NOT a silent E0. Wiring a real native-app `prepareSinglePhaseRun`
   (build the LiquidPropTable app-side) is a later β slice; the supercritical path is fully wired.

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
