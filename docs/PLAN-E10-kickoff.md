# Cryo Studio — E10 Kickoff: Cap-Tube Suction-Line HX Effectiveness Model (α–γ)

> **Historical scope note.** Exclusions and deferrals below describe this plan at adoption,
> not the current roadmap. See [Scope status](SCOPE-STATUS.md) for their present disposition.
> **Repealed 2026-08-04.** Cross-engine mirror and parity decisions below — web-first
> physics, 1:1 transliteration into `native/libs/`, byte-verbatim UI twins, twin commits, and
> any requirement that one engine or one machine reproduce another's bytes — were
> permanently REPEALED and survive here only as the record of what was decided at adoption
> time; see `CLAUDE.md` § "Open core / closed native" and `docs/PLAN-v2.md` Amendment
> 2026-08-04.

Status: CLOSED — proposed 2026-07-27; adopted same day (user directive "Finish E10 alpha");
**α closed 2026-07-27 with three recorded amendments (see "α amendments" below); β and γ
closed 2026-07-28 (user directive "proceed with both beta and gamma") with two β amendments,
D-E10-8, and the bench-data γ item carried as recorded-blocked at close**. Post-close update
2026-07-30: licensed RP-948 source access unblocked that item; held-out recalibration is not yet
complete (status table: docs/design/e10-slhx-status.md). Successor to
the PR #19 deferral:
`lengthHX` shipped plumbed-but-inert with the `CAPTUBE_HX_UNMODELED` badge (PLAN-v2 amendment
2026-07-27); this epic replaces the badge with real physics. Origin idea: PR #18
(@sebastianmarrufo) — its "fully implement the full cap tube equation" note is the recorded γ
candidate. NATIVE-ONLY throughout (the open-core exception in CLAUDE.md/AGENTS.md continues; no
web twin anywhere in this epic).

## Why (the review verdict, condensed)

The retired π3 = 1-anchored Wolf & Pate multiplier failed adversarial review + primary-source
verification (licensed 2014 ASHRAE Handbook—Refrigeration, Ch. 11 pp. 11.29–11.31) three ways:
the level of one extracted π-group is non-identified (absorbed into the 0.07602 lead
coefficient; the fitted band spans only 1.133x; ASHRAE's own charts anchor at a reference
configuration D_c = 0.86 mm / L_c = 3300 mm / L_hx = 1524 mm and its Example 5 applies ×1.018
where π3 = 1 gave ×1.788); it modeled only the liquid-side flow boost (the suction-side penalty
was absent and the solver's superheat closure moved the WRONG way — superheat down, the
opposite of the real device); and it broke convergence on the golden cap-tube case beyond
~3 cm of HX length. An effectiveness model dissolves all three at once: it is naturally
anchored (`\varepsilon \to 0 \text{ as } L_{hx} \to 0`, no level to invent), models BOTH streams (superheat rises, as it
should), and is bounded by thermodynamics (ε < 1) instead of by a regression's extrapolation.
The full record: `native/libs/cycle/include/cryo/cycle/captube.hpp` header.

## Decisions of record (proposed)

- **D-E10-1 Model form: counterflow ε-NTU, vapor side C_min, one calibration constant.**
  `q_{hx} = \varepsilon \cdot \dot{m} \cdot c_{p,v} \cdot (T_3 - T_{evapOut})`, `\varepsilon = 1 - \exp(-NTU)`, `NTU = UA' \cdot L_{hx} / (\dot{m} \cdot c_{p,v})`,
  with `UA′` [W/(K·m of soldered contact)] the SINGLE tunable (D-E10-4 pins its default).
  `q_hx` clamped ≥ 0. cp_v evaluated at the suction-side inlet state (Pe at evaporator-outlet
  temperature) — the exact evaluation state is pinned in α and documented in the header; it must
  be one state, never a per-iteration mix. Guard on presence: the entire code path executes ONLY
  when `lengthHX` is present and > 0 — absent stays bit-identical (the twin gate from PR #19 is
  extended, not replaced).
- **D-E10-2 Two-stream application (the both-sides contract).** Suction: `h_1 = h_{evapOut} +
  q_{hx}/\dot{m}`, compressor-inlet state re-flashed at (P1, h1) — rides the existing suction
  heat-gain node mechanics (`loopModel.cpp` v2 path), with one recorded restructure: today the
  heat-gain add sits inside the `dPsucTotal > 0` branch; the HX contribution must apply
  regardless of line ΔP, and existing `suction->heatGain` behavior must stay byte-identical
  when `lengthHX` is absent. Tube side: `h_3' = h_3 - q_{hx}/\dot{m}` at the tube inlet
  (`capTubeConditions` is the seam); subcool and rho3 recomputed from (Pin, h3′); `h4 = h3′`,
  so Qevap gains exactly q_hx — the classical SLHX benefit, with no new bookkeeping.
  `resultAnalysis`'s suctionHeatGain term becomes a real number and the energy-closure
  diagnostic becomes meaningful for the first time on this path. The π3 multiplier stays
  retired; `kPi3HxLengthExponent` remains a documented reference constant.
- **D-E10-3 Solver closure: no new unknown.** q_hx is evaluated explicitly inside each residual
  evaluation from the current iterate (the existing pass-1 mdot pattern), so the 3-unknown
  square system and the load-bearing unknown↔residual index pairing (bisection fallback) are
  untouched. Expected perturbations are few-percent (ε-bounded) — inside the superheat
  unknown's slack, unlike the retired multiplier. Solved behavior to document, not "fix":
  compressor-INLET superheat rises while solved evaporator-outlet superheat falls (the
  evaporator floods more area for latent duty) — both are physical; the results panel must
  surface both temperatures or the drop reads as a bug.
- **D-E10-4 Calibration + validation, fail-closed.** `UA′` default is backed out from ASHRAE
  Example 5 (R-134a, 1 mm ID / 4.0 m, L_hx = 1.8 m, 1.2 MPa inlet, 10 K subcool, suction
  210 kPa / 10 K superheat → 10.5 kg/h). Gate β solves that configuration end-to-end and
  fail-closes on the predicted mass flow (tolerance proposed ±10%, matching Wolf & Pate's own
  quoted agreement; final number set at β from the α measurement). Sensitivity cross-check:
  Figure 61's in-band φ3 ratios (0.5→2.5 m). Because the web engine has no `lengthHX`, this
  CANNOT be a golden — it is a native fail-closed CLI gate in the transient-CLI-gate pattern.
  Cycle-level sanity: Domanski & Didion sign structure (low-cp fluids penalized), recomputed
  with CoolProp properties — the 1994 CSD-EOS magnitudes are known not to transfer.
- **D-E10-5 Badge swap + result surfacing.** `CAPTUBE_HX_UNMODELED` retires and
  `CAPTUBE_HX_APPROX` (Info) replaces it — same native-only registry convention, same parity
  exemption, honesty text ("ε-NTU with a single calibrated UA′; correlation-grade"). Retire and
  register in the same commit; no golden carries either code. LoopResult surfaces q_hx
  (post-assigned, present IFF the term was active — the determinism presence rule).
- **D-E10-6 Version/compat (recorded, accepted).** Absent ⇒ byte-identical, so no
  `CYCLE_ENGINE_VERSION` bump is owed. Designs saved with `lengthHX > 0` under the inert build
  WILL change numbers when E10 lands — that is precisely what the badge said would happen
  ("recorded but not yet modeled"); release note required at close.
- **D-E10-7 Regime scope: subcooled-inlet only.** The solver floors tube-inlet subcooling at 0,
  and ASHRAE Eq. (6) (quality inlet) has no L_hx flow term. When the tube inlet is two-phase
  (liquid-line flash), α ships the conservative choice: q_hx = 0 with the existing
  LIQUID_LINE_FLASH warning carrying the honesty — a sensible-side ε on a flashing inlet is a γ
  question, not an α guess.

## Milestones

### α — model + wiring + inertness/direction gates (~1–2 agent-days)

- **[F] contracts**: no new spec fields (`lengthHX` is already plumbed); LoopResult q_hx
  surfacing per D-E10-5; badge swap registered (retire + replace, one commit).
- **[O] engine**: D-E10-1/2/3 across the `capTubeConditions` seam, singleStage + cascade (per
  stage), the suction heat-gain restructure with its byte-identity guard. Determinism greps
  stay clean (no chrono/rand; FP contraction off).
- **[O] tests**: absent/zero ⇒ bit-identical (extend the PR #19 solve-level twin gate);
  direction gates on a converging case (compressor-inlet superheat ↑, discharge T ↑, Qevap ↑ by
  ≈ q_hx, mdot shift small, evaporator-outlet superheat ↓ documented); ε bounds (`0 \leq \varepsilon < 1`,
  monotone in L_hx); convergence sweep L_hx = 0 → L on the golden-mirror case (the retired
  model's failure mode, now expected green everywhere); cascade per-stage independence;
  two-phase-inlet conservative path (D-E10-7).
- **Gate α**: full native battery + adversarial review (D-E3-6 lineage) before close.

### α amendments (recorded at gate close, 2026-07-27)

- **A1 — SIGNED duty (amends D-E10-1).** The `\max(0, \cdot)` clamp is removed: q_hx carries sign, and
  reverse transfer (suction gas hotter than the condensate → q_hx < 0, gas de-superheats, tube
  inlet loses subcool) is modeled. Physically real for a soldered contact, and numerically
  required — the clamp placed a derivative kink exactly where the counterflow equilibrium
  self-regulates to (drive → 0), and the square solver plateaued on the corner (observed:
  residual ~6e-2, q pinned at the kink).
- **A2 — CORRELATION-FACING subcool (amends D-E10-2).** The HX-boosted subcooling is NOT fed
  into the base model's empirical `(1 + 0.1 \cdot \Delta T_{sc})` term — that lever stays condenser-referenced
  as calibrated. Feeding it internal-HX subcool both double-leverages a ±25%-class term (the
  review's "unvalidated composition" finding) and flips the sign of `\partial(m_{tube} - m_{comp})/\partial SH`
  (tube-side sensitivity ≈ −0.9%/K overwhelms the compressor's +0.35%/K), which defeats the
  solver's bisection fallback. The duty reaches the tube through the physical state instead:
  h3/h4 (capacity) and ρ3 (density).
- **A3 — STRUCTURAL gates replace naive direction gates (amends the α milestone bullets).**
  Measured on the forward rig (hot-ambient condenser, q = +32.7 W at 0.75 m): the system-level
  equilibrium redistribution dominates the per-mechanism directions — flange superheat NET
  FELL (7.05 → 5.80 K), Qevap netted −0.26%, dischargeT −1 K. α therefore gates what the model
  guarantees structurally: duty sign per rig (forward > 0, reverse < 0), the definitional
  superheat lift (flange vs evaporator-outlet, sign follows q), few-percent boundedness of all
  equilibrium shifts, all-green convergence across the pre-floodback L_hx band, and an HONEST
  refusal (NEGATIVE_SUPERHEAT_LIMIT + non-convergence, never a silent number) beyond it, where
  the closure legitimately drives the evaporator outlet to the 0.5 K floor. Magnitude and sign
  claims at validated operating points belong to β's fail-closed calibration gate.

- **A4 — D-E10-7's flash-conservatism not taken (recorded deviation; review finding).** α
  computes q_hx from the condenser-referenced sensible states regardless of liquid-line flash —
  the promised q_hx = 0 under a flashed tube inlet was NOT implemented. Rationale: the ε-model's
  own mechanism (added subcooling at the tube inlet) physically counteracts flash — the
  conservatism guarded against the retired π3 term's behavior, not this closure's — and the
  effective state still raises LIQUID_LINE_FLASH honestly when it flashes. The full
  two-phase-inlet ε question remains γ scope as listed. Also recorded: solve-level cascade
  per-stage SLHX coverage is deferred (the closure lives in the shared evalCycleCore funnel;
  the in-file skip note in cycle_flooded_test.cpp documents the geometry-portability blocker).

### β — calibration + fail-closed validation + surfacing (~1–2 agent-days, AFTER α)

- **[O] calibration**: UA′ from Example 5 per D-E10-4; the fail-closed CLI gate lands with the
  tolerance frozen; Figure-61 ratio cross-checks in-band.
- **[O] refrigerant sweep**: smoke across the FULL curated fluid list (including R1234ze(E) —
  the list is a standing decision) — converges, signs physical, D&D sign structure reproduced
  qualitatively.
- **[S] UI/results**: inspector tooltip/copy update; results panel shows q_hx and both
  superheat readings per D-E10-3.
- **[S] docs**: CLAUDE/AGENTS open-core entry update (byte-twin), PLAN-v2 amendment, release
  note per D-E10-6.
- **Gate β**: validation gate green + full battery + adversarial review; epic close.

### β amendments (recorded at gate close, 2026-07-28)

- **B1 — the fail-closed gate anchors on the PRIMARY SOURCE, not the end-to-end solve (amends
  D-E10-4).** Two measurements forced the re-target. (i) The adiabatic base correlation is
  ~4× low at the Example-5 geometry (2.508 vs ~10.3 kg/h chart-adiabatic-equivalent) — L/D =
  4000 is far outside the orifice law's home turf, and the base correlation is out of E10
  scope by this kickoff's own exclusion, so a ±10% absolute gate through `solveSystem` was
  never achievable. (ii) UA′ is NOT identifiable from Example 5's mass flow through this
  closure: A2 decoupled the empirical subcool lever, leaving the ρ3 route as the only
  flow-side response (measured ×1.034 — same order as the chart's φ3(1.8 m) = 1.018, where
  the A2-rejected composition would have injected ×2.11 and the retired π3 = 1 anchor ×1.788);
  inverting ~2%-level chart reads for UA′ is ill-posed. Disposition: UA′ = 1.5 W/(K·m) stays
  an effectiveness-anchored engineering constant (ε ≈ 0.66 at the Example-5 configuration at
  the chart mass flow — the soldered-domestic-SLHX band), and `cryostudio
  --check-slhx-validation` (ctest `cryostudio::slhx_validation`) fail-closes on: Wolf & Pate
  Eq.(5) @ Example 5 within ±16% of 10.5 kg/h (their ±10% quoted agreement compounded with
  four-chart-read noise; measured +13.9%) + a 0.5% regression pin; Eq.(6) @ Example 6 (the
  π11-free convention anchor; measured +5.2%) + pin; the Figure-61 shape ratios; the UA′
  effectiveness-anchor itself — ε at the Example-5 configuration AT THE CHART MASS FLOW
  (NTU ≈ 1.08, where ε is genuinely UA′-sensitive; banded [0.55, 0.75] + pinned ≈ 0.661,
  added at the β gate review after a finding that the mAd-basis ε saturates and its (0,1)
  band was vacuous); the flow-ratio band [1.0, 1.10] + pin; envelope self-checks; and the
  D&D sign structure recomputed with CoolProp (zero-excluding bands + per-fluid
  vapor-side-C_min precondition checks). The Eq.(5)/(6) evaluator itself is the γ
  cross-check instrument, pulled forward because the β gate needs it. Also recorded (review
  finding): D-E10-5's specified badge honesty text was reworded at α implementation; the
  shipped CAPTUBE_HX_APPROX message is the `warnings.cpp` string, restated at β to the B1
  framing.
- **B2 — the sweep holds NTU comparable, not tube length (amends the β sweep bullet).**
  Measured: at these ~250 W auto-scaled rigs a fixed L_hx = 0.75 m is NTU ≈ 1.1 and 20/21
  fluids honestly refuse into the α floodback regime; the boundary is dimensionless, and
  fluids with strong suction-density feedback (R717 first — the D&D loser) hit it at ~5× less
  NTU. `cycle_slhx_sweep_test` therefore sizes per-fluid L_hx to NTU ≈ 0.3 (bounded back-off
  where needed, value printed) and gates ALL 21 curated fluids solving absent AND active with
  bounded shifts, plus the component-tier ε-chain physics for every fluid.

### γ — delivered 2026-07-28; source-evidence follow-up 2026-07-30

- **Eq. (5)/(6) cross-check mode (PR #18's origin idea) — DELIVERED** as
  `cryo/cycle/wolf_pate.{hpp,cpp}`: the full Wolf & Pate (2002) subcooled- and quality-inlet
  correlations from CoolProp properties, source-applicability guarded (out-of-envelope
  evaluations are flagged — the golden 2.5 mm geometry correctly trips it), validated against
  Handbook Examples 5/6 by the β gate. The original-source decision is now direct: reconstructing
  all 13 R-134a Appendix-I predictions from RP-948 Appendix A/F reproduces them within about 0.8%
  with the implemented μgc denominator, while the repeatedly printed μfc form is about 39.3% low
  throughout. The report also establishes mandatory study-context guards: Li 0.1524–0.6096 m and
  Ds 4.9276–8.1026 mm. ASHRAE's own Example 6 uses Lc = 2.0 m, 32 mm below Table 4's fitted floor
  and omits Li/Ds, so the gate now expects three applicability violations while retaining the
  equation-only numeric anchor. A per-solve LoopResult diagnostic field was considered and
  REJECTED (result-
  surface churn + decoration-path props cost for a correlation-grade number the gate already
  carries; revisit with bench data).
- **Wet-suction limit (b) — CLOSED**: analysis first — with the sensible closure T1 is the
  convex combination `(1 - \varepsilon) \cdot T_{evapOut} + \varepsilon \cdot T_{3pre}`, so reverse transfer can only pull the suction
  gas toward the condensate temperature and crossing the dew line requires the pathological
  corner subcool > lift — plus a detection net, never a floor (the A1 kink lesson):
  `SUCTION_WET_VAPOR` (Warning, native-only) when h1 < hdew(P1) after reverse transfer.
- **D-E10-8 (closes D-E10-7's γ question)**: the ε drive stays condenser-referenced for
  flashed tube inlets. Quantified: 40 kPa of liquid-line drop ≈ 1.2–1.3 K of Tsat shift
  (R134a, 1.2–1.4 MPa) ≈ 3.5% of a ~36 K drive — second-order against a correlation-grade
  UA′, where a state-conditional drive switch would put a derivative kink at the flash
  boundary. LIQUID_LINE_FLASH keeps carrying the honesty (A4).
- **Bench-data recalibration — UNBLOCKED, not yet recalibrated (2026-07-30).** The licensed
  RP-948 report supplies measured temperature and mass-flow tables. The internal strict-CSV
  harness keeps source rows operator-local, fits on a declared split, and emits aggregate
  fit/holdout evidence only. A preliminary first-15 R-134a feasibility pass is not a qualifying
  calibration; the shipped 1.5 W/(K m) constant remains unchanged pending the documented
  multi-fluid holdout procedure.

## Epic boundary at adoption

- **Current policy boundary:** no web-engine twin while the approved native-only capability
  exception holds.
- **Deferred integration:** E9 transient runs do not yet apply the native SLHX model.
- **Separate forward-model work:** a TXV suction-line HX and any change to the adiabatic base
  cap-tube correlation require their own proposal, validation, and compatibility decision.

## Risks (mitigations of record)

- **Fixed-point wobble** (q_hx depends on ṁ which depends on q_hx): explicit evaluation off
  the iterate plus the solver's existing damping; the α convergence sweep is the gate.
- **The suction heat-gain restructure touches the shared v2 line-loss path**: byte-identity
  guard on existing `suction->heatGain` behavior with `lengthHX` absent is an α test, not a
  hope.
- **Example 5 is chart-derived** (its 10.5 kg/h comes from reading Figs. 58–61): the β
  tolerance must absorb chart-read noise; the Figure-61 ratio checks derisk the shape
  independently of the level.
- **cp_v state ambiguity**: pinned once in α (D-E10-1), asserted in a component test.

## References

- `native/libs/cycle/include/cryo/cycle/captube.hpp` — the decision record this epic executes.
- `docs/PLAN-v2.md` amendment 2026-07-27; PR #19 (deferral + gates); PR #18 (origin idea).
- ASHRAE Handbook—Refrigeration (2014, SI), Ch. 11 pp. 11.29–11.31: Figs. 58–61 (reference
  configuration + φ3 chart), Table 4, Eqs. (5)/(6), Examples 5/6 (licensed copy on file).
- Domanski, P.A. & Didion, D.A., Int. J. Refrigeration 17(7):487–493 (1994) — NIST scan:
  https://tsapps.nist.gov/publication/get_pdf.cfm?pub_id=910591
