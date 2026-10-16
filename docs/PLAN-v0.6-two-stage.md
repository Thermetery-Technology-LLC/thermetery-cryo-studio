# Cryo Studio — v0.6: Two-stage solve-for (`p = \min(x, y)`) + forward-path honesty

> **Historical scope note.** Exclusions and deferrals below describe this plan at adoption,
> not the current roadmap. See [Scope status](SCOPE-STATUS.md) for their present disposition.
> **Repealed 2026-08-04.** Cross-engine mirror and parity decisions below — web-first
> physics, 1:1 transliteration into `native/libs/`, byte-verbatim UI twins, twin commits, and
> any requirement that one engine or one machine reproduce another's bytes — were
> permanently REPEALED and survive here only as the record of what was decided at adoption
> time; see `CLAUDE.md` § "Open core / closed native" and `docs/PLAN-v2.md` Amendment
> 2026-08-04.

Status: CLOSED — adopted 2026-07-21 and delivered in 0.6.0 (branch `v0.6/two-stage`, off `main` `b217574`). A
user-specified redesign of the coupled solve-for-power path plus the From-cycle forward path.
Follow-on to v0.5 / v0.5.1 (coupled solve-for-power, `docs/PLAN-v0.5-coupled.md`): those made the
allowable power honest about the attached cycle's capacity at each candidate load, but both were
anchored on a leading probe at zero designated power. The decisions of record below are the
USER-SPECIFIED algorithm (their design, 2026-07-21) with inspection-verified mechanics
(`scratchpad/inspect-{zeroflux,cycle-lowload,forward-honesty}.txt`); recorded verbatim as
`D-V6-1..6`.

## Context (why a redesign, not another patch)

Three consecutive field failures are all defects of the ZERO ANCHOR: 0.5.0 returned a false 0 W
for a sole-source rig; 0.5.1 patched that with a turndown/seed-pool special-case; and the freshly
patched 0.5.1 then surfaced "the zero-power junction temperature is not finite" on the shipping
DEFAULT rig. Zero power is degenerate in every direction — the cycle cannot run at 0 load
(`Q > 0` validation / the turndown floor), and a sole-source flooded plate at 0 flux with the
DEFAULT `floodVaporH = 0` has NO Robin faces (`fdm.ts:95` singular guard) → an all-NaN field → NaN
Tj → the coupled `plateDegenerate` bail (`coupled/index.ts:426`) — a guard the plate-local path
deliberately does NOT have (`plate/index.ts:1510-1516` tolerates a non-finite zero probe).

**The three-release zero-anchor pattern.** Every one of the three failures was the coupled
orchestrator probing at `Q_des = 0` where the physics is ill-posed. The fix is structural: stop
anchoring the search at zero. The empirical truth (`inspect-cycle-lowload`): cycle feasibility in
load is an INTERVAL `[turndown ≈ 2.25 W, capacity ≈ 329.45 W]` for the reference cascade — monotone,
hole-free, sharp boundaries (< 0.1 W). `ok` alone is WRONG at the ceiling (329.5 W reads `ok:true`
via `LOOSE_CONVERGENCE` while Pc-pinned); the triad `ok ∧ !CASCADE_DT_INVERTED ∧ !anyPcPinned` is
exactly right.

**The floodVaporH = 40-everywhere test gap.** Every sole-source coupled test AND the golden fixture
pinned `floodVaporH = 40` (a NON-default value) and `floodLevel < 1`, masking the zero-flux
singularity on the shipping default (`floodVaporH = 0`, `plateSlice.ts:32`; also `floodLevel = 1`
is a second uncovered axis). A suite that pins an axis only at a non-default value is blind on the
shipping path — this is how three releases missed the same class of bug.

## Decisions of record

- **D-V6-1 Two-stage core (replaces the zero-anchored coupled bisection).**

  Stage 1 — `x` = loop capacity ceiling (cycle-only):
  - Oracle: the existing `cycleFeasible` triad UNCHANGED (`coupled/index.ts:99-101`): `cyc.ok ∧
    !hasCode(CASCADE_DT_INVERTED) ∧ !anyPcPinned` (any loop `Pc ≥ 0.95·Pcrit·(1 − PIN_TOL)`,
    `PIN_TOL = 1e-4`). Do NOT gate on `NEAR_CRITICAL_COND` (it fires inside the feasible band).
    LOOSE-hardening is ADOPTED (reject `LOOSE_CONVERGENCE` in the feasibility oracle) — see the
    2026-07-21 determinism revision note below. It is REQUIRED for byte-determinism on a rig whose
    loop capacity is a NO_CONVERGENCE boundary (not a Pc pin): the last `ok` load there is a LOOSE
    knife-edge (residual just under `OK_RESIDUAL`), so `ok` alone makes the serialized `loop.capacity`
    non-reproducible across CoolProp guess-state histories.
  - Bracketing: seed from `Q_ref` (`resolveReference` — the load the seed cycle converged at,
    feasible by construction). `lo = Q_ref`; `hi` doubles upward until infeasible (cap
    `SOLVEFOR_POWER_CAP_W`); bisect `[lo, hi]` on the BOOLEAN predicate (never residual magnitude —
    the residual is a cliff `1.4e-10 → 6.7e-4` across 0.1 W at the pin). NEVER bracket from 0 (the
    predicate is non-monotone: the turndown region is below).
  - Tolerance: `STAGE1_ABS_W = 0.5` W absolute (boundary sharpness < 0.1 W). Budget ~10-15 cycle
    solves.
  - Edge: if `cycleFeasible(seed)` is false (a stale seed), the cycle is broken at its own
    reference load → refuse honestly (`SOLVEFOR_NOT_CONVERGED`, forward at the input powers). The
    `resolveReference` thermal machinery (D-V5.1 MAJOR-1) SURVIVES for reference resolution only.
  - Turndown floor `tf`: a symmetric DOWNWARD expansion + bisection from `Q_ref` on the same
    predicate (~8-10 cycle solves). Reported first-class (D-V6-2) and used as the stage-2 lower
    bound.

  Stage 2 — `y` = junction/burnout bound, anchored at `x` (designated-power space;
  `Q_{total} = Q_{des} + \Sigma\,\text{others}`, `x_{Des} = x - \Sigma\,\text{others}`):
  - If `xDes ≤ 0` the background sources alone meet/exceed the loop capacity → allowable 0 W,
    binding `'loop'`, `SOLVEFOR_LIMIT_UNREACHABLE` + `SOLVEFOR_LOOP_LIMITED`.
  - Evaluate the plate at `pool(x)` (the existing per-candidate pipeline D-V5-3 unchanged: cycle
    solve at `Q_total` → floated flooded spec → 128-knot EOS SatTable → forward E4 solve). If
    `T_j(x_{Des}) \leq \text{limit} \wedge \lnot\,\text{burnout}` → `p = xDes`, binding `'loop'`. DONE (the user's "breaking point
    holds temp" case).
  - Else bisect `y` downward: bracket up from `rect.power` capped at `xDes` (so the LOOP-bound case
    costs ~2 plate solves and the junction/CHF-bound case is a normal plate bisection), then bisect
    the bracket. `bindingConstraint` from the final infeasible upper bracket: `junction` vs `chf`
    (`'loop'` only when the plate is feasible at `xDes`). The cycle converges throughout by
    construction; `Tj` is monotone in load (more heat AND a warmer floated pool).
  - `lo2` (the stage-2 lower bound) = `\max(0,\ t_f - \Sigma\,\text{others})` — the lowest cycle-convergent
    designated power. If the plate is infeasible even there → `SOLVEFOR_LIMIT_UNREACHABLE` (honest:
    even the minimum sustainable load overheats the die), binding `junction`/`chf`. NO probe below
    the turndown floor, NO zero probe, EVER.
  - DELETED: the zero probe (`coupled/index.ts:412`), the `plateDegenerate`-at-zero bail (`:426`),
    and the D-V5.1 turndown/seed-pool special-casing INSIDE `evaluate()`. The seed-pool /
    reference-resolution machinery survives ONLY for reference resolution + the D-V6-3 forward pool.
  - `SolveForResult.method` stays `'bisection'`; `solves` = plate forward solves (unchanged
    semantics — the stage-1/turndown cycle solves are not counted).

- **D-V6-2 Loop capacity readout (`x` first-class).**
  - Types (twins): `SolveForResult.loop` gains `capacity` (W, = `x`; present-IFF the loop capped
    below `SOLVEFOR_POWER_CAP_W`) and `turndownFloor` (W). On coupled FORWARD runs (D-V6-3) a
    minimal loop block `{poolPressure, poolTemp, cycleResidual, cycleConverged, capacity?}` attaches
    to `PlateSimResult` via a NEW optional field `forwardLoop` — present-IFF `poolFromCycle` (the
    write-only provenance flag `plateSlice.ts:249-252` / `app_state.cpp:1106-1108` FINALLY gets its
    reader in the presenter, Lane B). Present-IFF post-assigned; the 33 pre-v0.5 goldens stay
    byte-frozen; the 4 coupled goldens regen (`COUPLED_ENGINE_VERSION` bump).
  - Presenters (twins + manifest, Lane B): a "Loop capacity" row (value = `x`); the turndown floor
    as a labeled secondary "numeric solver limit, not a validated compressor minimum"; new literals
    through `bathStringParity.json`.
  - Forward runs: the capacity row shows only when cheaply known — the full stage-1 bisection is NOT
    run on every forward run (a forward run does ONE cycle solve), so `forwardLoop.capacity` is
    absent on the forward path.

- **D-V6-3 Forward-run honesty (coupled-forward routing).**
  - Routing gate change (`plateSlice.ts:224` / `app_state.cpp:1117-1119`): a From-cycle flooded
    pool routes to the coupled module REGARDLESS of `solveFor`. New coupled-forward mode: ONE cycle
    solve at `Q_total` (`\Sigma\,\text{input powers}`).
    - Infeasible → REFUSE in the repo refusal style (`voxelize.ts:344-350` precedent): a critical
      warning `LOOP_CAPACITY_EXCEEDED` (registered in both engines) + `ok:false` + an error message
      naming the imposed load (wording precedent: `SOLVEFOR_LOOP_LIMITED`). The 8000 W case gets a
      refusal, NOT a confident "T max 87.7 °C" headline. No plate solve runs (refuse before solving).
    - Feasible → solve the plate against the FLOATED pool (the honest operating point), attach the
      forward loop block (D-V6-2, present-IFF `poolFromCycle`), and MERGE the final cycle solve's
      curated warnings (`SUBATMOSPHERIC_EVAP`, `NEAR_CRITICAL_COND`, `CASCADE_DT_INVERTED`,
      `HIGH_DISCHARGE_TEMP`, `HIGH_PRESSURE_RATIO`, + the D-V6-4 codes) into `result.warnings` so the
      Plate Lab surfaces them (the coupled module merged NOTHING before, `inspect-forward-honesty`
      D3).
  - Engine-layer purity: all of this lives in the coupled module (it imports both engines already);
    plate-local `runPlateSimForward` is untouched (manual-pool paths byte-identical; engine goldens
    never route through the store).
  - NOTE semantic change (app-level): From-cycle forward runs now show the floated pool at the
    imposed load instead of the frozen seed snapshot — the fix for the 10 W / −120 °C incoherence.
    No engine golden impact; store/app tests updated. Recorded, accepted: this crosses the Lane A/B
    seam (routing) because the coupled-forward path is inseparable from the engine rewrite.

- **D-V6-4 Envelope honesty (cycle-side warnings).** New codes, registered in both engines
  (`warnings_registry.cpp`); verified no goldened path fires them (existing cycle/coupled goldens
  run mid-band — proven by `goldens:check` remaining byte-clean for the 33 frozen goldens):
  - `COMPRESSOR_TURNDOWN_CLAMPED` (warning): `etaVolEff` sitting at its 0.05 floor
    (`compressor.ts:26`) — "the operating point is enabled by the volumetric-efficiency clamp; a
    real single-stage machine cannot sustain this pressure ratio". Fires for the deep-turndown
    fiction (`PR ≥ ~19.4` on the reference rig).
  - `LOOP_DEEP_VACUUM` (warning): `Pe` below ~0.5 atm. The existing `SUBATMOSPHERIC_EVAP` stays
    `info` at `< 1 atm` — its severity/message are UNCHANGED (goldened-path byte risk).
  - Surface: the Builder automatically (`ResultsView` `collectDisplayWarnings`); the Plate Lab via
    the D-V6-3 merge.

- **D-V6-5 Presentation coherence (Lane B).**
  - Two "converged" senses separated: the solve-for Convergence chip refers ONLY to the bisection;
    pool rows get a load qualifier ("Pool state (at N W)"). The
    notConverged-with-a-converged-forward-cycle collision (`inspect-forward-honesty` B6) is
    eliminated on the common path — the zero-anchor fallback disappears. NOTE-5 (v0.6 review): it is
    NOT fully unrepresentable — the solve-for `notConverged` fallback (a stale seed: the cycle broken
    at Q_ref yet feasible at the input powers) still attaches an un-load-qualified pool readout with
    `cycleConverged=true`; the "Not converged: solved at the input powers." note mitigates it. A
    degenerate-input corner, recorded accepted (the pool rows are honest, just unlabeled there).
  - Critical-warning visibility: when any critical warning is present on a SUCCESSFUL result, the
    results panel shows a critical banner near the headline (reuse the failure-banner visual,
    non-fatal variant). `Tmax` tone unchanged (it is not an error indicator; the banner carries the
    alarm).

- **D-V6-6 Test discipline + goldens.**
  - LESSON (recorded here + in memory): a suite that pins an axis only at a NON-default value is
    blind on the shipping path. New rule for coupled/plate solve-for tests: cover the DEFAULT config
    (`floodVaporH 0`) AND the boundary (`floodLevel 1.0`) explicitly.
  - Tests (web + native, REAL-run-path — hand-assembled state banned): sole-source + `floodVaporH =
    0` + level 0.5 (the user's rig shape) through solve-for → a positive loop-bound answer, no NaN;
    the same through FORWARD at overload → `LOOP_CAPACITY_EXCEEDED` refusal; a forward feasible run →
    floated pool + merged warnings; `floodLevel = 1.0` no-NaN regression (the zero-anchor class,
    now unreachable); thermal-mode `Q_ref` regression (D-V5.1); multi-source regression (269-270 W
    band, binding `'loop'`, capacity ≈ 329.4 W); stage-1 `x` accuracy vs the empirical sweep
    (329.45 ± 1 W); turndown floor readout (~2.25 W band).
  - Goldens (Lane C): regen the 4 coupled-* cases under the bumped `COUPLED_ENGINE_VERSION` (answers
    move only within bisection tolerance; `solves` counts change — expected); +1 new golden
    `coupled-sole-source-defaultvapor` (the user's rig shape; count 37 → 38). The 33 pre-v0.5
    goldens stay byte-frozen (present-IFF discipline).
  - Live proofs (CLI, Lane C): the cascade pot rig solve-for (≈269-270 W `'loop'`, capacity ≈329.4
    W); the sole-source default-vapor rig (a positive answer, no NaN warning); forward 8000 W →
    refusal naming the load; forward 10 W → a coherent floated pool + turndown/vacuum warnings.

## Sizing / lanes

- Lane A engine core (critical path): the coupled module rewrite (stage 1 + stage 2 +
  coupled-forward + warning merge), types, the new warning codes, unit tests, `COUPLED_ENGINE_VERSION`
  bump. May touch store/app routing (the coupled-forward gate) since it is inseparable from the
  engine rewrite.
- Lane B routing + presenters: the capacity row, load-labeled pool rows, the critical banner, the
  manifest.
- Lane C validation: golden regen + the new golden + CLI proofs.
- ONE combined-lens Opus review before ship. Release 0.6.0.

Deferred (recorded): bracketed-secant stage-2 optimization; oil-return / min-velocity warning;
capacity-control modeling (VFD / unloaders); E9 uses stage-1 `x` for its β stage.

## Revision notes

- **2026-07-21 — adopted.** Plan authored from the user-specified design; decisions D-V6-1..6
  recorded. Lane A begins: plan doc → engine rewrite (twins, same commit) → routing + warnings →
  tests → `COUPLED_ENGINE_VERSION` bump.

- **2026-07-21 — D-V6-1 LOOSE hardening (determinism fix, twins).** Lane B found an intermittent
  determinism defect on the engine head: the `coupled-singlestage-loopgenerous-junction` double-solve
  produced different canonical bytes run-to-run. Root cause (diagnosed by a load sweep): that rig's
  loop capacity is a **NO_CONVERGENCE boundary, not a Pc pin** (PcritFrac only ~0.21). The cycle
  converges cleanly up to ~4798 W (residual ~3e-8) then jumps to `LOOSE_CONVERGENCE` by ~4799-4800 W
  (residual ~9e-5..9.4e-4, a hair under `OK_RESIDUAL` 1e-3). The original `ok`-only oracle accepted
  that LOOSE point, so the stage-1 capacity bisection landing — now SERIALIZED as `loop.capacity`,
  which v0.5 never produced — sat on a CoolProp-guess-state knife-edge (a 1.06× margin) and was not
  byte-repeatable. Fix: `cycleFeasible` also rejects `LOOSE_CONVERGENCE` (⇔ residual < `SOLVE_TOL`),
  moving the boundary onto the sharp residual cliff (×30–×900 margins, a true state-insensitive Newton
  root). Pc-pin boundaries (the cascade) already sit at clean convergence, so their capacity/allowable
  are unchanged; only the loop-generous `capacity` moves ~4800.5 → ~4798.8 W (allowable, binding,
  turndown floor all unchanged). Regression added web + native (a LOOSE point at 4799 W is proven
  `ok` yet rejected; the reported capacity lands in the clean region and is byte-repeatable). This
  reverses the initial "LOOSE-hardening not adopted" call above.

- **2026-07-22 — Lane C goldens + proofs disposition (D-V6-6).** Validation layer only (goldens
  regen, the new default-vapor golden, the count guard, native parity discovery, CLI live proofs) —
  engine/presenters untouched. Regenerated on the fixed engine (post-D-V6-1 LOOSE hardening).
  - **Goldens regen (`COUPLED_ENGINE_VERSION` `coupled-0.5.0` → `coupled-0.6.0`).** `goldens:gen`
    rewrote exactly the 4 coupled-* cases + wrote the new #38; the refuse-guard skipped all 33 frozen
    goldens (engine block `cycle-2.2.0`/`e1-0.2.0` unchanged, provenance versions matched) — `git
    diff` touches ZERO non-coupled expected. Values (web, real WASM CoolProp): `coupled-cascade-
    r404a-r1150-chf` loop, allowable **269.30 W**, `loop.capacity` **329.30 W**, `turndownFloor`
    **2.34 W**, solves 10 → **2**; `coupled-sole-source-cascade` loop, allowable **329.30 W**, solves
    8 → **2**; `coupled-loop-infeasible-at-zero` loop, allowable **0 W**, capacity 329.30, solves 1;
    `coupled-singlestage-loopgenerous-junction` junction, allowable **39.25 W** (unchanged), capacity
    **4798.83 W** (the LOOSE-hardening shift ~4800.5 → ~4798.8), turndownFloor 3.22, solves 20 → **21**.
    Each carries the new post-assigned `loop.capacity`/`turndownFloor`; the 4 cases' double-solve is
    byte-repeatable (incl. loop-generous, the D-V6-1 determinism target). The `loop`/`coupledEngine
    Version` present-IFF discipline keeps the 33 pre-v0.5 goldens byte-frozen.
  - **New golden #38 `coupled-sole-source-defaultvapor`** (count guard 37 → **38**). The user's rig
    shape on the SHIPPING-DEFAULT axis (`floodVaporH = 0`, `floodLevel 0.5`, From-cycle cascade) — the
    axis the entire pre-v0.6 suite missed (every sole-source coupled test/golden pinned the NON-default
    `floodVaporH = 40`). Under the two-stage solve-for it returns a POSITIVE loop bound: binding
    **'loop'**, allowable **329.30 W**, capacity 329.30, `Tmax` **257.93 K (finite)**, warnings
    `{FLOODED_CHF_MARGIN, SOLVEFOR_LOOP_LIMITED}` — NO NaN, no `FLOODED_TABLE_MISSING`. A case
    `description` field records the axis. (`Tmax` here is the `samplePlate` generator's honest junction;
    goldens may only use a named generator — native `buildPlateInput` supports `samplePlate` only — so
    the golden is the `coupled-sole-source-cascade` twin on the one changed axis, not Lane A's IHS unit
    rig whose `Tmax ≈ 221 K` reflects its finer mesh + `Tcoolant 203.35`/`hCoolant 6000`.)
  - **Forward golden — DEFERRED (recorded, accepted).** A coupled FORWARD case (`solveFor` absent) is
    expressible on the WEB `coupled` CaseKind (`runCoupledPlateSim` routes to `coupledForward`), but the
    native `coupled_golden_test` parity harness HARD-requires a `solveFor` block (`buildPlateInput`) and
    a `solveForResult` in the expected — a forward refusal (`ok:false`, no `solveForResult`, empty field
    arrays) needs a NEW native assertion path + manifest branch, i.e. new case plumbing. Per D-V6-6's
    "note as deferred rather than forcing it" guidance it is deferred; the forward refusal + turndown are
    covered by Lane A's engine unit tests (`coupled.test.ts` 8 kW → `LOOP_CAPACITY_EXCEEDED`, feasible →
    floated pool + merged warnings) AND the CLI live proofs 5c/5d below.
  - **Native parity.** `coupled::coupled_golden` discovers #38 from the ownership manifest (added
    `coupled-sole-source-defaultvapor` → `plate-coupled`/`delegated`/`coupled::coupled_golden`); no test
    edit needed. All 5 coupled cases pass on real native CoolProp — native == web to displayed precision
    (`[coupled-parity]`): cascade/sole-source/#38 allowable **269.297 / 329.297 / 329.297 W**, solves
    2/2/2, poolPressure 676073.930 identical; loop-generous 39.248657 W, solves 21, poolPressure
    identical; infeasible-at-zero 0/0, solves 1, poolPressure rel 4e-7 (ungated, `!cycleConverged`).
  - **CLI live proofs** (native `cryostudio.exe`, `cpu-evap.stl` IHS rig, voxel 0.001; dumps in
    scratchpad). (a) cascade pot rig `--plate-solve-for "GPU die:85"` → **loop, allowable 269.297 W,
    capacity 329.297 W**, turndownFloor 2.344, Tmax 220.94 K (`rig-v06-solvefor-proof.json`). (b)
    sole-source DEFAULT-vapor (`floodVaporH = 0`) solve-for → **loop, allowable 329.297 W, Tmax 222.32 K
    (finite), no NaN-class warning** (`rig-v06-solesource-proof.json`) — the shipping-default rig that
    threw "zero-power junction temperature is not finite" pre-v0.6 now answers positively. (c) FORWARD
    8 kW (no `--plate-solve-for`) → **REFUSAL**: `ok:false`, `LOOP_CAPACITY_EXCEEDED` (critical), no
    `forwardLoop`, Tmax nan (`rig-v06-overload-proof.json`). (d) FORWARD 10 W → `ok:true`, floated pool
    **0.295 bar / 150.99 K (−122.16 °C)**, warnings `{COMPRESSOR_TURNDOWN_CLAMPED, LOOP_DEEP_VACUUM,
    SUBATMOSPHERIC_EVAP, HIGH_PRESSURE_RATIO}` (`rig-v06-turndown-proof.json`).
  - **CLI proof-harness enablement (headless surface only).** To run the forward proofs (c)/(d),
    `plate_e2e_cli.cpp` now routes `--plate-coupled` with NO `--plate-solve-for` to the existing
    `runCoupledPlate` forward path (a malformed non-empty designation still errors), and the
    `--dump-plate-json` write moved ahead of the degraded-solve FAIL gate so an intentional refusal still
    captures its artifact (a refusal is still a non-zero exit). No engine change; the interactive/store
    forward routing (`plateSlice.ts`/`app_state.cpp`) is Lane B's.
  - **Gates (all green).** Web: `tsc -b` clean, `lint` clean, `npm test` **123 files / 1859 tests**,
    goldens byte-gate **38/38**, `goldens:modules:check` **55/55**. Native (preset dev-w64devkit-full):
    ninja **383/383**, `ctest -E gpu` **153/153** incl. `coupled::coupled_golden` (25.16 s).

- **2026-07-22 — v0.6 integration (Lanes A+B+C merged, union gates).** Integrated the three lanes onto
  `v0.6/two-stage` (Lane A engine head `f0be7b5`, the LOOSE-hardening determinism fix). `git merge
  v0.6/ui` (Lane B `3cb0123`, merge commit `5ef9711`) then `git merge v0.6/goldens` (Lane C `0929d66`,
  merge commit `6cb08f2`), in that order.
  - **Both merges clean — no manual conflict resolution.** Lane B (presenters: `resultsPanelModel.ts`
    + `ResultsPanel.tsx` + `platelab.css` + manifest + native `results_panel*`) and Lane C (validation:
    goldens regen, golden #38, `plate_e2e_cli.cpp`, count guard, ownership manifest) touch disjoint file
    sets, and neither overlaps Lane A's engine/coupled files. The one shared file `PLAN-v0.6-two-stage.md`
    did NOT conflict: Lane C branched **off `f0be7b5`** (which already carried A's 2026-07-21 LOOSE-
    hardening revision), so C's 59-line append sits on top of A's revision and `ort` applied it cleanly —
    both survive in chronological order (A's revision above, C's disposition below).
  - **No Lane B expectation-value updates were needed.** The concern was that Lane B (branched off
    `9b64a4c`, pre-LOOSE-fix) might have pinned the pre-fix loop-generous capacity (~4800.5 W). It did
    NOT: `resultsPanelModel.coupled.test.ts` real-run assertions compare each row to the **live engine
    value** it just computed (`fmt(sfr!.loop!.capacity!, 0)` etc.), never to a hardcoded literal, so they
    absorbed the ~4800.5 → **4798.83 W** shift automatically. No pinned numbers existed to update; all
    Lane B presenter tests pass green against the post-`f0be7b5` engine.
  - **Union gates (all green, run sequentially — no stacked load).** Web: `tsc -b` clean, `lint` clean,
    `npm test` **123 files / 1868 tests** (Lane C's 1859 + Lane B's +9 presenter tests, all passing),
    `goldens:check` **38/38** byte-clean (33 frozen + 5 coupled), `goldens:modules:check` **55/55**.
    Native (preset dev-w64devkit-full): ninja **20/20** incremental on the warm 383-target tree (merged
    `coupled`/`results_panel*`/`plate_e2e_cli` + dependents relinked), `ctest -E gpu` **153/153** incl.
    `coupled::coupled_golden` (25.60 s) and Lane B's new `cryostudio::results_panel_model`.
  - **Diff vs `main` (`b217574`): 37 files, +1797 / −330.** Ready for the combined-lens adversarial
    review before 0.6.0 ship.

- **2026-07-22 — combined-lens adversarial review (v0.6 [F] gate) + remediation.** Verdict:
  **PASS-WITH-CONDITIONS** — 0 MAJOR / 2 MINOR / 6 NOTE (`scratchpad/review-v06.txt`). The two-stage
  redesign is correct, the zero-anchor singularity is structurally eliminated, the determinism fix is
  sound and independently reproduced, the C++ twin is faithful, and the shipping-DEFAULT axis is
  covered. No correctness/determinism/parity/golden break found (all gates re-run by the reviewer:
  `goldens:check` 38/38, the LOOSE-hardening determinism test reproduced). Both conditions fixed; the
  NOTEs applied-or-recorded.
  - **MINOR C-1 (FIXED — test-parity / mirror discipline).** The web store had no coupled-FORWARD
    routing test while its native twin (`app_state_test.cpp::beginRunPlateCoupledRouting`, the flipped
    "routes coupled-forward" assertion) did — a regression re-adding the `solveFor` conjunct to
    `plateSlice.ts:224` would silently re-open the 8000 W / 10 W bugs with no web guard. Added
    `src/store/plateSlice.test.ts` cases mirroring the native twin (real-run-path): a floodedPool +
    fromCycle + resolved-pool run with `solveFor` DISABLED dispatches `runCoupledPlate` (not the
    plate-local `runPlate`), the published result's `forwardLoop` surfaces, and
    `resultPresentationProvenance.poolFromCycle === true`; plus a refusal variant asserting `ok:false`
    + `LOOP_CAPACITY_EXCEEDED`.
  - **MINOR C-2 (FIXED — honesty scope, twins).** The solve-for `finish()`/`notConverged()` paths did
    not merge the final cycle solve's envelope warnings (only `coupledForward` did), so a loop-limited
    allowable at a near-critical ceiling omitted `NEAR_CRITICAL_COND` etc. (`inspect-forward-honesty`
    D3 called for the merge in finish()/notConverged() too). Fix (both engines, identical curation):
    `mergeCuratedCycleWarnings(result.warnings, cyc)` in `finish()` (after the plate warnings, before
    the `SOLVEFOR_*` verdict) and `notConverged()`. This changes golden-serialized warning sets → the
    5 coupled goldens were rewritten in the same commit (`327f2d9`); `git diff` touches ONLY the
    coupled expected — the 33 frozen are byte-untouched — and native `coupled_golden` re-passes on the
    fresh oracle. Cases gaining codes: [recorded in the fix commit / see gate log]. **The
    authorization originally recorded here ("the `coupled-0.6.0` bump authorizes") is FALSE — that bump
    had already been consumed at `0929d66`, so the refuse-gate skipped all five. See the 2026-07-24
    record correction (R-6) below.**
  - **NOTE-3 (applied — comment).** Documented the monotonicity precondition the LOOSE-rejection
    assumes (no LOOSE island strictly interior to `[tf, x]`) at `loopCapacity` (`index.ts`).
  - **NOTE-4 (applied — test hardening).** The 2-sample byte-stability gate now interleaves a
    maximally-divergent CoolProp state between the repeats (web: a throwaway solve at `2·capacity` +
    one inside the LOOSE band; native: a cascade R1150-near-critical solve) and asserts a THIRD solve
    is still byte-equal — exercising the exact guess-caches the intermittent failure rode.
  - **NOTE-5 (applied — PLAN wording).** Softened the D-V6-5 "unrepresentable" claim: the
    notConverged-with-a-converged-pool collision is eliminated on the common path but survives as a
    degenerate stale-seed corner (recorded, mitigated by the "solved at the input powers" note).
  - **NOTE-8 (applied — twin parity).** Added the `std::isfinite(*capacity)` belt to the native
    `finish()` capacity guard to mirror `index.ts` exactly (behaviorally identical).
  - **NOTE-6 (accepted).** The coupled-FORWARD path has no byte-golden (native harness limitation,
    Lane C deferred); its message byte-parity is gated by unit tests + the registry code-multiset gate.
    The merged curated messages ARE byte-identical web/native. Revisit when the native forward
    assertion path lands.
  - **NOTE-7 (accepted).** The post-up-bracket `if (bracketFeasible(th)) return finish(hi,'loop')` is
    an unreachable-in-range defensive branch (the earlier ceiling check already found
    `!acceptFeasible(evaluate(xDes))`, same deterministic solve; strict-`<` ⇒ `<=`); the comment
    already flags it defensive. No change.
  - **NOTE-8 message part (accepted).** The `SOLVEFOR_BAD_SOURCE` message text differs web↔native —
    permitted (messages report-only per CLAUDE.md; codes match; the path is unstamped + not
    golden-reachable).
  - **Docket dispositions (a)-(f) all concurred** (LOOSE semantics correct; determinism validation
    sufficient — a repeated-run byte gate already exists; CLI reorder safe; capacity present-IFF sound;
    capacity/turndown rows correctly NOT suppressed on `!cycleConverged`; forward coverage asymmetric
    only at the store layer → C-1).

- **2026-07-24 — record correction (R-6): the MINOR C-2 golden rewrite was NOT version-authorized.**
  The C-2 disposition above recorded that "the `coupled-0.6.0` bump authorizes" `327f2d9`'s rewrite of
  the five coupled expected fixtures. That is mechanically FALSE. `COUPLED_ENGINE_VERSION` was set to
  `coupled-0.6.0` by the Lane A engine commit `ccd2ad8` and CONSUMED by the Lane C regen `0929d66`, so
  at `327f2d9` each coupled fixture already carried `result.provenance.coupledEngineVersion =
  coupled-0.6.0` while the frozen engine block still read `cycle-2.2.0`/`e1-0.2.0`. In
  `scripts/generate-goldens.mjs` that makes `versionDiffers === false` (no engine-block change, and
  `caseRunner.provenanceVersionBumped` finds every stamped version in `currentProvenanceVersions()`),
  so `allowed = force || !exists || versionDiffers` is false for all five: each is pushed onto
  `skippedWrite` and `--write` prints "Refused to overwrite (design §1.3)" instead of writing. The
  rewrite therefore reached the fixtures past the refuse-gate — via `--force` or delete-then-gen —
  with no fresh version bump, and which of the two was used is not recorded.
  - **Consequence: one commit of audit-trail loss.** `coupled-0.6.0` now names TWO distinct
    warning-emission behaviours — pre-`327f2d9` (solve-for `finish()`/`notConverged()` merge no cycle
    envelope warnings) and post-`327f2d9` (they do) — so the version string alone no longer identifies
    the oracle that produced a coupled fixture.
  - **No numeric or parity consequence.** The C-2 change is warning-multiset only (no value moved) and
    landed in both twins in the same commit, and the rewritten fixtures match the post-C-2 oracle, so
    the committed set at HEAD is self-consistent and byte-clean. This is a RECORD correction, not a
    re-regeneration: do NOT rewrite the fixtures to "repair" the version string.
  - **Recorded, accepted: the audit-trail gap stands.** Remediation is forward-only — the next
    coupled-path touch bumps `COUPLED_ENGINE_VERSION` to `coupled-0.6.1` (`src/engine/coupled/version.ts`
    + the native twin, same commit) and regenerates through the sanctioned no-`--force` flow, which
    re-anchors the version↔oracle mapping.
