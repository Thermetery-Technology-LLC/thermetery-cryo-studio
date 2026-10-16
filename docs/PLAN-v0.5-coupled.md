# Cryo Studio — v0.5: Coupled Solve-for-Power

Status: CLOSED — adopted 2026-07-20 and delivered in the 0.5.x release batch (Opus design agent,
verified file:line). Follow-on to the 0.4.2 D-V4-8 pool-boiling feasibility work: that
decision made solve-for-power honest about the PLATE-LOCAL dryout limit at a FIXED pool
state, then flagged (From-cycle advisory) that the attached cycle's capacity was still
unverified — the 1hp/1hp R404A/R1150 cascade rig cannot absorb kilowatts at −69.8 °C even
though the die is far under its junction limit. v0.5 closes that: solve-for-power for a
From-cycle flooded pool re-solves the CYCLE at each candidate load and reports the
loop-limited allowable, with a new `'loop'` binding constraint. New engine module, both
engines (web source-of-truth + native transliteration), full lane discipline: this plan →
executor lanes → combined-lens adversarial review → gates → integration.

The decisions of record below are recorded verbatim from the approved design. Lane A (this
executor) owns the engine core (coupled module web+native, helper single-sourcing, types,
unit tests); lanes B (plumbing), C (UI/manifest), D (validation/goldens/parity), E (optional
apply-to-loop pool fix) follow.

## Verified foundation (design §"Verified foundation")

- Solve-for orchestrator `runPlateSim` (src/engine/plate/index.ts:1351-1638) / `simulatePlate`
  (native/libs/plate/src/simulate.cpp:996-1241): bisects the designated rect's power against a
  FIXED input.flooded + FIXED SatTable; feasibility `(T_j \leq L) \land !burnout`; bindingConstraint ∈
  {junction,chf,filmBoiling} from the final infeasible upper bracket. Policy constants
  :1204-1208 / :903-907. Helpers `measureJunction`/`measureBurnout`/`poolBurnoutKind`/
  `withDesignatedPower` are file-local today.
- Cycle solver `solveSystem(spec, props)` (src/engine/cycle/index.ts:24). Load:
  `loops[0].evaporator = {mode:'imposedLoad', Q, flooded?:true}` (types.ts:133-146). Signals:
  `ok` = residual < OK_RESIDUAL 1e-3 (report.ts:322); CASCADE_DT_INVERTED when `cascadeQ \leq 0`
  (cascade.ts:239-246); Pc bound = `0.95 \cdot P_{crit}` (loopModel.ts:474); NEAR_CRITICAL_COND soft
  precursor `0.9 \cdot P_{crit}` (warnings.ts:88-94).
- Coupling surface (src/store/plateInput.ts:266-304 `selectEffectiveFloodedSpec` fromCycle):
  loop.Pe→flooded.pressure, loop.refrigerant, chargeInverse from compressor refrigerantCharge +
  loop.charge/loop.massFlow. SatTable prep `prepareFloodedRun` = 128 knots over `[0.4 \cdot Pe, 1.6 \cdot Pe]`,
  'eos' mode (src/engine/worker/channelsPrep.ts:106-135; native solver_thread.cpp:96-125).
- Layering: plate/ must not import cycle/. Worker owns props (engine.worker.ts); one-job
  coordinator (engineCoordinator.ts:50-64). Native SolverThread mailboxes.
- Types: SolveForResult (types.ts:923-953, types.hpp:851-868), BindingConstraint union
  (types.ts:956); serialized plate_cli_json.cpp:155-166; all present-IFF post-assigned.
- Registry/guards/goldens: SOLVEFOR_* warnings_registry.cpp:69-72; GUARDED_DIRS=
  ['cycle','plate','worker','validation'] (determinismGuard.test.ts:24); golden count guard
  toBe(33) (goldens.test.ts:84); caseRunner.ts CaseKind='plate'|'cycle'.

## Decisions of record

- **D-V5-1 Module placement / APIs.** New sibling engine module, driven inside the worker,
  taking props as a parameter. Web `src/engine/coupled/index.ts`:

  ```ts
  export interface CoupledPlateArgs {
    input: PlateSimInput;        // floodedPool; carries solveFor + load; input.flooded is a seed, overridden per candidate
    cycleSpec: SystemSpec;       // compiled from the graph; loops[coldIdx].evaporator overridden per candidate
    commandedChargeKg?: number;  // compressor refrigerantCharge/1000, for per-candidate chargeInverse
  }
  export function runCoupledPlateSim(args, props: PropsAPI, onProgress?): PlateSimResult;
  // = forward E4 solve at the allowable power + post-assigned solveForResult (bindingConstraint may be 'loop', + loop block)
  ```

  Export shared helpers from plate (extract to src/engine/plate/solveForFeasibility.ts or
  re-export from index): measureJunction, measureBurnout, poolBurnoutKind, withDesignatedPower,
  SOLVEFOR_* constants — single-sourced numeric policy.

  Web protocol/worker (lane B): WorkerRequest kind 'runCoupledPlate' {input, cycleSpec,
  commandedChargeKg?}; response reuses plateResult. EngineClient.runCoupledPlate(...). Probes
  silent; only the final forward solve reports progress.

  Native: new lib `native/libs/coupled/` (include/cryo/coupled/coupled.hpp, src/coupled.cpp),
  deps cryo_cycle + cryo_plate (CoolProp lane):

  ```cpp
  namespace cryo::coupled {
  struct CoupledPlateArgs { cryo::PlateSimInput input; cryo::SystemSpec cycleSpec; std::optional<double> commandedChargeKg; };
  cryo::PlateSimResult runCoupledPlate(const CoupledPlateArgs&, cryo::PropsAPI&, cc::ConductionBackend*, const ProgressFn& = {});
  }
  ```

  Plate helpers exposed via new header cryo/plate/solve_for.hpp (lifted from simulate.cpp anon
  namespace). SolverThread (lane B): submitPlateCoupled(...) + takeCoupledResult() + doCoupled
  branch (props() + conductionBackend()).

- **D-V5-2 Semantics.**
  - AUTOMATIC when poolFromCycle ∧ solveFor enabled (wettedMode==floodedPool ∧
    channels.source==fromCycle ∧ cycle solved ∧ solveFor). REPLACES the plate-local answer. No
    new toggle.
  - Manual pool / bath / channels: coupled inapplicable; plate-local unchanged, byte-frozen;
    'loop' never appears.
  - Multi-source: only the designated source varies. `Q_{total}(Q_{des}) = Q_{des} + \sum_{i \neq des} power_i` →
    evaporator {mode:'imposedLoad', Q:Q_total, flooded:true}.
  - Monotonicity: rising Q_total → Pc_L rises monotonically to the `0.95 \cdot P_{crit}` ceiling; once pinned
    stays infeasible; Tj/chfRatio monotone ⇒ bisection valid. Edges handled like today's bracket
    failures: infeasible-at-0 ⇒ allowable 0 + SOLVEFOR_LIMIT_UNREACHABLE (binding 'loop');
    feasible-to-cap ⇒ cap lower bound + SOLVEFOR_NOT_CONVERGED.

- **D-V5-3 Cycle feasibility oracle + per-candidate pipeline.**

  ```
  cycleFeasible(cyc) = cyc.ok ∧ !hasCode(cyc,'CASCADE_DT_INVERTED') ∧ !anyPcPinned(cyc, props)
  anyPcPinned: any loop with Pc ≥ 0.95·Pcrit(refrigerant)·(1 − PIN_TOL), PIN_TOL = 1e-4
  ```

  Pc-pin is the authoritative monotone boundary (raw ok is least monotone — backstop only).
  NEAR_CRITICAL_COND deliberately NOT a gate. Per candidate:

  1. `Q_{total} = Q_{des} + \sum \text{others}`.
  2. spec' = clone(cycleSpec); spec'.loops[coldIdx=0].evaporator = {mode:'imposedLoad',
     Q:Q_total, flooded:true}.
  3. cyc = solveSystem(spec', props).
  4. If !cycleFeasible → 'loop' probe, NO plate solve.
  5. loop = cyc.loops[0]; flooded = {refrigerant, pressure:loop.Pe}; if commandedChargeKg &&
     loop.charge: chargeInverse {commandedKg, externalInventoryKg:Σ non-evap items,
     mdotTotal:loop.massFlow} — exactly selectEffectiveFloodedSpec fromCycle.
  6. table = buildSatTable(props, refrigerant, 0.4·Pe, 1.6·Pe, 128, 'eos') — exactly
     prepareFloodedRun.
  7. cand = {...input, flooded, load:withDesignatedPower(input,index,Q_des), solveFor:undefined}.
  8. pr = runPlateSimForward(cand, undefined, table, null, null).
  9. Tj = measureJunction; burnout = measureBurnout(pr, cand, 'chf'); feasible = `T_j \leq L` ∧ !over.

  bindingConstraint at the final infeasible upper bracket: !cycleFeasible ⇒ 'loop'; else Tj>L ⇒
  'junction'; else 'chf'. Cost: plate-solve count unchanged (~15-20); + 1 cycle solve + 1 128-pt
  EOS table per candidate ⇒ ≈ +30-50 % wall. No caching in v0.5.

- **D-V5-4 Types / result.**
  - BindingConstraint += 'loop' (types.ts:956; native already optional<string>).
  - SolveForResult.loop?: { poolPressure /*Pa*/, poolTemp /*K*/, cycleResidual, cycleConverged } —
    post-assigned present-IFF-coupled ⇒ 33 goldens gain no key. Native
    std::optional<SolveForLoopReadout> in types.hpp; serialize in plate_cli_json.cpp present-IFF.
  - New warning SOLVEFOR_LOOP_LIMITED (severity warning) appended when binding=='loop'; register
    warnings_registry.cpp + web tests. Reuse SOLVEFOR_LIMIT_UNREACHABLE/NOT_CONVERGED for
    loop-caused zero/cap edges.
  - provenance.coupledEngineVersion = 'coupled-0.5.0' (present-IFF coupled); add to
    currentProvenanceVersions() + provenanceVersionBumped() key list (caseRunner.ts:222-256).

- **D-V5-5 UI (lane C).**
  - bindingConstraintLabel: 'loop' → "loop capacity" (warning tone; die is under limit, the loop
    capped it).
  - New rows when the loop block present: "Pool pressure" (bar), "Pool temperature" (K/°C via
    units.ts), "Cycle residual".
  - REPLACE the advisory (same commit, both presenters + manifest): remove
    bathStringParity.json:160 string; add "Allowable incorporates loop capacity — the cycle was
    re-solved at each candidate load." and when binding=='loop': "Loop capacity binds: the cycle
    has no sub-critical operating point above this load."
  - Apply-to-loop pool fix (milestone δ, optional/cuttable): pool runs (no channels,
    wettedMode==floodedPool) impose Q = result.totalPower as {mode:'imposedLoad', Q, flooded:true}
    on the coldplate node (evapDP unchanged/0). Both engines; reason strings byte-verbatim.

- **D-V5-6 Testing / verification.**
  - Web unit src/engine/coupled/coupled.test.ts (REAL CoolProp via getProps; real-run-path only —
    hand-assembled presentation state BANNED):
    - Cascade CHF rig (1hp/1hp R404A/R1150 pot): runCoupledPlateSim → bindingConstraint==='loop'
      ∧ allowablePower < 620 ∧ cycleConverged at boundary ∧ next-power-up pins Pc_L.
    - Loop-generous single-stage: binding 'junction'/'chf', ≈ plate-local within tolerance.
    - Infeasible-at-zero: `\sum \text{others}` alone exceeds capacity → 0 W, 'loop', SOLVEFOR_LIMIT_UNREACHABLE.
    - Determinism double-solve byte-repeat.
    GUARDED_DIRS += 'coupled'. Native grep-guard: no chrono/rand in libs/coupled.
  - Goldens/parity (lane D): caseRunner.ts CaseKind 'coupled' (input = {plate, cycleSpec,
    commandedChargeKg?}); 3 cases (coupled-cascade-r404a-r1150-chf → 'loop', `\ll 620\text{ W}`;
    coupled-singlestage-loopgenerous-junction; coupled-loop-infeasible-at-zero). goldens.test.ts
    count 33→36; cryoparity dispatch coupled-* → cryo::coupled::runCoupledPlate;
    COUPLED_ENGINE_VERSION='coupled-0.5.0'. Byte-gate win32/node24, tolerance off-platform;
    plate-solve count gated exactly, cycle-solve count ±N (PIN_TOL sized to prevent flips).
  - Native ctest: libs/coupled/tests/coupled_test.cpp (coolprop label) mirroring the four unit
    cases; solver_thread_test (mailbox), results_panel_model_test (loop block + advisory),
    bath_string_parity (lanes B/C/D).
  - Live-rig proof (lane B, CLI): new flags `--plate-coupled --plate-solve-for LABEL:TJ` in
    plate_e2e_cli.cpp/cli_options.cpp: load rig, compileGraph→SystemSpec, inject solveFor spec,
    runCoupledPlate, --dump-plate-json. Proof: binding 'loop', allowable < 620 W, sub-critical
    poolPressure. Rig: scratchpad rig-cascade-pot-ihs.cryostudio.json. solveFor persistence stays
    OUT of v0.5.

- **D-V5-7 Lanes / milestones / risks.**
  - Lanes: A engine core (critical path — signatures first: coupled module web+native, helper
    exports, types, unit tests) · B plumbing (protocol/client/worker; plateSlice runPlate branch
    compiling spec + commandedChargeKg; SolverThread mailbox; CLI flags) · C UI/manifest · D
    validation/goldens · E apply-to-loop pool fix (optional).
  - Milestones: 0.5/α lane A + tests → 0.5/β end-to-end web + native CLI rig proof → 0.5/γ
    goldens+parity+ONE combined-lens Opus adversarial review → 0.5/δ optional lane E.
  - Adopted: cold loop index = loops[0]; loop block = 4 fields only.
  - Risks: (1) cross-engine feasibility-boundary determinism (ulp flips the boundary candidate) →
    Pc-pin+PIN_TOL authoritative, byte-gate on-platform only, ±N-solve gate; (2) golden
    byte-freeze regression → present-IFF discipline; coupled is a distinct entry the 33 goldens
    never call; goldens:check every commit; (3) single-worker perf → EOS-only tables, silent
    probes, GPU on native, document the cost envelope.

## Gates

Web battery (tsc/vitest/lint/goldens/modules/manifest) with `goldens:check` proving the 33
existing goldens byte-frozen every commit; native ninja + `ctest -E gpu` (preset
dev-w64devkit-full) locally, full gpu battery in the release lane. The helper single-sourcing is
a pure refactor: `runPlateSim` / `simulatePlate` stay byte-identical (the plate goldens +
`plate::system` ctest are the proof). The coupled module is a DISTINCT engine entry the 33
existing goldens never call — the present-IFF `loop` block / `coupledEngineVersion` keep every
non-coupled result byte-frozen.

## Revision notes

- **2026-07-20 — adopted.** Plan authored from the approved design; decisions D-V5-1..7 recorded
  verbatim. Lane A begins: helper single-sourcing (pure refactor, both engines) → types + registry
  + serialization (both engines) → coupled module + unit tests (both engines).

- **2026-07-21 — Lane D goldens/parity disposition (D-V5-6).** Validation layer only (caseRunner,
  cases, count guard, native parity) — engine/UI/worker untouched.
  - **caseRunner.** New `CaseKind 'coupled'` with input `{plate: <PlateCaseInput>, cycleSpec:
    SystemSpec, commandedChargeKg?}`; `solveCase` dispatches to `runCoupledPlateSim` (plate seed via
    the extracted `buildPlateInput`, cycle revived like the cycle path). `buildExpected`
    canonicalizes the PlateSimResult through the existing plate path; the present-IFF `loop` block +
    `coupledEngineVersion` mean the 33 frozen goldens are byte-untouched (verified by sha256, and
    `goldens:gen` refused-to-overwrite all 33). Provenance regen-gating rides `coupledEngineVersion`
    (already in `currentProvenanceVersions()`).
  - **3 cases (samplePlate floodedPool, voxel 0.003).** `coupled-cascade-r404a-r1150-chf` — the
    1hp/1hp R404A/R1150 cascade pot, solveFor die @ 85 °C → binding **'loop'**, allowable **269.38 W**
    (`\ll 620`; the cascade Pc pins to `0.95 \cdot P_{crit}(R1150) = 4.79\text{ MPa}` at `Q_{total} \approx 350\text{ W}`), cycle converged,
    SOLVEFOR_LOOP_LIMITED. `coupled-singlestage-loopgenerous-junction` — a generous R134a loop (never
    pins) → binding **'junction'**, allowable **39.25 W**, no loop warning. `coupled-loop-infeasible-
    at-zero` — a 800 W background source alone exceeds cascade capacity → allowable **0 W**, binding
    **'loop'**, SOLVEFOR_LIMIT_UNREACHABLE + SOLVEFOR_LOOP_LIMITED. Count guard 33 → **36**;
    `goldens:check` **36/36** byte-clean.
  - **Native parity.** coupled-* delegated (ownership manifest) to the new `coupled::coupled_golden`
    ctest (libs/coupled/tests/coupled_golden_test.cpp) — builds the SAME CoupledPlateArgs from the
    case (plate seed + SystemSpec via the shared cycle ADL) and re-solves through
    `cryo::coupled::runCoupledPlate` on real CoolProp, gated vs the web oracle. cryoparity accounts
    for them as delegated (its inline runners cover only cycle + E0, so coupled follows the
    flooded/bath/e1 delegated precedent — the aggregate runner is not extended). **Cross-engine is
    tolerance-gated, NOT byte-identical** (a full flooded CG + native-vs-WASM CoolProp solve —
    CLAUDE.md's cross-engine rule; the byte gate is the web `goldens:check`). Discrete fields gated
    EXACTLY (bindingConstraint, converged, loop.cycleConverged, warning-code multiset); `solves` gated
    ±2 (plate::flooded_coolprop precedent) because the loop Pc-pin boundary ulp-flips one bisection
    probe cross-engine; continuous pool/plate fields gated on tolerance only when the final cycle
    converged (the infeasible-at-zero pool is a non-converged Newton iterate, not gateable). Measured
    native vs web: cascade binding loop=loop, allowable 269.403 vs 269.385 W (rel 6.8e-5), solves
    11 vs 10, poolPressure 677040 vs 676873 Pa (rel 2.5e-4); single-stage junction=junction, allowable
    /solves/poolPressure identical to 6 sf; infeasible-at-zero loop=loop, allowable 0=0, solves 1=1.
    `ctest -E gpu` **153/153**.

- **2026-07-21 — integration (integrator + Lane E).** Merged the lane branches into
  `v0.5/coupled` and landed the optional Lane E apply-to-loop pool fix (milestone δ).
  - **Merges.** `v0.5/ui` (Lane C `e5bc263`) → merge commit `4d3e1ef`; `v0.5/goldens` (Lane D
    `15130b5`) → merge commit `a4e6d26`. Both `ort`-clean. The one anticipated overlap —
    `src/store/plateSlice.test.ts` (Lane B store-routing tests vs Lane C advisory edit) —
    auto-merged (disjoint hunks) and was verified SEMANTICALLY, not just textually: Lane B's
    coupled-routing test (the `runCoupledPlate` mock + compiled-spec/`commandedChargeKg`/ambient
    routing) AND Lane C's renamed `D-V4-8/D-V5-5` expectation (a plate-local result shows NO
    advisory — the presenter now gates it on the coupled `loop` block, and the old plate-local
    advisory string is gone) both survive.
  - **Lane E (D-V5-5 δ, both engines, same commit).** `applyPlateToLoop` extended: when the plate
    result has NO channels block, `result.ok`, and `plate.wettedMode == floodedPool`, impose
    `Q = result.totalPower` on the sole cold-plate node as a flooded imposed load (compiles to
    `{mode:'imposedLoad', Q, flooded:true}` via compile.ts:533-538); `evapDP` 0 (no channel flow),
    `linkedToPlateLab` false (unchanged apply semantics). Web `src/store/plateSlice.ts` + native
    `libs/app/src/app_state.cpp`; the three verbatim reason strings are byte-UNCHANGED and no new
    user-visible string is added, so `bathStringParity.json` is untouched (an unconverged / non-pool
    channel-less result still falls through to the byte-frozen "run the plate sim with channels
    enabled" reason). Tests are REAL-run-path on both engines (a compact box + synthetic-SatTable
    flooded solve → `applyPlateToLoop` → the cold-plate node gets `Q=totalPower`, `evapDP 0`,
    `flooded true`; plus an unconverged-pool negative): `plateSlice.test.ts` (applyPlateToLoop
    bridge) and `app_state_test.cpp::applyPlateToLoopFloodedPool`.
  - **Union gates (all green).** Web: `tsc -b` clean, `lint` clean, `npm test` **123 files / 1843
    tests**, `goldens:check` **36/36**, `goldens:modules:check` **55/55**. Native (preset
    dev-w64devkit-full): ninja **122/122**, `ctest -E gpu` **153/153** (incl. `coupled::coupled`,
    `coupled::coupled_golden`, `app::app_state`). The 33 pre-v0.5 goldens stay byte-frozen
    (present-IFF `loop` block + `coupledEngineVersion`).

- **2026-07-21 — combined-lens adversarial review (D-V5-5 [F] gate) + remediation.** Verdict:
  **PASS** — 0 MAJOR / 3 MINOR / 5 NOTE (`scratchpad/review-v05.txt`). Engine core correct and
  faithfully mirrored; byte-freeze discipline holds; coupled routing is exactly `poolFromCycle ∧
  solveFor`; determinism guards clean on both engines. All three MINORs fixed exactly; NOTE-4/5
  applied (trivial, zero-risk); NOTE-6/7/8 accepted. Both presenter twins ride the same commit.
  - **MINOR-1 (UI honesty — pool readouts from a NON-converged cycle iterate).** The presenter
    rendered Pool pressure / Pool temperature from the infeasible-at-zero case's diverged Newton
    iterate (a ~12 bar reading that looks sub-critical and contradicts the advisory), never surfacing
    `loop.cycleConverged=false`. Fix (byte-mirrored, both engines): when `!cycleConverged`, suppress
    the Pool pressure / Pool temperature rows to an em dash and tone the Cycle residual row as a
    **warning** (the residual is then the honest non-converged tell). `resultsPanelModel.ts:299-311`
    ↔ `results_panel_model.cpp:297-305`. **No new manifest literal** (the em dash is composed;
    labels unchanged), so `bathStringParity.json` is untouched. Coverage: a REAL infeasible-at-zero
    run added to `resultsPanelModel.coupled.test.ts` (crank the GPU die to 6000 W, designate HBM1 —
    the same rig Lane A uses), plus a hand-assembled native presenter case (NOTE-8 scope).
  - **MINOR-2 (test-integrity — pool-derived code in an exact multiset when !cycleConverged).** The
    infeasible-at-zero coupled golden gated the warning multiset EXACTLY while including
    `FLOODED_CHF_MARGIN` — a soft margin-band code computed over the non-converged, cross-engine
    path-sensitive pool state, which can band-flip and fail-loud. Fix (`coupled_golden_test.cpp:207-`
    `226`): when `!cycleConverged`, gate only the semantically-pinned `SOLVEFOR_*` codes and exclude
    pool/plate-derived warnings — consistent with the header's reason for skipping the continuous pool
    fields. **Test-only change: no engine bytes and no expected-file bytes change** (the web
    `goldens:check` still byte-pins the full honest multiset, `FLOODED_CHF_MARGIN` included), so **no
    `COUPLED_ENGINE_VERSION` bump** and **no golden regeneration** — the 3 coupled expected files and
    all 33 pre-v0.5 goldens stay byte-frozen.
  - **MINOR-3 (coverage asymmetry — native routing untested).** `beginRunPlate`'s coupled-routing
    decision + `commandedChargeKgForColdLoop` had no direct native gate (only the web twin). Added
    `app_state_test.cpp::beginRunPlateCoupledRouting` (real `r290-chiller-1kw` demo, genuine
    `compileGraph`): asserts `coupledCycleSpec` present (+ ambient attached, + `commandedChargeKg =
    grams/1000`) under the coupled condition, and absent for each negated conjunct (manual pool /
    non-floodedPool / no-solveFor / cycle-unsolved), plus the commandedCharge present/absent branches.
    Mirrors the web `plateSlice.test.ts` routing test.
  - **NOTE-4 (applied — doc only).** `stampCoupledProvenance` is skipped on the `SOLVEFOR_BAD_SOURCE`
    path, so the "always set" comment overstated. Tightened both twin comments (`index.ts` ↔
    `coupled.cpp`) to scope "always" to the solve-for paths (the degenerate forward path returns
    unstamped — harmless, cross-engine-consistent, not golden-reachable). No behavior change.
  - **NOTE-5 (applied — parity).** `plateSlice.ts` guarded `if (state.ambient)` while the sibling
    `cycleSlice.ts` and native `app_state.cpp` attach ambient unconditionally. `state.ambient` is
    non-optional (`appStoreTypes.ts`), so the guard was redundant; attach unconditionally now, closing
    the latent divergence risk. Behavior-identical today (verified: the routing test still asserts the
    attached ambient).
  - **NOTE-6 (accepted).** `solves` gated ±2 vs the D-V5-6 "exactly" wording — correct (the plate
    feasibility boundary ulp-flips one bisection step cross-engine), already documented in the Lane D
    revision note + test header; only the plan wording differed.
  - **NOTE-7 (accepted).** `SOLVEFOR_BAD_SOURCE` message text differs web↔native — messages are not
    cross-engine parity-gated (codes only) and the path is not golden-reachable.
  - **NOTE-8 (accepted).** The native presenter test hand-assembles the loop block — sanctioned for a
    presenter UNIT test; the REAL coupled→presenter path is gated web-side
    (`resultsPanelModel.coupled.test.ts`) + native `coupled_test`.
  - **Remediation gates (all green).** Web: `tsc -b` clean, `lint` clean, `npm test` **123 files /
    1844 tests** (+1 coupled-presentation test), `goldens:check` **36/36**, `goldens:modules:check`
    **55/55**. Native (dev-w64devkit-full): ninja clean, `ctest -E gpu` **153/153** (incl.
    `coupled::coupled_golden`, `app::app_state`, `cryostudio::results_panel_model`). No engine-version
    bump (all changes are presentation- or test-only).

## v0.5.1 addendum — zero-load / sole-source turndown (D-V5.1-1..6)

Status: CLOSED — adopted 2026-07-21 and delivered as the 0.5.1 follow-on (branch `v0.5.1/zero-load`, off `main` `ef189ed`). A
field report against the freshly-shipped 0.5.0 coupled solve-for-power. This is a diagnose+fix
follow-on; the decisions of record below are **D-V5.1-1..6**.

### Field report

A **sole-source** flooded-pool rig (a single "die" heat source, 300 W, From-cycle pool) returns
allowable **0 W** with the warning "the attached cycle has no sub-critical operating point even at
zero designated power (the other sources alone exceed the loop capacity)" — **false: there are no
other sources** — plus a failed decoration solve surfacing the raw prep error
"floodedPool needs a pool refrigerant and pressure — saturation table unavailable"
(`FLOODED_TABLE_MISSING`). Reproduced on **both** an R404A/R1150 cascade and a 2 hp single-stage
loop. Every 0.5.0 test/golden used a MULTI-source rig (positive background load at the zero probe),
so the sole-source path was never exercised.

### Root cause (verified file:line + empirically reproduced)

The coupled orchestrator's shared leading probe evaluates the cycle at
`Q_{total} = Q_{des}(0) + \sum \text{others} = 0\text{ W}` (`src/engine/coupled/index.ts` `evaluate(0)`; native
`coupled.cpp`). For a sole-source rig `\sum \text{others} = 0`, so `Q_{total} = 0`.

- **Defect 1 — false 'loop' at zero.** `solveSystem` rejects the imposed load at the **`Q > 0`
  validation** (`src/engine/cycle/index.ts:115` `else if (!(e.Q > 0)) return "imposed load Q must
  be > 0 W"`) → `errorResult(..., 'INVALID_SPEC')` (`report.ts:376-387`), which returns
  **`loops: []`**, `ok:false`, `residual:Infinity`. So `cycleFeasible(cyc)` is false and the
  `!t0.cycFeasible` branch fires the "other sources exceed loop capacity" `SOLVEFOR_LIMIT_UNREACHABLE`
  + binding `'loop'` at 0 W. Empirically confirmed (cascade probe): `Q=0 → ok=0 loops=0
  codes=[INVALID_SPEC]`; `Q=1 → NO_CONVERGENCE` (turndown best-iterate); `Q=5..300 → FEASIBLE`;
  `Q \geq 340 \to pinned` (genuine capacity). So this is the **`Q>0` validation reject**, distinct from the
  small-positive turndown non-convergence — both are TURNDOWN, not capacity.
- **The DESIGN FLAW (owned).** Cycle feasibility in load is an **interval `[turndown, capacity]`**,
  not `[0, capacity]`. The v0.5 monotonicity argument (D-V5-2) covered only the UPPER boundary
  (rising `Q_total` → `Pc` pins → infeasible). The lower boundary — below the loop's turndown floor
  the imposed-load cycle cannot converge (or `Q_total = 0` fails validation) — was never modelled,
  and every 0.5.0 golden carried a positive background load so `\sum \text{others} \geq \text{turndown}` at the zero
  probe and the lower boundary was never hit.
- **Defect 2 — raw prep error leaks.** With `loops: []` the final decoration solve
  (`forwardAt`) has `cold = undefined`, so it left `table = null` while keeping a flooded spec
  (`input.flooded` seed) → `runPlateSimForward` emits `FLOODED_TABLE_MISSING`
  ("saturation table unavailable", `flooded/warnings.ts:92-97`). The coupled path must never
  surface a raw prep error.

### Decisions of record (D-V5.1)

- **D-V5.1-1 — Q_ref + turndown = loop-FEASIBLE.** Define `Q_ref` = the reference load the seed
  cycle converged at, read from `cycleSpec.loops[COLD_LOOP_INDEX].evaporator.Q` when the cold-loop
  evaporator is an imposed load (the spec the user last solved; `0` otherwise). A cycle failure at
  `Q_{total} < Q_{ref}` (equivalently `Q_{total} \leq 0`) is **TURNDOWN, not capacity** → treated as
  **loop-FEASIBLE** for the max-power search, with the probe's plate check run against the **SEED
  pool state** (the reference-load pool: `input.flooded` when the caller supplied it — the store's
  `selectEffectiveFloodedSpec` snapshot at the reference load — else reconstructed inside the module
  by solving the cycle once at `Q_ref`; the CLI/native paths do not pre-snapshot flooded). Using the
  reference-load pool at part load is **physically conservative**: at a reduced load the loop would
  pull the pool COLDER, so the warmer reference pool understates the die's cooling → a lower, safe
  allowable. A cycle failure at `Q_{total} \geq Q_{ref}` remains a genuine **capacity** bound → `'loop'`
  (unchanged); `Q_total == 0` is the degenerate case of the same rule (loop constraint vacuous ⇒
  feasible). This restores a **monotone feasible set `[0, Q*]`**. The `Pc`-pin oracle + `PIN_TOL`
  are unchanged for the `\geq Q_{ref}` region. `Q_ref` is safely between the turndown floor (~5 W on the
  rig) and capacity (~330 W) because the seed cycle converged at `Q_ref` by definition ⇒
  `Q_{ref} \geq \text{turndown floor}`, and rising-load monotonicity ⇒ every failure above `Q_ref` is a pin.
- **D-V5.1-2 — the false message only when TRUE.** The "no sub-critical operating point even at
  zero designated power / the other sources alone exceed the loop capacity" `SOLVEFOR_LIMIT_UNREACHABLE`
  now fires ONLY from the genuine case (`!t0.loopFeasible`, i.e. the cycle fails at `Q_{total} = \sum \text{others}
  \geq Q_{ref}` with `\sum \text{others} > 0`). Branching alone fixes WHEN it appears; the message text is left
  **byte-unchanged** (still accurate whenever reached — a multi-source rig whose background genuinely
  exceeds capacity), so the infeasible-at-zero golden's serialized warning is untouched and no
  presenter/manifest (`bathStringParity.json`) edit is required.
- **D-V5.1-3 — decoration always has a pool.** `forwardAt` now builds a SatTable for **whatever**
  flooded spec it uses: the solved/pinned cold loop when the cycle gives one (feasible OR
  `Q_{total} \geq Q_{ref}` — the existing byte-frozen path), else the SEED pool + its table (turndown or
  empty loops). A present flooded spec is **never** paired with a null table ⇒
  `FLOODED_TABLE_MISSING` is **unreachable** from the coupled path. A turndown-final answer attaches
  a loop readout from the seed pool with `cycleConverged=false` (the MINOR-1 presenter already
  suppresses pool rows and tones the residual when `!cycleConverged`), so the seed provenance is
  observable.
- **D-V5.1-4 — no COUPLED_ENGINE_VERSION bump.** The fix is **byte-transparent to all 3 existing
  coupled goldens**: their leading probes are cycle-feasible (cascade/single-stage `\sum \text{others} = 60 \geq
  \text{turndown}`) or genuinely over capacity (`coupled-loop-infeasible-at-zero`, `\sum \text{others} = 800 \geq
  Q_ref = 300`), so the turndown branch never fires and the final decoration keeps `cold` defined
  (solved / pinned) — the seed branches are unreachable for them. `goldens:check` proves 36/36
  byte-clean. Bumping to `coupled-0.5.1` would itself change the serialized
  `provenance.coupledEngineVersion` bytes (forcing a needless regen and breaking the frozen 3), so
  the version **stays `coupled-0.5.0`** (D-V5-4's "bump on a coupled numeric change" — there is none
  for the frozen cases). 33 pre-v0.5 goldens untouched (present-IFF discipline).
- **D-V5.1-5 — tests (web + native, real-run-path).** (a) sole-source cascade (single die,
  From-cycle pool) → positive loop-/CHF-bound allowable, cycle converged at the boundary, no failed
  decoration; (b) sole-source single-stage → same; (c) regression — the 4 existing coupled unit
  cases + 3 goldens keep their semantics (multi-source genuine infeasible-at-zero STILL 0 W + 'loop');
  (d) a turndown-final rig (junction binds below the loop's turndown floor) asserts the seed pool
  was used (`loop.cycleConverged === false` ∧ `loop.poolPressure ===` the reference-pool Pe). New
  golden `coupled-sole-source-cascade` (count guard 36 → 37) added if clean.
- **D-V5.1-6 — twins + gates.** Web `src/engine/coupled/index.ts` and native
  `native/libs/coupled/src/coupled.cpp` land the identical arithmetic in the fix commit. Gates: web
  `npm test` + `goldens:check` + `goldens:modules:check` + `tsc -b` + `lint`; native
  `dev-w64devkit-full` ninja + `ctest -E gpu`; plus the LIVE CLI proof on
  `scratchpad/rig-cascade-pot-ihs.cryostudio.json` (multi-source regression, ≈269 W 'loop') and a
  constructed sole-source variant (`scratchpad/rig-solesource-proof.json`).

### v0.5.1 adversarial review disposition (`scratchpad/review-v051.txt`)

Verdict: **PASS-WITH-CONDITIONS — 1 MAJOR / 1 MINOR / 4 NOTE.** The fix is correct and faithfully
mirrored for the configuration the field report, every unit test, and all 4 goldens exercise
(a From-cycle flooded pool whose cold-loop absorber is a COLD-PLATE node ⇒ evaporator mode
`imposedLoad`, Q_ref > 0). MAJOR-1 fixed exactly; MINOR-1 recorded (genuinely unconstructible, with
evidence); NOTE-1..4 accepted.

- **MAJOR-1 (FIXED — thermal/UA cold-loop evaporator collapsed Q_ref to 0).** A **thermal** (UA)
  cold-loop evaporator NODE is reachable via the coupled route — `selectEffectiveFloodedSpec`
  fromCycle binds the From-cycle pool to `loops[0].Pe` regardless of absorber kind
  (`plateInput.ts:273-296`), and `compile.ts:525-535` emits evaporator mode `'thermal'` for an
  evaporator node vs `'imposedLoad'` for a cold-plate node. The old `referenceLoad` returned
  `Q_ref = 0` for thermal, which (a) restricted turndown to exactly `Q_total == 0` and (b) — via the
  `Q_ref > 0` seed-reconstruction gate — **voided the documented CLI seed-pool reconstruction**, so a
  sole-source thermal rig on the raw `--plate-coupled` path (no pre-snapshotted `input.flooded`)
  re-leaked the ORIGINAL defects (false 0 W + 'loop' + `FLOODED_TABLE/SOURCE_MISSING`). Fixed per the
  reviewer's option 1 (both engines, identical arithmetic, `index.ts` `resolveReference` ↔
  `coupled.cpp` `resolveReference`/`ReferenceCtx`): **Q_ref is now honest for thermal** — solve the
  cycle **as-given** ONCE and read the SOLVED cold-loop heat `loops[0].Qevap` (imposedLoad still reads
  the exact spec Q with no solve); and the **`Q_ref > 0` gate is dropped** — `!input.flooded` always
  reconstructs the seed (thermal reuses the as-given reference solve's cold loop directly; imposedLoad
  solves at Q_ref, matching the per-candidate imposedLoad solves). Coverage added (web + native): a
  thermal single-stage sole-source run with `input.flooded` ABSENT now returns a POSITIVE allowable
  (measured 627 W, CHF-bound) with no `FLOODED_*_MISSING` and no false `SOLVEFOR_LIMIT_UNREACHABLE`.
  **Byte-transparent to all 4 goldens** (every golden is imposedLoad ⇒ takes the exact-spec-Q branch,
  no as-given solve, Q_ref=300 unchanged): `goldens:check` 37/37; native coupled parity unchanged
  (269.40/269.38 loop, 0/0, 39.25/39.25, 329.39/329.39). **No `COUPLED_ENGINE_VERSION` bump.**
- **MINOR-1 (RECORDED — a turndown-FINAL rig is unconstructible for a physically-monotone loop).**
  D-V5.1-5(d)'s promised test (a returned answer with `loop.cycleConverged === false` ∧
  `loop.poolPressure ===` the reference Pe) cannot be built. **Proof:** for the returned answer to land
  in the turndown region (`Q* < turndown floor`), every probed power ≥ floor must be infeasible — but
  turndown probes evaluate Tj against the WARM reference (seed) pool while just-above-floor converged
  probes use the SOLVED pool, which by the monotone "higher load ⇒ higher Pe ⇒ warmer pool" property
  (review NOTE-3) is COLDER than the reference for every load below Q_ref. So any `maxJunctionTemp`
  that makes the zero probe feasible (`\geq T_j(0, \text{seed})`) also makes the just-above-floor converged probe
  feasible (`T_j < T_j(0, \text{seed}) \leq maxJ`), and the bisection returns the converged/loop boundary, never a
  turndown-final; conversely `maxJ < T_j(0, \text{seed})` hits the leading `t0.Tj > Tlimit` branch → 0 W
  immediately. **Evidence:** an 18-point junction-limit sweep against the reference pool (Te 203.4 K):
  every feasible limit 205–250 K bound in the CONVERGED region (`cycleConverged=true`, allowable
  229–329 W) — none turndown-final. The seed-pool loop-readout branch
  (`attachLoopReadout` poolSource='seed') is therefore a **defensive fallback** (dead for a monotone
  loop) — retained because it is correct and cannot mislead the UI (review NOTE-1: `cycleConverged=false`
  ⇒ the presenter suppresses the pool rows to an em dash); the turndown seed-POOL usage itself IS
  covered (the `!input.flooded` sole-source + thermal tests prove the zero probe consumes the
  reconstructed seed pool, else the answer collapses to 0 W).
- **NOTE-1 (accepted).** Turndown-final readout cannot mislead the UI — confirmed; no change.
- **NOTE-2 (accepted).** Reconstruction determinism/cost OK; the unresolved-seed fallback (revert to
  old 0-W behavior, no crash) is safe — now only reachable if the as-given/thermal reference solve
  itself fails (a broken rig), not via Q_ref=0 (fixed by MAJOR-1).
- **NOTE-3 (accepted).** "Only under-report, never over-report" holds; magnitude bounded to a few W —
  rests on the monotone Pe↑ assumption (holds for the single-stage + cascade closures), noted for any
  future loop model that inverts it.
- **NOTE-4 (accepted).** Seed `poolTemp` provenance differs (`TdewAtP` for a caller-snapshot pool vs
  `cold.Te` for a reconstructed one); both are Tdew at Pe, immaterial (suppressed in the UI, not
  byte-gated), and web/native are internally consistent.
