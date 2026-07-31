# Cryo Studio — E6 Kickoff: Inverse HVAC System Identification (α–ε)

> **Proposal status.** E6 is an unadopted, unimplemented draft—not a committed milestone.
> Its exclusions record proposal-stage safety and identifiability boundaries. See
> [Scope status](SCOPE-STATUS.md).

Status: DRAFT — proposed 2026-07-10, pending user sign-off. Upgraded from the 2026-07-10 STUB
(split out of the E5 kickoff, where it was briefly drafted as milestone δ) after a scoping
pass against the engine, then revised the same day against a three-lane adversarial review
(code-truth / physics / scope): pin fixes, wet-coil and hermetic-bookkeeping physics, field-
access realities, and gate/ordering repairs are folded in below. The stub's open questions
Q-E6-1..4 are answered by the decisions below (each tagged with the Q it closes). Engine-only
epic: depends on the cycle solver (`src/engine/cycle/`) and the validation harness, not on
E5. Phase tags are Greek per the E5 naming note (α–ε; ASCII `e6/alpha` … in branch/commit
names). Companion status record to be created at adoption
(`docs/design/e6-inverse-status.md`, per the E4 pattern).

## What E6 is

Estimate refrigerant charge, capillary-tube length, and other parameters of an existing,
*working* HVAC system from field measurements — the inverse of the forward cycle solver.
`solveSystem(spec, props)` (`src/engine/cycle/index.ts:24-41`) is a pure, deterministic,
never-throwing function of its spec; E6 fits it to one measured steady operating point
(service-valve pressures, line temperatures, true electrical power, …), recovering per-tier
fitted parameters (HX UAs, compressor efficiency lump, cap-tube length) and then reading the
implied charge inventory off the converged state via the existing `computeCharge()`
decoration. It is the multi-parameter generalization of the shipped E4 single-unknown inverse
(`FloodedPoolSpec.chargeInverse`, `docs/PLAN-E4-kickoff.md` P3), and it inherits that
feature's contract discipline wholesale. Target uses, with honesty verdicts baked into the
decisions below: a cut-and-try starting length for a replacement cap tube *when a healthy
operating point is measurable* (a pre-failure record, a like-for-like working unit, or
post-repair verification — a lost tube with no measurement admits no fit, and a fit to a
*suspect* system faithfully recovers the current, possibly faulted, flow: D-E6-4 makes the
result say so); gross-fault verification of a suspect system (with the attribution caveat,
D-E6-4); charge sanity checks and lineset-delta corrections when the nameplate is missing —
never charging-by-weight. The plate-side inverse (solve-for-allowable-power under a Tj limit)
is NOT this epic: it ships as E5's γ.

## Decisions of record (proposed — need your sign-off)

- **D-E6-1 Tiered measurement contract (answers Q-E6-1).** Three tiers. Required in ALL
  tiers (the forward model cannot anchor without them): refrigerant identity; expansion
  device type; cap-tube bore D — declared with **provenance** (pin/drill-shank gauge at a
  cut end, or manufacturer spec; never a caliper, which reads OD, not bore — fact #9) and a
  mandatory uncertainty (propagated at ×5.167 into L̂, fact #2); compressor displacement ×
  speed — displacement with declared **datasheet provenance and uncertainty** (hermetic
  nameplates carry model/voltage/LRA, not displacement, fact #9), speed as fixed-speed
  nominal + slip band (3–5%, load-dependent) or, on inverter drives, drive-reported speed
  as a required field (absent ⇒ refuse the fit); medium inlet temperatures at both HXs;
  suction and discharge pressure — **absolute** in the contract, field readings entered as
  gauge + declared barometric; superheat (a fit residual on cap-tube systems; on TXV
  systems the **measured operating superheat** is consumed as the spec input — never the
  nameplate setpoint, which is optional metadata: field TXVs drift and hunt ±2–3 K).
  **MINIMAL** adds true electrical power (a power-quality clamp, or amps × volts × declared
  PF with a PF uncertainty — PSC power factor spans 0.6–0.98 with load) and **measured
  subcool** (liquid-line clamp against the already-required high-side gauge — promoted from
  STANDARD: zero new tooling for the biggest single accuracy lever on L̂ and the β charge
  read-off; a defaulted subcool is accepted only as an explicitly-degraded mode carrying a
  mandatory declared default uncertainty, propagated at ~0.14/K into L̂ and a documented
  ∂(charge)/∂SC penalty into β). **STANDARD** adds air-on/off temperatures at both HXs
  (single-probe air-off carries a mandatory sampling-uncertainty floor ≥2–4 K — spatial
  nonuniformity, fact #9) and discharge temperature (probe type is a contract field with a
  contact-uncertainty floor: clamp-on line probes read 3–10 K below gas temperature, and T2
  pairs 1:1 with heatLossFraction). **FULL** (bench/commissioning grade — Coriolis means
  opening the circuit) adds medium flows and Coriolis mass flow — the only tier that
  resolves the compressor-vs-tube confound (facts #5, #9) — plus optionally a second
  operating point at a different ambient, with the **production method declared**:
  condenser-airflow-blocking changes C_c/UA_c and violates cross-point parameter invariance
  (⇒ per-point C_c or refuse multi-point constant-parameter fitting). Quantities enter as
  **raw (T, P, location) tuples — never tech-computed superheat/subcool**: the engine's
  saturation references (superheat ↔ dew, subcool ↔ bubble, HX ΔT ↔ sat-mid; fact #3) are
  not computable in the field (Pe is not measurable at a service valve once suction drops
  are declared), so a precomputed number guarantees a convention mismatch; residuals are
  built in engine conventions internally. Sensor-location conventions are *contract fields,
  not documentation*: superheat clamp at the compressor flange (`suctionSuperheat` =
  T1 − Tdew(Pe), `report.ts:238`; an evaporator-outlet clamp maps to `TevapOut` instead and
  differs once suction lines are declared, `types.ts:370-376`); the motor-efficiency rule
  is **per compressor type**, because `Wcomp` is shaft power (fact #5): suction-cooled
  hermetic ⇒ ηmotor := 1 (motor losses heat the suction gas and stay in the enthalpy path;
  shell-to-ambient loss lives in heatLossFraction), open/semi-hermetic ⇒ declared
  ηmotor < 1. Coil condition is declared: wet/dry evaporator + frost state (facts #4, #9).
  Every measured quantity carries a mandatory uncertainty, bench-harness style (fail-closed
  on missing metadata, `bench.ts` precedent), plus mandatory **stability metadata**
  (observation window, max drift |dP/dt| and |dT/dt| — per-quantity uncertainty cannot
  represent a mid-transient snapshot biased as a *set*: thermostat cycling, frost growth,
  TXV hunting, condenser-fan cycling are the target population's normal state). Access and
  back-action are contract fields too: declared hose/manifold dead volume and fitting
  policy, with a connection-loss warning on small-charge systems (fact #9 — 5–20 g against
  30–150 g totals moves the point being measured); the pressure-required tiers honestly
  target port-equipped equipment, and a ports-less temperatures-only tier is explicitly
  rejected (Out of scope) — the fit cannot anchor without both pressures.
- **D-E6-2 Fitted vs declared; square by design at MINIMAL/STANDARD, FULL deliberately
  overdetermined (answers Q-E6-2).** At MINIMAL and STANDARD the fitted set is chosen so
  #fitted parameters = #measurement residuals — this is what makes D-E6-5 cheap; FULL is
  overdetermined by construction and routed to γ's LM path. Cap-tube single stage:

  | Tier | Fitted | Measurement residuals |
  |---|---|---|
  | MINIMAL | UA_e^eff, UA_c^eff, L, ηis·ηmotor lump (4) | P1, P2, superheat, W (4) |
  | STANDARD | + C_e, C_c (UA/C separated via ε, fact #4 — dry coils only; wet evaporator ⇒ the evap pair is dropped, squareness kept), heatLossFraction (7) | + air-off ×2, discharge T (7) |
  | FULL | + ηvol (ṁ pins it); ηvolSlope with a 2nd point | + ṁ — overdetermined ⇒ γ machinery |

  TXV systems fit one fewer everywhere: **no expansion parameter is fittable** — the TXV is
  idealized (no valve capacity model exists) and measured operating superheat is consumed
  as the spec input; the TXV deliverable is UAs + compressor lump + the charge read-off.
  Always declared, never fitted: D, displacement·speed, motor efficiency, line geometry, HX
  internal volumes, the correlation constants. **Declared is not exact**: the ṁ chain
  (displacement·speed·ηvol) carries mandatory declared uncertainties, propagated into the
  D-E6-4 budget at ×2.083 on L̂ and ~1:1 into the UAs and the ηis lump — an aged
  compressor's ηvol runs 5–20% under datasheet (fact #9), so below FULL the fit **cannot
  attribute a flow deficit between tube and compressor**, and the verdict wording must say
  so. TXV superheat / subcooling / `mediumInletT` are input echoes — anchoring inputs,
  never residuals (fact #3). At MINIMAL, heatLossFraction is silently defaulted; like the
  degraded subcool mode, the default carries a declared uncertainty and its error is
  documented as landing in UA_c^eff. **Square fits exactly — residual ≈ 0 by construction —
  so model-error detection at square tiers is zero**: non-condensables, a fractionated
  top-off, or a substituted refrigerant all fit cleanly and wrongly; fitted parameters are
  conditional on the declared refrigerant being pure and correct, and the FitResult
  contract states this. Mitigations: the measured-subcool consistency screen at MINIMAL
  (anomalous apparent subcool of T_liq against Tbubble(P2) is the standard non-condensables
  tell — a warning-level validity gate), and γ's overdetermined/multi-point machinery, the
  only genuine model-error detector. MINIMAL/STANDARD verdicts are parameter estimates
  *assuming* the model, not tests *of* the system.
- **D-E6-3 Charge is fit-then-read-off — never a fitted parameter.** The measured operating
  point contains zero information about charge (fact #1); "estimate the charge" =
  reconcile the model to the measured state, then evaluate the existing `computeCharge()`
  decoration at the fitted state over *declared* volumes. Presence rule (E4 discipline):
  the charge block appears iff `volumes` AND line geometry are declared; absent volumes ⇒
  refuse with a typed warning, never guess — deliberately **stricter than the forward
  decoration's OR-gate** (`hasActiveLine || hasVolume`, `report.ts:280-284`; `computeCharge`
  itself happily emits line-only inventories), so the rule is enforced by the fit wrapper,
  not inherited. Volume declarations carry **mandatory per-volume uncertainties and a
  provenance field** (manufacturer service data / geometry estimate from coil face area ×
  rows / unknown ⇒ refuse) — symmetry with D-E6-1's measurement rule; the total's interval
  is **computed from them** plus the Zivi void-model class, never quoted: the scoping figure
  "±40–50% ≈2σ" is the representative output at ±50%-declared volumes, itself generous for
  HX internals no field tech can obtain (55% of modeled inventory sits there, fact #1).
  Every rendered total carries (i) that computed multiplicative interval and (ii) a
  mandatory pinned warning naming the documented exclusions (`charge.ts:24-29`) and their
  one-sided LOW bias. The tight sub-deliverable is the **lineset-delta correction** —
  Δm = ρ_liq·(π/4)·ID²·ΔL for a non-standard liquid-line run, ±6–8%, needing no HX volumes;
  it reproduces the industry "g per meter beyond the standard lineset" tables from first
  principles — and it applies to TXV/orifice **split systems** with discrete linesets, not
  the cap-tube hermetics that dominate this document (the UI says so). **Decided, not
  optional**: a charge-to-conditions aid renders the fitted model's predicted healthy-point
  pressures/superheat as charging *targets* — an effective-parameter use where L̂'s class
  bias cancels; it never renders grams, and no charge→state physics is claimed (none exists
  in the model). It is gated at β.
- **D-E6-4 Interval deliverables — multiplicative, asymmetric, warning-gated (answers
  Q-E6-3).** The primary cap-tube output is the lumped conductance G (what one steady point
  actually measures) plus, per declared bore, L̂ with explicit endpoints [L_lo, L_hi] —
  never a symmetric ±, never a bare point. The ±25% correlation class raises to the
  1/0.48 = 2.083 power: class floor ×[0.63, 1.82] on L, irreducible by more operating
  points (fact #2). The composed per-tier endpoints are an **α.2 output, not an input**: a
  per-source ln-L error-budget table (source, assumed 2σ, contribution, tier — bore D at
  ×5.167, the declared-ṁ chain at ×2.083, gauges, subcool at ~0.14/K where defaulted),
  composed **asymmetrically end to end** — never symmetrized, since no composed upper
  endpoint may sit below the class floor's 1.82 (the drafting pass's symmetric ×/÷2.05 /
  1.79 / 1.73 figures violated exactly that and silently assumed a ±3 K subcool default;
  they are superseded by the pinned table, and the default-subcool uncertainty is a declared
  contract field, D-E6-1). Instrumentation has weak returns against the floor; only a
  bench-calibrated Cd (×/÷~1.39 at Cd ± 10%, **conditional on δD ≲ 1%** — post-calibration,
  bore uncertainty dominates) breaks it ⇒ milestone ε. Note the α coverage gate validates
  the *machinery* on synthetic data drawn from the same correlation — the class floor
  itself is asserted-not-validated until ε. **Verdict on Q-E6-3: ship without waiting for
  calibration.** Actionable as a cut-and-try starting length — cut at L_hi, then trim
  against measured superheat, the standard field procedure — with the worst case quoted
  honestly over the interval, not the point estimate: underfeed floor
  (L_hi/L_lo)^−0.48 ≈ **40%** at the class floor and ≈ **50%** with the MINIMAL-tier stack
  (not the 2^−0.48 ≈ 28% a point-estimate reading suggests). High superheat is the safe
  direction for floodback but hard on motor cooling on suction-cooled hermetics: the
  documented workflow bounds the trim session and watches discharge temperature, and prices
  trim iterations honestly (each is recover → cut → braze → evacuate → recharge on a
  ±5–10 g charge-critical system). Also actionable as a gross-fault verdict — resolves flow
  deficits ≳26–28% — **without attribution below FULL** (severe tube restriction and a
  15%-worn ηvol are indistinguishable at one point without measured ṁ; the verdict text
  says "flow deficit — cannot attribute between tube and compressor"). NOT actionable as a
  cut-once length, a subtle-degradation detector, or any input to charging by weight — and
  the deliverable *form* must make those misreadings impossible: validity gates (fact #8)
  suppress the estimate with pinned warnings, and the result contract explicitly
  distinguishes the effective-parameter reading (bias cancels for prediction at the fitted
  point) from the physical-length reading (full interval applies), and warns that a fit to
  a suspect system reproduces the *current* (possibly faulted) flow — sizing from it must
  be cross-checked against the expected-geometry G.
- **D-E6-5 Fitting machinery: augmented square Newton reusing `solveBounded` directly
  (answers Q-E6-4).** The fit is posed as ONE square bounded system solved by the existing
  damped-Newton / FD-Jacobian / coordinate-bisection machinery: unknowns
  [ln Pe, ln Pc, (SH)] ⊕ log-parameterized fitted parameters; residuals = the cycle
  balances ⊕ uncertainty-scaled measurement mismatches, index-paired to respect the
  invariant the bisection fallback exploits (`solverUtils.ts:252-257`): ln UA_e ↔ r_P1,
  ln UA_c ↔ r_P2, ln L ↔ r_SH, ηis-lump ↔ r_W, C's ↔ air-off temps, heatLossFraction ↔
  r_T2, ln ηvol ↔ r_ṁ. NOT an outer least-squares over `solveSystem` calls: the square
  solve costs a few forward-solve equivalents versus an order of magnitude more for outer
  FD-LSQ, and the pathological long-running `ok=false` inner solves never occur because
  there is no outer loop re-solving from cold (fact #7 — scoping measurements, re-validated
  at Gate α). The residual builder goes through `evalCycleCore`/`hxHeatFlow`/
  `capTubeMassFlow` directly, `singleStage.ts`-style — the public `solveSystem` has no
  parameter-injection or warm-start hook (fact #6). One shared `makeCachedProps`-wrapped
  PropsAPI across all evaluations (legal: purely functional, failures cached).
  Overdetermined FULL/multi-point fits get a small Gauss–Newton/LM module reusing the
  exported `solveLinear`, applied to **ONE stacked residual vector** — per-point cycle
  unknowns ⊕ shared parameters against per-point cycle balances ⊕ mismatches, built
  evalCycleCore-direct exactly like the square path: **no nested `solveSystem` calls, so
  there is no `ok` flag to gate on**; evaluability gating is the same PropsError ⇒ null
  contract, and parameter bounds keep every evaluation on-manifold — γ, not α. The final
  FD Jacobian doubles as the interval/sensitivity machinery for D-E6-4 at zero extra cost.
- **D-E6-6 Single-stage only for v1.** Cascade adds ≥3 parameters (second compressor + UAs
  + `cascadeHX.UA` + `cascadeSubcooling`) while its coupling residuals consume 2 of the 4
  pressure observables internally, and low-stage field gauge access is typically worse. The
  §D-E6-5 machinery generalizes without redesign; reopening requires a concrete cascade
  measurement set that survives the D-E6-2 identifiability audit, not new architecture.
- **D-E6-7 TS-engine-first; E4 inverse-contract discipline; native parity is its own
  milestone (δ) — a deliberate, compensated deviation from D-E4-2.** Physics lands in the
  web TS engine first with tests/goldens (D-E4-1 — never native-first). D-E4-2's rule is
  per-milestone dual UI ("a lane inside the milestone, not a deferred epic",
  `PLAN-E4-kickoff.md:22-23`, followed by E5); E6 deviates knowingly: the fit surface is
  one module with one consumer and a schema that stabilizes only at γ — porting once at δ
  is cheaper than porting three times. Compensating controls: (i) no web-side edits to
  already-mirrored files (`solverUtils.ts` and friends) during α–γ without a same-commit
  native mirror; (ii) δ ships the **native fit panel**, not just engine parity — the
  dual-UI debt is paid inside this epic, never deferred past it; (iii) ε lands on both
  sides by construction (see ε). The fit input is a runtime-only key: absent ⇒ every
  pre-existing golden byte-identical; the fit result block is present iff the input key was
  (the `channels`/`flooded` presence rule, `types.ts:586-599` precedent). Best-iterate
  honesty + a `converged` flag + byte-pinned severity-typed warnings on every edge — never
  a silent point estimate (the `flooded/level.ts` discipline). A version-stamped
  measurement-set JSON (the α.3 fixture format) ships at α.3 as the import/export
  interchange — a de facto schema exists from the first golden regardless, so it is
  versioned from day one; **design-file** integration stays deferred until the schema
  survives α–γ.
- **D-E6-8 Delegation tiers**: as D-E3-6/D-E4-6/D-E5-5 ([S]/[O]/[F], stuck-report rule,
  adversarial review before every [F] gate).

## Corrections of record / verified facts (executor briefs must not re-derive these wrong)

1. **Charge is a forward decoration, full stop.** `computeCharge` is called ONCE at the
   converged state (`report.ts:284-305`; "Nothing here runs inside the residual
   evaluation", `charge.ts:4-6`); `LoopSpec.refrigerantCharge` is never read by the solver
   (`types.ts:287-292`). `volumes.*` never enter the residual path ⇒ HX internal volumes
   are **structurally unfittable at any measurement tier**; declared-volume errors pass
   ~1:1 into the estimate. The forward decoration's gate is an OR
   (`hasActiveLine || hasVolume`, `report.ts:280-284`) and `computeCharge` emits line-only
   inventories without volumes — D-E6-3's stricter AND-refusal is new fit-wrapper logic,
   not inherited behavior. Documented exclusions (`charge.ts:24-29`: hermetic shell gas,
   oil-dissolved refrigerant, receiver/accumulator) bias the estimate LOW — an estimated
   10–40% of actual charge on the hermetics E6 targets (domain estimate, flagged as such).
   Real inventory shares (committed golden `cycle-single-r290-captube-lines`): condenser
   41.9%, liquid line 31.4%, evaporator 13.1%, two-phase line 9.3%, suction+discharge 4.3%
   — 55% of modeled inventory sits in the two field-unknowable volumes.
2. **Cap-tube law, its degeneracy, and its structural form.** `ṁ = 0.7·(π/4)D²·
   √(ρ3·max(0, Pc−Pe))·(L/D)^−0.48·(1+0.1·max(0,SC))` (`captube.ts:27-30`), all constants
   hardcoded, stated class accuracy ±25% (`captube.ts:13-14`), evaluated at post-line
   conditions (`capTubeConditions`, `loopModel.ts:424-443`). Geometry enters only through
   the condition-independent monomial D^2.48·L^−0.48 ⇒ **L and D are never jointly
   identifiable at any number of operating points**, and Cd and L are the same degree of
   freedom (fit exactly one). Closed-form inverse, exponent 1/0.48 = 2.083; elasticities of
   ln L: ṁ −2.083, D **+5.167**, ΔP +1.04, subcool ≈0.14/K at 5 K. N operating points are
   N reads of the same scalar G — the class floor stands at N = ∞; a second point buys
   ηvol/ηvolSlope separation and a shape consistency diagnostic, not a tighter L. **The
   √(ρ3·ΔP) form is a surrogate for a correlation family describing *choked* flow**
   (upstream-limited): it injects a spurious downstream sensitivity ∂ln ṁ/∂ln Pe ≈
   −½·Pe/(Pc−Pe) (≈ −0.2 at Pe/Pc ≈ 0.3) that a real choked tube doesn't have. For the
   inverse: the +1.04 ΔP elasticity decomposes into a real Pc part and an artifact Pe part;
   low-side gauge error enters L̂ through a model artifact; γ's cross-point diagnostic will
   read Pe-correlated drift as functional-form error, not system fault (its documentation
   says "suspect the model form before the system"); and ε's scalar Cd calibration cannot
   repair a wrong Pe-dependence across conditions. The ±25% class figure covers family
   scatter at rating conditions, not this structural deviation far off nominal PR.
3. **Observable content of one point, and the engine's saturation conventions.** TXV
   superheat and condenser subcooling are enforced-by-construction input echoes
   (`singleStage.ts:54`; `loopModel.ts:314`) — zero residual information; cap-tube
   superheat is a genuine solved unknown bounded [SH_MIN 0.5, SH_MAX 40] K
   (`constants.ts:28-29`). A single-stage TXV point yields only 2 solved quantities (ln Pe,
   ln Pc); everything else on `LoopResult` is echo or derived decoration
   (`report.ts:224-253`). Conventions the contract must translate to, never accept
   pre-computed: superheat ↔ **dew** (`suctionSuperheat = T1 − TdewE`, `report.ts:238`);
   subcool ↔ **bubble** (`report.ts:239`; `T3 = TbubbleC − subcooling`,
   `loopModel.ts:313-314`; cap-tube inlet SC at Tbubble(Pin), `loopModel.ts:440`); HX
   driving ΔT ↔ **saturation mid-temperature** (Tdew+Tbubble)/2 (`hx.ts:2-5`) — "dew for
   glide blends" is right for superheat only. A tech's field superheat is
   T1 − Tsat(P1 at the service valve), which differs from the engine's T1 − Tdew(Pe) by the
   suction-drop dew shift once lines are declared (`loopModel.ts:274-277`) — hence
   D-E6-1's raw-pairs rule.
4. **UA↔C degeneracy, its breaker, and where the breaker is invalid.** The refrigerant side
   is isothermal ε-NTU (`hx.ts:14-17`), so UA_eff = (1−e^(−UA/C))·C is constant across
   operating points — repeat points add zero separation. Air-off temperature breaks it with
   no flow measurement: ε = (Tin−Tout)/(Tin−Tsat) ⇒ NTU = −ln(1−ε), C = Q/(ε·(Tin−Tsat)).
   **No medium-outlet field exists anywhere in the engine** (grep-verified) — E6 computes
   Tout = Tin ± Q/C itself. Pinch limit: ∂lnQ/∂lnUA ≈ 0.16 at UA/C = 3 — beyond ε ≈ 0.95,
   UA must be reported as a lower bound, not an estimate, and **the C-residual is
   ill-conditioned too**: the gate fires on both sides. And the breaker is **dry-coil
   only**: the engine medium side is sensible (humidity is "Pure decoration — never touches
   cycle numbers", `env.ts:1-14`), but a field comfort-cooling evaporator runs wet at
   SHR ≈ 0.65–0.8 — the refrigerant-side Q the fit balances is total while the dry-bulb
   air-off drop is sensible-only, so C_e from the ε formula comes out biased by roughly the
   latent fraction (~20–35%). Wet evaporator ⇒ refuse the evaporator-side separation with a
   typed warning (condenser side is always dry — unaffected); MINIMAL's lumped UA_e^eff on
   a wet coil is **humidity-local** — valid at the measured latent load only, the same
   caveat class as point-local ηvol (fact #5).
5. **Compressor observability and hermetic energy bookkeeping.** `Wcomp` is SHAFT power; no
   motor-efficiency field exists (`CompressorParams`, `types.ts:76-93`), and
   h2 = h1 + w_shaft·(1−heatLossFraction) (`loopModel.ts:310-311`). On a **suction-cooled
   hermetic — the epic's main target — motor losses do not leave the system**: they heat
   the suction gas and reappear in h2 and Q_c, so declaring ηmotor ≈ 0.85 discards ~10–15%
   of W from the enthalpy path, biasing h2/T2/Q_c low — at STANDARD that lands 1:1 in the
   fitted heatLossFraction via the r_T2 pairing (driving it toward zero/nonphysical), at
   MINIMAL in UA_c^eff. Declaration rule (D-E6-1): hermetic ⇒ ηmotor := 1 (electrical ≈
   enthalpy-relevant input; shell loss lives in heatLossFraction; residual in-shell
   suction-heating effects are second-order, partially folded into datasheet ηvol at rating
   conditions); open/semi-hermetic ⇒ declared ηmotor < 1. Electrical power must be **true
   power**, not amps × volts (fact #9 / D-E6-1).
   `ṁ = ρ1·displacement·speed·ηvolEff`, `ηvolEff = clamp(ηvol − slope·(PR−1), 0.05, 1)`
   (`compressor.ts:24-28`): only the products V̇·ηvol and V̇·slope are observable —
   nameplate V̇ is declared; slope needs ≥2 points at different PR and is harmless to zero
   for single-point deliverables (all readouts are point-local, but the fitted ηvol is then
   not portable and must be labeled point-local).
6. **Machinery reuse.** `solveBounded` is square-only (#unknowns = #residuals,
   `solverUtils.ts:16-17`) with the unknown↔residual index-pairing the coordinate-bisection
   fallback depends on (`solverUtils.ts:252-257`); `solveLinear` (Gaussian elimination,
   null on singular) is exported on BOTH sides (`solverUtils.ts:67-68`,
   `solverUtils.hpp:66-68`), and the whole root-finder is already 1:1 mirrored
   (`native/libs/cycle/src/solverUtils.cpp`). No other optimizer exists in project code
   (CoolProp's internal Brent is PRIVATE-linked behind the props layer, unreachable).
   `solveSystem` has no initial-guess or parameter-injection hook (the guess is built
   internally, `singleStage.ts:90-99`).
7. **Cost + honesty semantics.** Scoping measurements (CoolProp WASM under node,
   2026-07-10, **not committed as a repo artifact — ephemeral, to be re-established at
   Gate α before the architecture is irreversible**): one forward solve 0.3–2 s warm
   (362–1449 unique props calls); physically inconsistent specs run 5–23 s to `ok=false`.
   The per-solve memo cache is rebuilt per `solveSystem` call (`index.ts:28`) — zero reuse
   across outer perturbations — but `makeCachedProps` is purely functional (failures cached
   too, `propsCache.ts:1-9`) and can legally be shared by the fit. `NO_CONVERGENCE` at
   residual ≥ OK_RESIDUAL = 1e-3 returns populated loops at the best iterate
   (`report.ts:323-326`) — EXCEPT the no-evaluable-point path (`noEvalResult`,
   `report.ts:361-374`), which emits the same warning code with `loops: []` and
   `residual = Infinity`. Two reasons, then, that anything consuming forward results must
   gate on `ok`/`residual` and handle empty loops — never on loops-populated.
8. **Gradient-hazard clamp inventory** the fitter must bound away from: `max(1, L/D)`
   (`captube.ts:29` — ∂ṁ/∂L = 0 for L ≤ D ⇒ bound L ≥ ~10·D); `max(0, Pc−Pe)`
   (`captube.ts:28` — inactive by construction under the PC_OVER_PE_MIN projection, listed
   for completeness); the double subcool clamp (`captube.ts:30` + `loopModel.ts:440` — SC
   pinned at 0 kills the L channel AND puts the correlation out of class: refuse the
   estimate, `LIQUID_LINE_FLASH` regime); superheat pinned at 0.5/40 K leaves the mass-flow
   residual unclosed — a boundary point, not a solution: refuse (note the committed golden
   itself sits at SH = 35.4 K, near SH_MAX — this regime is not exotic);
   `clamp(ηvolEff, 0.05, 1)` (`compressor.ts:26`); `SUCTION_P1_FLOOR = 0.6·Pe`
   (`loopModel.ts:36,277`); the `PC_OVER_PE_MIN = 1.02` projection (`constants.ts:32`);
   PropsError ⇒ residual `null` — the objective is *undefined* off-manifold, not merely
   kinked (`singleStage.ts:120-138`; `solveBounded` already treats null as
   worse-than-anything-evaluable).
9. **Field-population realities (domain facts, flagged as such — they shaped D-E6-1).**
   (i) A caliper on an installed tube reads OD; bore requires a pin gauge at a cut end or a
   spec sheet, and wall thickness varies across identical ODs — at elasticity +5.167, a
   ±2–3% ID error is ±11–16% on L̂, dominant post-ε. (ii) The cap-tube population (domestic
   refrigeration, window/portable AC, dehumidifiers) is mostly **port-less**: pressures
   mean piercing valves (permanent leak liability) and hose/manifold dead volume of ~5–20 g
   against 30–150 g total charges — the measurement moves the point being measured; R600a
   suction runs sub-atmospheric (~0.4–0.7 bar abs): air-ingress risk and worst gauge
   accuracy exactly there. (iii) Hermetic nameplates carry model/voltage/LRA, not
   displacement — displacement is a datasheet lookup that fails on old/OEM-relabeled units;
   inverter-driven systems have unknown, varying speed without drive data; induction slip
   is 3–5%, load-dependent. (iv) Aged field compressors run ηvol 5–20% below datasheet —
   the compressor/tube confound of D-E6-2. (v) Comfort-cooling evaporators run wet
   (latent 20–35% of Q_e), refrigeration coils frost (UA_e drifts during the measurement
   window) — the wet/dry/frost declarations of D-E6-1 and the refusal rule of fact #4.

## Milestones

Estimate honesty: the epic totals ~25–30 agent-days — roughly 2× E5 — because α and γ are
novel estimation work, not schema plumbing.

### α — Fit core: MINIMAL tier, single point, single stage (~8–9 agent-days; α.0→α.1 serial — the pairing table gates the fit core — α.2 and the α.3 [S] UI lane can run as parallel worktree lanes off α.1, E4 P1.4 precedent)

- **α.0 [F] contracts, FIRST — COMPLETE for the stable core**: `MeasuredPoint` schema (SI
  quantities as raw (T, P, location) tuples — never precomputed superheat/subcool, fact #3;
  mandatory per-quantity uncertainties AND stability metadata — window + drift bounds;
  sensor-location enums — flange vs evaporator-outlet, probe type with contact/sampling
  uncertainty floors; absolute-pressure semantics with declared barometric; wet/dry coil +
  frost declaration; access/back-action fields — hose dead volume, fitting policy);
  declared-parameter block (bore D provenance + uncertainty, displacement provenance +
  uncertainty, speed provenance incl. the inverter drive-reported-speed rule, per-type
  motor-efficiency rule, subcool/HLF default policies each with declared default
  uncertainty); tier validation (fail-closed, `bench.ts` discipline); `FitResult` stable
  core (fitted θ, per-parameter multiplicative endpoints [lo, hi], lumped conductance G,
  `converged` flag, byte-pinned validity warnings incl. the attribution and model-error
  caveats). The per-parameter sensitivity + condition **telemetry sub-block is explicitly
  draft-until-Gate-α** (it is defined by α.2's work) and is pinned at the gate — the E4
  complete-schema-first precedent applies only to what is knowable now. Runtime-only input
  key; absent ⇒ byte-identical everything (D-E6-7). The unknown↔residual pairing table
  (D-E6-5) is pinned here.
- **α.1 [O] engine**: new `src/engine/cycle/fit/` module — augmented square system built
  singleStage-style over `evalCycleCore`/`hxHeatFlow`/`capTubeMassFlow`, solved by
  `solveBounded` with clamp-aware bounds (fact #8), log-parameterized positive parameters,
  uncertainty-scaled measurement residuals, one shared cached PropsAPI; best-iterate +
  `converged` honesty; the measured-subcool non-condensables screen (D-E6-2); TXV and
  cap-tube variants (D-E6-2 row 1). α's user-facing deliverable is the cap-tube G/L̂
  interval; the TXV variant lands as engine capability whose user deliverable (the charge
  read-off) completes at β.
- **α.2 [O] intervals**: the per-source ln-L error-budget table (D-E6-4) pinned as contract
  + fixture; FD sensitivity rows at the solution → measurement-stack interval, composed
  asymmetrically with the ×[0.63, 1.82] class floor; suppression rules (SH pinned / SC = 0
  / `ok=false` / anomalous-subcool screen ⇒ no L̂, pinned warning instead — D-E6-4).
- **α.3 [S] goldens + web UI**: TWO synthetic-measurement golden cases — (1) noise-free
  (measurements = forward-solved θ* values carrying uncertainty metadata) and (2) a
  **seeded, committed** perturbed fixture (a golden, not a generator — one fixed draw at
  the declared uncertainties); minimal web panel — measured-point entry, fitted table,
  interval readout — plus version-stamped JSON import/export of the measurement set (the
  fixture format doubles as the interchange; explicitly NOT the design-file schema,
  D-E6-7).
- **Gate α**: noise-free round-trip (θ* recovered to solver tolerance; determinism
  double-fit byte-identical); seeded-fixture coverage (the interval covers θ* **for that
  pinned draw**, and the interval *width* matches the hand-computed composition of the α.2
  budget table — coverage on noise-free data is vacuous and unseeded coverage is flaky, so
  neither is the test); monotonicity properties (measured superheat ↑ ⇒ L̂ ↑ at fixed
  pressures; measured power ↑ ⇒ fitted ηis-lump ↓); ALL pre-existing goldens byte-untouched
  (absent fit key ⇒ old behavior exactly); each validity-gated case (SH-pin, SC = 0,
  non-convergent forward point incl. the empty-loops `noEvalResult` shape, anomalous
  subcool) emits its byte-pinned warning and suppresses the estimate — never a silent
  point; a unit test forces a Newton stall and exercises the coordinate-bisection fallback
  on the augmented system; the fact #7 cost envelope re-measured and recorded in the status
  doc (the scoping numbers confirmed or replaced) before β proceeds.

### β — Charge read-off + lineset delta (~3–4 agent-days)

- **[F] volume-declaration contract**: charge block present iff `volumes` AND line geometry
  declared (presence rule — stricter than the forward OR-gate, enforced here, fact #1);
  mandatory per-volume uncertainties + provenance enum (D-E6-3); refuse-with-typed-warning
  when absent; the exclusion caveat (shell gas / oil / receiver, `charge.ts:24-29`) is a
  pinned warning attached to every rendered total, not documentation.
- **[O] engine**: evaluate the unmodified `computeCharge` at the fitted state; interval
  COMPUTED from declared per-volume uncertainties (1:1) + Zivi void class on two-phase
  zones + the ∂(charge)/∂SC term where subcool was defaulted; lineset-delta correction
  Δm = ρ_liq·(π/4)·ID²·ΔL against a declared baseline length (±6–8% class; split-system
  labeling per D-E6-3).
- **[S] web UI**: per-item inventory table (`ChargeItem[]` contract already exists,
  `types.ts:253-267`) with intervals + caveat; lineset-delta readout; the **decided**
  charge-to-conditions aid (D-E6-3): predicted healthy-point pressures/superheat as
  charging targets — never grams.
- **Gate β**: presence rule tested both ways (volumes absent ⇒ no charge block + warning);
  per-item masses byte-equal to `computeCharge` at the fitted state; total interval
  reproduces the hand-computed composition from the declared volume uncertainties; lineset
  delta pinned by a hand-computed test; the exclusion warning is unconditional wherever a
  total renders; the charge-to-conditions aid renders states only — a contract-level test
  asserts no gram-denominated output exists on its result type.

### γ — STANDARD/FULL tiers + overdetermined fits (~6–7 agent-days)

- **[F] contract extension**: air-on/off temperatures (E6 computes Tout = Tin ± Q/C itself
  — fact #4; sampling-uncertainty floors per D-E6-1), discharge temperature (probe type +
  contact floor), Coriolis ṁ, multi-point measurement sets with per-point production
  provenance (D-E6-1's second-point rule).
- **[O] engine**: UA/C separation via ε-residuals — **dry-coil only**: wet evaporator ⇒
  typed refusal, the evap pair dropped, squareness kept (fact #4); heatLossFraction via T2;
  ηvol via measured ṁ (the only tier that resolves the compressor/tube confound);
  Gauss–Newton/LM on the stacked augmented residual per D-E6-5 (pure numbers-in/
  numbers-out, reusing the exported `solveLinear`) for overdetermined and multi-point fits;
  ηvolSlope with ≥2 PRs; cross-point G-consistency diagnostic reported per the
  `pass`/`pass-with-bias`/`fail` trichotomy (`docs/validation.md:284-308`) — a
  **consistency check, not a fault classifier**: it flags inconsistency without attributing
  it (model form vs system fault; Pe-correlated drift ⇒ suspect the √ΔP surrogate first,
  fact #2).
- **[S] goldens**: STANDARD-tier case + a two-point FULL case + a wet-coil refusal case.
- **Gate γ**: the overdetermined path reproduces α's square answers when given exactly p
  measurements; a synthetic two-point test separates ηvol from ηvolSlope; a pinched-HX case
  (ε → 1) reports UA as a lower bound, never an estimate, and flags the C-residual
  conditioning (fact #4); the wet-coil case refuses the evaporator separation with its
  pinned warning; trichotomy fixtures — an injected G-inconsistency asserts `fail`, a
  consistent set asserts `pass` (the three-verdict fixture pattern Gate ε uses); demoted
  extra measurements match held-out predictions within stated uncertainties **on the
  seeded, committed draw** (never an unseeded generator).

### δ — Native parity + native fit panel (~5–6 agent-days — the epic's highest-variance estimate: parity gates are where E1/E4 schedules slipped, and δ transliterates three milestones' accumulated surface in one shot, the price of the D-E6-7 deviation)

- **[O] transliteration**: 1:1 file pairs into `native/libs/cycle` (fit module; the LM
  module is pure numerics with no props dependency); every new source appended to
  `_cycle_guard_sources` (the determinism grep-guard, `libs/cycle/CMakeLists.txt:58-112`).
- **[S] native fit panel**: measured-point entry, fitted table, interval readout in
  `native/apps/cryostudio/ui/` (workshop_view pattern) — the D-E4-2 dual-UI debt paid
  here, inside the epic (D-E6-7).
- **[S] ctest + goldens**: new `cycle::cycle_fit_test` (labels `cpu;coolprop;golden`); fit
  golden cases wired through `CRYO_VALIDATION_DIR`.
- **[F] gate-class additions in BOTH places**: `cycle_golden_test.cpp` AND
  `apps/cryoparity/main.cpp` (the deliberate-local-duplication rule, `main.cpp:16-22`).
- **Gate δ**: web-vs-native fit parity within a pinned gate class (fitted θ and interval
  endpoints rel-tol, warning multiset identical — Gate-C1 style); native determinism
  double-fit; the native panel renders the α web panel's field set; `cryoparity::smoke`
  covers the fit cases; both CI jobs green.

### ε — Bench calibration of Cd (conditional — decide at γ exit; ~3–4 agent-days engine-side, rig time external)

The only lever below ×/÷1.5 on L̂ (D-E6-4; conditional on δD ≲ 1%, fact #9); everything
else is floor-limited by the correlation class.

- **[F] campaign design** per `docs/validation.md:290-308`: the calibration factor is a
  **documented factor ON TOP** — never folded into `captube.ts`'s hardcoded 0.7/−0.48
  (silent absorption would make the next campaign's `pass-with-bias` unfalsifiable). Note
  a scalar Cd cannot repair the surrogate's Pe-dependence (fact #2) — the campaign design
  says what it does and does not calibrate.
- **[S] bench-harness CSV kind** (`cryobench-bench-captube-v1`) on the E4 `level`-kind
  template (`bench.ts:10-14`): engine-solved predicted side keyed to a golden case,
  fail-closed joins, mandatory rig + uncertainty metadata, per-row tolerance overrides.
- **[O] plumb-through, BOTH sides in the same milestone**: declared calibration-factor
  input on the fit spec + interval recomputation with the shrunk class term (×/÷~1.39 at
  Cd ± 10%, STANDARD tier), web AND native — a web-only plumb-through would silently stale
  Gate δ's parity claim, so the δ gate class is re-asserted at ε exit.
- **Gate ε**: harness fail-closed tests; a synthetic campaign fixture exercising all three
  verdicts; the campaign write-up documents the *future* campaign's obligations (rig
  execution is external — not an epic-exit blocker) and records where the factor lives;
  web/native parity re-run green; engine constants byte-untouched.

## Out of scope (explicitly)

- **Fault diagnosis** (leak detection, compressor wear trending) and **transient/pull-down
  identification** — this epic targets steady-state parameter estimation of a *working*
  system against the existing steady-state model (stub carryover; γ's misfit diagnostic is
  a consistency check, not a fault classifier).
- **Cascade systems** (D-E6-6) — single-stage only for v1; reopening needs a measurement
  set that survives the D-E6-2 audit.
- **A TXV capacity model** — the valve is idealized today; making an expansion parameter
  fittable on TXV systems is new forward physics, its own epic if ever.
- **Wet-coil air-side identification** (air-enthalpy/wet-bulb measurements) — the engine
  medium side is sensible-only (fact #4); latent-capable HX physics is a new forward model,
  its own epic if ever. E6's obligation is the refusal rule and the humidity-local caveat,
  not the physics.
- **A ports-less (temperatures-only) tier** — rejected: the fit cannot anchor without both
  pressures; the honest boundary is D-E6-1's access/back-action contract and the
  port-equipped scope statement.
- **Fitting the structurally unfittable**: HX internal volumes, line geometry, bore D,
  motor efficiency, the correlation constants (facts #1, #2, #5) — declared only, always.
- **A charge-closure inverse** (fitting subcool so `computeCharge` matches a commanded
  charge, E4-style) — it would launder the declared-volume errors into a garbage fitted
  subcool; the physics for charge→conditions does not exist in the engine.
- **Charging-by-weight outputs** — a volume-uncertainty-dominated interval plus a one-sided
  undercount can never compete with a nameplate (±5 g) or recovery-and-weigh (±10 g), and
  cap-tube systems are charge-critical to ±5–10 g; a grams target would damage systems.
- **Swapping in a better cap-tube correlation** (±10–15% class) — touches `captube.ts` +
  the native mirror + all cap-tube goldens for less benefit per unit effort than ε; a
  time-boxed [S] memo may revisit after ε reports (and after fact #2's Pe-artifact evidence
  from γ, which a correlation swap WOULD address where ε cannot).

## Risks (mitigations of record)

| Risk | Mitigation |
|---|---|
| Users quote L̂ as a measured, cut-once length | interval-only contract (D-E6-4): explicit [L_lo, L_hi] endpoints, effective-parameter vs physical-length readings separated in the result type, UI never renders a bare point; replacement workflow documented as cut-at-L_hi-then-trim with the interval-honest 40–50% worst-case underfeed, a discharge-T/motor-cooling caution, and per-iteration trim cost stated |
| Charge output used as a grams charging target | unconditional exclusion-caveat warning + computed interval on every rendered total; refuse when volumes absent (presence rule); the charge-to-conditions aid renders states, never grams (contract-tested at Gate β); positioning is sanity-check + lineset delta |
| Flow deficit misattributed between tube and compressor (aged ηvol masquerades as restriction, and vice versa) | mandatory declared uncertainty on the ṁ chain propagated at ×2.083 into the budget (D-E6-2); verdict wording states non-attribution below FULL; FULL's measured ṁ is the resolver |
| Model error (non-condensables, fractionated blend, substitute refrigerant) fits cleanly at square tiers | stated conditionality in D-E6-2 + FitResult; measured-subcool consistency screen at MINIMAL (warning-gated); γ's overdetermined path is the real detector — MINIMAL/STANDARD are estimates assuming the model |
| Fitter converges onto a clamp kink and reports a boundary point as an estimate | clamp inventory (fact #8) baked into the [F] bounds; SH-pin / SC=0 / pinch cases suppress the estimate with byte-pinned warnings — Gate α case list |
| Augmented system conditions badly (pinched HX, near-degenerate parameter pairs) | per-parameter sensitivity + condition telemetry in `FitResult` (pinned at Gate α); ε < 0.95 gate firing on BOTH the UA and C sides, with UA-as-lower-bound beyond (fact #4) |
| Sensor-location/convention ambiguity silently biases every fit (flange vs evap-outlet; dew vs bubble; electrical vs shaft; gauge vs absolute) | raw (T, P, location) tuples only — the engine computes SH/SC in its own conventions (fact #3); locations, probe types, PF/motor-efficiency rule, and barometric are required contract fields with fail-closed validation (D-E6-1), not documentation |
| Taking the measurement changes the system (hose dead volume on 30–150 g charges; air ingress on sub-atmospheric R600a suction) | declared dead volume + fitting policy; connection-loss warning on small-charge systems; honest port-equipped scope statement (D-E6-1, fact #9) |
| Mid-transient snapshot passes per-quantity validation while biased as a set (thermostat cycling, frost drift, TXV hunting) | mandatory stability metadata — window + drift bounds — fail-closed like the rest of the contract; frost/wet declarations (D-E6-1) |
| Non-convergent/inconsistent forward evaluations treated as data | no fit path calls `solveSystem` internally — square AND LM stack evalCycleCore-direct residuals with PropsError ⇒ null (worse-than-anything-evaluable, fact #8/D-E6-5); consumers of forward results (goldens, β read-off) gate on `ok`/`residual` and handle the `noEvalResult` empty-loops shape (fact #7) |
| New residual wiring breaks the unknown↔residual pairing invariant the bisection fallback needs | pairing table pinned in the α.0 [F] contract; a unit test forces a Newton stall and exercises the coordinate fallback on the augmented system |
| Bench calibration factor gets folded into the engine constants | binding `docs/validation.md` policy: documented factor on top; Gate ε asserts `captube.ts` byte-untouched |
| Native fit port drifts from web during the deferred-δ window | D-E6-7's compensating controls: no edits to already-mirrored files during α–γ without a same-commit native mirror; δ re-runs full parity + determinism + guard-list + the dual gate-class duplication; ε lands on both sides and re-asserts the δ gate class |
