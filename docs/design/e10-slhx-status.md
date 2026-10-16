# E10 — Cap-Tube Suction-Line HX Effectiveness Model: status

Records the state of E10 (α: ε-NTU model + wiring + inertness/direction gates; β: calibration +
fail-closed validation + surfacing; γ: source access unblocked, held-out UA′ recalibration not yet
performed).
Plan of record:
[PLAN-E10-kickoff.md](../PLAN-E10-kickoff.md) (adopted 2026-07-27; α closed same day with three
recorded amendments + one review-disposed deviation). Branch `claude/e10-kickoff`, PR #20.
NATIVE-ONLY throughout (open-core exception, no web twin anywhere in this epic — CLAUDE.md/AGENTS.md).
Local `ctest` is the gate of record.

## Status — α (model + wiring + inertness/direction gates)

| Item | State | Evidence |
|---|---|---|
| α [F] contracts + badge swap | **DONE** | No new spec fields (`lengthHX` already plumbed by the PR #19 deferral, `53f608f` lineage on main). `CAPTUBE_HX_UNMODELED` retired, `CAPTUBE_HX_APPROX` (Info) registered in the same commit (native-only warnings registry, same parity exemption). RECORDED (β review finding): D-E10-5 specified honesty text "ε-NTU with a single calibrated UA′; correlation-grade", but α shipped a reworded message. The current `loopWarnings` text says "UA' effectiveness-anchored; RP-948 recalibration pending held-out qualification"—source access is no longer the blocker, but the magnitude remains correlation-grade. `LoopResult` gains `qSuctionHX` (post-assigned, present IFF the term was active — the determinism presence rule). |
| α [O] engine (D-E10-1/2/3) | **DONE** | Counterflow ε-NTU closure (`q_hx = ε·ṁ·cp_v·(T3 − T_evapOut)`, `ε = 1 − exp(−NTU)`, `NTU = UA′·L_hx/(ṁ·cp_v)`, single tunable `UA′`) wired into `evalCycleCore` across the `capTubeConditions` seam, both singleStage and cascade (per stage). Two-stream application per D-E10-2: suction `h1 = h_evapOut + q_hx/ṁ`, compressor-inlet re-flashed at (P1, h1); tube side `h3′ = h3 − q_hx/ṁ`, subcool/ρ3 recomputed from (Pin, h3′), `h4 = h3′` (Qevap gains exactly q_hx). The suction heat-gain restructure applies the HX contribution regardless of line ΔP (previously gated inside the `dPsucTotal > 0` branch) while holding existing `suction->heatGain` behavior byte-identical when `lengthHX` is absent. No new solver unknown (D-E10-3): q_hx evaluated explicitly off the current iterate, same 3-unknown square system, same unknown↔residual index pairing (bisection fallback untouched). Determinism greps clean (no chrono/rand; FP contraction off). |
| α [O] tests | **DONE** | Absent/zero ⇒ bit-identical (extends the PR #19 solve-level twin gate). Gated per amendment A3's STRUCTURAL replacement of the originally-planned naive direction gates: duty sign per rig (forward > 0, reverse < 0), the definitional superheat lift (flange vs evaporator-outlet, sign follows q), few-percent boundedness of all equilibrium shifts, all-green convergence across the pre-floodback L_hx band, and an honest refusal (`NEGATIVE_SUPERHEAT_LIMIT` + non-convergence, never a silent number) beyond it. Cascade per-stage independence exercised (solve-level cascade per-stage SLHX coverage itself recorded deferred — the closure lives in the shared `evalCycleCore` funnel; in-file skip note in `cycle_flooded_test.cpp` documents the geometry-portability blocker). Two-phase-inlet path exercised per amendment A4's actual behavior, not the originally-planned q_hx=0 clamp (see Recorded deviations below). |
| α amendments (recorded at gate close, 2026-07-27) | **RECORDED** | **A1 — signed duty** (amends D-E10-1): the `max(0,·)` clamp on q_hx is removed; reverse transfer (suction gas hotter than the condensate → q_hx < 0, gas de-superheats, tube inlet loses subcool) is modeled — physically real for a soldered contact and numerically required (the clamp placed a derivative kink exactly at the counterflow self-regulation point; the square solver plateaued on the corner, observed residual ~6e-2, q pinned at the kink). **A2 — correlation-facing subcool** (amends D-E10-2): the HX-boosted subcooling is NOT fed into the base model's empirical `(1 + 0.1·ΔT_sc)` term — that lever stays condenser-referenced as calibrated (double-leverages a ±25%-class term and flips the sign of `∂(m_tube − m_comp)/∂SH`, defeating the solver's bisection fallback); duty reaches the tube through the physical state instead (h3/h4, ρ3). **A3 — structural gates** (amends the α milestone bullets): measured on the forward rig (hot-ambient condenser, q = +32.7 W @ 0.75 m), system-level equilibrium redistribution dominates per-mechanism directions (flange superheat NET FELL 7.05 → 5.80 K, Qevap netted −0.26%, dischargeT −1 K); α therefore gates duty sign, the definitional superheat lift, boundedness, and honest refusal rather than naive per-mechanism direction signs. **A4** — see Recorded deviations below (this one surfaced FROM the adversarial review, not authored ahead of it). |
| Gate α battery | **PASSED** | Native full battery `ctest --test-dir build\dev-w64devkit-full --output-on-failure` → **100% tests passed, 0 tests failed out of 169**. Landed in commit `437faa9` "cycle(slhx): E10α — signed ε-NTU suction-line HX model live for cap-tube lengthHX", 18 files, +531/−142. Web untouched (no web file in the change; NATIVE-ONLY epic, no web gate reads the changed files). |
| α adversarial review (D-E3-6 lineage) | **DISPOSED** (2026-07-27) | 14 agents: **1 MAJOR**, 4 refuted-with-corrections applied, 13 minor dispositioned. The 1 MAJOR — D-E10-7's flash-conservatism was not implemented (α computes q_hx from the condenser-referenced sensible states regardless of liquid-line flash, not the planned q_hx=0-under-flash clamp) — was disposed via **amendment A4**: recorded as an accepted deviation rather than patched in code. Rationale (kickoff record): the ε-model's own mechanism (added tube-inlet subcooling) physically counteracts flash, the original conservatism guarded against the RETIRED π3 term's behavior rather than this closure's, and `LIQUID_LINE_FLASH` still raises honestly when the effective state flashes; the full two-phase-inlet ε question is carried to γ (D-E10-7). Per-item disposition detail for the 4 refuted-with-corrections and 13 minor findings travels with the α close commit message (`437faa9`). |

## Status — β (calibration + fail-closed validation + surfacing)

Delivered 2026-07-28 in the two E10 β/γ close commits on `claude/e10-kickoff` (PR #20) — the β
commit carries the gate/evaluator/sweep/UI code, the γ commit the wet-suction guard,
dispositions, and docs.

| Item | State | Evidence |
|---|---|---|
| β [O] calibration (D-E10-4) | **DONE (today)** | Fail-closed native CLI validation gate `cryostudio --check-slhx-validation` landed (ctest `cryostudio::slhx_validation`, labels `app;cycle;coolprop`, `PASS_REGULAR_EXPRESSION` "SLHX VALIDATION: ALL CHECKS PASSED"), measured green locally: Eq.(5)@Example-5 = **11.959 kg/h** vs 10.5 anchor (+13.9%, inside the ±16% band — Wolf & Pate's own ±10% quoted agreement compounded with four-chart-read noise); Eq.(6)@Example-6 = **4.101 kg/h** vs 3.9 (+5.2%); Figure-61 shape ratios **1.1329** and **1.0130**, both in-band; ε-chain @Example-5: ε=**0.9892**, flow ratio **1.0342** (band [1.0, 1.10]). Evidence line: `cryostudio --check-slhx-validation → SLHX VALIDATION: ALL CHECKS PASSED (exit 0, 2026-07-28)`. |
| β [cross-check] Domanski & Didion sign structure (D-E10-4) | **DONE (today)** | Recomputed with CoolProp properties (the 1994 CSD-EOS magnitudes are known not to transfer — sign structure only): gainers R134a +2.09%, R600a +3.37%, R404A +5.00%, R507A +5.34%, R1234ze(E) +3.69%, R290 +2.33%; losers R717 −3.53%, R32 −2.12%. |
| β [O] refrigerant sweep (full curated fluid list) | **DONE (today)** | `cycle_slhx_sweep_test` (ctest `cycle::cycle_slhx_sweep_test`, labels `cpu;coolprop`, ~6 s): component tier runs the exact ε-NTU chain for ALL 21 curated fluids (list from `PropsAPI::fluids()`, so future list edits auto-covered; size ≥ 21 + R1234ze(E)/R717/R744/R290/R134a membership asserted — the never-prune standing decision) with scale-free physics gates (ε ∈ (0,1), forward duty > 0, subcool boost > design, ρ3 up, flow ratio ∈ [1.0, 1.15]); solve tier converges EVERY curated fluid absent AND with an active HX on an auto-scaled rig (operating-point-corrected bore sizing + deterministic interior-targeting retry ladder + NTU-comparable L_hx with bounded intensity back-off), gating badge/`qSuctionHX` presence and bounded equilibrium shifts (max observed: dQevap 0.57%, dmdot 1.31%, d dischargeT 3.39 K vs gates 10%/10%/8 K). Notable measurements recorded below (floodback-is-an-NTU-boundary; R23 flat equilibrium). |
| β [S] UI/results surfacing (q_hx + both superheats + inspector tooltip) | **DONE (today)** | `results_view.cpp` loopCard: native-only rows guarded by `qSuctionHX` presence — "Suction-line HX duty" (`fmtQ`, signed) and "Superheat at evap outlet" (`fmtK(TevapOut − Te)`, the documented Te-relative reading) — satisfying D-E10-3's both-readings requirement (the existing "Superheat / Subcool" row stays the compressor-flange reading). `inspector.cpp` cap-tube tooltip updated: "Length soldered to the suction line — modeled as a counterflow ε-NTU exchange (correlation-grade UA′); 0 = adiabatic tube". |
| β [S] docs (CLAUDE/AGENTS open-core entry update; PLAN-v2 amendment; release note) | **DONE (today)** | Release note per D-E10-6: [`docs/RELEASE-NOTES.md`](../RELEASE-NOTES.md) **0.8.0** (released 2026-07-28 from `fbbb33f`). PLAN-v2 "Amendment 2026-07-28 — E10 β+γ" appended; CLAUDE.md/AGENTS.md open-core cap-tube entry rewritten to the B1/γ truth (byte-twin verified: `diff <(tail -n +13 CLAUDE.md) <(tail -n +13 AGENTS.md)` empty). |
| Gate β (validation gate + full battery + adversarial review; epic close) | **PASSED** (2026-07-28) | Validation gate green (`cryostudio --check-slhx-validation → SLHX VALIDATION: ALL CHECKS PASSED`, incl. the review-added UA′ chart-basis anchor ε = 0.661309 ∈ [0.55, 0.75]). Full native battery post-review-fixes: `ctest --test-dir build\dev-w64devkit-full` → **100% tests passed, 0 tests failed out of 171** (169 α-era + `cryostudio::slhx_validation` + `cycle::cycle_slhx_sweep_test`). Adversarial review: 4 Sonnet lenses (correlation physics / determinism-presence / test integrity / docs-vs-code) — 7 MAJOR raised: 5 fixed (vacuous ε band → chart-basis UA′ anchor + pin; sweep gating semantics → frozen `kSolveGated` list + subset guard; stale "pending β calibration" wording in badge message/registry/captube.hpp; status-ledger polarity errors), 2 dispositioned with rationale (all-or-nothing-gate margin → frozen-list semantics + TIMEOUT + drift-only-on-deliberate-CoolProp-bump argument; CLOSED-declared-mid-gate → evidence completed before the close commit, this row). 17 minor: 15 fixed, 1 refuted (the Table 3 (μf−μg)/μg citation IS primary-verified from the licensed p. 11.28), 1 kept-with-comment (the q > 0 wiring sanity check). |

## Status — γ (source evidence follow-up)

Kickoff scoped γ as "recorded, not committed": bench-data recalibration, the full Eq.(5)
cross-check mode (PR #18's idea), and the two-phase-inlet ε question (D-E10-7). The licensed
RP-948 final report became available on 2026-07-30. It settles the π11 question directly and
provides measured temperatures/mass flow suitable for a held-out UA′ calibration. Access is
unblocked; a replacement constant has not been qualified.

| Item | State | Evidence |
|---|---|---|
| γ Wolf & Pate Eq.(5)/(6) evaluator (PR #18's idea) | **DONE; EVIDENCE STRENGTHENED 2026-07-30** | `native/libs/cycle/include/cryo/cycle/wolf_pate.hpp` + `native/libs/cycle/src/wolf_pate.cpp`. The μgc denominator is now supported by direct reconstruction: Appendix-A inputs + Appendix-F properties reproduce all 13 R-134a Appendix-I Eq.(11.1) predictions within about 0.8%; the repeatedly printed μfc form is about 39.3% low across all 13. The earlier Table-3/Example-5 reasoning is superseded as the decision basis. |
| γ RP-948 applicability context | **DONE 2026-07-30** | `WolfPateSubcooledInputs`/`WolfPateQualityInputs` now carry optional-but-required-for-qualification `Li` and `Ds`. Range checks fail closed when either is missing or outside the RP-948 facility ranges (0.1524–0.6096 m and 4.9276–8.1026 mm). The roughly 3.40 m Dirik entrance comparison is the concrete long-entrance failure evidence. Pure C++ tests pin missing, boundary, and extrapolation cases. |
| γ Example-6 marginal-Lc note | **RECORDED** | ASHRAE's own worked Example 6 uses Lc = 2.0 m, 32 mm below Table 4's fitted floor of 2.032 m (= 80 in) and omits Li/Ds. The validation gate therefore asserts three applicability violations: marginal Lc plus the two missing-context guards. The equation-only mass-flow anchor remains valid as a source reconstruction check, not a qualified application. |
| γ wet-suction guard (recorded α limit (b)) | **CLOSED (today)** | Closed by ANALYSIS plus a detection net, never a floor (a state-conditional clamp is the A1 derivative kink): with the sensible closure `T1 = (1-\varepsilon)\cdot TevapOut + \varepsilon\cdot T3pre` is a convex combination, so reverse transfer can only pull the suction gas toward the condensate temperature — crossing the dew line requires the pathological corner subcool > lift. The corner is detected (`loopModel.cpp`: h1 < hdew(P1) after reverse transfer, computed only when q_hx < 0 so the absent/forward paths are untouched) and surfaced as `SUCTION_WET_VAPOR` (Warning, native-only registry, parity-exempt). Emission mechanics unit-gated in `cycle_components_test` (present iff slhxActive ∧ slhxWetSuction; gated silent otherwise). |
| γ two-phase-inlet ε disposition (D-E10-7 → D-E10-8) | **CLOSED (today)** | D-E10-8 (recorded in `captube.hpp` + the kickoff): the drive stays CONDENSER-referenced for flashed tube inlets too. Quantified: a 40 kPa liquid-line drop shifts Tsat by ~1.2–1.3 K (R134a, 1.2–1.4 MPa) ≈ 3.5% of a ~36 K drive — second-order against a correlation-grade UA′, while a state-conditional drive switch would place a derivative kink at the flash boundary (the A1 lesson). `LIQUID_LINE_FLASH` continues to carry the honesty (A4). A true two-phase-inlet ε model remains separate, unimplemented research and is not implied by the subcooled calibration harness. |
| γ bench-data recalibration of UA′ | **UNBLOCKED / NOT YET RECALIBRATED** (2026-07-30) | The licensed RP-948 raw temperature and mass-flow tables provide a measured basis. A strict internal harness now accepts operator-local CSV, rejects schema/nonfinite/nonphysical inputs, fits one UA′ on a declared fit split, and emits aggregate fit/holdout evidence only; the PDF and extracted rows remain outside Git. A preliminary, non-holdout first-15 R-134a check found ε=0.544–0.860 and effective UA′=1.62–3.01 W/(K m) (mean/median 2.187/2.178); this is feasibility evidence only. `kSlhxUAPerMeter` remains 1.5 pending the documented held-out multi-fluid procedure. See [`docs/validation/rp948-slhx-calibration.md`](../validation/rp948-slhx-calibration.md). |
| γ gate / adversarial review | **PASSED** (2026-07-28) | Shared with Gate β (one 4-lens review + one battery covered the whole β/γ change set — see the Gate β row for the full disposition; the γ-specific findings were the SUCTION_WET_VAPOR truth-table cell, the registry-comment staleness, and the wet-suction "iff" coverage, all fixed). |

## Recorded deviations / notes

- **π11 denominator: direct reconstruction disposition.** RP-948 repeatedly prints
  `(\mu_{fc} - \mu_{gc})/\mu_{fc}` (Table 5.1 p. 79, Eq. 11.1 definitions p. 183, Appendix H Eq. H.31 p. 444),
  and the Handbook repeats it. The report's own computed results prove that printing was not used:
  reconstruction of all 13 R-134a Appendix-I predictions from Appendix A/F reproduces every value
  within about 0.8% with μgc, while μfc is about 39.3% low throughout. The implementation uses
  μgc as a repeated publication/typesetting defect established directly from the original
  source. Table-3 analogy and Handbook Examples 5/6 remain corroborating regression context only.
- **Example-6 marginal Lc and missing context.** ASHRAE's own Example 6 uses Lc = 2.0 m, 32 mm
  short of Table 4's fitted floor of 2.032 m (80 in), and does not state Li/Ds. Recorded as a known
  limitation of the worked example; the validation gate now expects all three applicability
  violations while retaining the equation-only numeric pin.
- **Li/Ds are applicability guards, not new fitted terms.** RP-948 varied Li and Ds only inside
  0.1524–0.6096 m and 4.9276–8.1026 mm. Their statistical insignificance inside that apparatus
  does not justify extrapolation. In particular, the report attributes material overprediction
  on Dirik's roughly 3.40 m entrance data to flashing upstream of the heat-exchange section.
- **Adiabatic base correlation's absolute level, out of E10 scope.** At the Example-5 geometry the
  adiabatic base correlation (pre-existing, retired-π3-independent) evaluates to 2.508 kg/h against
  the 10.5 kg/h chart anchor. This absolute-level gap is RECORDED but explicitly OUT OF SCOPE for
  E10 per the kickoff's "Out of scope" section: "any change to the adiabatic base correlation."
  E10 only adds the SLHX ε-NTU term on top of whatever the base correlation returns.
- **A2 composition measurement (confirms amendment A2's rationale).** Measured check: feeding the
  HX-boosted subcool into the base model's empirical 0.1/K lever (the composition amendment A2
  explicitly rejects) would give ×2.11 at the Example-5 geometry — a large, unvalidated swing that
  numerically confirms why A2 keeps that lever condenser-referenced instead of letting the SLHX
  duty double-leverage it.
- **Floodback is an NTU boundary, not a geometric one (β sweep measurement).** On the ~250 W
  auto-scaled rigs (mass flow ~10× below the golden-mirror rig) a fixed L_hx = 0.75 m meant
  NTU ≈ 1.1 and 20/21 fluids honestly refused with `NEGATIVE_SUPERHEAT_LIMIT` — the α floodback
  regime reproduced on cue by dimensionless intensity, not tube length. Fluids with strong
  suction-density feedback (R717 first — the classic D&D loser) reach the boundary at ~5× less
  NTU than the R134a class: the D&D penalty structure showing up as solver behavior. The sweep
  therefore holds NTU comparable (≈0.3, backed off where needed; per-fluid L_hx printed).
- **R23's near-flat equilibrium.** At its 193/243 K rating point R23's tube-vs-compressor balance
  is nearly flat in the superheat unknown: from an absent solve at SH 27.2 K, a 2.9 W duty moved
  the equilibrium 20 K (+10.8% flow, −24 K discharge). Landing the rig interior (SH ≈ 11 K via
  the finer ladder step) restores a modest, R134a-class response — recorded as a rig-conditioning
  note for anyone extending the sweep.
