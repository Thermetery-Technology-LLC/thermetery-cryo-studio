# E15 Secondary Coolant Loop — status record

Kickoff: `docs/PLAN-E15-kickoff.md` (PROPOSED 2026-10-30; owner answered Q1–Q3 on 2026-10-30
(trailing field; constants + slopes; fixed-flow pump first); Q4 (fluid library) and Q5 (sink
order) take the recommendations unless the owner says otherwise; adoption pending the merge of
the M0 PR). Planning branch `plan/e15-coolant-loop`, based on the E14 completion
head `37bce19` (draft PR #74). No milestone has started; every row below is the skeleton the lanes
fill with command-verified evidence (a number read from a run on the gating box, a ctest name with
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
| D-E15-1 extend `plate.loop` / `PlateLoopSpec::secondary{}` (owner Q1 answered 2026-10-30: trailing field) | not started | |
| D-E15-2 `CoolantFluidSpec` → one `LiquidPropTable`; table built once at prep; CoolProp-free loop; custom = constants + slopes (owner Q2, 2026-10-30) | **M0 done** | `cryo/plate_loop.hpp` CoolantFluidSpec; `cryo/coolant_table.hpp` buildCoolantTable (cryo_props) + cryo_coolant (CoolProp-free registry/IPA/custom); M0 rows (i)–(vi) |
| D-E15-3 `Tsat` = validity ceiling for dome-less fluids; `freezeT` trailing optional | **M0 done (amended)** | `LiquidPropTable::freezeT` last; ceiling = the fluid's validity bound (recorded deviation); `remapCoolantWarnings`; M0 rows (ii), (vii) |
| D-E15-4 channels-card fluid selector; `channels.fluid` present-IFF | **M0 done** | `PlateChannelsUI::fluid`, `channelsToOjson` after `inletTemperature`, `design_file.cpp` parse, `patchCoolantFluid`; selector strings in `plate_panel_model`; M0 row (viii), `cryostudio::plate_panel_model` |
| D-E15-5 topology pump → supply → manifold → return → sink | not started | |
| D-E15-6 lines via `singlePhaseDP` with coolant `\rho, \mu`; fixed two-pass mean state | not started | |
| D-E15-7 sinks: setpoint / evaporatorUA / fromCycle | not started | |
| D-E15-8 pump fixed flow (M1), curve + fixed-40 bisection (M4), pump heat opt-in (owner Q3) | not started | |
| D-E15-9 closure: one unknown `T_{ret}`, damped Picard + secant, cap 20, mK data-deterministic exit | not started | |
| D-E15-10 Builder coupling targets the Evaporator part; `withThermalEvaporator`; `coupled.cpp` untouched | not started | |
| D-E15-11 design-file keys after `inlet`; sub-object all-or-nothing; patch chain; presets clear | not started | |
| D-E15-12 no bump; `(NO BUMP)` entries in `types.hpp` and `plate_loop.hpp` | **M0 half done** | `types.hpp` E15/M0 entry present; `NATIVE_ENGINE_VERSION` native-0.3.0 unchanged; the `plate_loop.hpp` entry is M1's (the loop engine is untouched at M0) |
| D-E15-13 present-IFF `PlateLoopResult::secondary{}`; canonical dump learns it | not started | |
| D-E15-14 E0 stations: `Tcoolant` derived, `hCoolant` authored (boundary) | not started | |
| D-E15-15 loop panel sections; strings in `loop_panel_model` | not started | |
| D-E15-16 CLI flags + ctests per milestone | **M0 done** | `--check-coolant-table`; `props::{incomp_table,custom_table,library_ipa}`, `cryostudio::{coolant_table_meg30,coolant_table_custom,coolant_table_ipa,plate_e2e_coolant_meg30}` |
| D-E15-17 determinism (grep guards, thread replay, table SHA in dump) | **M0 done** | `plate::determinism_guard` + `cryostudio::determinism_guard` green; thread byte-replay row (ix); `knotHashFnv1a64` in the table dump (recorded deviation: FNV, not SHA) |
| D-E15-18 non-goals held (two-phase, transient, graph parts, web) | **M0 held** | `git diff --stat -- src` EMPTY; `singlePhase/*.cpp` untouched (`git diff --stat -- native/libs/plate/src/channels/singlePhase` EMPTY) |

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
| (ix) thread byte-replay, rerun bitEqual | **done** | `cryostudio::plate_e2e_coolant_meg30`: `--cpu-threads 1` + `CRYO_HOST_THREADS=1` vs `4`/`4` dumps `cmake -E compare_files` identical (832,108 B); `props::custom_table` rerun `duty` / `mixedExitTemperature` bit-equal; `plate_e2e_coolant.cmake` is the driver. |
| `--check-coolant-table` registered in `headless_dispatch` | **done** | `HeadlessCommand::CoolantTable` between `SlhxValidation` and `Transient`; `cryostudio::headless_dispatch` (selector + precedence) and `cryostudio::cli_options` (two operands; one ⇒ ignored) PASS; three ctests `cryostudio::coolant_table_{meg30,custom,ipa}` pin the verdict lines. |
| Adversarial review before the [F] gate | **done** | 2026-10-30 self-review + advisor pass; findings and dispositions under "Recorded deviations" below (ceiling semantics, kind-(a) `freezeT`, `SP_HIGH_EXIT_DT` suppression, library endpoints, Picard-residual gate, FNV fingerprint, `coolantLibrary` namespace). |
| Gate command green | **done** | The M0 regex `ctest -R "props::(props_parity\|sat_interp\|inlet_quality\|incomp_table\|custom_table\|library_ipa)\|plate::(singlephase_golden_test\|singlephase_unit\|system\|determinism_guard)\|app::app_state\|cryostudio::(plate_cli_json\|save_roundtrip\|headless_dispatch\|cli_options)"` plus `cryostudio::(plate_panel_model\|results_panel_model\|region_editor_model\|coolant_table_meg30\|coolant_table_custom\|coolant_table_ipa\|plate_e2e_coolant_meg30\|plate_e2e_coolant_ceiling\|solver_thread\|determinism_guard)\|coupled::coupled_golden\|cpu::conduction_golden`: first final run 25/25, final tree 27/28 — every M0-regex test PASS; the one red row is `cryostudio::solver_thread`, whose failing assertions are EXACTLY the E14-recorded pre-existing transient race pin (`checkTransientMailbox`: "race pin: the first completion is march A's" / "cancel(A) -> submit(B) leaves A CANCELLED", then ~945 s of polling; `docs/design/e14-load-placement-status.md` "transient race pin is timing-dependent"); the SAME committed source passed that test in 4.29 s inside the first final battery, and the E15 case `checkCoolantPrepAndRemap` in that binary passes (no E15 FAIL line in any run). Light preset (`dev-w64devkit`, CoolProp OFF): build exit 0; `props::custom_table`, `props::library_ipa`, `cryostudio::coolant_table_{custom,ipa}`, `cryostudio::{cli_options,headless_dispatch,headless_dispatch_e2e,plate_panel_model,results_panel_model,region_editor_model,save_roundtrip}`, `app::app_state`, `plate::{singlephase_unit,determinism_guard}` PASS; its `solver_thread` shows the same pre-existing race pin. |

## M1 (β) — closed loop, lines, fixed-flow pump, setpoint sink

| Item | State | Evidence |
|---|---|---|
| (i) absent ⇒ byte-identical; degenerate secondary ⇒ plain-loop subtree bytes, 1 iteration | not started | |
| (ii) series exact rise with line gains ≤ 1e-9 K | not started | |
| (iii) line ΔP == `singlePhaseDP` 1e-12; hand Darcy 2 % | not started | |
| (iv) inventory `==` | not started | |
| (v) manifold pressure == pump datum − supply drop | not started | |
| (vi) freeze margin warn / refuse | not started | |
| (vii) laminar disclosure on MPG, none on Water | not started | |
| (viii) cancel + failure shapes | not started | |
| (ix) design-file round-trip, sub-object rule, presets, stale clear | not started | |
| (x) thread byte-replay, rerun, `coupled::determinism_guard` | not started | |
| (xi) `(NO BUMP)` entries present | not started | |
| Adversarial review before the [F] gate | not started | |
| Gate command green | not started | |
| Demo numbers recorded (MEG 30 %, 20 L/min, 2 × 6 m, −15 °C) | not started | |

## M2 (γ) — evaporator-UA sink, closure

| Item | State | Evidence |
|---|---|---|
| (i) sink law 1e-9; energy closure 1e-6 | not started | |
| (ii) `UA → ∞` ≡ setpoint ≤ 1e-6 K; `UA → 0` refuses | not started | |
| (iii) monotonicity in `UA` and `\dot m` | not started | |
| (iv) iteration count realized `==` pin; stiff case hits cap | not started | |
| (v) setpoint fixture bytes unchanged | not started | |
| (vi) replay / rerun | not started | |
| Adversarial review before the [F] gate | not started | |
| Gate command green | not started | |

## M3 (δ) — Builder coupling

| Item | State | Evidence |
|---|---|---|
| (i) energy invariant across the seam ±0.2 % | not started | |
| (ii) apply writes Evaporator node `==`; coldplate untouched | not started | |
| (iii) seven plate-coupled goldens byte-frozen; `coupled.cpp` diff EMPTY | not started | |
| (iv) refusals pinned | not started | |
| (v) standalone vs coupled sink agree ≤ 1e-3 K | not started | |
| (vi) replay / rerun / `--check-spec` smoke | not started | |
| Adversarial review before the [F] gate | not started | |
| Gate command green | not started | |

## M4 (ε) — pump curve

| Item | State | Evidence |
|---|---|---|
| (i) curves meet 1e-9 after exactly 40 | not started | |
| (ii) flat curve ≡ fixed flow | not started | |
| (iii) pump heat `==` | not started | |
| (iv) no-intersection refusal | not started | |
| (v) `plateSolves == 40 ×` fixed-flow count | not started | |
| (vi) replay / rerun | not started | |
| Adversarial review before the [F] gate | not started | |
| Gate command green | not started | |

## M5 (ζ) — loop panel

| Item | State | Evidence |
|---|---|---|
| (i) `cryostudio::loop_panel_model` strings/tones/thresholds pinned | not started | |
| (ii) custom-fluid editor validation (sign crossing); spec `==` CLI fixture | not started | |
| (iii) fluid readout row 1e-9 | not started | |
| (iv) `cryostudio::determinism_guard` green | not started | |
| (v) owner walkthrough recorded before any push | not started | |
| (vi) no `*_ENGINE_VERSION` bump | not started | |
| Adversarial review before the gate (the [O] knot-editor model) | not started | |
| Gate command green | not started | |

## Recorded deviations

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
