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
| γ — TEC stages | **DONE** | see [Status — γ](#status--γ-tec--peltier-stage) below |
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
| `TEC_UNSUPPORTED_MODE` (new) | `engine.test.ts` (E1 + E4) | `tec_unit_test.cpp` testUnsupportedModeE1E4 + factory pin |
