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
| D-E15-2 `CoolantFluidSpec` → one `LiquidPropTable`; table built once at prep; CoolProp-free loop; custom = constants + slopes (owner Q2, 2026-10-30) | not started | |
| D-E15-3 `Tsat` = validity ceiling for dome-less fluids; `freezeT` trailing optional | not started | |
| D-E15-4 channels-card fluid selector; `channels.fluid` present-IFF | not started | |
| D-E15-5 topology pump → supply → manifold → return → sink | not started | |
| D-E15-6 lines via `singlePhaseDP` with coolant `\rho, \mu`; fixed two-pass mean state | not started | |
| D-E15-7 sinks: setpoint / evaporatorUA / fromCycle | not started | |
| D-E15-8 pump fixed flow (M1), curve + fixed-40 bisection (M4), pump heat opt-in (owner Q3) | not started | |
| D-E15-9 closure: one unknown `T_{ret}`, damped Picard + secant, cap 20, mK data-deterministic exit | not started | |
| D-E15-10 Builder coupling targets the Evaporator part; `withThermalEvaporator`; `coupled.cpp` untouched | not started | |
| D-E15-11 design-file keys after `inlet`; sub-object all-or-nothing; patch chain; presets clear | not started | |
| D-E15-12 no bump; `(NO BUMP)` entries in `types.hpp` and `plate_loop.hpp` | not started | |
| D-E15-13 present-IFF `PlateLoopResult::secondary{}`; canonical dump learns it | not started | |
| D-E15-14 E0 stations: `Tcoolant` derived, `hCoolant` authored (boundary) | not started | |
| D-E15-15 loop panel sections; strings in `loop_panel_model` | not started | |
| D-E15-16 CLI flags + ctests per milestone | not started | |
| D-E15-17 determinism (grep guards, thread replay, table SHA in dump) | not started | |
| D-E15-18 non-goals held (two-phase, transient, graph parts, web) | not started | |

## M0 (α) — fluid source

| Item | State | Evidence |
|---|---|---|
| (i) absent ⇒ byte-identical table + fixture SHA matrix | not started | |
| (ii) `INCOMP::MEG-30%` table shape, `freezeT` realized pin | not started | |
| (iii) constant custom fluid `h(T) = c_p (T - T_0)` ≤ 1e-12; exit T ≤ 1e-9 K | not started | |
| (iv) library IPA == `bath_ipa_props.cpp` knots, `freezeT == 184` | not started | |
| (v) `INCOMP::Water` vs HEOS Water 0.5 % / 5 % | not started | |
| (vi) refusals: unknown / fraction range / table invalid / clipped | not started | |
| (vii) `SP_BOILING_ONSET` vs `COOLANT_TABLE_CEILING` by kind | not started | |
| (viii) design file `channels.fluid` round-trip, malformed ⇒ absent | not started | |
| (ix) thread byte-replay, rerun bitEqual | not started | |
| `--check-coolant-table` registered in `headless_dispatch` | not started | |
| Adversarial review before the [F] gate | not started | |
| Gate command green | not started | |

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

None yet. ("Recorded, accepted: …" entries go here as lanes land.)
