# E15 Secondary Coolant Loop — status record

Kickoff: `docs/PLAN-E15-kickoff.md` (proposed 2026-10-30, ADOPTED as recorded 2026-11-24 in the
PLAN-v2 amendment "E15 adopted; M5 built by E18 2F"; owner answered Q1–Q3 on 2026-10-30
(trailing field; constants + slopes; fixed-flow pump first); Q4 (fluid library) and Q5 (sink
order) took the recommendations; the M0 to M4 stack is on `main`). Planning branch `plan/e15-coolant-loop`, based on the E14 completion
head `37bce19` (draft PR #74). M0 to M4 have landed as stacked draft PRs #76–#80 (see the rows below; the swarm-review dispositions close the record). M5 was built on 2026-11-24 by E18 spec 2F, steps 2F.1 to 2F.6, on the E17/E18 integration branch; its web note (2F.7) is on hold and its walkthrough has not been run (see the M5 rows). Every row carries
command-verified evidence (a number read from a run on the gating box, a ctest name with
its pass line, a `cmp`/SHA result), never a lane report copied in.

Gating preconditions (recorded 2026-10-30): the CoolProp submodule is NOT checked out in this clone
(`git submodule status` → `-ba21c74f…`); every `coolprop`-labelled ctest below needs
`git submodule update --init --recursive native/third_party/CoolProp` first. Toolchain on this box:
w64devkit GCC 16.1 at `C:\cryo-toolchain` (CLAUDE.md still says `D:`), preset `dev-w64devkit-full`
with `-DCRYO_GLSLANG=OFF`; MSVC 14.51 via preset `ci-msvc`. No Node, so `gates:web` cannot run here
(no web file changes are planned, `git diff --stat -- src` EMPTY is the substitute evidence).

## Decisions

| Item | State | Evidence |
|---|---|---|
| D-E15-1 extend `plate.loop` / `PlateLoopSpec::secondary{}` (owner Q1 answered 2026-10-30: trailing field) | **M1 done** | `cryo/plate_loop.hpp` `PlateLoopSpec::secondary{}` declared last; `runPlateLoop`/`runPlateLoopWith` dispatch on `has_value()` (`plate_loop.cpp`); M1 row (i) |
| D-E15-2 `CoolantFluidSpec` → one `LiquidPropTable`; table built once at prep; CoolProp-free loop; custom = constants + slopes (owner Q2, 2026-10-30) | **M0 done** | `cryo/plate_loop.hpp` CoolantFluidSpec; `cryo/coolant_table.hpp` buildCoolantTable (cryo_props) + cryo_coolant (CoolProp-free registry/IPA/custom); M0 rows (i)–(vi) |
| D-E15-3 `Tsat` = validity ceiling for dome-less fluids; `freezeT` trailing optional | **M0 done (amended)** | `LiquidPropTable::freezeT` last; ceiling = the fluid's validity bound (recorded deviation); `remapCoolantWarnings`; M0 rows (ii), (vii) |
| D-E15-4 channels-card fluid selector; `channels.fluid` present-IFF | **M0 done** | `PlateChannelsUI::fluid`, `channelsToOjson` after `inletTemperature`, `design_file.cpp` parse, `patchCoolantFluid`; selector strings in `plate_panel_model`; M0 row (viii), `cryostudio::plate_panel_model` |
| D-E15-5 topology pump → supply → manifold → return → sink | **M1 done** | `libs/coupled/src/secondary_loop.cpp`: chillerOut → supply line → the shipped manifold (inner spec, `secondary` reset) → return line → sink; datum = authored `inlet.pressure` as the pump discharge (recorded deviation); M1 rows (ii), (v) |
| D-E15-6 lines via `singlePhaseDP` with coolant `\rho, \mu`; fixed two-pass mean state | **M1 done** | `libs/coupled/src/secondary_lines.hpp` (header-only, CoolProp-free, under the determinism-guard glob): two passes, `q = heatGain + UA(T_{amb} - \bar T)`, Re / regime / volume / mass; M1 rows (ii)–(iv), (vii) |
| D-E15-7 sinks: setpoint / evaporatorUA / fromCycle | **M3 done (all three)** | M3 `fromCycle`: the Builder's thermal Evaporator is the sink — per closure iterate `solveSystem(withThermalEvaporator(cycleSpec, T_{ret}, C), props)`, `Q_{evap}` is the sink duty, `h_{out} = h_{ret} - Q_{evap}/dot m` (`secondary_loop.cpp` + `cycle_sink.cpp`, M3 rows (i), (iv), (v)); the table floor is the prep's imposed-load `T_e` estimate minus 5 K (recorded deviation). M2 record: `SinkSpec{kind, supplyT?, UA?, Tsat?}`; all three kinds parse/persist; M1 setpoint; M2 `evaporatorUA{UA, Tsat}` = `hxHeatFlow(UA, C, T_{ret} - T_{sat})` with the secant-mean `C` and the table anchored at `T_{sat}` (`secondary_loop.cpp`, M2 rows (i)–(iii)); `fromCycle` refuses (`LOOP_SPEC_INVALID` + pinned blocker string) until M3 |
| D-E15-8 pump fixed flow (M1), curve + fixed-40 bisection (M4), pump heat opt-in (owner Q3) | **M1: fixed flow; M4: curve + pump heat** | M4: fixed-40 bisection on `\ln \dot m`, `heatToFluid` on the curve pump, `LOOP_PRESSURE_BELOW_FLOOR` (M4 rows; the M1 refusal of both is lifted for the curve). M1: `PumpSpec{kind, mdot?, volumeFlow?, a0..a2?, efficiency?, heatToFluid?}`; `volumeFlow` converted once at the table's low knot (`mdot == volumeFlow \cdot \rho_0` pinned `==`); hydraulic / shaft power reported; `curve` and `heatToFluid = true` refuse until M4 (recorded deviation); M1 row (viii) |
| D-E15-9 closure: one unknown `T_{ret}`, damped Picard + secant, cap 20, mK data-deterministic exit | **M2 done (exit tightened to 1 µK, recorded)** | M2: the unknown is `h_{ret}` (first iterate = the authored load through the sink law, then damped Picard `\omega = 0.7`, then a secant step with `\omega` halving on a growing residual, cap 20, exit `\lvert T_{ret}^{\prime} - T_{ret} \rvert < 10^{-6}` K AND duty moved < 0.1 %); `LOOP_CLOSURE_NOT_CONVERGED` returns the best iterate; `LOOP_SINK_INCAPABLE` refuses before any solve (M2 rows (ii), (iv)). M1 record:  setpoint sink ⇒ the supply state is independent of `T_{ret}` ⇒ ONE manifold evaluation IS the fixed point: `closureIterations == 1`, `closureConverged == true` pinned (`coupled::secondary_loop`, the fixture dump); the Picard / secant machinery lands with the evaporatorUA sink (M2) |
| D-E15-10 Builder coupling targets the Evaporator part; `withThermalEvaporator`; `coupled.cpp` untouched | **M3 done** | `cryo/coupled/cycle_sink.hpp` (`withThermalEvaporator`, `cycleHasThermalEvaporator`, `CycleSinkEvaluator`, `makeCycleSinkEvaluator` over the same `makeCachedProps` memo + an exact-key `(T_{ret}, C)` solve memo, `evaporatingTemperatureAtLoad`); `AppState::applySecondaryLoopToEvaporator()` writes `mediumInletT = T_{ret}`, `mediumFlowCapacity = dot m ar c_p`, never `evapDP`; `applyPlateToLoop` / `applyPlateLoopToLoop` / `coupled.cpp` / `coupled_internal.hpp` textually untouched (M3 rows (ii), (iii)); `SECONDARY_LOOP_NEEDS_THERMAL_EVAPORATOR` registered (row (iv)); the Evaporator Inspector readback rows (`evaporatorLoopReadback`, strings pinned by `cryostudio::builder_view_model`) |
| D-E15-11 design-file keys after `inlet`; sub-object all-or-nothing; patch chain; presets clear | **M1 done** | `libs/core/src/secondary_loop_json.hpp` (lines / pump / sink parse + write; fluid = M0's parser), `parseLoopConfig` / `loopToOjson` (app_state.cpp), `patchLoop` four `patch.object` slots between `inlet` and `e0Reference`; M1 row (ix) |
| D-E15-12 no bump; `(NO BUMP)` entries in `types.hpp` and `plate_loop.hpp` | **M4 done** | M4: the E15/M4 `(NO BUMP)` entries in `types.hpp` and `plate_loop.hpp` (five present-IFF result fields; PUMP_CURVE_NO_INTERSECTION and LOOP_PRESSURE_BELOW_FLOOR registered). M3: `types.hpp` E15/M0 + E15/M1 + E15/M2 + E15/M3 entries; `plate_loop.hpp` E15/M1 + E15/M2 + E15/M3 entries beside `PLATE_LOOP_ENGINE_VERSION`; `NATIVE_ENGINE_VERSION` native-0.3.0, `COUPLED_ENGINE_VERSION` coupled-0.9.0, `PLATE_LOOP_ENGINE_VERSION` plate-loop-0.1.0 unchanged; M1 row (xi) |
| D-E15-13 present-IFF `PlateLoopResult::secondary{}`; canonical dump learns it | **M4 done** | M4: `pumpOutlet` / `pumpHeatW` IFF heatToFluid, `pumpCurveDP` / `pumpCurveResidual` / `pumpCurveIterations` IFF a curve pump, written by `canonicalPlateLoopResultJson` present-IFF (the five demo SHAs unchanged). M3: `SecondaryLoopResult::cycle` (`SecondaryCycleSink{Te, Qevap, Qcond, Wcomp, COP, massFlow, cycleSolves}`) trailing optional, present IFF the sink is `fromCycle`; the three M2 fields are present on BOTH the UA and the fromCycle paths; `canonicalPlateLoopResultJson` writes `secondary.cycle` (the e2e driver pins its key set). M2: `sinkCapacityRate` / `sinkEffectiveness` / `closureResidualK` trailing optionals, present IFF the sink is `evaporatorUA` (the setpoint dump byte-frozen, M2 row (v)). M1: `SecondaryLoopResult` declared last on `PlateLoopResult`, post-assigned; present IFF the spec opted in AND validation passed (recorded deviation: absent on a refusal, partial on cancel / failure); `canonicalPlateLoop{Spec,Result}Json` learn `secondary` (`cryostudio::plate_cli_json` pins the key set); `tableHash` = the shared `liquidTableKnotHash` |
| D-E15-14 E0 stations: `Tcoolant` derived, `hCoolant` authored (boundary) | **M1 done** | the driver hands the supply state to the shipped `marchBranch`, which sets `Tcoolant = tRef` exactly as before; `hCoolant` untouched; `coupled::secondary_loop` (a) runs the real sample plate as an E0 station (Tmax 312.86350730890967 K bit-equal to the plain loop) |
| D-E15-15 loop panel sections; strings in `loop_panel_model` | not started | |
| D-E15-16 CLI flags + ctests per milestone | **M4 done** | M4: `cryostudio::plate_e2e_loop_secondary_curve` (replay, rerun, cost pin, heat, floor, shutoff and clamp arms), `coupled::secondary_loop` (m)/(n); the swarm review added the async coolant arm to `plate_e2e_coolant`, the IPA remap arm to the setpoint driver and the UA apply arm to the cycle driver. M3: `--apply-loop-to-evaporator` (apply + cycle re-solve + the seam check, exit 1 on a miss); `cryostudio::plate_e2e_loop_secondary_cycle` (iteration pin 6, replay, apply, the DX refusal arm), `coupled::secondary_loop` (l), `app::app_state` (blocker / request / apply), `cryostudio::builder_view_model` (readback strings). M2: no new flag; `cryostudio::plate_e2e_loop_secondary_ua` (iteration pin, replay, the UA → 0 refusal arm), `coupled::secondary_loop` (k). M1: no new flag (`--run-plate-loop` / `--dump-plate-loop-json` carry the `secondary` block); `coupled::secondary_loop` (inside the CoolProp guard, recorded deviation), `app::secondary_loop_config`, `cryostudio::plate_e2e_loop_secondary_setpoint`. M0: `--check-coolant-table`; `props::{incomp_table,custom_table,library_ipa}`, `cryostudio::{coolant_table_meg30,coolant_table_custom,coolant_table_ipa,plate_e2e_coolant_meg30}` |
| D-E15-17 determinism (grep guards, thread replay, table SHA in dump) | **M4 done** | M4: the new emitters live in `secondary_loop.cpp` under the `coupled::determinism_guard` glob; the curve e2e byte-replays threads 1 vs 4 and reruns bit-equal; the INCOMP in-process rerun is bitEqualF32 ((n)). M3: `cycle_sink.cpp` under the `coupled::determinism_guard` glob (no chrono / rand / threads; the two memos are result-invisible, exact-key, NaN-bypassed); `cryostudio::plate_e2e_loop_secondary_cycle` byte-replays threads 1 vs 4 with the iteration count pinned; fresh-memo rerun bit-identical (M3 row (vi)). M2: the closure is chrono- / rand-free under the same glob; `cryostudio::plate_e2e_loop_secondary_ua` byte-replays threads 1 vs 4 with the iteration count pinned (M2 rows (iv), (vi)). M1: `coupled::determinism_guard` green with `secondary_loop.cpp` + `secondary_lines.hpp` in its glob; `cryostudio::plate_e2e_loop_secondary_setpoint` byte-replays threads 1 vs 4; the result's `tableHash` is `liquidTableKnotHash` (FNV-1a 64, shared with the M0 CLI dump); M1 row (x) |
| D-E15-18 non-goals held (two-phase, transient, graph parts, web) | **M1 held** | M1: `SECONDARY_LOOP_SINGLE_PHASE_ONLY` refuses a two-phase inlet; `git diff --stat -- src` EMPTY; `coupled.cpp` / `singlePhase/*.cpp` untouched. M0: `git diff --stat -- src` EMPTY; `singlePhase/*.cpp` untouched (`git diff --stat -- native/libs/plate/src/channels/singlePhase` EMPTY) |

## M0 (α) — fluid source

Lane landed 2026-10-30 on `claude/alpha-fluid-source-698622` (worktree build `dev-w64devkit-full`,
`-DCRYO_GLSLANG=OFF`, CoolProp submodule `ba21c74f` checked out, w64devkit GCC 16.1). Every number
below was read from a run on this box; `git diff --stat -- src` is EMPTY.

| Item | State | Evidence |
|---|---|---|
| (i) absent ⇒ byte-identical table + fixture SHA matrix | **done** | `props::incomp_table` pins `buildCoolantTable({coolprop,"Water"}, 2e5, 300, 310)` `==` on every column, `Tsat` (393.36009132797182 K) and knot count (64) against a VERBATIM copy of the pre-E15 `buildAppLiquidPropTable` body carried in the test; `freezeT` absent; Ethanol likewise. `plate::singlephase_golden_test` / `plate::singlephase_unit` PASS unchanged. SHA-256 of `--open <fixture> --plate-use-sample --run-plate --dump-plate-json` BEFORE (base `18fd0cf`) and AFTER (final tree), all identical: `plate-e13-two-dies-p1` `c4c1a152…fe02` (597,286 B); `plate-e13-two-dies` `f7652811…d4f4`; `plate-e13-loop-series-e0` `d67809ed…ddae`; `plate-e13-loop-2x1` `3c22a6ec…d9b5`; `plate-e14-die-region` `aa145b72…15f7`; `plate-e14-m0-dies-channels` `15ad5e9e…64f9`; `plate-e14-six-faces` `f6ebfce2…394c`; the E14 assembly demo (`--import-stl … --check-input-vs-lower`) `41236353…0e4`; both `--dump-plate-loop-json` loop fixtures `55ba4737c2eb9b73418d18b9f91344cbd842a10d5019e8d54ced2d729fa789e0` / `43c38881cc227567cff04e32006c643dab1f566cbe6f1b1941be0e3a2d40397f`. The seven plate hashes equal the E14/M4 record. `coupled::coupled_golden` and `cpu::conduction_golden` PASS (the HEOS `stateFor` path is byte-proved). |
| (ii) `INCOMP::MEG-30%` table shape, `freezeT` realized pin | **done** | `props::incomp_table`: 64 knots, `h` ascending, `\rho` and `\mu` decreasing in T; `freezeT` REALIZED `258.57422213921586 K` (−14.58 °C), pinned at 1e-9 rel. 253 K sits below it, so the floor is clipped (`COOLANT_TABLE_CLIPPED`) and the knots cover `[T_{freeze}, 293]`; Tmax 373.15 K. ASHRAE sanity check (the kickoff asks for it against the Fundamentals "Physical Properties of Secondary Coolants" table): NOT performed — the Handbook is not on this box; the test guards the value with a 250–265 K plausibility band only, and the owner's read of the Handbook row for 30 % EG by mass is an OPEN item (see "Recorded deviations"). `cryostudio::coolant_table_meg30`: `coolant-table: ok=1 fluid=INCOMP::MEG-30% n=64 Tsat=373.14999999999998 freezeT=258.574222 warnings=1`, knot fingerprint `knotHashFnv1a64 = b9d9594223ad6f00`. At 263 K: ρ 1046.52, cp 3640.06, μ 5.44e-3, k 0.440. |
| (iii) constant custom fluid `h(T) = c_p (T - T_0)` ≤ 1e-12; exit T ≤ 1e-9 K | **done** | `props::custom_table`: closed-form `h` ≤ 1e-12 rel at all 64 knots (slopes 0 and `c_p' = 10`, `b = 0.03`); `\mu(T_0+20) = \mu_0 e^{-0.6}` ≤ 1e-12 rel at knot 20 of a 1 K grid. March primitive exit `305 K` exact (0 K). Plate-level (sample plate, 200 W, 0.005 kg/s): `T_{exit} = T_{in} + h_{mix}/c_p` to 5.7e-14 K; against the wall-side `duty` the gap is 4.5e-9 K — the SP closure's Picard residual (`duty` is extracted from the final field, `h_{mix}` from the accepted iterate), gated at 1e-7 K. Recorded, accepted. `cryostudio::coolant_table_custom`: `ok=1 fluid=const-4000 n=64 Tsat=inf freezeT=none warnings=0`, fingerprint `afc91095005af7b4`. |
| (iv) library IPA == `bath_ipa_props.cpp` knots, `freezeT == 184` | **done** | `props::library_ipa`: over [184, 300] exactly 8 knots, `ρ/μ/k/c_p ==` `cryo::plate::ipaLiquidStateAt(T_i)` at every knot, `freezeT == 184`, `Tsat == 300`, trapezoid `h ==` recomputed. `cryostudio::coolant_table_ipa`: `ok=1 fluid=IPA n=8 Tsat=300 freezeT=184.000000 warnings=0`, fingerprint `11fe6348bb3a52a1`. |
| (v) `INCOMP::Water` vs HEOS Water 0.5 % / 5 % | **done** | Realized over [275, 350] K at 2e5 Pa (identical 64-knot grids): worst rel `\rho` 3.104882e-03, `c_p` 7.202700e-03, `\mu` 1.380884e-02 (`k` 8.905133e-03, printed, not gated). PROVISIONAL bands 1e-2 / 1e-2 / 5e-2 replaced by the realized values rounded up: 3.2e-3 / 7.5e-3 / 1.4e-2 (`props::incomp_table`). Note `c_p` exceeds the kickoff's "0.5 %" guess: the INCOMP Water fit is a polynomial, not the IAPWS EOS. |
| (vi) refusals: unknown / fraction range / table invalid / clipped | **done** | `props::incomp_table`: `NoSuchBrine` ⇒ `COOLANT_FLUID_UNKNOWN`; MEG at 0.9 ⇒ `COOLANT_FRACTION_OUT_OF_RANGE` with CoolProp's own `[0, 0.6]` in the text; span above Tmax ⇒ `COOLANT_TABLE_INVALID`; HEOS unknown ⇒ silent nullopt (the SP_PROPS_RANGE dedup kept). `props::custom_table`: cp / ρ zero-crossing inside the span, a missing value, `\mu_0 \leq 0`, NaN ⇒ `COOLANT_TABLE_INVALID`; `freezeT` above the floor ⇒ `COOLANT_TABLE_CLIPPED` + table; `props::library_ipa`: band clip ⇒ `COOLANT_TABLE_CLIPPED`, span outside ⇒ `COOLANT_TABLE_INVALID`. Prep-level: an inlet at or below `freezeT` ⇒ `COOLANT_BELOW_FREEZE` (solver_thread.cpp). |
| (vii) `SP_BOILING_ONSET` vs `COOLANT_TABLE_CEILING` by kind | **done** | `cryostudio::solver_thread checkCoolantPrepAndRemap` unit-pins the remap (byte-pinned ceiling text with the parsed 541.24 K peak, `SP_HIGH_EXIT_DT` dropped, a Water prep a byte no-op); `cryostudio::plate_e2e_coolant_ceiling` runs the committed 600 W twin fixture `plate-e15-m0-meg30-ceiling.design.json` and requires exactly the ceiling code; `cryostudio::plate_e2e_coolant_meg30` asserts no `SP_BOILING_ONSET` / `SP_HIGH_EXIT_DT` on the MEG run (200 W: Tmax 368.71 K, exit 265.904 K, 2 outer iterations, no warning at all). Paired 600 W runs of the same fixture: MEG-30 % at 263.15 K ⇒ `run-plate ok=1 Tmax 578.27 K … 178 iters`, ONE `COOLANT_TABLE_CEILING` ("peak wall temperature 541.24 K crossed the fluid's property-validity ceiling T = 373.15 K"), no SP code; Water at 293.15 K ⇒ `Tmax 538.94 K … 174 iters`, ONE `SP_BOILING_ONSET` as today. |
| (viii) design file `channels.fluid` round-trip, malformed ⇒ absent | **done** | `app::app_state coolantFluidRoundTrips`: no fluid ⇒ no key; MEG emits exactly `"inletTemperature": 263.15, "fluid": {"kind": "incomp", "name": "MEG", "massFraction": 0.3}` and a second open → save is byte-identical; a custom block with `T0`, four values, four slopes, `freezeT`, `label` round-trips `==`; a block missing `cp0` and an unknown `kind` ⇒ absent with the channels block otherwise loading and the effective spec back on `"Water"`; the waterblock preset clears an authored fluid. `cryostudio::save_roundtrip` PASS (doc-preserving = fresh-build = 1 on the E0 design). |
| (ix) thread byte-replay, rerun bitEqual | **done** | Swarm review (12): `coupled::secondary_loop` (n) builds INCOMP::MEG-30% with `buildCoolantTable` twice in ONE process and solves the sample plate's single-phase channels on each — `bitEqualF32(T)`, `Tmax`, `duty`, `mixedExitTemperature` and the warnings identical (Tmax 378.79146814674436 K). `cryostudio::plate_e2e_coolant_meg30`: `--cpu-threads 1` + `CRYO_HOST_THREADS=1` vs `4`/`4` dumps `cmake -E compare_files` identical (832,108 B); `props::custom_table` rerun `duty` / `mixedExitTemperature` bit-equal; `plate_e2e_coolant.cmake` is the driver. |
| `--check-coolant-table` registered in `headless_dispatch` | **done** | `HeadlessCommand::CoolantTable` between `SlhxValidation` and `Transient`; `cryostudio::headless_dispatch` (selector + precedence) and `cryostudio::cli_options` (two operands; one ⇒ ignored) PASS; three ctests `cryostudio::coolant_table_{meg30,custom,ipa}` pin the verdict lines. |
| Adversarial review before the [F] gate | **done** | 2026-10-30 self-review + advisor pass; findings and dispositions under "Recorded deviations" below (ceiling semantics, kind-(a) `freezeT`, `SP_HIGH_EXIT_DT` suppression, library endpoints, Picard-residual gate, FNV fingerprint, `coolantLibrary` namespace). |
| Gate command green | **done** | The M0 regex `ctest -R "props::(props_parity\|sat_interp\|inlet_quality\|incomp_table\|custom_table\|library_ipa)\|plate::(singlephase_golden_test\|singlephase_unit\|system\|determinism_guard)\|app::app_state\|cryostudio::(plate_cli_json\|save_roundtrip\|headless_dispatch\|cli_options)"` plus `cryostudio::(plate_panel_model\|results_panel_model\|region_editor_model\|coolant_table_meg30\|coolant_table_custom\|coolant_table_ipa\|plate_e2e_coolant_meg30\|plate_e2e_coolant_ceiling\|solver_thread\|determinism_guard)\|coupled::coupled_golden\|cpu::conduction_golden`: first final run 25/25, final tree 27/28 — every M0-regex test PASS; the one red row is `cryostudio::solver_thread`, whose failing assertions are EXACTLY the E14-recorded pre-existing transient race pin (`checkTransientMailbox`: "race pin: the first completion is march A's" / "cancel(A) -> submit(B) leaves A CANCELLED", then ~945 s of polling; `docs/design/e14-load-placement-status.md` "transient race pin is timing-dependent"); the SAME committed source passed that test in 4.29 s inside the first final battery, and the E15 case `checkCoolantPrepAndRemap` in that binary passes (no E15 FAIL line in any run). Light preset (`dev-w64devkit`, CoolProp OFF): build exit 0; `props::custom_table`, `props::library_ipa`, `cryostudio::coolant_table_{custom,ipa}`, `cryostudio::{cli_options,headless_dispatch,headless_dispatch_e2e,plate_panel_model,results_panel_model,region_editor_model,save_roundtrip}`, `app::app_state`, `plate::{singlephase_unit,determinism_guard}` PASS; its `solver_thread` shows the same pre-existing race pin. |

## M1 (β) — closed loop, lines, fixed-flow pump, setpoint sink

Lane landed 2026-10-30 on `claude/beta-secondary-loop-f36275` (worktree cut from the M0 head
`7d1a7f1`; build `dev-w64devkit-full`, `-DCRYO_GLSLANG=OFF`, CoolProp submodule `ba21c74f`,
w64devkit GCC 16.1). Every number below was read from a run on this box; `git diff --stat -- src`
is EMPTY.

| Item | State | Evidence |
|---|---|---|
| (i) absent ⇒ byte-identical; degenerate secondary ⇒ plain-loop subtree bytes, 1 iteration | **done** | SHA-256 of `--open <fixture> --plate-use-sample --run-plate-loop --dump-plate-loop-json` BEFORE (base `7d1a7f1`, built on this box before the first edit) and AFTER (final tree), identical: `plate-e13-loop-2x1` `43c38881cc227567cff04e32006c643dab1f566cbe6f1b1941be0e3a2d40397f` (1,435,294 B), `plate-e13-loop-series-e0` `55ba4737c2eb9b73418d18b9f91344cbd842a10d5019e8d54ced2d729fa789e0` (1,189,341 B) — the M0 record's values. `coupled::secondary_loop` (a): a 1 × 2 E0 loop on the REAL sample plate (CPU conduction, synthetic constant-cp table) with `{sink setpoint 300 K == the authored inlet T, pump fixedFlow 0.05 == mdotTotal, no lines}` reproduces the plain loop's `branches` / `mixedExit` / `totalDuty` subtree field-for-field (every station state, duty, dP, `Tmax` / `TbaseAvg` / `Rjc` / iterations, the f32 field `bitEqualF32`, warnings verbatim) with `secondary.closureIterations == 1` (`==`), `closureConverged`, the plain run carrying NO `secondary` block; `runSecondaryLoop` ≡ `runPlateLoop(secondary)` bit for bit. Realized: totalDuty 400 W, Tmax 312.86350730890967 K, 2 solves. `coupled::plate_loop` PASS unchanged. |
| (ii) series exact rise with line gains ≤ 1e-9 K | **done** | `coupled::secondary_loop` (b): 1 × 1 E0 station, `Q = 200` W, `\dot m = 0.05`, `c_p = 4000`, supply line 6 m / 12 mm with `q_{gain} = 40` W, return line with 80 W: `T_{sup} - T_{set} = 0.2` K and `T_{ret} - T_{sup} = 1.4` K both within 1e-9 K (realized `T_{sup}` 300.20000000000005, `T_{ret}` 301.59999999999997); `sinkDuty = Q + q_{sup} + q_{ret} = 320` W to 1e-9 rel; the authored gains ride back verbatim. |
| (iii) line ΔP == `singlePhaseDP` 1e-12; hand Darcy 2 % | **done** | (c): at `Re = 10^5` (`\dot m = 0.94247779607693782` kg/s in 12 mm, `\mu = 10^{-3}`), `lineDrops.supply` == `singlePhaseDP(\dot m, line, \rho(\bar T), \mu(\bar T))` recomputed in the test at the reported `lineMeanTemperature` to 1e-12 rel; realized 322947.9645293575 Pa vs hand Darcy–Weisbach with a 30-iteration Colebrook `f = 0.018639607130237337` giving 323604.29045550927 Pa — 0.20 % apart (gated 2 %); the reported `Re` is `10^5` to 1e-9 rel; no `LINE_LAMINAR`. |
| (iv) inventory `==` | **done** | (d): a 1 × 2 channels-mock loop (two channels of 1.5e-5 and 2.5e-5 m³ per station) reports `plateVolume == \sum` station channel volumes (`==`, 8e-5 m³), `lineVolume == V_{sup} + V_{ret}` (`==`), and `totalMass == \rho_{sup} V_{sup} + \rho_{ret} V_{ret} + \rho_{plate} V_{plate}` (`==`, every ρ read back through `LiquidInterp` at the reported mean states; the constant-density table interpolates to exactly 1000). |
| (v) manifold pressure == pump datum − supply drop | **done** | (b): `pumpDischargeP == inlet.pressure` (3e5), station 1's `inlet.pressure == pumpDischargeP - lineDrops.supply` EXACTLY, `supply.pressure` is that value, `pumpDP == \Delta P_{sup} + dP_{common} + \Delta P_{ret}`, `ret.pressure == chillerOut.pressure == pumpDischargeP - pumpDP` (`==`). |
| (vi) freeze margin warn / refuse | **done** | (i) on the REAL `INCOMP::MEG-30%` table (`freezeT` realized `258.57422213921586` K, the M0 pin): setpoint `T_{freeze} + 3` ⇒ `ok`, exactly ONE `COOLANT_FREEZE_MARGIN`, `freezeMarginK == 3.0` to 1e-9, `freezeT` carried; setpoint `== T_{freeze}` ⇒ `ok == false`, exactly ONE `COOLANT_BELOW_FREEZE`, `plateSolves == 0` (refused before any solve); `T_{freeze} + 8` ⇒ no margin row. The same refusal on a hand-built table (`freezeT` 300 K) in (g). Prep-level (solver_thread.cpp): a setpoint at or below `freezeT` refuses with `COOLANT_BELOW_FREEZE` as the FIRST row (the −15 °C demo below). |
| (vii) laminar disclosure on MPG, none on Water | **done** | (j): `INCOMP::MPG-40%` at 253 K, 2 × 6 m of 12 mm at 0.05 kg/s ⇒ `Re_{sup} = 114.12034043506009` (< 2300), both lines `laminar`, exactly TWO `LINE_LAMINAR` rows, `\Delta P_{sup}` 26104.308295800329 Pa (and a 0.418 K freeze margin ⇒ `COOLANT_FREEZE_MARGIN`); HEOS Water at 293.15 K, same lines ⇒ `Re_{sup} = 5296.8710969963577` (turbulent), no `LINE_LAMINAR`, no `freezeT` (the M0 kind-(a) deviation). |
| (viii) cancel + failure shapes | **done** | (f): a cancel polled before station 2 of a 1 × 3 loop ⇒ `cancelled == true`, `ok == false`, `error == "cancelled"`, `plateSolves == 1`, ONE station retained, `secondary` present with the supply line evaluated (`lineDrops.supply > 0`, `lineHeatGain.supply == 40`), `closureConverged == false`, nothing downstream booked; a station failure ⇒ `error` `b1/b1s2: boom`, `plateSolves == 2`, one `LOOP_STATION_FAILED`, `secondary` present, `closureConverged == false`. (g) refusals (two-phase inlet ⇒ `SECONDARY_LOOP_SINGLE_PHASE_ONLY`; no table ⇒ `LOOP_TABLE_MISSING`; evaporatorUA / fromCycle sinks, no `supplyT`, pump curve, `heatToFluid`, `mdot = 0`, a line without a diameter, `uaAmbient` without `tAmbient` ⇒ `LOOP_SPEC_INVALID`) all `plateSolves == 0`, `secondary` ABSENT. (h): `volumeFlow` 1e-4 m³/s ⇒ `mdot == 10^{-4} \cdot \rho_0` (`==`), the manifold ran at it, `pumpShaftW == pumpHydraulicW / 0.5`; no pump block ⇒ the authored ṁ; an ambient-UA line gains `UA (T_{amb} - \bar T)` with `\bar T` the pass-1 mean (1e-9). |
| (ix) design-file round-trip, sub-object rule, presets, stale clear | **done** | `app::secondary_loop_config`: the loop block's key order is `enabled/branches/stationsPerBranch/inlet/fluid/lines/pump/sink/e0Reference`; `fluid` is the M0 shape; `lines{supply{length, innerDiameter, bendCount, heatGain}, return{length, innerDiameter, uaAmbient, tAmbient}}` (`bendCount` present-IFF non-zero); `pump{kind, volumeFlow, efficiency}`; `sink{kind, supplyT}`; the manual inlet keys persist; reload adopts every value `==` and re-serializes byte-identically; `curve` / `heatToFluid: true` / `evaporatorUA{UA, Tsat}` persist for the later milestones. Sub-object rule: an unknown pump kind, a non-positive diameter, `uaAmbient` without `tAmbient`, a non-numeric member, an unknown sink kind, a non-boolean `heatToFluid` each drop THAT sub-object only (fluid and sink adopt beside a dropped pump). A loop design without the keys clears stale `fluid/lines/pump/sink`; `loadPlateDesignPreset("waterblock")` clears the block. Document-preserving patch: a foreign `zzForeign` member survives, an edited `supplyT` and a newly authored `pump` are written with `pump` INSERTED before `sink` at the serializer's anchor. `app::app_state` PASS unchanged (the shipped blocker strings and order). |
| (x) thread byte-replay, rerun, `coupled::determinism_guard` | **done** | `cryostudio::plate_e2e_loop_secondary_setpoint`: `CRYO_HOST_THREADS=1 --cpu-threads 1` vs `4 / 4` dumps `cmake -E compare_files` identical; the dump carries `"secondary"`, `"closureIterations":1[,}]`, `"closureConverged":true`, `"fluid":"IPA"`, `"freezeT":184.0`, exactly `COOLANT_TABLE_CEILING` on the station and no `SP_BOILING_ONSET` / `SP_HIGH_EXIT_DT` / freeze row; the refusal arm runs the same design at 184 K and requires the `COOLANT_BELOW_FREEZE` text first. `coupled::secondary_loop` (a): a rerun with a fresh backend and fresh tables is bit-identical on the subtree AND every `secondary` field. `coupled::determinism_guard` PASS (`secondary_loop.cpp` + `secondary_lines.hpp` scanned). |
| (xi) `(NO BUMP)` entries present | **done** | `cryo/plate_loop.hpp` (beside `PLATE_LOOP_ENGINE_VERSION`) and `cryo/types.hpp` (after the E15/M0 entry) carry the E15/M1 `(NO BUMP)` entries; `NATIVE_ENGINE_VERSION` native-0.3.0, `COUPLED_ENGINE_VERSION` coupled-0.9.0, `PLATE_LOOP_ENGINE_VERSION` plate-loop-0.1.0 unchanged. |
| Adversarial review before the [F] gate | **done** | 2026-10-30 advisor pass before coding + a fresh-agent adversarial review of the diff (ten findings, all fixed or recorded — see "Review findings" under "Recorded deviations" (M1)); the gate re-ran green after the fixes and both committed loop-fixture SHAs re-read unchanged. |
| Gate command green | **done** | `ctest -R "coupled::(secondary_loop\|plate_loop\|plate_loop_split\|determinism_guard)\|app::(app_state\|plate_loop_config\|secondary_loop_config)\|cryostudio::(plate_e2e_loop\|plate_cli_json\|cli_options\|headless_dispatch\|save_roundtrip)"` on the final tree: **15/15 PASS** (final run after `e3f1a67`: `coupled::plate_loop` 8.84 s, `coupled::secondary_loop` 0.13 s, `coupled::determinism_guard`, `coupled::plate_loop_split`, `app::app_state`, `app::plate_loop_config`, `app::secondary_loop_config`, `cryostudio::cli_options`, `cryostudio::headless_dispatch`, `cryostudio::headless_dispatch_e2e`, `cryostudio::plate_cli_json`, `cryostudio::save_roundtrip`, `cryostudio::plate_e2e_loop_parallel` 4.84 s, `cryostudio::plate_e2e_loop_series` 0.14 s, `cryostudio::plate_e2e_loop_secondary_setpoint` 0.13 s; total 14.21 s) + both loop-fixture SHAs unchanged (row (i)). `cryostudio::solver_thread` is outside the regex (its pre-existing transient race pin is the E14/M0 record). |
| Demo numbers recorded (MEG 30 %, 20 L/min, 2 × 6 m, −15 °C) | **superseded** (IPA, owner decision; see "Demo retarget" below) | Owner decision 2026-10-30 (relayed): *"Let's just use IPA for the ease of mind so that freeze point isn't a blocker for the demo."* Fixture `plate-e15-loop-secondary-setpoint.design.json` (the M0 channels plate, 200 W of bodies, 1 × 1, library `IPA`, `volumeFlow` 3.3333e-4 m³/s, 2 × 6 m of 12 mm line, setpoint 258.15 K = −15 °C): `run-plate-loop ok=1 stations=1 dPCommon 5369.2 Pa totalDuty 200.0 W split it=0 solves=1`, dump SHA-256 `4626f253493d26f0f1ab3a80ed2456a324e5b19fa8f904049828e55e30a27a43` (834,294 B). `secondary`: `mdot` 0.27318216666666667 kg/s (20 L/min at the setpoint density 819.55 kg/m³), supply 258.15 K at 126597.73 Pa, return 258.46712044293554 K at 48029.23 Pa (`== chillerOut.pressure`), `sinkDuty` 199.99999227812253 W, `lineDrops` supply 73402.2702124745 / return 73199.31544603163 Pa, `dPCommon` 5369.182387545741 Pa, `pumpDP` 151970.76804605187 Pa, `pumpHydraulicW` 50.65692268201729 W, `Re` 3842.20 / 3881.35 (turbulent — above 2300, no `LINE_LAMINAR`), inventory line 1.3571680263507906e-3 m³ + plate 5.6e-6 m³ = 1.1166594543956383 kg, `freezeT` 184 K, `freezeMarginK` 74.15 (no freeze row), `closureIterations` 1, `closureConverged` true, `tableHash` `bff2b854bd1e9dbd`. The station's wall reaches Tmax 516.3704139738787 K (IPA's `k`/`c_p` give a far lower channel `h` than the brine): it crosses the library table's 300 K validity ceiling and the station carries exactly ONE `COOLANT_TABLE_CEILING` ("peak wall temperature 504.05 K crossed the fluid's property-validity ceiling T = 300.00 K"), the M0 remap now applied to loop stations (`remapLoopCoolantWarnings`); no `SP_BOILING_ONSET` / `SP_HIGH_EXIT_DT` leak. The earlier MEG-30 % run at −10 °C (263.15 K; supply 263.15 K, return 263.308 K, line ΔP 83265 / 83097 Pa, `dPCommon` 8274.4 Pa, `pumpDP` 174637 Pa, 58.21 W, Re 5693 / 5733, 1.4275 kg, freeze margin 4.576 K ⇒ `COOLANT_FREEZE_MARGIN`, Tmax 326.47 K) and the MEG −15 °C refusal (`COOLANT_BELOW_FREEZE` first, exit 1) stay recorded as the freeze-guard evidence; the MEG refusal is pinned in `coupled::secondary_loop` (i). |

## M2 (γ) — evaporator-UA sink, closure

Lane landed 2026-10-30 on `claude/e15-m2-ua-sink-9da5a8` (worktree cut from the M1 head
`6912a5d`; build `dev-w64devkit-full`, `-DCRYO_GLSLANG=OFF`, CoolProp submodule `ba21c74f`,
w64devkit GCC 16.1). Every number below was read from a run on this box; `git diff --stat -- src`
is EMPTY. Pump heat (`heatToFluid`) stays refused until M4, so `W_{pump,fluid} = 0` in every
energy-closure row.

| Item | State | Evidence |
|---|---|---|
| (i) sink law 1e-9; energy closure 1e-6 | **done** | `coupled::secondary_loop` (k)(i): 1 × 1 E0 station, 200 W, `\dot m = 0.05`, `c_p = 4000`, `UA = 100` W/K, `T_{sat} = 300` K, lines 40 W / 80 W: on the REPORTED values `\lvert sinkDuty - (1 - e^{-UA/C})\,C\,(T_{ret} - T_{sat}) \rvert \leq 10^{-9}\,sinkDuty` with `C = sinkCapacityRate` (realized `C = 199.99999999999858`, `\varepsilon = 0.39346934028736869`), `sinkDuty = totalDuty + \sum q_{gain} = 320` W to 1e-6 rel, `T_{ret} - T_{sat} = Q_{tot}/(\varepsilon C) = 4.0663905320589` K and `T_{out} - T_{sat} = (1 - \varepsilon)(T_{ret} - T_{sat})` both to 1e-9 K, `closureIterations == 1` (the authored-load first iterate IS the fixed point; residual 7.3e-15 K), `plateSolves == 1`. (k)(i′): the station books 1.5× its authored power ⇒ guess + damped Picard + ONE secant step: `closureIterations == 3` (`==`), `plateSolves == 3`, the fixed point is the realized 300 W, residual 1.5e-14 K. (k)(ii) on the REAL sample plate: the law holds to 1e-9 at `UA = 10^{12}`. Demo (below): law vs ledger agree to the 8.5e-14 K residual. |
| (ii) `UA → ∞` ≡ setpoint ≤ 1e-6 K; `UA → 0` refuses | **done** | (k)(ii): a 1 × 2 E0 loop on the REAL sample plate (CPU conduction) with `evaporatorUA{UA = 10^{12}, T_{sat} = 300}` vs `setpoint{300}`: `T_{sup}` and `T_{ret}` equal within 1e-6 K — realized BIT FOR BIT (`sameLoopSubtree` on `branches` / `mixedExit` / `totalDuty`, `chillerOut` ON the anchor: `T = T_{sat}` verbatim, `h = inlet.enthalpy`, `\varepsilon == 1`, no `LOOP_TABLE_RANGE`), `closureIterations == 1`, realized `T_{ret} = 302` K, 400 W, 2 solves. `UA = 0` and `UA = 10^{-9}` refuse with `LOOP_SINK_INCAPABLE` (`plateSolves == 0`, `secondary` ABSENT, `ok == false`); the capability arm: 10 kW through 100 W/K at 0.05 kg/s needs `T_{ret} - T_{sat} = 254` K past the 350 K table top ⇒ refused before any solve. CLI: `cryostudio::plate_e2e_loop_secondary_ua` runs the demo design at `UA = 10^{-6}` W/K ⇒ exit 1, `loop degraded (ok=0 critical=1)`, `LOOP_SINK_INCAPABLE` the FIRST warning row ("… rejects at most 4.885e-05 W with the return at the table ceiling 300 K, below the authored load 200 W"), `plateSolves` 0, no `secondary` block. |
| (iii) monotonicity in `UA` and `\dot m` | **done** | (k)(iii) on the realized values (E0 200 W + 40/80 W lines): `UA` 100 → 200 W/K at 0.05 kg/s lowers `T_{sup}` 302.66639053205887 → 301.13116273099098 K (strict); `\dot m` 0.05 → 0.10 kg/s at `UA = 100` lowers `T_{ret} - T_{sup}` 1.4000000000000341 → 0.69999999999998863 K (strict). |
| (iv) iteration count realized `==` pin; stiff case hits cap | **done** | Demo: `closureIterations == 3` pinned in `cryostudio::plate_e2e_loop_secondary_ua` (`-DEXPECT_ITER=3`, regex `"closureIterations":3[,}]`), bit-stable across reruns and `CRYO_HOST_THREADS=1 --cpu-threads 1` vs `4 / 4` (the two dumps `compare_files` identical). Realized residual ladder on the real plate: about 1.74 mK after the authored-load estimate and 0.70 mK after the damped Picard step (traced once with a temporary print BEFORE the review follow-ups `dbc06b2` changed the outlet form and the residual definition — three figures only, not re-read on the final tree), then 8.526512829121202e-14 K after the secant step (the final tree's committed dump value, `closureResidualK`) (the plate's duty is independent of its inlet temperature to 2e-11 W, so the map is affine in `h` and the secant lands at round-off). The cap case (k)(iv): a station booking 1000 W while its inlet is below 304 K and 200 W above it has NO fixed point (`T_{sup}^* = 307.7` K on the 1000 W branch, 301.5 K on the 200 W branch, each on the wrong side of the threshold) ⇒ exactly 20 evaluations, `plateSolves == 20`, `closureConverged == false`, ONE `LOOP_CLOSURE_NOT_CONVERGED`, `ok` true, the BEST iterate returned (realized `closureResidualK = 2.8982858471953441` K, `T_{ret} = 308.23977992973209` K, 1000 W) with its ledger closed (`sinkDuty == totalDuty` to 1e-9), rerun bit-identical. |
| (v) setpoint fixture bytes unchanged | **done** | SHA-256 of `--open <fixture> --plate-use-sample --run-plate-loop --cpu-threads 1 --dump-plate-loop-json` BEFORE (the M1 head `6912a5d`, the sibling worktree's build) and AFTER (final tree): `plate-e15-loop-secondary-setpoint` `4626f253493d26f0f1ab3a80ed2456a324e5b19fa8f904049828e55e30a27a43` (834,294 B), `plate-e13-loop-2x1` `43c38881cc227567cff04e32006c643dab1f566cbe6f1b1941be0e3a2d40397f` (1,435,294 B), `plate-e13-loop-series-e0` `55ba4737c2eb9b73418d18b9f91344cbd842a10d5019e8d54ced2d729fa789e0` (1,189,341 B) — all three identical to the M1 record. The setpoint path runs the M1 arithmetic in the M1 order through the shared `evaluateLoopOnce` / `finishLoop` helpers; the three new result fields are `std::optional`, post-assigned on the UA path only, so the setpoint dump carries no new key. `cryostudio::plate_e2e_loop_secondary_setpoint` PASS unchanged (`"closureIterations":1`). |
| (vi) replay / rerun | **done** | `cryostudio::plate_e2e_loop_secondary_ua`: threads 1 vs 4 dumps byte-identical (the UA fixture's SHA `b8fd61e4d48bd2aae0007d0186df3b99248456e2b0ee5f5e676f336d3f583e92`, 834,751 B); (k)(ii), (k)(iv) and the pinned-ceiling (k)(iv′) (authored 3000 W, booked 5000 W: 20 evaluations, NOT converged, `LOOP_TABLE_RANGE`, best residual 5.3265329856316672 K — review finding 1): reruns bit-identical on the subtree, every `secondary` field and the three UA fields; `coupled::determinism_guard` PASS (`secondary_loop.cpp` still under its glob; the closure uses no chrono / rand / threads). |
| Adversarial review before the [F] gate | **done** | 2026-10-30 advisor pass before coding (the enthalpy-space iterate, the secant-mean `C`, the optional fields, the discontinuous-load cap case all adopted) + a fresh-agent adversarial review of the diff — see "Review findings" under "Recorded deviations" (M2); the gate re-ran green after the fixes and the three M1 SHAs re-read unchanged. |
| Gate command green | **done** | `ctest -R "coupled::(secondary_loop\|determinism_guard)\|cryostudio::plate_e2e_loop_secondary_ua"` **3/3 PASS** (0.49 s) and the M1 regex `ctest -R "coupled::(secondary_loop\|plate_loop\|plate_loop_split\|determinism_guard)\|app::(app_state\|plate_loop_config\|secondary_loop_config)\|cryostudio::(plate_e2e_loop\|plate_cli_json\|cli_options\|headless_dispatch\|save_roundtrip)"` (which now includes the UA e2e) **16/16 PASS** on the final tree + the three loop-fixture SHAs unchanged (row (v)). `cryostudio::solver_thread` is outside both regexes (its pre-existing transient race pin is the E14/M0 record). |
| Demo numbers recorded (the M1 loop, 1.2 kW/K evaporator at −22 °C) | **superseded** (IPA; see "Demo retarget" below) | Fixture `plate-e15-loop-secondary-ua.design.json` (the M1 IPA loop: 200 W of bodies, 1 × 1, library `IPA`, `volumeFlow` 3.3333e-4 m³/s, 2 × 6 m of 12 mm line; sink `evaporatorUA{UA 1200 W/K, Tsat 251.15 K}`): `run-plate-loop ok=1 stations=1 dPCommon 5740.4 Pa totalDuty 200.0 W split it=0 solves=3`. `secondary`: **supply 251.2045347107852 K (−21.945 °C), return 251.52658639562114 K (−21.623 °C), closureIterations 3**, `closureResidualK` 8.526512829121202e-14 K, `sinkCapacityRate` 621.018335354124 W/K (`\dot m = 0.2752588333333333` kg/s — 20 L/min at the 251.15 K density 825.78 kg/m³ — times the secant-mean `c_p` 2256.1 J/(kg·K)), `sinkEffectiveness` 0.8551867209774946 (`NTU = 1.93`), `sinkDuty` 200.00000121484445 W (`== totalDuty`; the law `\varepsilon C (T_{ret} - T_{sat})` reproduces it to the residual), chillerOut = supply (no supply-line gain) at 39165.68 Pa, `lineDrops` 77562.90 / 77531.06 Pa, `pumpDP` 160834.32 Pa, `pumpHydraulicW` 53.61 W, Re 3170.8 / 3197.6 (turbulent), inventory 1.1250803655754773 kg, `freezeT` 184 K, `freezeMarginK` 67.20, `tableHash` `3a41fb3b8fa2eee4`. **Known demo limitation (carried from M1, kept honest):** IPA's low `k` / `c_p` leave the 200 W plate wall at `Tmax` 515.7813468986903 K, above IPA's 355 K boiling point and the library table's 300 K validity ceiling, so the station carries exactly ONE `COOLANT_TABLE_CEILING` ("peak wall temperature 503.45 K crossed the fluid's property-validity ceiling T = 300.00 K") — the fluid-property model boundary D-E15-3 names, disclosed on the station and asserted PRESENT by the e2e driver, never hidden. The loop-side numbers (supply / return / sink) sit inside the table band. |

## M3 (δ) — Builder coupling

Lane landed 2026-10-30 on `claude/e15-m3-evap-couple-c5cd97` (worktree cut from the M2 head
`ea4a78b`; build `dev-w64devkit-full`, `-DCRYO_GLSLANG=OFF`, CoolProp submodule `ba21c74f`,
w64devkit GCC 16.1). Every number below was read from a run on this box; `git diff --stat -- src`
is EMPTY. The sink is the Builder's thermal Evaporator part: per closure iterate the cycle is
re-solved with `withThermalEvaporator(cycleSpec, T_{ret}, C)` (the thermal sibling of
`withImposedLoad`, NEW `libs/coupled/src/cycle_sink.cpp`) and the cold loop's realized `Q_{evap}`
is the sink duty (`h_{out} = h_{ret} - Q_{evap}/\dot m`). Pump heat and the pump curve stay at M4.

| Item | State | Evidence |
|---|---|---|
| (i) energy invariant across the seam ±0.2 % | **done** | `coupled::secondary_loop` (l) real arm — the demo chiller (R404A, 3 cm³/rev at 2900 rpm, air condenser 120 W/K at 298.15 K, thermal Evaporator `UA = 150` W/K, 7 K TXV) on the IPA loop with an injected E0 station (200 W), `\dot m = 0.27641` kg/s: `Q_{evap,cycle} = 200.00006377437097` W vs `sinkDuty = 200.0000012…` W (3.1e-7 relative, gate 2e-3); `Q_{cond} = 270.93794061693802` W vs `Q_{evap} + W_{comp}(1 - 0.1) = 200.0000546 + 0.9 \times 78.819861751339971 = 270.93793…` (realized 0.0 to the printed digits, gate 2e-3; no lines ⇒ `heatGain_{suction} = 0`). CLI (`cryostudio::plate_e2e_loop_secondary_cycle`, `--apply-loop-to-evaporator`): after the apply and the cycle re-solve on the PATCHED graph `Qevap=200.00006412310702 W sinkDuty=200.00000121971686 W seam=3.145e-07 OK ledger=2.098e-16 OK` (the CLI exits 1 past 0.2 %; the "OK" tokens are asserted by the driver). Synthetic (l-b): a floating-`T_e` analytic cycle closes `Q_{evap} = sinkDuty = totalDuty + q_{gain}` to 1e-9 and `Q_{cond} = Q_{evap} + 0.9\,W_{comp}` on the readout. |
| (ii) apply writes Evaporator node `==`; coldplate untouched | **done** | `app::app_state` `applySecondaryLoopToEvaporatorBranches`: on a chiller graph plus a stray cold-plate node, `applySecondaryLoopToEvaporator()` writes `mediumInletT == ret.temperature` and `mediumFlowCapacity == sinkCapacityRate` EXACTLY (the test's synthetic result: 253.09057214463661 K, 618.39631361439217 W/K), keeps the part's `UA`, leaves the cold-plate node's `Q` / `evapDP` / `linkedToPlateLab` / `flooded` untouched, sets `cycleStale` (via `updateNodeData`). Refusals pinned verbatim: "No secondary-loop result to apply — run the loop with a sink first." (no result / a plain loop result), "The secondary-loop result carries no evaporator capacity rate — run the loop with an evaporator-UA or from-cycle sink to convergence first." (a setpoint result; an unconverged closure), "The graph has no evaporator part to receive the loop results." / "Multiple evaporator parts in the graph — apply the values manually." (the `applyPlateToLoop` shape). CLI: `plate-e2e: apply-loop-to-evaporator ok mediumInletT=253.09056394125849 K mediumFlowCapacity=618.42917943167924 W/K cycleStale=1` (the e2e driver asserts the line). |
| (iii) seven plate-coupled goldens byte-frozen; `coupled.cpp` diff EMPTY | **done** | `git diff --stat ea4a78b -- native/libs/coupled/src/coupled.cpp native/libs/coupled/src/coupled_internal.hpp` EMPTY (0 lines; `cycle_sink.cpp` INCLUDES `coupled_internal.hpp` read-only for `kColdLoopIndex` / `withImposedLoad`). `coupled::coupled_golden` PASS (8.57 s) and `coupled::coupled_parallel` PASS (14.47 s) unchanged on the final tree. The four committed loop-fixture dumps re-read BYTE-IDENTICAL to the M2 record on the final tree (`--plate-use-sample --run-plate-loop --cpu-threads 1 --dump-plate-loop-json`, `CRYO_HOST_THREADS=1`): setpoint `4626f253493d26f0f1ab3a80ed2456a324e5b19fa8f904049828e55e30a27a43` (834,294 B), UA `b8fd61e4d48bd2aae0007d0186df3b99248456e2b0ee5f5e676f336d3f583e92` (834,751 B), 2x1 `43c38881cc227567cff04e32006c643dab1f566cbe6f1b1941be0e3a2d40397f` (1,435,294 B), series-e0 `55ba4737c2eb9b73418d18b9f91344cbd842a10d5019e8d54ced2d729fa789e0` (1,189,341 B) — the UA closure body was restructured around a per-kind sink evaluation with the UA expressions textually unchanged in the same order, and the UA SHA is the byte proof. |
| (iv) refusals pinned | **done** | DX cold plate as the absorber: the ENGINE door `runSecondaryLoop(spec, tables, cycleSpec, props)` refuses with `SECONDARY_LOOP_NEEDS_THERMAL_EVAPORATOR`{crit}, `ok == false`, `plateSolves == 0`, `secondary` ABSENT (`coupled::secondary_loop` (l) real (iv)); the APP blocker names the code in its string, pinned in `app::app_state`: "from-cycle sink needs a thermal Evaporator part as the cold loop's heat absorber (SECONDARY_LOOP_NEEDS_THERMAL_EVAPORATOR) — the absorber is a DX cold plate; swap it for an Evaporator, or pick the setpoint or evaporator-UA sink"; the e2e driver swaps the fixture's Evaporator for a cold plate and asserts that stderr line with NO dump written. No solved cycle ⇒ "from-cycle sink needs a solved cycle — solve the Builder cycle first (or pick the setpoint or evaporator-UA sink)" (pinned in `app::app_state` and `app::secondary_loop_config`, which pinned the M1 "lands in E15/M3" string until now); a graph that does not compile ⇒ "from-cycle sink: the Builder graph does not compile — fix the graph first". Engine: a fromCycle spec reaching a door WITHOUT a cycle evaluator ⇒ `LOOP_SPEC_INVALID`; a cycle that does not solve at the FIRST iterate ⇒ `LOOP_SINK_INCAPABLE` refusal (no solve, `secondary` absent); at a LATER iterate ⇒ the best iterate reported with `ok == false`, `LOOP_SINK_INCAPABLE` first, `LOOP_CLOSURE_NOT_CONVERGED` kept ((l-c), pinned). |
| (v) standalone vs coupled sink agree ≤ 1e-3 K | **done (asserted on Ethanol; IPA recorded at 1.7 mK)** | (l) real (v): the Builder evaporator's `UA = 150` W/K and the coupled run's evaporator saturation temperature typed into an `evaporatorUA` sink. R404A has glide and the cycle's ε-NTU residual uses `T_{sat,E} = (T_{dew} + T_{bubble})/2` (`loopModel.cpp`), so the typed `T_{sat}` is the MID-glide value at the coupled `P_e` (`251.58900107946937` K; the readout's dew `T_e = 251.8966` K sits glide/2 above it). On a 64-knot CoolProp-sampled fluid (Ethanol, 0.25 kg/s): `\lvert \Delta T_{sup} \rvert = 7.5877e-5` K, `\lvert \Delta T_{ret} \rvert = 7.5813e-5` K (gate 1e-3 K). On the 8-knot IPA library table the two runs anchor their tables at different floors (`T_{sat}` vs `T_{e,est} - 5` K), the span endpoints change the segment secants, and the agreement is `\Delta T_{sup} = 1.1577e-3` K, `\Delta T_{ret} = -1.7559e-3` K — a table-resolution effect of the M0 library fluid, recorded and bounded at 3e-3 K in the gate. The discriminating check (same gate): the COUPLED sink run on the UA twin's OWN table (floor `T_{sat,mid}`, above the coupled `T_e`) agrees with the UA twin to `\lvert \Delta T_{sup} \rvert = \lvert \Delta T_{ret} \rvert = 7.2745e-6` K on IPA (Ethanol same-floor: 8.80e-5 K) — the 1.7 mK IS the floor, not the coupling. |
| (vi) replay / rerun / `--check-spec` smoke | **done** | `cryostudio::plate_e2e_loop_secondary_cycle`: `CRYO_HOST_THREADS=1 --cpu-threads 1` vs `4 / 4` dumps byte-identical (`compare_files`); fixture dump SHA-256 `1d7395f8ee8945ca52852dcdb5e4344e3861f97e327131f71205bbda129b4de5` (834,941 B). (l) real (vi): rerun through FRESH evaluators (fresh props + solve memos) bit-identical on every `secondary` field and the `cycle` block; (l-b) synthetic rerun bit-identical. `cryostudio::cycle_demo1` (`--check-spec` read-compat smoke) PASS unchanged; `coupled::determinism_guard` PASS with `cycle_sink.cpp` under its glob. |
| Adversarial review before the [F] gate | **done** | 2026-10-30: a fresh-agent adversarial review of `git diff ea4a78b -- native/` (ten findings: one high, five medium, four low — seven FIXED, three RECORDED; see "Review findings" under "Recorded deviations" (M3)) + an advisor pass before the push (the same-floor discriminating check for (v), the `-L app` sweep, the base-diff re-check all adopted). The gates re-ran green after the fixes, the four M1/M2 fixture SHAs re-read unchanged, the cycle fixture's SHA moved with finding (2) and is the value recorded in row (vi). |
| Gate command green | **done** | `ctest -R "coupled::(secondary_loop\|coupled_golden\|coupled_parallel\|determinism_guard)\|app::app_state\|cycle::cycle_golden_test\|cryostudio::(plate_e2e_loop_secondary_cycle\|cycle_demo1\|builder_view_model)"` **9/9 PASS** (24.67 s); the M1 regex (now 17 tests incl. the cycle e2e) **17/17 PASS** (15.35 s); the M2 regex **3/3 PASS** (0.68 s); the four loop-fixture SHAs unchanged (row (iii)). `cryostudio::solver_thread` is outside every regex (its pre-existing transient race pin is the E14/M0 record). Broader sweep `ctest -L app -E solver_thread` 113/114 PASS: the one failure, `cryostudio::bath_string_parity` ("native UI sources contain manifest bath string … Water (R718)"), PRE-DATES M3 — the label moved from `ui/platelab` into the M0 coolant registry (`libs/props/src/coolant_fluids.cpp`, present at the M2 head `ea4a78b`); `git diff ea4a78b -- native/apps/cryostudio/ui/platelab src/ui/platelab/bathStringParity.json` is EMPTY. It is a retired cross-engine string-parity gate (CLAUDE.md: keep green or delete in the dismantlement epic) — flagged to the owner, not fixed here. The CoolProp-free light preset (`dev-w64devkit`) builds from the final tree (exit 0; registration-only, as recorded at M1). |
| Demo numbers recorded (the IPA loop bound to a single-stage R404A chiller, one apply, one re-solve) | **superseded** (IPA; see "Demo retarget" below) | Fixture `plate-e15-loop-secondary-cycle.design.json` (the M2 IPA loop — 200 W of bodies, 1 × 1, library `IPA`, `volumeFlow` 3.3333e-4 m³/s, 2 × 6 m of 12 mm line — with `sink {kind: fromCycle}` and a Builder graph: R404A compressor 3.0e-6 m³/rev at 48.33 rev/s, `\eta_v` 0.85 / slope 0.02 / `\eta_s` 0.65 / heat loss 0.1, condenser 120 W/K air 298.15 K 500 W/K 3 K subcooling, thermal Evaporator `UA` 150 W/K at the authored 285.15 K / 300 W/K, TXV 7 K). Builder pre-solve (the authored medium): `Te = 280.353` K, `Q_{evap} = 594.833` W, `COP = 6.37151`. Loop run: `run-plate-loop ok=1 stations=1 dPCommon 5653.7 Pa totalDuty 200.0 W split it=0 solves=6`; **closureIterations 6** (`closureResidualK` 1.0530798095258044e-07 K; the coupled Picard map has slope ≈ `1 - (dQ_c/dT_e)/C \approx 0.97`, so the secant steps do the work), `cycle{Te 251.89663050228873 K (−21.25 °C), Qevap 200.00006497998808 W, Qcond 270.9379419892797 W, Wcomp 78.81986334365736 W, COP 2.537432272725224, massFlow 1.5953539007453733e-3 kg/s, cycleSolves 6}`, **supply 252.76750026726822 K (−20.38 °C)**, return 253.0905639412585 K (−20.06 °C), `\dot m` 0.2764896346762946 kg/s, `sinkCapacityRate` 618.4291794316792 W/K, `sinkEffectiveness` 0.2708694405231466 (realized `Q/(C\,(T_{ret} - T_{e,dew}))`; `1 - e^{-UA/C} = 0.2155` against the mid-glide `T_{sat,E}`), `sinkDuty` 200.00000121971686 W, `lineDrops` 77603.98 / 77479.05 Pa, `pumpDP` 160736.74 Pa, 53.91 W, Re 3368 / 3396, inventory 1.1232 kg, freeze margin 68.77 K, table floor (the prep anchor) `T_{e,est} - 5 = 246.8966` K (`T_{e,est} = 251.89662322222807` K from the imposed-load solve at 200 W with the loop's own TXV — 7e-6 K from the coupled `T_e`), `tableHash` `177979be3afa1d88`, dump SHA `1d7395f8…4de5`. **Apply + re-solve:** `mediumInletT = 253.09056394125849` K, `mediumFlowCapacity = 618.42917943167924` W/K, `cycleStale = 1`; the re-solved Builder cycle reads **`Te = 251.89663040599666` K, `COP = 2.537432266092476`, `Q_{evap} = 200.00006412310702` W** — the Builder and the loop now agree (seam 3.1e-7, `Q_{cond}` ledger 2.1e-16). **Known demo limitation (carried from M1/M2, kept honest):** IPA's low `k` / `c_p` leave the 200 W plate wall above IPA's 355 K boiling point and the library table's 300 K validity ceiling, so the station carries exactly ONE `COOLANT_TABLE_CEILING` — disclosed on the station and asserted PRESENT by the e2e driver, never hidden. |

## Demo retarget — a functional brine demo (2026-10-30)

Owner decision 2026-10-30, after the M3 report: *"We need a functional demo, one way or another."*
The IPA demos of M1–M3 ran, but the 200 W plate wall reached about 516 K, above IPA's 355 K
boiling point and the library table's 300 K validity ceiling, so every headline number carried
`COOLANT_TABLE_CEILING`. Landed as one commit on the M3 branch; the M1 / M2 demo numbers in the
PR #77 / #78 descriptions are superseded here.

**Change.** All three demo fixtures (`plate-e15-loop-secondary-{setpoint,ua,cycle}.design.json`)
move from library `IPA` to INCOMP `MCA` (calcium-chloride brine) at a mass fraction of 0.28, at
30 L/min (`volumeFlow` 5e-4 m³/s) through 2 × 6 m of 19 mm line. The 200 W load, the setpoints
(−15 °C, −22 °C), the evaporator, the Builder graph and the inlet pressure (200 kPa) are unchanged.
The three e2e drivers now assert the brine name, its `freezeT` and the ABSENCE of
`COOLANT_TABLE_CEILING`; the setpoint driver's freeze-refusal arm runs the brine at 230 K, below
its 234.17 K freeze point. The iteration pins (1, 3, 6) are unchanged.

**How it was chosen** (scratch runs on the setpoint fixture, −15 °C, 200 W, 20 L/min, 12 mm line):

| Fluid | Peak T | Warnings |
|---|---|---|
| library IPA | 516.4 K | `COOLANT_TABLE_CEILING` |
| MEG 50 % | 378.5 K | `LINE_LAMINAR` |
| MPG 50 % | — | `LOOP_SPEC_INVALID` |
| MKC 40 % | 351.7 K | `COOLANT_TABLE_CEILING`, `CHANNEL_MARCH_PRESSURE_FLOOR` |
| MCA 25 % | 293.8 K | none |

MCA's CoolProp fit is valid only to 313.15 K. At 20 L/min the −22 °C demos put the channel wall
at 317–323 K and raised the ceiling warning, because the colder brine's viscosity pushes the
plate channels toward the laminar side. 30 L/min clears it on all three demos with margin;
25 L/min does not on the UA demo (a steep step, recorded). 30 L/min through the original 12 mm
line drops about 203 kPa per line and drove the return to a NEGATIVE absolute pressure
(−27 to −61 kPa) with no warning (see the finding below), so the lines move to 19 mm (3/4 in),
the usual size for this flow. MCA 0.28 rather than 0.25 buys freeze margin (`freezeT` 234.17 K
against 244.10 K).

**Realized** (`--cpu-threads 1`, `--dump-plate-loop-json`):

| Quantity | Setpoint −15 °C | UA 1.2 kW/K at −22 °C | R404A fromCycle |
|---|---|---|---|
| Supply / return T | 258.150 / 258.265 K | 251.266 / 251.381 K | 252.866 / 252.981 K |
| Peak T (`Tmax`) | 284.05 K | 286.67 K | 284.52 K |
| Closure iterations | 1 | 3 | 6 |
| Pump ΔP / hydraulic power | 67.5 kPa / 33.7 W | 72.8 kPa / 36.4 W | 71.7 kPa / 35.9 W |
| Line ΔP supply / return | 23.2 / 23.2 kPa | 25.3 / 25.2 kPa | 24.8 / 24.8 kPa |
| Supply / return pressure | 176.8 / 132.5 kPa | 174.7 / 127.2 kPa | 175.2 / 128.3 kPa |
| Reynolds (supply) | 5411 | 4140 | 4427 |
| Freeze margin | 23.98 K | 17.09 K | 18.69 K |
| Inventory | 4.348 kg | 4.357 kg | 4.355 kg |
| Cycle | — | — | Te 251.897 K, COP 2.537 |
| Warnings | none | none | none |
| Dump SHA-256 | `bb192849…d415a8` | `6b895503…564988` | `5b66a929…b0f4ca` |

The numbers in this table and the three dump SHAs were moved by E18 2D (the corrected single-phase
plate model, `e7-sp-native-1.0.0`); the re-recorded values are in
[E18 2D re-record](#e18-2d-re-record--loop-fixture-dumps-2026-11-24) below.

The cycle e2e's apply + re-solve reads seam 6.8e-8 and ledger 0 (both OK). `Tmax` is the body
peak; the ceiling test is on the channel-wall peak, which stays under 313.15 K on every demo.

**Gate.** The combined M1 / M2 / M3 regex passes 22 of 22. The two E13 loop fixtures re-dump
SHA-identical (`43c38881…`, `55ba4737…`); the three E15 demo dumps change by design (above).
The light preset was not rebuilt; the three e2e tests are registered inside the CoolProp guard,
where the INCOMP brine needs them.

**Finding for M4, not fixed here: a negative absolute pressure passes silently.** The 12 mm /
30 L/min trial returned `return.pressure` −26.9 kPa (setpoint) and −60.9 kPa (UA) with
`ok=1` and no warning. The pump work at M4 touches exactly this ledger; it should refuse or warn
when any loop state's absolute pressure falls below a floor (vapour pressure, or at least zero).
**Closed at M4** (2026-10-31): `LOOP_PRESSURE_BELOW_FLOOR` refuses; see the M4 rows, including
which of these numbers re-ran on the committed fixture.

## M4 (ε) — pump curve

Branch `claude/e15-m4-pump-curve-a302ac`, cut from the M3 head `df2c9de` (the demo retarget).
`git diff --stat -- src` is EMPTY. Engine: `libs/coupled/src/secondary_loop.cpp` — the M1–M3
closure body is extracted VERBATIM into `closeLoopAt(…, ṁ, PumpProbe)`; a fixed-flow pump calls
it once (the pump discharge is the suction state verbatim, no split warm start), a curve pump
calls it exactly 40 times. Model, as built:

- System curve `\Delta P_{sys}(\dot m)` = the probe's realized `pumpDP` (supply line + manifold +
  return line). Pump curve `\Delta P_{pump}(\dot m) = a_0 + a_1\dot m + a_2\dot m^2`, admitted with
  `a_0 > 0`, `a_1 \leq 0`, `a_2 \leq 0` (absent ⇒ 0; a non-increasing curve, so
  `f = \Delta P_{pump} - \Delta P_{sys}` is monotone).
- Bracket on `\ln \dot m`: `[\dot m_s/64,\ \min(64\,\dot m_s,\ \dot m_{runout})]` with the seed
  `\dot m_s` resolved exactly like a fixed flow (`mdot` | `volumeFlow \cdot \rho_0` |
  `inlet.mdotTotal`) and the runout `\dot m_{runout} = (a_1 + \sqrt{a_1^2 - 4a_2a_0})/(-2a_2)`
  (`a_0/(-a_1)` when `a_2 = 0`); a runout below the seed floor moves the floor to
  `\dot m_{runout}/4096`. Each probe at `\exp(\tfrac{1}{2}(\ln lo + \ln hi))`; `f > 0` raises `lo`.
  Exactly 40 probes, no early exit; the reported result IS the 40th probe (its ṁ as evaluated), so
  the root lies within `\ln(4096)/2^{40} = 7.6\times10^{-12}` in `\ln \dot m`. The split is
  warm-started from the previous probe's branch flows (B > 1, no authored `initialMdot`).
- Pump heat (`heatToFluid`, curve only): `W_{shaft} = \dot m\,\Delta P_{pump}(\dot m)/(\rho(T_{chillerOut})\,\eta)`
  off the CURVE head, known before the pass, so the setpoint closure stays ONE evaluation;
  `h_{pumpOut} = h_{chillerOut} + W_{shaft}/\dot m` at the discharge datum, the supply line's inlet.
- Result (present-IFF, post-assigned): `pumpCurveDP`, `pumpCurveResidual` (`= pumpCurveDP - pumpDP`),
  `pumpCurveIterations` IFF curve; `pumpOutlet`, `pumpHeatW` IFF heatToFluid.

| Item | State | Evidence |
|---|---|---|
| (i) curves meet 1e-9 after exactly 40 | **done** | `coupled::secondary_loop` (m): synthetic constant-ρ/μ loop (2 × 6 m of 12 mm, E0 mock), `a_0 = 1.5\,\Delta P_{sys}(0.1)`, seed 0.08 kg/s: `pumpCurveIterations == 40`, `pumpCurveDP == a_0 + a_2\dot m^2` (`==`), residual `9.45e-08` Pa of `12011.85` Pa (`7.9e-12` rel). Real plate (the curve fixture, MCA-28 %): residual `6.357367965392768e-07` Pa of `63657.93468043467` Pa (`1.0e-11` rel), asserted present in the e2e dump with `"pumpCurveIterations":40`. |
| (ii) flat curve ≡ fixed flow | **done** | (m): flat `a_0 = \Delta P_{sys}(0.1)` seeded at 0.1 kg/s ⇒ `\dot m^* = 0.099999999999243513` (`7.6e-12` rel); the fixed-flow run authored at the realized `\dot m^*` (bit-equal, asserted `==`) gives `sameLoopSubtree` + `sameSecondary` + verbatim warnings BYTE-IDENTICAL (the `plateSolves` field excepted, 40 vs 1 by design). Asserted on 1 × 1 (with B > 1 the warm-started split takes a different iterate path than a cold fixed-flow run; recorded). |
| (iii) pump heat `==` | **done** | (m), `\eta = 0.5`: `pumpHeatW == (\dot m\,pumpCurveDP/\rho)/\eta` (`==`), `pumpOutlet.enthalpy == chillerOut.enthalpy + pumpHeatW/\dot m` (`==`), `pumpOutlet.pressure == pumpDischargeP`, `T_{pumpOut} = 300.00600592288453` K `= T_{set} + W/(\dot m c_p)` (1e-9); constant ρ/μ ⇒ the heat-on ṁ is the heat-off ṁ bit for bit, and the sink duty rises by `2.4023691538011747` W against `pumpHeatW = 2.4023691538021841` W (`4e-13` W). `pumpHeatW` (curve head) and `pumpShaftW` (system sum) agree to 1e-9 rel. |
| (iv) no-intersection refusal | **done** | (m): a flat 1 Pa curve ⇒ `PUMP_CURVE_NO_INTERSECTION` FIRST, `ok == false`, `error ==` its message, the last probe kept (`secondary` present, 40 probes, `plateSolves` 40); a flat `10^{12}` Pa curve at a 1 GPa datum (the pump out-heads the system up to the bracket top) refuses the same way. E2e: the curve fixture with a flat 10 Pa curve ⇒ `"pump curve: the system curve lies above the pump curve at every probed flow down to 0.00996755 kg/s (system 276.863 Pa against the curve's 10 Pa…"` first. |
| (v) `plateSolves == 40 ×` fixed-flow count | **done** | (m): `plateSolves == 40 * fixed.plateSolves` AND evaluator calls `== 40 *` the fixed run's (40 == 40 × 1). E2e: `"plateSolves":40` on the real plate (the setpoint fixed-flow demo books `solves=1`). On an iterating sink (UA / fromCycle) the cost is `\sum` over probes of each closure's evaluations — reported, not pinned (recorded). |
| (vi) replay / rerun | **done** | E2e `cryostudio::plate_e2e_loop_secondary_curve`: `CRYO_HOST_THREADS=1 --cpu-threads 1` vs `=4 / 4` dumps `compare_files` MATCH, and a second 1-thread run MATCH. Dump SHA-256 `0e82f1f2a506b454982cf864c0a231ea6a486adbc1f3c7c71ab55a05c28bc62f` (834,613 B); heat arm `ab8f8f9e9fba5600425988d4870b58e8db54831ca107cfa568a709427afcac8b` (834,815 B). (m) rerun bit-identical. |
| Pressure floor (the retarget finding) | **done — refusal** | `LOOP_PRESSURE_BELOW_FLOOR`{crit}, floor 0 Pa (the table carries no vapour-pressure curve; `Tsat` is one point at the table pressure). Two sites: a manifold inlet at or below the floor refuses BEFORE the manifold (supply side kept, `plateSolves` 0 — the shipped lane would otherwise refuse with its own misleading `LOOP_SPEC_INVALID` "loop inlet pressure must be finite and positive" and drop the block); any other loop state (pump suction, manifold outlet, return, station inlets/outlets) refuses post-solve, the freeze-guard shape. E2e, on the setpoint fixture with 12 mm lines: 30 L/min ⇒ `"the supply line drops 203046 Pa of the 200000 Pa pump discharge — the manifold inlet sits at -3045.69 Pa…"` first; 22.5 L/min ⇒ post-solve `"…the pump suction is -58351.5 Pa…"`, `ok=0`. Re-run on the M3 binary (`df2c9de`): the 30 L/min trial gave the lane's `LOOP_SPEC_INVALID` and no `secondary` block; 22.5 L/min gave `ok=1`, return −58351.5 Pa, only station-level `CHANNEL_MARCH_PRESSURE_FLOOR` rows — the silent case, now refused. Synthetic pins in (m) for both sites. Why a refusal: see the deviations. |
| SHA matrix (absent ⇒ byte-identical) | **done** | `--cpu-threads 1 --dump-plate-loop-json` on the final tree, identical to the recorded values: setpoint `bb1928497f4542224d9b49420ac5f0da3d5371128528268cec786de2e4d415a8`, UA `6b895503a205ae84070270a68000e0023fca6389f3bc87bfd8ba5f3d2b564988`, cycle `5b66a929a505293ef77578f9006ba0cf12833fe954b505007ce49c7e78b0f4ca`, 2x1 `43c38881cc227567cff04e32006c643dab1f566cbe6f1b1941be0e3a2d40397f`, series-e0 `55ba4737c2eb9b73418d18b9f91344cbd842a10d5019e8d54ced2d729fa789e0`. |
| Adversarial review before the [F] gate | **done** | An independent read-only reviewer on the diff `df2c9de..149bc6d`. It confirmed the fixed-flow / setpoint / UA / fromCycle arithmetic order is unchanged, the runout root and the sign convention are right, and no moved-from object is read. Its findings, fixed in the follow-up commit: (1) a search ending on a pressure-floor boundary could report `ok` off the crossing — now a residual guard (`|f| > 10^{-6}\,\Delta P_{pump}` ⇒ `PUMP_CURVE_NO_INTERSECTION`, a guard far above the realized 1e-11; narrowed after a second check to searches that saw a floor probe), pinned (since the swarm review, genuinely reached) with a no-return-line case at a 210 kPa datum; (2) an aborted search dropped the curve fields — the probe count and `pumpCurveDP` are now kept, with no residual, pinned with a failing evaluator at probe 3; (3) an all-floor search led with a false "system above the curve" message over an unevaluated `pumpDP` — the floor row now leads; (4) the runout lost all its digits on a near-linear curve — now the cancellation-free `2a_0/(-a_1 + \sqrt{a_1^2 - 4a_2a_0})`, pinned at `a_2 = 0` and `-10^{-20}`; (5) test gaps — added an evaporatorUA sink under the curve pump and the linear runout branch; (7) an unguarded e2e rewrite — guarded; (8) the app blocker now checks `a_0, a_1, a_2` are finite; the "takes mdot OR volumeFlow" text no longer says "fixed-flow". Recorded, not changed: (6) a fixed-flow design whose supply line already sat below 0 Pa now refuses with `LOOP_PRESSURE_BELOW_FLOOR` (secondary kept) in place of the lane's `LOOP_SPEC_INVALID` (no committed fixture is affected); the runout fix moved the curve dump's last bits (SHA above re-read after the fix). |
| Gate command green | **done** | Final tree: `ctest -R "coupled::(secondary_loop\|determinism_guard)\|cryostudio::plate_e2e_loop_secondary_curve"` 3/3 PASS (e2e 5.98 s); the combined M1/M2/M3 regex + the new e2e 23/23 PASS (44.85 s; the 22 of the base all pass); `cpu::warnings_registry_test` PASS. Full `ctest -LE gpu -j 4` (pre-fix tree): only the two known pre-existing failures, `cryostudio::bath_string_parity` and `cryostudio::solver_thread` (the latter hung on its transient race pins and was stopped by hand). The light preset was not built. |

**Demo (the brine loop with a real pump curve).** Fixture `plate-e15-loop-secondary-curve.design.json`
= the MCA-28 % setpoint demo (200 W, 2 × 6 m of 19 mm, −15 °C, 200 kPa discharge) with
`pump {kind: curve, a0 135000, a2 -187500, efficiency 0.6, volumeFlow 5e-4 (seed)}`:
`run-plate-loop ok=1 stations=1 dPCommon 19785.1 Pa totalDuty 200.0 W split it=0 solves=40`.

| Quantity | `heatToFluid` absent | `heatToFluid: true` |
|---|---|---|
| Operating flow | 0.6168395 kg/s (29.01 L/min at `\rho_0` 1275.85 kg/m³) | 0.6168853 kg/s |
| Head (`pumpCurveDP`) / system `pumpDP` | 63657.93 / 63657.93 Pa | 63647.35 / 63647.35 Pa |
| Hydraulic / shaft power | 30.777 / 51.295 W | 30.774 / 51.290 W (`pumpHeatW` 51.2903 W) |
| Supply temperature (manifold inlet) | 258.1500 K | 258.1804 K (+0.0304 K) |
| Return temperature | 258.2686 K | 258.2990 K |
| Sink duty | 200.0005 W | 251.2908 W (+51.2903 W = `pumpHeatW`) |
| Supply / suction pressure | 178.05 / 136.34 kPa | 178.05 / 136.35 kPa |
| Line ΔP supply / return, Re (supply) | 21.95 / 21.92 kPa, 5232 | 21.95 / 21.92 kPa, 5238 |
| Warnings | none | none |

Pump heat warms the brine 0.03 K and lowers its viscosity, which moves the operating point
4.6e-5 kg/s up the curve.

## E18 2D re-record — loop-fixture dumps (2026-11-24)

E18 step 2D.6 (spec 2D, "Re-pins and qualification"). The plate inside every E15 loop runs the
single-phase march, which E18 2D replaced: friction from the duct shape and the developing-flow
term, plenum port losses (`K_{in} = 0.5`, `K_{out} = 1.0`) and mid-flux acceleration in the
pressure drop, and a duct-shape, thermal-entrance `Nu` in place of `Nu = 4.36`. The loop lines keep
`singlePhaseDP` and `singlePhaseNu`, so the line drops, the supply pressure, the supply and return
temperatures, the Reynolds numbers, the freeze margins, the inventories and the cycle readout do
not move; the plate's drop (`dPCommon`), the pump head, the return and suction pressures and the
plate's peak temperature do. Minted on Linux aarch64 (GCC 13.3, `dev-linux-gcc`), not on the
Windows build that minted the values above, so every SHA here is a per-environment value for
confirmation on the owner's Windows machine (E18 [F] ruling 8). Earlier rows stay as recorded.

Command, for each fixture `native/tests/fixtures/<name>.design.json`, from the repository root, at
`N = 1` and `N = 4`:
`CRYO_HOST_THREADS=N native/build/dev-linux-gcc/apps/cryostudio/cryostudio --open <fixture> --plate-use-sample --run-plate-loop --cpu-threads N --dump-plate-loop-json <out>`.
Every 1-thread dump is byte-identical to its 4-thread dump (`cmp`).

| Fixture | SHA-256 (1 thread == 4 threads) | Bytes | Verdict line |
|---|---|---|---|
| `plate-e15-loop-secondary-setpoint` | `3185170b88e45e28e3a730dfd461915ba71e5f3dcdad1a833ec2967ec26ab0d3` | 834,744 | `ok=1 stations=1 dPCommon 35630.9 Pa totalDuty 200.0 W split it=0 … solves=1` |
| `plate-e15-loop-secondary-ua` | `c9c3bd121277a8d11a4735a845aea4c23ce8297bb56925b1bb75c9aa45ed367c` | 837,328 | `ok=1 stations=1 dPCommon 39424.8 Pa totalDuty 200.0 W split it=0 … solves=3` |
| `plate-e15-loop-secondary-cycle` | `2b2eb63e5e0063425080a246f9eaf26df3da4d6b2b68e239351f8043bed2f88e` | 835,928 | `ok=1 stations=1 dPCommon 38444.0 Pa totalDuty 200.0 W split it=0 … solves=6` |
| `plate-e15-loop-secondary-curve` | `16b43eaa6366dde743730e89d08ae253629cf809398a475374b81f765a6522c7` | 835,018 | `ok=1 stations=1 dPCommon 30738.1 Pa totalDuty 200.0 W split it=0 … solves=40` |
| curve, `heatToFluid: true` (the e2e heat arm) | `9444392d8aacbec95db2af23c9038773e3273b701a3caacb780bb9daf58a8203` | 835,180 | `ok=1 stations=1 dPCommon 30730.6 Pa totalDuty 200.0 W split it=0 … solves=40` |
| `plate-e13-loop-series-e0` | `55ba4737c2eb9b73418d18b9f91344cbd842a10d5019e8d54ced2d729fa789e0` | 1,189,341 | unchanged: the E0 stations run no channel march |
| `plate-e13-loop-2x1` | `0b0cf7f852dcad7815228a778e3470a1ff3885425f7768cd4ab286279a6904dc` | 1,435,328 | two-phase R134a, not moved by 2D (E18 2D.4 found its dump identical before and after); this is the aarch64 value of the dump recorded above as `43c38881…` on x86-64, the same platform split as its plate-only dump in the E14 record |

The heat-arm design is the curve fixture with `"heatToFluid": true` after `"efficiency": 0.6`, the
rewrite `plate_e2e_loop_secondary_curve.cmake` makes.

**Walkthrough values** (the retarget table above; before is that table, after is these dumps):

| Quantity | Setpoint −15 °C | UA 1.2 kW/K at −22 °C | R404A fromCycle |
|---|---|---|---|
| Supply / return T | 258.150 / 258.265 K (unchanged) | 251.266 / 251.381 K (unchanged) | 252.866 / 252.981 K (unchanged) |
| Peak T (`Tmax`) | 284.05 → 282.40 K | 286.67 → 277.07 K | 284.52 → 278.25 K |
| Plate ΔP (`dPCommon`) | 21.1 → 35.6 kPa | 22.3 → 39.4 kPa | 22.1 → 38.4 kPa |
| Plate ΔP parts, channel 0 (friction / ports / acceleration) | 9.45 / 23.08 / 3.10 kPa | 13.19 / 23.13 / 3.11 kPa | 12.13 / 23.20 / 3.12 kPa |
| Closure iterations | 1 | 3 | 6 |
| Pump ΔP / hydraulic power | 67.5 kPa / 33.7 W → 82.1 kPa / 41.0 W | 72.8 kPa / 36.4 W → 89.9 kPa / 45.0 W | 71.7 kPa / 35.9 W → 88.1 kPa / 44.1 W |
| Line ΔP supply / return | 23.2 / 23.2 kPa (unchanged) | 25.3 / 25.2 kPa (unchanged) | 24.8 / 24.8 kPa (unchanged) |
| Supply / return pressure | 176.8 / 132.5 → 176.8 / 117.9 kPa | 174.7 / 127.2 → 174.7 / 110.1 kPa | 175.2 / 128.3 → 175.2 / 111.9 kPa |
| Reynolds (supply) | 5411 | 4140 | 4427 |
| Freeze margin | 23.98 K | 17.09 K | 18.69 K |
| Inventory | 4.348 kg | 4.357 kg | 4.355 kg |
| Cycle | — | — | Te 251.897 K, COP 2.537 (unchanged) |
| Warnings | none | none | none |

The "before" plate ΔP is the old pump ΔP less the two line drops. The ports part dominates at
30 L/min: `\Delta P_{ports} = (K_{in} + K_{out})\,\frac{G_c^2}{2\rho}` with `G_c = \dot{m}/A_c`.

Pump-curve demo (the M4 table above; `\rho_0` 1275.85 kg/m³):

| Quantity | `heatToFluid` absent | `heatToFluid: true` |
|---|---|---|
| Operating flow | 0.6168395 → 0.5850010 kg/s (27.51 L/min) | 0.6168853 → 0.5850668 kg/s |
| Head (`pumpCurveDP`) / system `pumpDP` | 63657.93 → 70832.59 / 70832.59 Pa | 63647.35 → 70818.16 / 70818.16 Pa |
| Hydraulic / shaft power | 30.777 / 51.295 → 32.478 / 54.130 W | 30.774 / 51.290 → 32.475 / 54.125 W (`pumpHeatW` 54.1253 W) |
| Supply temperature (manifold inlet) | 258.1500 K | 258.1804 → 258.1838 K |
| Return temperature | 258.2686 → 258.2750 K | 258.2990 → 258.3089 K |
| Sink duty | 200.0005 → 199.9991 W | 251.2908 → 254.1245 W (`= 200 + pumpHeatW`) |
| Supply / suction pressure | 178.05 / 136.34 → 179.94 / 129.17 kPa | 178.05 / 136.35 → 179.94 / 129.18 kPa |
| Line ΔP supply / return, Re (supply) | 21.95 / 21.92 → 20.06 / 20.03 kPa, 5232 → 4962 | 21.95 / 21.92 → 20.06 / 20.03 kPa, 5238 → 4968 |
| Warnings | none | none |

The steeper plate drop moves the operating point 0.032 kg/s down the curve, so the lines carry
less flow and drop less. The 40th probe sits `7.2 \times 10^{-7}` Pa off the crossing
(`1.0 \times 10^{-11}` of the head), as before.

Flow split: every station in these dumps carries no `CHANNEL_SPLIT_NOT_CONVERGED` (the warning the
plate's `FlowSplit` audit raises when it is not converged), and the loop-level `splitConverged` is
`true` in all seven dumps.

Ceiling arms (acceptance (vii) and the setpoint driver's IPA arm, both still asserting their
warning): the 600 W MEG-30 % twin no longer reaches 373.15 K under 2D (die 398.23 K, no warning),
so `plate-e15-m0-meg30-ceiling.design.json` is now 1200 W at 0.04 kg/s: `run-plate ok=1 Tmax
500.33 K Rjc 0.1647 K/W 54 iters`, one `COOLANT_TABLE_CEILING` ("peak wall temperature 426.39 K").
Power alone cannot do it at 0.02 kg/s: the box-body table span is the 10 K minimum, and at 800 W
the bulk reaches its top and `SP_PROPS_RANGE` fires. The IPA arm raises each body from 100 W to
300 W: peak wall 340.81 K against IPA's 300 K ceiling, one `COOLANT_TABLE_CEILING`, no `SP_*` row.
The 200 W MEG-30 % fixture reads `Tmax 308.30 K Rjc 0.1919 K/W 45 iters`, no warning.

The values in this section were moved again by E18 2D.8; the re-recorded values are in the next
section.

## E18 2D.8 re-record — loop-fixture dumps (2026-11-24)

E18 step 2D.8 ([F] ruling 44, single-phase engine `e7-sp-native-1.1.0`). On the voxel grid the
plate's single-phase channels now take their flow area from the section between the port regions,
the duct shape from one leg, and run every bin at the channel flux `G_c = \dot{m}/A_c`. The sample
plate's bores read their true 5 x 4 mm section (`A_c` 20 mm², `\alpha = 0.8`) where the two-layer
inlet box gave 20.36 mm² and `\alpha = 0.70`, and the acceleration part is now the brine's
`G_c^2(1/\rho_{out} - 1/\rho_{in})`, a few pascals. The loop lines are unchanged, so the line drops,
the supply state, the temperatures, the Reynolds numbers, the freeze margins and the inventories
keep their values; the plate's drop, the pump head, the return pressure, the peak temperature and
the cycle readout's last digits move. Same command, same machine (Linux aarch64, GCC 13.3,
`dev-linux-gcc`), same per-environment status (E18 [F] ruling 8). Every 1-thread dump is
byte-identical to its 4-thread dump (`cmp`).

| Fixture | SHA-256 (1 thread == 4 threads) | Bytes | Verdict line |
|---|---|---|---|
| `plate-e15-loop-secondary-setpoint` | `1a208394f0c1c809ac4411ffcc2d4c122d5ac8806a2429365497ea9d42fcc541` | 834,930 | `ok=1 stations=1 dPCommon 34072.4 Pa totalDuty 200.0 W split it=0 … solves=1` |
| `plate-e15-loop-secondary-ua` | `04b95a6b8a52b5738085d434fa1a3197d76c2ef012477d97720db75a3e546e43` | 837,459 | `ok=1 stations=1 dPCommon 39203.2 Pa totalDuty 200.0 W split it=0 … solves=3` |
| `plate-e15-loop-secondary-cycle` | `5e928c46021024594308cb4e120d3247b2fe82156453ef6cd2cce31fdc9b3792` | 835,558 | `ok=1 stations=1 dPCommon 38057.0 Pa totalDuty 200.0 W split it=0 … solves=6` |
| `plate-e15-loop-secondary-curve` | `09a70febb7d47ffdefe1c086b452a03ecdad2a1c395c40d8a8e0dd6ae9416734` | 835,239 | `ok=1 stations=1 dPCommon 30010.0 Pa totalDuty 200.0 W split it=0 … solves=40` |
| curve, `heatToFluid: true` (the e2e heat arm) | `f6accdc727863dc6ce95e08479091fb2f91664bc29b8013b8dc14b89b6d3d779` | 835,300 | `ok=1 stations=1 dPCommon 29997.1 Pa totalDuty 200.0 W split it=0 … solves=40` |
| `plate-e13-loop-series-e0` | `55ba4737c2eb9b73418d18b9f91344cbd842a10d5019e8d54ced2d729fa789e0` | 1,189,341 | unchanged: the E0 stations run no channel march |
| `plate-e13-loop-2x1` | `0b0cf7f852dcad7815228a778e3470a1ff3885425f7768cd4ab286279a6904dc` | 1,435,328 | unchanged: two-phase R134a, byte-identical to the 2D re-record |

**Walkthrough values** (before is the 2D re-record above, after is these dumps):

| Quantity | Setpoint −15 °C | UA 1.2 kW/K at −22 °C | R404A fromCycle |
|---|---|---|---|
| Supply / return T | 258.150 / 258.265 K (unchanged) | 251.266 / 251.381 K (unchanged) | 252.866 / 252.981 K (unchanged) |
| Peak T (`Tmax`) | 282.40 → 282.41 K | 277.07 → 277.13 K | 278.25 → 278.31 K |
| Plate ΔP (`dPCommon`) | 35.6 → 34.1 kPa | 39.4 → 39.2 kPa | 38.4 → 38.1 kPa |
| Plate ΔP parts, channel 0 (friction / ports / acceleration) | 9.45 / 23.08 / 3.10 → 10.15 / 23.92 / 0.00 kPa | 13.19 / 23.13 / 3.11 → 15.23 / 23.98 / 0.00 kPa | 12.13 / 23.20 / 3.12 → 14.01 / 24.05 / 0.00 kPa |
| Closure iterations | 1 | 3 | 6 |
| Pump ΔP / hydraulic power | 82.1 kPa / 41.0 W → 80.5 kPa / 40.3 W | 89.9 kPa / 45.0 W → 89.7 kPa / 44.9 W | 88.1 kPa / 44.1 W → 87.7 kPa / 43.9 W |
| Line ΔP supply / return | 23.2 / 23.2 kPa (unchanged) | 25.3 / 25.2 kPa (unchanged) | 24.8 / 24.8 kPa (unchanged) |
| Supply / return pressure | 176.8 / 117.9 → 176.8 / 119.5 kPa | 174.7 / 110.1 → 174.7 / 110.3 kPa | 175.2 / 111.9 → 175.2 / 112.3 kPa |
| Reynolds (supply) | 5411 | 4140 | 4427 |
| Freeze margin | 23.98 K | 17.09 K | 18.69 K |
| Inventory | 4.348 kg | 4.357 kg | 4.355 kg |
| Cycle (apply and re-solve) | — | — | Te 251.897 K, COP 2.537 (251.89657 → 251.89659 K, 2.537428 → 2.537429) |
| Warnings | none | none | none |

The acceleration of 3.1 kPa under 2D was the end bins' binned areas, not the brine (its density
changes by a few parts in `10^5` across the plate). The ports part rises by the ratio of the two
sections squared, `(20.36/20)^2 = 1.036`, and the friction by the true shape and the channel
flux in every bin.

Pump-curve demo:

| Quantity | `heatToFluid` absent | `heatToFluid: true` |
|---|---|---|
| Operating flow | 0.5850010 → 0.5871658 kg/s | 0.5850668 → 0.5872476 kg/s |
| Head (`pumpCurveDP`) / system `pumpDP` | 70832.59 → 70356.80 / 70356.80 Pa | 70818.16 → 70338.81 / 70338.81 Pa |
| Hydraulic / shaft power | 32.478 / 54.130 → 32.379 / 53.966 W | 32.475 / 54.125 → 32.376 / 53.959 W (`pumpHeatW` 53.9593 W) |
| Supply temperature (manifold inlet) | 258.1500 K | 258.1838 → 258.1836 K |
| Return temperature | 258.2750 → 258.2746 K | 258.3089 → 258.3082 K |
| Sink duty | 199.9991 → 199.9992 W | 254.1245 → 253.9584 W (`= 200 + pumpHeatW`) |
| Supply / suction pressure | 179.94 / 129.17 → 179.81 / 129.64 kPa | 179.94 / 129.18 → 179.82 / 129.66 kPa |
| Line ΔP supply / return, Re (supply) | 20.06 / 20.03 → 20.19 / 20.16 kPa, 4962 → 4980 | 20.06 / 20.03 → 20.18 / 20.16 kPa, 4968 → 4987 |
| Warnings | none | none |

Flow split: no station in the seven dumps carries `CHANNEL_SPLIT_NOT_CONVERGED`, and the
loop-level `splitConverged` is `true` in all seven. The curve e2e's floor arm moves with the plate
drop: its post-solve suction pin goes from −69907.4 to −69803.7 Pa
(`plate_e2e_loop_secondary_curve.cmake`). The ceiling arms and the IPA arm still raise their
`COOLANT_TABLE_CEILING` (`cryostudio::plate_e2e_coolant_ceiling` and
`cryostudio::plate_e2e_loop_secondary_setpoint` pass unchanged).

The values in this section were moved again by the E18 2D.8 amendment; the re-recorded values are
in the next section.

## E18 2D.8 amendment re-record — loop-fixture dumps (2026-11-24)

The [F] amendments of 2026-11-24 to step 2D.8, inside the same single-phase engine
`e7-sp-native-1.1.0` (it has not left the branch, so it is not bumped again). On the voxel grid the
walls of the plate's inlet port regions now take the developed `h = Nu_{dev}\,k/D_{h,c}` instead of
the entrance mean of bin 0 (see "Port regions" in `docs/design/sp-duct-model.md`). The section, the
shape and the flux do not change, so the plate's drop moves only through its fluid properties, by
0.5 to 1.3 Pa; the peak temperature rises by 0.15 to 0.26 K, and the cycle readout's last digits
move. The loop lines, the supply state, the line drops, the Reynolds numbers, the freeze margins and
the inventories keep their values. Same command as "E18 2D re-record", same machine (Linux aarch64,
GCC 13.3, `dev-linux-gcc`), same per-environment status (E18 [F] ruling 8). Every 1-thread dump is
byte-identical to its 4-thread dump (`cmp`). The heat arm is the curve fixture with
`"heatToFluid": true` added after `"efficiency": 0.6`, as `plate_e2e_loop_secondary_curve.cmake`
makes it.

| Fixture | SHA-256 (1 thread == 4 threads) | Bytes | Verdict line |
|---|---|---|---|
| `plate-e15-loop-secondary-setpoint` | `7d6f621bb34b46fc5c772774542ae649cc75cf65cf661fb977333ec01bf048f7` | 834,820 | `ok=1 stations=1 dPCommon 34072.9 Pa totalDuty 200.0 W split it=0 … solves=1` |
| `plate-e15-loop-secondary-ua` | `925e82eb3c196fe05ccbfcc81baf9f333c39f545eaa427fc8a7d7b57146e629a` | 836,191 | `ok=1 stations=1 dPCommon 39204.4 Pa totalDuty 200.0 W split it=0 … solves=3` |
| `plate-e15-loop-secondary-cycle` | `3dba0a7af16be42c27debc595f9baed72c5f0500e16556ff3529d32734bd5469` | 835,628 | `ok=1 stations=1 dPCommon 38058.3 Pa totalDuty 200.0 W split it=0 … solves=6` |
| `plate-e15-loop-secondary-curve` | `8d4c6aa50dfa6dda7d195632429dfc5747055077a7882e9be8608f79a671f013` | 835,036 | `ok=1 stations=1 dPCommon 30010.6 Pa totalDuty 200.0 W split it=0 … solves=40` |
| curve, `heatToFluid: true` (the e2e heat arm) | `3b9f915ebed19298f94d264ba1d70ba51944590c746d4cded73140eff22cced7` | 835,617 | `ok=1 stations=1 dPCommon 29997.7 Pa totalDuty 200.0 W split it=0 … solves=40` |
| `plate-e13-loop-series-e0` | `55ba4737c2eb9b73418d18b9f91344cbd842a10d5019e8d54ced2d729fa789e0` | 1,189,341 | unchanged: the E0 stations run no channel march |
| `plate-e13-loop-2x1` | `0b0cf7f852dcad7815228a778e3470a1ff3885425f7768cd4ab286279a6904dc` | 1,435,328 | unchanged: two-phase R134a |

**Walkthrough values** (before is the 2D.8 re-record above, after is these dumps; a row not listed
here did not move at its printed precision):

| Quantity | Setpoint −15 °C | UA 1.2 kW/K at −22 °C | R404A fromCycle |
|---|---|---|---|
| Peak T (`Tmax`) | 282.41 → 282.56 K | 277.13 → 277.39 K | 278.31 → 278.54 K |
| Plate ΔP (`dPCommon`) | 34072.4 → 34072.9 Pa (34.1 kPa) | 39203.2 → 39204.4 Pa (39.2 kPa) | 38057.0 → 38058.3 Pa (38.1 kPa) |
| Cycle (apply and re-solve) | — | — | `mediumInletT` 252.98060038978156 → 252.98051611527669 K, Te 251.89658696092368 → 251.89650777850542 K, COP 2.5374292735197441 → 2.5374238193263947, seam `6.866 \times 10^{-8}` → `6.895 \times 10^{-8}` OK |

The plate ΔP parts of channel 0 (10.15 / 23.92 / 0.00, 15.23 / 23.98 / 0.00 and 14.01 / 24.05 /
0.00 kPa), the closure iterations (1, 3, 6), the pump ΔP and power (80.5 kPa / 40.3 W, 89.7 kPa /
44.9 W, 87.7 kPa / 43.9 W) and the supply and return pressures keep their printed values.

Pump-curve demo (before is the 2D.8 re-record above; rows not listed keep their values):

| Quantity | `heatToFluid` absent | `heatToFluid: true` |
|---|---|---|
| Operating flow | 0.5871658 → 0.5871640 kg/s | 0.5872476 → 0.5872457 kg/s |
| Head (`pumpCurveDP`) / system `pumpDP` | 70356.80 → 70357.20 / 70357.20 Pa | 70338.81 → 70339.21 / 70339.21 Pa |
| Sink duty | 199.9992 → 199.9981 W | 253.9584 → 253.9575 W (`pumpHeatW` 53.9593 → 53.9595 W) |

The curve e2e's floor arm moves with the plate: its post-solve suction pin goes from −69803.7 to
−69804.6 Pa (`plate_e2e_loop_secondary_curve.cmake`). No station carries
`CHANNEL_SPLIT_NOT_CONVERGED`, `splitConverged` is `true` in all seven dumps, and none carries a
warning.

## M5 (ζ) — loop panel

Built by E18 spec 2F ([2F-coolant-loop-panel.md](../specs/2F-coolant-loop-panel.md)), steps 2F.1
to 2F.6, on the integration branch `agent/e17-e18-integration` (PRs #130, #137, #140, #141, #142,
#143), with the review fixes of step 2F.8. Built and tested on Linux aarch64 (GCC 13.3, preset
`dev-linux-gcc`); the command output behind each row is in the 2F entries of
[e18-plate-authoring-status.md](e18-plate-authoring-status.md). Nothing of 2F has been seen on
screen by anyone: every layout, label, plot and click is untested until the walkthrough below runs.
Step 2F.7, the web note, is on hold under E17 [F] ruling 31, so `src/` is untouched.

| Item | State | Evidence |
|---|---|---|
| (i) `cryostudio::loop_panel_model` strings/tones/thresholds pinned | done (2F.2, 2F.3, 2F.6, 2F.8) | Spec 2F tests 2, 5, 6 and 9 pass in `cryostudio::loop_panel_model`: the chiller toggle rules, an explicit fluid on every row, panel authoring that reproduces the CLI fixture's `plate.loop` as a JSON value, the result rows, the ΔP bar (shares sum to 1 within 1e-12), the curve rows and the button switch. 2F.8 removed the one solver threshold the model repeated: the Reynolds row now reads the engine's `laminar.supply` and `laminar.ret`. |
| (ii) custom-fluid editor validation (sign crossing); spec `==` CLI fixture | done (2F.4) | Spec 2F test 7 in `cryostudio::coolant_fluid_editor_model` (CoolProp-free): the values of `coolant-custom-const.fluid.json` give a spec `==` `parseCoolantFluidSpec` of the fixture, ceiling 320 K; `rhoSlope` −50 at anchor 300 K gives no message and at 315 K a text with `COOLANT_TABLE_INVALID`. A failing draft is never committed. |
| (iii) fluid readout row 1e-9 | done (2F.5), read as below | Spec 2F test 8 in `cryostudio::coolant_preview`: the preview's `\rho`, `c_p`, `\mu`, `k` and freezing point equal `tables.liquid` knot 0 of `preparePlateLoopRun`, bit for bit, at the setpoint, which is stricter than 1e-9 relative. The preview reads the table at its anchor (knot 0), not at a run's supply temperature. |
| (iv) `cryostudio::determinism_guard` green | done | Passes in spec 2F test 10 and in the M5 gate command below, on the 2F.8 tree. |
| (v) owner walkthrough recorded before any push | **NOT RUN** | The script is below, as spec 2F test 12 amends it. The owner runs it on Windows (`cryostudio.exe`, preset `dev-w64devkit-full`). The 2F steps were pushed to the integration branch before it ran; nothing goes to main without the owner. |
| (vi) no `*_ENGINE_VERSION` bump | done | No 2F step changed an engine version; `PLATE_LOOP_ENGINE_VERSION` stays `plate-loop-0.1.0`. On the 2F.8 tree the six loop fixtures and the curve heat arm re-dump to the SHA-256 values of "E18 2D re-record" above, at 1 and 4 threads (spec 2F test 10). |
| Adversarial review before the gate (the [O] knot-editor model) | not run in 2F | The one phase-2 adversarial review runs under E18-F1, by the [F] session; it covers 2F. Each 2F step was also reviewed against its spec before it landed (E18 [F] ruling 43 records the findings, and 2F.8 fixed the ones it carried). |
| Gate command green | done (Linux aarch64) | `ctest -R "cryostudio::(loop_panel_model\|plate_panel_model\|results_panel_model\|plate_lab_view_model\|determinism_guard)\|app::(app_state\|loadmap)"`: `100% tests passed, 0 tests failed out of 7` on the 2F.8 tree. |

### M5 recorded deviations (spec 2F, 2026-11-24)

No D-E15 number is assigned for these; E18 assigns none, and spec 2F's open questions take its
recommendations under D-E18-10.

- **Recorded, accepted: the secondary admission checks moved** from `AppState::loopRunBlocker` to
  the pure `secondaryLoopIssues` in `libs/app` (2F.1). Every existing blocker string is byte for
  byte the same; the run gate returns the first issue. The parser's line invariants are issues too,
  so the panel refuses a value a reload would drop.
- **Recorded, accepted: the web note breaks the "src untouched" non-goal** (D-E18-10, spec 2F
  question 1). The note is step 2F.7, which is on hold under E17 [F] ruling 31 (the owner may retire
  the web app). Until it runs, `src/` stays untouched.
- **Recorded, accepted: the walkthrough uses the committed MCA-28 % fixtures.** The planned 40 %
  MPG at −25 °C sits below that brine's freezing point (the record above has a 0.418 K margin at
  253 K), so the kickoff's (v) script could not run as written.
- **Recorded, accepted: the mass fraction is a number field** checked against CoolProp's fitted
  range, not a 0 to 60 % slider.
- **Recorded, accepted: pump curves are entered as coefficients only** (spec 2F question 2), and
  pump and chiller Builder parts stay deferred (question 3, D-E15-1).
- **Recorded, accepted: how the panel is wired** (E18 [F] ruling 43). The Evaporator Apply press
  is a frame request in `PlateLabUiState` that `window_app.cpp` drains; the pump-curve plot draws
  the authored pump's coefficients, because `PlateLoopResult` does not carry them, and only while
  the result is current; `solver_thread.hpp` includes `ui/platelab/loop_panel_model.hpp` for the
  plain-data preview type.
- **Recorded, accepted: the custom-fluid editor checks a fromCycle loop at the authored inlet
  temperature**, while the run anchors near the imposed-load estimate, so a fluid can pass the
  editor and be refused by the run. The span line says so; the engine stays the authority.
- **Recorded, today's behaviour: the chiller sink stash is wiped** with the rest of
  `PlateLabUiState` on a plate-changing undo and on leaving Plate Lab, so turning the chiller loop
  on again after either creates a default sink, not the stashed one.
- **Recorded, open: `pollCoolantPreview` in `window_app.cpp` is not run by a test**, and a click on
  "Use this fluid" straight after typing the last value may need a second click, which nobody has
  seen on screen.

### M5 walkthrough (spec 2F test 12) — NOT RUN

The owner's, in `cryostudio.exe` (preset `dev-w64devkit-full`). Record each value as read on
screen in the "On screen" column, with the date, the build commit and the machine. The "Headless
value" column comes from the CLI on Linux aarch64 at the 2F.8 tree (E18 [F] ruling 8: a
per-environment value); it is what the panel should show, and nobody has seen it on screen. E18
2D.8 re-recorded every value at its tree: the step 3 pump row and the three step 6 numbers moved
(each row says so), and every other value is unchanged. The 2D.8 amendment moved the three step 6
numbers again (each row says so); the step 3 pump row keeps its printed value.

1. Open `native/tests/fixtures/plate-e15-loop-secondary-setpoint.design.json`, then Plate Lab.
2. Read the Loop card's sections.
3. Run loop.
4. Set the setpoint to −36 °C and read the advisory before running; run. Set −40 °C and Run.
5. Press Ctrl+Z until the setpoint reads −15 °C.
6. Open `plate-e15-loop-secondary-cycle.design.json`, solve the cycle, Run loop, press the
   Evaporator Apply button ("Apply return T and ṁ·cp to Evaporator part"), read the Evaporator's
   Inspector, then re-solve the cycle.

| Step | Value to record | Headless value (CLI, not seen on screen) | On screen |
|---|---|---|---|
| 2 | Fluid | MCA 28 % (fixture `fluid` incomp MCA, mass fraction 0.28) | not run |
| 2 | Freezing point | 234.175 K (dump `freezeT` 234.174997 K) | not run |
| 2 | Pump flow | 30 L/min (fixture `volumeFlow` 0.0005 m³/s) | not run |
| 2 | Lines | 2 × 6 m of 19 mm | not run |
| 2 | Setpoint | −15 °C (258.15 K) | not run |
| 2 | Refrigerant inlet fields | hidden | not run |
| 3 | Supply / return T | 258.150 / 258.265 K | not run |
| 3 | Pump ΔP / pump power | 80.5 kPa / 40.3 W (moved by E18 2D.8; 82.1 kPa / 41.0 W at 2F.8, pre-2D 67.5 kPa / 33.7 W) | not run |
| 3 | Freeze margin | 23.98 K | not run |
| 3 | Reynolds supply / return | 5411 / 5433, both turbulent (`laminar` false) | not run |
| 3 | Warnings; Apply button | none; no Apply button (setpoint sink) | not run |
| 4 | −36 °C: advisory before the run | panel only, no headless value | not run |
| 4 | −36 °C: run | runs; `COOLANT_FREEZE_MARGIN` ("sits only 2.975 K above the fluid's freezing point 234.174997 K (advisory band 5 K)"); both lines `LINE_LAMINAR` (Re 2128 / 2141), so the Reynolds row is a warning | not run |
| 4 | −40 °C: Run | refused before any solve: `COOLANT_BELOW_FREEZE`, "the chiller setpoint 233.150000 K is at or below the fluid's freezing point 234.174997 K — the loop would be frozen." | not run |
| 5 | Setpoint after Ctrl+Z | −15 °C | not run |
| 6 | Evaporator Medium inlet | 252.981 K (`mediumInletT` 252.98051611527669 K, moved by the E18 2D.8 amendment from 252.98060038978156 K, by E18 2D.8 from 252.98058457107925 K; `mediumFlowCapacity` 1739.52 W/K) | not run |
| 6 | Re-solved Te | 251.897 K (251.89650777850542 K, moved by the E18 2D.8 amendment from 251.89658696092368 K, by E18 2D.8 from 251.89657209831239 K) | not run |
| 6 | COP | 2.537 (2.5374238193263947, moved by the E18 2D.8 amendment from 2.5374292735197441, by E18 2D.8 from 2.5374282497615361) | not run |

Headless commands, from the repository root on the binary the native gate built: steps 3 and 6 are
the "E18 2D re-record" command above on the setpoint and cycle fixtures (step 6 adds
`--apply-loop-to-evaporator`, which applies, re-solves the cycle and checks the energy seam:
`seam=6.527e-08 OK`; `seam=6.866e-08 OK` after E18 2D.8, `seam=6.895e-08 OK` after its amendment). Step 4 runs copies of the setpoint fixture with `supplyT` 237.15 K and
233.15 K. Step 2's numbers are the fixture's fields and the dump's `freezeT`; how the panel words
them is untested.

## Swarm review dispositions (2026-10-31)

Owner decision on the E15 swarm review of PRs #75–#80 (relayed): *"Fix all 16"*. Sixteen
confirmed findings (six medium, ten low; the two refuted entries were not defects). Each was
checked against the code before the fix, and each fix is on the stack head
`claude/e15-m4-pump-curve-a302ac` (PR #80).

| # | Sev | Finding | Disposition and evidence |
|---|---|---|---|
| 1 | med | The curve bisection and the post-solve floor trusted a station ΔP the channel march had clamped at half its inlet pressure, so a curve walked to the runout with `ok=1`, zero head and no row. | **Fixed.** `marchFlooredStation()` reads `CHANNEL_MARCH_PRESSURE_FLOOR` on any station. `finishLoop` refuses with `LOOP_PRESSURE_BELOW_FLOOR` ("station b1s1's channel pressure march hit its numerical floor…") on every pump kind. The bisection reads such a probe as `f \leq 0` and a floor hit (`sawFloor`, no residual). E2e clamp arm: the curve fixture with zero-length lines at 30 kPa now gives `ok=0`, that row first, and no runout (`\dot m` 0.29698 kg/s, 40 probes). Before the fix it gave 0.84853 kg/s with `ok=1`. Unit pin: a mocked floored station on a fixed-flow pump refuses with every state positive. |
| 2 | med | `--plate-async` dropped the authored coolant, so the worker's fluid path had no async-vs-sync check. | **Fixed.** `plate_e2e_cli.cpp` passes `plateRun->coolantFluid` to `submitPlateAuto`. `plate_e2e_coolant.cmake` gains an async arm requiring "async ok=1; matches sync=1" on both `plate_e2e_coolant_meg30` and `_ceiling`. Both PASS. |
| 3, 6 | med | No test reached the pump-curve residual guard, although the comment and this record said it was pinned. | **Fixed.** (m) (iv''') runs the no-return-line spec at a 210 kPa datum, where probe 40 lands just under the floor boundary. It asserts `PUMP_CURVE_NO_INTERSECTION` first with "pressure floor", `error` equal to its message, no floor row, `pumpCurveResidual` present and above `10^{-6}\,\Delta P_{pump}`, 40 probes, and a positive supply pressure. Only that code is accepted. (iv'') keeps the either-side form, with the comment saying why. |
| 4 | med | After the brine retarget, no test exercised the loop-station remap of `SP_BOILING_ONSET` to `COOLANT_TABLE_CEILING`. | **Fixed without touching the demos.** `plate_e2e_loop_secondary.cmake` gains a library-IPA arm: the setpoint fixture with only the fluid rewritten, read fresh from the fixture. It requires exactly one `COOLANT_TABLE_CEILING` and no `SP_BOILING_ONSET` or `SP_HIGH_EXIT_DT`. PASS. |
| 5 | med | The curve driver's refusal arms read fixed dump paths without deleting them first, so a stale file could pass. | **Fixed.** `run_loop` removes the dump before every run and fails unless the file exists afterwards and stdout carries the engine's `run-plate-loop ok=` verdict. The refusal arms also require `ok=0`. The cycle driver's DX arm removes its dump before checking that none is written. |
| 7 | low | A fromCycle `volumeFlow` is converted at the table-floor density (`T_{e,est} - 5` K), undisclosed. | **Recorded, with a reason** (M3 deviations, first entry): the exact density is a closure output, and a pre-solve estimate would only shrink the 0.18 % offset while re-pinning a demo SHA. The comments are corrected. |
| 8 | low | The `sinkDuty` doc omitted pump heat. | **Fixed.** It now reads "= plate duty + line gains (+ pumpHeatW when a curve pump sets heatToFluid)". |
| 9 | low | Save was not byte-idempotent for an unnamed custom fluid or an authored `bendCount: 0`. | **Fixed** in the document-preserving patchers (`plate_document_patch.cpp`). `patchCoolantFluid` adds no default "name": "custom" when the target had none, and `patchSecondaryLine` keeps an authored zero `bendCount`. `app::secondary_loop_config` pins that an unedited save leaves the loop block member-for-member identical (ordered, so order-sensitive). The model writers, and therefore every canonical dump, are unchanged. |
| 10 | low | `--apply-loop-to-evaporator` applied the 0.2 % seam gate to an evaporatorUA sink, which never couples to the Builder cycle. | **Fixed.** The seam gates only when the result carries the fromCycle `cycle` block. Otherwise it prints `seam=… INFO` and only the cycle ledger gates. New cycle-driver arm (sink rewritten to evaporatorUA, UA 1200 W/K, Tsat 251.15 K): exit 0, `seam=6.538e-02 INFO ledger=0.000e+00 OK`. This run failed before the fix. |
| 11 | low | `cryostudio::coolant_table_meg30` did not pin `freezeT`. | **Fixed.** `PASS_REGULAR_EXPRESSION` is the full verdict line, `ok=1 fluid=INCOMP::MEG-30% n=64 Tsat=373\.1[0-9]* freezeT=258\.574222 warnings=1` (realized `Tsat=373.14999999999998`). PASS. |
| 12 | low | M0 (ix): no in-process INCOMP rerun was `bitEqualF32`. | **Fixed.** `coupled::secondary_loop` (n): MEG-30 % is built twice in one process, the single-phase channels are solved on each, and the field, Tmax, duty, mixedExitTemperature and warnings are all identical (M0 row (ix)). |
| 13 | low | The fixtures README described the superseded IPA setpoint demo. | **Fixed.** It now describes MCA-28 %, 19 mm, 30 L/min, the absence assertions, the 230 K refusal arm and the IPA remap arm, with the history noted. |
| 14 | low | The cycle e2e lacked the `freezeT` check this record claimed. | **Fixed.** `plate_e2e_loop_secondary_cycle.cmake` now requires `"freezeT":234.17`. PASS, so the retarget claim now holds. |
| 15 | low | The app blocker still said "fixed-flow pump takes mdot or volumeFlow" for a curve pump. | **Fixed.** It now reads "a pump takes mdot or volumeFlow, not both". The fixed-flow pin is updated and a curve-pump-with-both-seeds case is added. |
| 16 | low | The header said "no milestone has started", and the D-E15-12/13/16/17 rows read "M3 done". | **Fixed.** The header states that M0–M4 have landed and M5 has not; those four rows read **M4 done** and name the M4 ledger entries, result fields, ctests and emitters. |

**SHA record after the dispositions** (`--cpu-threads 1 --dump-plate-loop-json`, final tree):
setpoint `bb1928497f45…d415a8`, UA `6b895503a205…564988`, cycle `5b66a929a505…b0f4ca`, 2x1
`43c38881cc22…40397f`, series-e0 `55ba4737c2eb…a789e0`, curve `0e82f1f2a506…8bc62f`, all
unchanged. No engine number on a committed fixture moved: the new floor refusal and the march-floor
read fire only on states the demos never reach.

**Gate after the dispositions** (final tree, w64devkit GCC 16.1, `dev-w64devkit-full`):
- The M4 gate `coupled::(secondary_loop|determinism_guard)|cryostudio::plate_e2e_loop_secondary_curve` passes 3/3.
- The combined M1–M4 regex, widened to `plate_e2e_coolant` and `coolant_table`, passes 28/28 (59.0 s).
- Full `ctest -LE gpu -j 4 -E "cryostudio::solver_thread$" --timeout 900`: 197 of 198 pass. The one failure is the known pre-existing `cryostudio::bath_string_parity`.
- **Fixed after the dispositions (owner: "Fix it"): `cryostudio::bath_string_parity`.** M0 moved the shipped-default label "Water (R718)" out of the Plate Lab UI sources into the coolant registry, so the parity manifest (`src/ui/platelab/bathStringParity.json`, web tree, untouched) no longer found it in the native UI half. `coolantSelectorLabel(nullopt)` in `plate_panel_model.cpp` now returns the literal, and `cryostudio::plate_panel_model` pins it equal to `coolantLibrary().front().label` so the UI string and the registry cannot drift. Full `ctest -LE gpu -E "cryostudio::solver_thread$"`: 198 of 198 pass.
- `cryostudio::solver_thread`, run alone with `--timeout 240`, TIMES OUT. It times out identically on the untouched M3 build (`df2c9de`, same command), so this is the known pre-existing transient race pin, not this change.
- The light preset was not built.

## Recorded deviations

M4 (ε), 2026-10-31 — each found against the code while the lane landed, none silent:

- **Recorded, accepted: the pressure floor is a REFUSAL, not a warning.** A negative absolute
  pressure is not a degraded result: the incompressible table cannot represent it, the brine would
  flash or cavitate long before it, and every pressure-dependent number downstream (the station
  channel march clamps at its own numerical floor) is unphysical. The freeze guard sets the
  precedent: a state the fluid cannot occupy refuses, with the computed block kept so the user
  sees where. The floor is 0 Pa because no table kind carries a vapour-pressure curve; a
  vapour-pressure floor needs a `p_{sat}(T)` column on `LiquidPropTable` (an M0-shape change, left as
  a follow-up).
- **Recorded, accepted: pump heat is admitted on the CURVE pump only.** A fixed-flow pump's head
  IS the system ΔP, known only after the pass; adding its heat would make the setpoint closure
  iterate. The fixed-flow + `heatToFluid` design still refuses (`LOOP_SPEC_INVALID`, new text
  "…needs the pump curve — a fixed-flow pump's head is known only after the pass"; the app blocker
  string is "pump heat to the fluid needs the pump curve — clear heatToFluid").
- **Recorded, accepted: `pumpHeatW` (curve head) and `pumpShaftW` (system sum) are separate
  fields.** They agree to the operating-point residual (1e-9 rel asserted); `pumpDP`,
  `pumpHydraulicW` and `pumpShaftW` keep their M1 meaning on every pump kind.
- **Recorded, accepted: the bracket is `\pm 64\times` about the seed, capped at the runout.** A
  closed loop has no static head (`\Delta P_{sys} \to 0` as `\dot m \to 0`), so a drooping curve always
  meets the system somewhere; `PUMP_CURVE_NO_INTERSECTION` is a statement about the bracket (no
  sign change between the floor and the top), not about the curve alone. With `a_2 < 0` the bracket
  follows a low runout down (a 10 Pa drooping curve finds a crossing at 3.9e-4 kg/s), so the e2e
  refusal arm uses a FLAT 10 Pa curve.
- **Recorded, accepted: a probe whose manifold inlet sits below the pressure floor reads as "too
  much flow"** (`f \leq 0`, the search moves down). Either the operating point lies lower, or every
  flow at or above it is below the floor too and the reported 40th probe carries the floor
  refusal (then `pumpCurveResidual` is absent — no system ΔP was evaluated); if the 40th probe
  lands just below that boundary, the residual guard refuses it (`PUMP_CURVE_NO_INTERSECTION`),
  so a floor boundary is never reported as an operating point. A cancelled or failed probe ends
  the search with its own shape, the cost so far and `pumpCurveIterations` = the probes run.
- **Recorded, accepted: (ii) and (v) are asserted where they are well defined.** (ii)'s byte
  identity is on a 1 × 1 loop (B > 1 warm-starts the split, a different iterate path from a cold
  fixed-flow run); (v)'s `== 40 ×` pin is on the setpoint sink (UA / fromCycle closures take a
  flow-dependent number of evaluations per probe; their `plateSolves` is the realized sum).
  (i)'s 1e-9 meeting on B > 1 with real station hydraulics is bounded by the split's
  `spreadTol` (absent ⇒ 1e-2), not asserted: `dPCommon` can step between neighbouring probes when
  the warm-started split takes one more iteration. For that reason the residual guard (review
  finding 1) runs ONLY when the search saw a pressure-floor probe.
- **Recorded, accepted: the retarget finding's numbers did not reproduce on the committed
  fixture.** The exact 12 mm / 30 L/min trial at the M3 head is refused by the shipped lane's
  inlet check (manifold inlet −3045.69 Pa), not silent; the silent shape (`ok=1`, return −58351.5 Pa)
  appears at 22.5 L/min. Both are now pinned in the e2e.
- **Recorded, accepted: the prep's table span is sized at the SEED flow.** Probes far below the
  operating point may clamp at the table ceiling (their warnings are not reported unless the
  probe is the 40th); the demo's reported probe carries no warning.

M3 (δ), 2026-10-30 — each found against the code while the lane landed, none silent:

- **Recorded, accepted (swarm review (7), 2026-10-31): a fromCycle `volumeFlow` is converted at
  the table-floor density, not the suction density.** The engine converts once, at the table's low
  knot (D-E15-8 "once, at prep"); for fromCycle that knot is the prep's anchor `T_{e,est} - 5` K
  (246.90 K on the MCA demo, `\rho` 1280.21 kg/m³ ⇒ `\dot m` 0.6401059667613512 kg/s, read off the
  dump), while the converged pump suction sits at 252.866 K, where the review read `\rho` 1277.93
  kg/m³ — the pump moves about 0.18 % more mass than 30 L/min at its own inlet state. Not changed:
  the exact pump-inlet density is a closure OUTPUT, so any pre-solve density is an estimate (the
  setpoint and UA sinks are exact only because their anchor IS the chiller outlet); moving the
  estimate to `T_{e,est}` would shrink, not remove, the offset and re-pin the cycle demo SHA. The
  comments at `secondary_loop.cpp` and the `PumpSpec` doc now say "the table's low-knot density"
  and name the fromCycle offset.
- **Recorded, accepted: the fromCycle table floor is the IMPOSED-LOAD evaporating temperature at
  the loop's authored load minus 5 K, not the solved cycle's `T_e`.** D-E15-3 anchors the table
  at the sink's coldest state; for a fromCycle sink that is the coupled `T_e`, which the Builder's
  solved cycle does not know — its evaporator runs at the AUTHORED medium (the demo's 285.15 K /
  300 W/K solves to `T_e = 280.35` K, 595 W) while the plate's 200 W pulls the same compressor to
  `T_e = 251.9` K. The prep (`solver_thread.cpp`) therefore solves the cycle ONCE with
  `withImposedLoad(cycleSpec, \sum P_{authored})` (`evaporatingTemperatureAtLoad`, the same
  `withImposedLoad` runCoupledPlate uses, read-only) and anchors at `T_{e,est} -
  k_{FromCycleAnchorMarginK}` with the margin fixed at 5 K (the demo's `T_{e,est} = 252.16` K,
  coupled `T_e = 251.90` K: 0.27 K under the estimate, inside the margin); when the margin
  reaches below the fluid's freezing point the floor is lifted to `T_{freeze} + 0.5` K and the
  table rebuilt once (gated on the ESTIMATE, not the placeholder — review finding 1), and an
  estimate at or below `T_{freeze}` refuses (`COOLANT_BELOW_FREEZE`,
  "the evaporator anchor temperature"). A cycle that does not solve at the load refuses at the
  prep ("…does not solve with its cold loop absorbing the loop's authored load"). The app still
  demands a SOLVED cycle (D-E15-10's blocker) and hands its `T_e` as a placeholder the prep
  replaces. The span estimate is widened by the same 5 K. A chiller outlet that still undercuts
  the floor is a clamp (`LOOP_TABLE_RANGE`) and the closure NEVER calls it converged ((l-d):
  cap hit, `LOOP_CLOSURE_NOT_CONVERGED`).
- **Recorded, accepted: the engine does not know the Builder evaporator's UA, so
  `sinkEffectiveness` on the fromCycle path is the REALIZED `Q_{evap}/(C\,(T_{ret} - T_e))`**,
  not `1 - e^{-UA/C}`. The two agree on a glide-free refrigerant ((l-a) pins it to 1e-12); on
  R404A the cycle's residual is written against the mid-glide `T_{sat,E} = (T_{dew} +
  T_{bubble})/2` while the readout carries the dew `T_e`, so the demo reads 0.2709 against
  0.2155 — the dump's `cycle.Te` is the dew point by the `LoopResult::Te` contract.
- **Recorded, accepted: `C` on the fromCycle path is the secant mean over `[T_e^{(k-1)},
  T_{ret}]`** — the PREVIOUS iterate's (dew) `T_e` as the span floor, the table floor before the
  first cycle solve, the table floor again whenever `T_e` sits below it. At convergence it is the
  UA sink's `[T_{sat}, T_{ret}]` form for the same `T_e` (acceptance (v)). The cycle is handed this
  `C` as `mediumFlowCapacity`.
- **Recorded, accepted: the fromCycle first iterate takes `\varepsilon = 1`** (the cycle's
  effectiveness is not known before its first solve), so an affine map costs 3 evaluations where
  the UA sink's exact authored-load guess costs 1 ((l-a) pins 1 vs 3); the demo's 6 evaluations
  reflect the near-unit slope of the coupled Picard map (`1 - (dQ_c/dT_e)/C`): the damped Picard
  steps barely move and the secant steps do the work.
- **Recorded, accepted: a cycle that does not solve at an iterate reuses `LOOP_SINK_INCAPABLE`**
  (the Builder machine cannot hold this loop) rather than a new code: at the FIRST iterate a
  validation-shaped refusal (`secondary` absent, `plateSolves == 0`); at a LATER iterate the best
  iterate is reported with `ok == false`, the refusal row first, `LOOP_CLOSURE_NOT_CONVERGED`
  kept ((l-c)).
- **Recorded, accepted: `applySecondaryLoopToEvaporator` also refuses an UNCONVERGED closure**
  and a result without a capacity rate (a setpoint sink): D-E15-10 names only "no evaporator /
  multiple evaporators / the loop has not run"; writing a cap-hit iterate's `T_{ret}` into the
  Builder would silently move the cycle to a state the loop never reached.
- **Recorded, accepted: `--apply-loop-to-evaporator` applies, RE-SOLVES the cycle and gates the
  seam** (D-E15-10 names the apply only): the invariant (i) is checked on the realized numbers
  of the patched graph, which is what the demo asks to "read together". `heatGain_{suction}` is
  read from the spec's suction `LineSpec::heatGain` (0 when the loop has no lines, the demo).
- **Recorded, accepted: acceptance (v) is ASSERTED on Ethanol (64-knot CoolProp table,
  7.6e-5 K) and RECORDED on IPA (8-knot library table, 1.1 / 1.7 mK, bounded at 3 mK).** The
  two runs anchor their tables at different floors; on the sparse library table the span
  endpoints change the segment secants (M0's recorded "authored knots plus the two endpoints"
  shape), and the 1e-3 K tier measures that resolution, not the coupling — PROVEN in the gate by re-running the coupled sink on the UA twin's own table: the IPA gap collapses from 1.8 mK to 7.3e-6 K (Ethanol: 7.6e-5 → 8.8e-5 K, both inside the tier).
- **Recorded, accepted: the Evaporator Inspector readback shows eight rows** (Supply T,
  Return T, coolant `\dot m`, fluid, Medium `\dot m c_p`, Coupled `T_e`, Coupled `Q_{evap}`,
  Coupled COP) plus a provenance note naming the sink kind, the evaluation count and the apply
  scope — the plan's four rows plus what the apply writes and what the cycle read. Read-only
  (ImGui text rows), no new editor.
- **Recorded, accepted: `loopRunBlocker()` compiles the graph when the sink is fromCycle** (the
  Loop card polls it per frame; `compileGraph` is a pure walk of a handful of nodes). The
  request carries the compiled spec with ambient attached exactly as `beginRunCycle` does.
- **Recorded, accepted: the fixture's compressor is 3 cm³/rev**, not the palette default
  (12 cm³/rev): a 200 W plate on a kW-class compressor would sit below its turndown. The
  Inspector's other defaults are kept.
- **Review findings (fresh-agent adversarial review of `git diff ea4a78b -- native/`, 2026-10-30),
  dispositions:**
  (1) FIXED (high) — the freeze-lift rebuild in the prep compared the PLACEHOLDER `inlet.temperature`
  (the uncoupled Builder `T_e`) against `T_{freeze}`, not the estimate, so a machine whose coupled
  `T_e` sits below the freezing point could be lifted onto a floor ABOVE the true `T_e` and run to the
  cap instead of refusing. The estimate is hoisted (`teEst`) and the lift is gated on `T_{e,est} >
  T_{freeze}`. RECORDED: the prep's fromCycle arm (anchor / margin / lift / refusals) has no direct
  unit test — IPA's 184 K freeze point is unreachable by the demo; the normal arm is exercised by the
  e2e gate; a freeze-lift fixture is an M4/M5 follow-up.
  (2) FIXED (medium) — the anchor estimate solved a FLOODED imposed-load cycle (`withImposedLoad`
  sets `flooded = true`) and was taken BEFORE the authored line gains were summed. It now switches
  only the evaporator MODE (the loop's own TXV / superheat kept) and runs after the gains are in the
  load; the estimate moved from 252.16 K to 251.8966 K (7e-6 K from the coupled `T_e`), the fixture
  dump SHA moved with it (recorded in row (vi)), the pinned iteration count (6) did not.
  (3) RECORDED (medium) — `sinkEffectiveness` on the fromCycle path is the realized
  `Q_{evap}/(C\,(T_{ret} - T_{e,dew}))`, above `1 - e^{-UA/C}` on a glide blend and not bounded by 1
  at a small approach; the result-field doc now says so (it claimed `1 - e^{-UA/C}`); the glide-free
  identity is pinned by (l-a).
  (4) FIXED (medium) — the Evaporator readback named the sink from the result SHAPE (a fromCycle pass
  that failed before its cycle block was set read as "evaporator-UA sink"); the view model now takes
  the AUTHORED `SinkKind` from the loop UI, a setpoint sink is not "bound" (no apply sentence), and
  the note names the CLI flag honestly (`--apply-loop-to-evaporator`; the panel control lands with
  the loop panel, M5 — there is no Apply button in the Inspector yet). Pinned.
  (5) FIXED (medium) — `loopRunBlocker()` compiled the graph on every per-frame poll and
  `beginRunPlateLoop` compiled it again: one `compiledGraphForLoop()` cache keyed on
  `cycleInputRevision` (every physics-relevant graph edit advances it) serves both.
  (6) FIXED (medium) — the CLI ledger added the suction `heatGain` unconditionally while the cycle
  books it only through an ACTIVE suction line; the gate now adds it IFF `lineDrops.suction > 0`.
  A liquid-line gain is not part of the §1.2 invariant (unchanged); a NaN seam compares false and
  FAILS (fail-closed, stated in the source).
  (7) FIXED / RECORDED (low) — `cycleSolves` is documented as the evaluator CALLS (one per
  evaluation plus the failed call on a later-iterate cycle failure; a memo hit counts); the
  `LOOP_CLOSURE_NOT_CONVERGED` text under fromCycle now names its own cause (a chiller outlet pinned
  at the floor ⇒ the anchor estimate missed the coupled `T_e`, rerun after the Builder cycle is
  re-solved with the applied medium; otherwise the machine may be unable to hold the load); the UA
  text is the M2 string verbatim.
  (8) RECORDED (low) — an anchor miss burns the full 20-evaluation cap with `ok == true` before it is
  disclosed; an early exit on a pinned chiller outlet is deferred (the cap is the D-E15-9 contract
  and (2) makes the miss unlikely).
  (9) RECORDED (low) — the `(T_{ret}, C)` solve memo is byte-neutral and rarely hits on a moving
  iterate; kept for the M4 pump-curve probes that re-evaluate the same medium state (comment
  reworded).
  (10) FIXED (hygiene) — `inspector.cpp` includes `cryo/plate_loop.hpp` directly.
  Spec deviations the reviewer asked to see recorded: the enthalpy-form chiller outlet
  `h_{ret} - Q_{evap}/\dot m` (D-E15-10 writes `T_{ret} - Q_{evap}/C`; equal up to the `c_p`
  variation the table carries) and the (v) IPA tolerance — both above.

M2 (γ), 2026-10-30 — each found against the code while the lane landed, none silent:

- **Recorded, accepted: the closure exit is 1 µK, not the kickoff's 1 mK.** D-E15-9 says
  "exit when `|T_{ret} - T_{ret}'| < 1\ \text{mK}` AND the duty changes by less than 0.1 %";
  acceptance (i) asks the REPORTED sink law to hold to `10^{-9}` relative. The two are
  incompatible: on the demo the damped Picard step alone leaves a 0.70 mK residual, which puts
  the law `(1 - \varepsilon)\,C\,r / Q \approx 3 \times 10^{-4}` off the energy ledger, while the
  secant step that follows lands at 8.5e-14 K. `kClosureTolK = 10^{-6}` K (a fixed,
  data-deterministic constant; the 0.1 % duty clause and the cap of 20 are as written) costs ONE
  more manifold evaluation on the demo (3 instead of 2); (i) then holds on the realized values
  because that secant step lands at round-off (the exit alone would bound the law's gap at
  `(1 - \varepsilon) C \cdot 10^{-6}\,\text{K}/Q`, review finding 2). Owner-visible: the plan text
  still says mK; this record is the amendment.
- **Recorded, accepted: the unknown is iterated in ENTHALPY and `C` is the secant mean over
  `[T_{sat}, T_{ret}]`.** D-E15-7(b) writes `C = \dot m\,\bar c_p` "over `[T_{sup}, T_{ret}]`";
  `T_{sup}` is downstream of the sink (circular before the first evaluation) and the sink's own
  span is `[T_{chiller,out}, T_{ret}] \subseteq [T_{sat}, T_{ret}]`. Shipped:
  `C = \dot m\,(h_{ret} - h(T_{sat}))/(T_{ret} - T_{sat})` read off the ONE table with `h(T_{sat})
  = inlet.enthalpy` (the prep's resolution site), `c_p(T_{sat})` when the span is empty; the
  outlet is `h_{out} = h_{ret} - Q/\dot m` (so `sinkDuty = \dot m (h_{ret} - h_{out})` closes the
  ledger exactly), evaluated as `h_{sat} + e^{-UA/C}(h_{ret} - h_{sat})` (algebraically the same,
  exact at `\varepsilon = 1` — review finding 3) with `T_{out}` from the table and `T_{sat}`
  verbatim when `h_{out}` lands on the anchor — the evaporator cannot cool the coolant below its
  own saturation temperature, and this is what makes the `UA = 10^{12}` limit the setpoint run
  bit for bit. In `h` the map is affine on a constant-`c_p` fluid, so the secant is exact after
  two points; the reported `sinkCapacityRate` / `sinkEffectiveness` are what acceptance (i)
  recomputes the law from.
- **Recorded, accepted: the prep ANCHORS the table at `T_{sat}` for a UA sink** (`effectiveLoopInlet`
  carries `inlet.temperature = Tsat`; the driver refuses `inlet.temperature != Tsat` exactly as the
  setpoint's one-authority rule) and widens the span estimate by `1/\varepsilon` with
  `\varepsilon = 1 - e^{-UA/(\dot m c_p(T_{sat}))}` — the return sits `Q/(\varepsilon C)` above the
  anchor, not `Q/C`. A UA near zero makes the estimate huge; the builder clips it to the fluid's
  band (`COOLANT_TABLE_CLIPPED`, visible in the `UA = 10^{-6}` refusal dump) and the driver then
  refuses on capability. The prep's two refusal messages name "the evaporator saturation
  temperature Tsat" for a UA sink; the setpoint wording the M1 e2e arm pins is unchanged.
- **Recorded, accepted: `LOOP_SINK_INCAPABLE` is a VALIDATION refusal with a data-deterministic
  estimate.** Refused when `\varepsilon(UA, \dot m c_p(T_{sat})) \leq 0` (UA = 0) or when the sink
  with the return at the table's TOP knot — `hxHeatFlow(UA, C_{top}, T_{top} - T_{sat})`, `C_{top}`
  the secant mean to the top — rejects less than the AUTHORED load (Σ station rects + bodies +
  positive authored line gains, the prep's own estimate; ambient-UA line terms are not known
  before the states exist). `secondary` absent, `plateSolves == 0`. A load the estimate cannot
  see (a station booking more than it was authored, an ambient-UA gain) is caught by the closure
  instead (the cap row).
- **Recorded, accepted: the "deliberately stiff" cap case is a load with NO fixed point.** A
  smooth map converges under the secant in ≤ 3 evaluations whatever `C` and `Q` are (damped
  Picard contracts by `|1 - 0.7\varepsilon| < 1` for every `\varepsilon`, and the secant is exact on
  an affine map), and a "small `C`, large `Q`" loop that leaves the table band is refused by the
  capability pre-check before it can iterate. The cap is therefore exercised by a station whose
  booked power jumps discontinuously with its inlet temperature (1000 W below 304 K, 200 W above —
  thermal runaway with a threshold), whose two branch fixed points each lie on the other side of
  the threshold; the iterates can only cross back and forth, 20 evaluations run, the best iterate
  is returned with `LOOP_CLOSURE_NOT_CONVERGED` and `ok` true. The warning text names the
  residual and the likely cause.
- **Recorded, accepted: `closureIterations` counts the manifold evaluations RUN and `plateSolves`
  SUMS over them** (the D-E15-9 cost statement `iterations \times B \times S`); on a cap hit the
  returned block is the best iterate's pass (its `branches` / `mixedExit` / `LOOP_*` rows, so no
  manifold row is duplicated) with `closureIterations == 20`. The three new fields
  (`sinkCapacityRate`, `sinkEffectiveness`, `closureResidualK`) are present IFF the sink is
  `evaporatorUA`; a cancelled / failed pass mid-closure carries the interrupted iterate's `C` and
  `\varepsilon` but no residual (pinned).
- **Recorded, accepted: the blocker admits a UA sink with `UA > 0` and `Tsat > 0`** (strings
  pinned: "needs a conductance (UA, W/K) and a saturation temperature (Tsat, K)", "UA must be
  positive (W/K)", "Tsat must be positive (K)"); the engine's `LOOP_SINK_INCAPABLE` is reached
  from the CLI with a tiny positive UA. No panel work (M5).
- **Recorded, accepted: the `volumeFlow` conversion density is `\rho(T_{sat})`, the table's low
  knot, not the pump-suction density** (D-E15-8 says "the SUPPLY density, once, at prep"). Under
  a UA sink the pump suction sits at `T_{sat} + (1 - \varepsilon)(T_{ret} - T_{sat})` — 0.055 K
  above `T_{sat}` on the demo (`\varepsilon = 0.855`), a density difference of 5e-5 relative on
  IPA; a low-ε design would be off by a few K. The conversion stays one-shot at prep (the
  D-E15-8 rule); the suction state is reported, so the discrepancy is readable from the dump.
- **Review findings (fresh-agent adversarial review, 2026-10-30), dispositions:**
  (1) FIXED (high) — `TfromH` clamps to the end knots, so a return state pinned at the table
  ceiling (a load the capability estimate cannot see: a station booking more than it was
  authored, an ambient-UA gain) or at the floor (a losing line with zero load) read a ZERO
  temperature residual and could be declared converged with `sinkDuty` far from the law.
  Convergence now requires an unclamped, in-band return state, and the residual is
  `\max(|T_{ret}' - T_{ret}|,\ |h_{ret}' - h_{ret}|/c_p(T_{sat}))`; the pinned-ceiling case
  (authored 3000 W, booked 5000 W, sink good for 3935 W at the 350 K top) now runs to the cap
  with `LOOP_CLOSURE_NOT_CONVERGED` + `LOOP_TABLE_RANGE`, `ret.clamped` true, best residual
  5.3265329856316672 K (new gate (k)(iv′)).
  (2) RECORDED (medium) — the 1 µK exit alone bounds the reported law's gap at
  `(1 - \varepsilon)\,C \cdot 10^{-6}\,\text{K}/Q` (≈ 4.5e-7 relative on the demo), not `10^{-9}`;
  acceptance (i) is met on the REALIZED residuals because the secant lands at round-off on a map
  that is affine in `h` (the plate's duty is independent of its inlet temperature to 2e-11 W). A
  load that varies with temperature would stop at the exit tolerance; `closureResidualK` makes
  that visible. `sinkCapacityRate` / `sinkEffectiveness` are the iterate's values (the reported
  `ret` is the evaluated return) — identical to the residual.
  (3) FIXED — the chiller outlet is `h_{sat} + e^{-UA/C}(h_{ret} - h_{sat})`, algebraically
  `h_{ret} - Q/\dot m` and exact at `\varepsilon = 1` in BOTH rounding directions (the one-sided
  floor could miss a one-ulp overshoot and move `T_{out}` off `T_{sat}`); the `UA = 10^{12}`
  bit-for-bit pin no longer depends on a rounding direction.
  (4) FIXED — the capability estimate sums SIGNED authored line gains (floored at 0): a 1000 W
  station with a −400 W return line runs on an 837 W sink (pinned, `sinkDuty = 600` W);
  ambient-UA terms and over-booked stations remain uncounted, backstopped by (1).
  (5) FIXED — the driver refuses `inlet.enthalpy \neq h(T_{sat})` off the table
  (`LOOP_SPEC_INVALID`, 1e-9 relative; pinned), so a hand-built table cannot feed the secant
  mean a wrong anchor; the density note above records the `\rho` observation.
  (6) FIXED (docs) — the header states the cancel / failure shape of the three UA fields.
  (7) FIXED / RECORDED — the best iterate is MOVED after the next step's scalars are read (no
  per-iterate copy of the station fields); the progress counter restarts per evaluation
  (recorded: the shipped manifold reports 1/N per pass); the 0.1 % duty clause can cost one
  identical evaluation when the load moves between the Picard and secant steps (the plan's
  clause, kept).
  (8) FIXED (tests) — the cancel pin is `closureIterations == 2`.
  (9) FIXED (docs) — the D-E15-9 decision row's LaTeX.

M1 (β), 2026-10-30 — each found against the code while the lane landed, none silent:

- **Recorded, owner-decided: the headline demo runs on library IPA at −15 °C, not MEG-30 %.**
  The kickoff's −15 °C setpoint (258.15 K) is below 30 % MEG's realized `T_{freeze}` 258.574 K
  (−14.58 °C, the M0 pin), so the MEG demo refused with `COOLANT_BELOW_FREEZE`. Owner, 2026-10-30
  (relayed by the planning session): *"Let's just use IPA for the ease of mind so that freeze point
  isn't a blocker for the demo."* The committed fixture is IPA (`freezeT` 184 K, margin 74 K) at
  258.15 K; the MEG freeze refusal stays pinned in `coupled::secondary_loop` (i) and the e2e
  driver's refusal arm now runs the IPA design AT 184 K. Consequence disclosed in the demo row:
  IPA's low `k` / `c_p` leave the 200 W plate wall at 516 K, above the library table's 300 K
  validity ceiling, so the station carries `COOLANT_TABLE_CEILING` — the fluid-property model
  boundary D-E15-3 names, not a refusal.
- **Recorded, accepted: `coupled::secondary_loop` is registered INSIDE the CoolProp guard.**
  D-E15-16 asked for the closure test outside it; `cryo_coupled` itself exists only behind
  `CRYO_BUILD_COOLPROP`, so the driver has no CoolProp-free link target. The synthetic gates make
  no CoolProp call; the MEG / MPG / Water gates need `buildCoolantTable`. `app::secondary_loop_config`,
  `cryostudio::plate_cli_json` and `coupled::determinism_guard` are REGISTERED outside the guard
  (the light preset was NOT built in this worktree — no claim is made about its run).
- **Recorded, accepted: pump heat (`heatToFluid`) is persisted and REFUSED at M1.** The owner's
  Q3 answer defers "the rest" of the pump to M4 and the kickoff's M4 lane owns `heatToFluid`; a
  shaft-heat term depends on `pumpDP` from the manifold evaluation, which would make the setpoint
  closure iterate and break the `closureIterations == 1` pin. The engine refuses `heatToFluid =
  true` with `LOOP_SPEC_INVALID`, the card string is pinned ("pump heat to the fluid lands in
  E15/M4 — clear heatToFluid"); `pumpHydraulicW` / `pumpShaftW` (with `efficiency`) ARE reported.
- **Recorded, accepted: the pump discharge datum is the authored `inlet.pressure`.** D-E15-11's
  `pump{}` carries no pressure key and the degenerate identity needs the manifold pressure `==`
  the authored value with no lines; the result block names it `pumpDischargeP` (a field D-E15-13
  did not list, added so acceptance (v) is an `==` on two reported numbers).
- **Recorded, accepted: `secondary` is present IFF a `sink` is authored** (the sink closes the
  loop); `fluid` absent ⇒ `{coolprop, inlet.fluid}`, `pump` absent ⇒ fixed flow at the authored
  ṁ, `lines` absent ⇒ none. On the result side the block is ABSENT after a validation refusal
  (nothing was evaluated, `plateSolves == 0`) and PRESENT-but-partial after a cancelled or failed
  manifold evaluation (supply side filled, `closureConverged == false`).
- **Recorded, accepted: `volumeFlow` converts in the ENGINE at the table's low knot** (the prep
  anchors the floor at the setpoint, so the low knot IS the setpoint density D-E15-8 names);
  `effectiveLoopInlet()` carries the authored ṁ as a placeholder under a `volumeFlow` pump.
- **Recorded, accepted: the D-E15-9 Picard / secant machinery is NOT in M1.** With the setpoint
  sink the supply state is independent of the return state, so one manifold evaluation is the
  exact fixed point by construction; the driver pins `closureIterations == 1` and the iteration
  lands with the evaporatorUA sink (M2), exactly as D-E15-9's own last sentence says.
- **Recorded, accepted: the result adds `mdot`, `lineMeanTemperature{}` and `laminar{}`** beyond
  D-E15-13's list — the converted mass flow, the mean each line's ΔP used (what acceptance (iii)
  recomputes against), and the regime per line (D-E15-6 "REPORTED").
- **Recorded, accepted: loop-station plate warnings ARE remapped on a dome-less loop table**
  (`remapLoopCoolantWarnings`, solver_thread.cpp — the M0 `remapCoolantWarnings` applied to each
  station's own `plate.warnings` at both seams, never hoisted; `PlateLoopPrepResult::
  coolantDomeless` is set only by the secondary-loop prep, so every HEOS loop keeps its bytes).
  Landed with the IPA demo, whose plate wall crosses the 300 K ceiling (demo row).
- **Recorded, accepted: the secondary admissions run BEFORE the shipped from-cycle blocker** in
  `loopRunBlocker()`: a sink on a from-cycle inlet is a design contradiction whatever the cycle
  state, so it is the first thing named; every shipped string and its order is unchanged
  (`app::app_state` PASS).
- **Review findings (fresh-agent adversarial review, 2026-10-30), dispositions:**
  (1) FIXED — a line LOSING heat drove the state under the table floor where `TfromH` clamps, so
  the freeze guard read the floor: the guard now extrapolates a below-floor state linearly with
  the floor-knot `c_p` (`T_{floor} + (h - h_{floor})/c_{p,floor}`), line clamps raise
  `LOOP_TABLE_RANGE` (deduplicated against the inner row), pinned by `coupled::secondary_loop`
  (g2) (−400 W supply line ⇒ `freezeMarginK = -1` K, refused, clamp disclosed).
  (2) FIXED — an INNER validation refusal (duplicate station id, empty branch) attached
  `secondary` with `closureIterations == 1`; the driver now returns without the block when the
  manifold refused with `plateSolves == 0` (pinned).
  (3) FIXED — the prep sized the table span with the shadowed placeholder ṁ under a `volumeFlow`
  pump; it now estimates `\dot m = \dot V \rho(T_{set})` through a kind-aware density read
  (`coolantRhoAtInlet`, the cp helper's twin); the engine still converts once off the low knot.
  (4) FIXED — `inlet.temperature` and `sink.supplyT` were two authorities for one state; the
  driver refuses `LOOP_SPEC_INVALID` when they differ (pinned).
  (5) FIXED — `chillerOut.pressure` was `P - \sum \Delta P`, an ulp from `ret.pressure`; it is
  now `ret.pressure` exactly (the sink's ΔP is 0) and the header says so; the pins are `==`.
  (6) FIXED — a zero-length line with bends dropped pressure through `equivalentLength` but
  reported `Re = 0`; Re / regime are now reported whenever `\Delta P > 0`.
  (7) FIXED — line-state clamps now surface as `LOOP_TABLE_RANGE` (see (1)).
  (8) RECORDED — a post-solve freeze refusal keeps `closureConverged == true` with `ok == false`
  ("converged, then refused"); `freezeT` / `freezeMarginK` are filled only by a completed
  evaluation (absent on cancel / failure); the header states both.
  (9) FIXED (tests) — the e2e regex anchors `"closureIterations":1[,}]`, asserts the dumped
  `freezeT` and the station's `COOLANT_TABLE_CEILING` (IPA), and runs a REFUSAL arm at the fluid's
  freeze point requiring the `COOLANT_BELOW_FREEZE` text first; the degenerate gate pins `ret == mixedExit` byte for byte
  and `chillerOut.pressure == ret.pressure`; a two-branch case pins the split on the converted
  ṁ; the arithmetic-mean ambient term is BOUNDED by the equilibrium exchange
  `|q| \leq \dot m c_p |T_{amb} - T_{in}|` (recorded model boundary: D-E15-6's mean form is an
  NTU-small model; the ε-NTU form is a follow-on) and pinned at `UA/(\dot m c_p) = 5`.
  (10) FIXED — the blocker names what the parser persists but the engine refuses: `mdot` and
  `volumeFlow` both, a non-positive flow, `efficiency 
otin (0, 1]`, a negative ambient UA
  (strings pinned); the engine refuses the both-flows case too. D-E15-8's "supply density"
  wording vs the setpoint (chiller-out) density the code converts at is recorded here: the two
  coincide at M1 (no pump heat, the supply line is downstream of the conversion point).


M0 (α), 2026-10-30 — each found against the code while the lane landed, none silent:

- **Recorded, accepted: dome-less `Tsat` is the FLUID's property-validity ceiling, not the sampled
  span top.** D-E15-3 says "the table's upper validity bound `T_{hi}`"; `T_{hi}` is also the
  builder's span argument, which the prep sizes at `T_{in} + \max(10\ \text{K}, 1.5\,\Delta T_{est})`.
  A channel wall above that is routine (the shipped Water path puts `Tsat` 93 K above a 300 K
  inlet), so a span-top ceiling would raise `COOLANT_TABLE_CEILING` on nearly every brine run and
  say nothing about the fluid. Shipped: INCOMP ⇒ CoolProp's `Tmax` (373.15 K for MEG), library ⇒
  the band top (300 K), custom ⇒ the first zero-crossing of a negative `\rho`/`k`/`c_p` slope above
  the span, else `+\infty` (dumped as `null`). The closure's `peakWallT > table.Tsat` test is
  textually untouched; the 600 W pair in row (vii) shows the remap firing at 373.15 K.
- **Recorded, accepted: kind (a) leaves `freezeT` absent.** D-E15-3 says both "from `Tmin` for
  (a)" and "Water (a) keeps today's bytes: `freezeT` absent". Absent ⇒ the implicit
  `{coolprop, "Water"}` spec, so an explicit Water must equal the absent path; `PropsAPI::Tmin`
  also carries a +2 K margin and is an EOS floor, not a freeze point. The loop freeze guard (M1)
  therefore skips HEOS liquids — stated on the card when M5 lands.
- **Recorded, accepted: `SP_HIGH_EXIT_DT` is dropped on a dome-less table** (the prep-owned remap,
  `remapCoolantWarnings`): its text names "available subcooling to Tsat", which has no meaning
  against a validity ceiling. `SP_BOILING_ONSET` is remapped, not dropped.
- **Recorded, accepted: the library (c) table is the authored knots inside the span PLUS the two
  span endpoints** (values by the bath's own linear-in-T interpolation), so the prep's inlet
  anchor `T(h_{in}) = T_{in}` holds; `h` is the trapezoid from the first built knot. Over the full
  band the table IS the eight knots (row (iv)). Between knots the engine interpolates with
  Fritsch–Carlson on these knots where the bath used linear — the two consumers never share a
  lookup.
- **Recorded, accepted: the (iii) plate-level exit identity is gated at 1e-7 K against the
  wall-side `duty`** (realized 4.5e-9 K, the SP closure's Picard residual, not a table error); the
  coolant-side identity against `h_{mix}` and the march primitive hold at ≤ 1e-9 K as written.
- **Recorded, accepted: the dump's knot fingerprint is FNV-1a 64 (`knotHashFnv1a64`)**, not a
  SHA — the tree carries no SHA routine and the fingerprint's only job is reproducibility from the
  dump (the SHA-256 of the dump file itself is the status-table hash).
- **Recorded, accepted: the registry is `cryo::coolantLibrary()`** in `cryo/coolant_table.hpp`
  (there is no `cryo_props` namespace; the library is the always-built `cryo_coolant` target so the
  selector and the CoolProp-free kinds work in the light preset).
- **Recorded, accepted: the authored fluid reaches the prep as a side channel**, not through
  `ChannelFlowSpec` (types.hpp is the [F] file, touched only for `freezeT`): `PlateRunRequest::
  coolantFluid` → `WindowPlateSubmission` → `SolverThread::submitPlateAuto(…, fluid)` →
  `preparePlateRun(props, input, fluid)`; the CLI passes `plateRun->coolantFluid` the same way.
  `ChannelFlowSpec::refrigerant` carries the display name (`INCOMP::MEG-30%`, the label of a
  custom fluid), which is what the canonical input dump and every warning text show.
- **Recorded, accepted: an inlet below the fluid's freezing point refuses at the prep**
  (`COOLANT_BELOW_FREEZE`, the code D-E15-3 reserves for the loop) rather than silently anchoring
  the inlet at the clipped table floor; the M1 loop guard reuses the code.
- **Recorded, accepted: the custom-fluid EDITOR is M5.** M0's selector offers the registry rows
  (INCOMP solutions at a 30 % default with a mass-fraction field); a custom spec loaded from a
  design file is shown as "Custom: <label>" and can be left, not edited, in the card.
- **OPEN (owner): the ASHRAE freeze-point sanity check for 30 % MEG.** The kickoff's (ii) asks
  for the realized `258.57422213921586 K` (−14.58 °C) to be checked against the ASHRAE Fundamentals
  secondary-coolants freeze-point table. The Handbook is not available on this box, so the lane
  pinned the CoolProp (Melinder-fit) value and guards it with a 250–265 K plausibility band; the
  owner's read of the Handbook row closes this item.

## PR backlog review follow-up — 2026-10-31

- **PR #76, coolant identity during native lowering — fixed.** `lowerDesign` uses the authored coolant name with the existing Water default, matching the app input. The new CoolProp-free `plate::design_lower_coolant` test covers omitted, HEOS, INCOMP, library, custom and malformed fluid inputs under both inlet-source modes. Compiling the exact PR #76 parsing/lowering sources locally with GCC C++20 and FP contraction disabled gave ten failing identity checks before the fix and zero failures after it.

Validation scope: these corrections were compiled and exercised locally from an exact-source partial snapshot, and each received an independent Sol review. The loop runners use supported injected station evaluators and real orchestration/interpolation/line-loss code. Full native/CoolProp, app, GPU and canonical fixture-dump gates were not rerun in this workspace; those remain the release/merge gates. No existing test expectation or tolerance was weakened.

## Windows values of the loop-fixture dumps (2026-11-25, i9-10900K, w64devkit GCC 16.1.0)

Recorded on `9a7aaa21051aa011e5ead49f39e8d33575467121` per `docs/design/e17-e18-windows-handoff.md` P18; the aarch64 values above are not changed. Command: `--open <fixture> --plate-use-sample --run-plate-loop --cpu-threads N --dump-plate-loop-json <out>` with `CRYO_HOST_THREADS=N`, N = 1 and 4 (identical in every pair). Details are in the E17 status entry "Windows battery on the integration tip (2026-11-25, i9-10900K / TITAN RTX)".

| Fixture | Windows SHA-256 | Matches the aarch64 value |
| --- | --- | --- |
| `plate-e15-loop-secondary-setpoint` | `a980124c8c1e569d2b6e01b520c4df330ddb4b231b2a56ea8659f723534cc5ce` | no |
| `plate-e15-loop-secondary-ua` | `2a70acc02c60aab496b5ca3c5180d26dd7a09aa613602bfc0739b3b4291d9a31` | no |
| `plate-e15-loop-secondary-cycle` | `12557bffbbbd8057a1520904b3448366b1ece2b086aa1240352177d29d036ddd` | no |
| `plate-e15-loop-secondary-curve` | `6e2f2f7c60c05ba88f7628b3b7a500abd93906e85b6814211174abe6d841e2cd` | no |
| curve with `heatToFluid` (heat arm) | `aea1b51492a40423602e973dffad10004787c592d326e785ea727b97e84e7077` | no |
| `plate-e13-loop-series-e0` | `55ba4737c2eb9b73418d18b9f91344cbd842a10d5019e8d54ced2d729fa789e0` | yes |
| `plate-e13-loop-2x1` | `43c38881cc227567cff04e32006c643dab1f566cbe6f1b1941be0e3a2d40397f` | no (the x86-64 value already recorded above) |
