# Cryo Studio — v0.5: Coupled Solve-for-Power

Status: ACTIVE — adopted 2026-07-20 from the approved v0.5 design (Opus design agent,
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
  FIXED input.flooded + FIXED SatTable; feasibility `(Tj ≤ L) ∧ !burnout`; bindingConstraint ∈
  {junction,chf,filmBoiling} from the final infeasible upper bracket. Policy constants
  :1204-1208 / :903-907. Helpers `measureJunction`/`measureBurnout`/`poolBurnoutKind`/
  `withDesignatedPower` are file-local today.
- Cycle solver `solveSystem(spec, props)` (src/engine/cycle/index.ts:24). Load:
  `loops[0].evaporator = {mode:'imposedLoad', Q, flooded?:true}` (types.ts:133-146). Signals:
  `ok` = residual < OK_RESIDUAL 1e-3 (report.ts:322); CASCADE_DT_INVERTED when cascadeQ ≤ 0
  (cascade.ts:239-246); Pc bound = 0.95·Pcrit (loopModel.ts:474); NEAR_CRITICAL_COND soft
  precursor 0.9·Pcrit (warnings.ts:88-94).
- Coupling surface (src/store/plateInput.ts:266-304 `selectEffectiveFloodedSpec` fromCycle):
  loop.Pe→flooded.pressure, loop.refrigerant, chargeInverse from compressor refrigerantCharge +
  loop.charge/loop.massFlow. SatTable prep `prepareFloodedRun` = 128 knots over [0.4·Pe, 1.6·Pe],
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
  - Multi-source: only the designated source varies. Q_total(Q_des) = Q_des + Σ_{i≠des} power_i →
    evaporator {mode:'imposedLoad', Q:Q_total, flooded:true}.
  - Monotonicity: rising Q_total → Pc_L rises monotonically to the 0.95·Pcrit ceiling; once pinned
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

  1. Q_total = Q_des + Σ others.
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
  9. Tj = measureJunction; burnout = measureBurnout(pr, cand, 'chf'); feasible = Tj≤L ∧ !over.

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
    - Infeasible-at-zero: Σ others alone exceeds capacity → 0 W, 'loop', SOLVEFOR_LIMIT_UNREACHABLE.
    - Determinism double-solve byte-repeat.
    GUARDED_DIRS += 'coupled'. Native grep-guard: no chrono/rand in libs/coupled.
  - Goldens/parity (lane D): caseRunner.ts CaseKind 'coupled' (input = {plate, cycleSpec,
    commandedChargeKg?}); 3 cases (coupled-cascade-r404a-r1150-chf → 'loop', ≪620 W;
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
    (≪ 620; the cascade Pc pins to 0.95·Pcrit(R1150)=4.79 MPa at Q_total≈350 W), cycle converged,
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
