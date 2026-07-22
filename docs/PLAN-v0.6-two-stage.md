# Cryo Studio — v0.6: Two-stage solve-for (p = min(x, y)) + forward-path honesty

Status: ACTIVE — adopted 2026-07-21 on branch `v0.6/two-stage` (off `main` `b217574`). A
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

  Stage 2 — `y` = junction/burnout bound, anchored at `x` (designated-power space; `Q_total =
  Q_des + Σ others`, `xDes = x − Σ others`):
  - If `xDes ≤ 0` the background sources alone meet/exceed the loop capacity → allowable 0 W,
    binding `'loop'`, `SOLVEFOR_LIMIT_UNREACHABLE` + `SOLVEFOR_LOOP_LIMITED`.
  - Evaluate the plate at `pool(x)` (the existing per-candidate pipeline D-V5-3 unchanged: cycle
    solve at `Q_total` → floated flooded spec → 128-knot EOS SatTable → forward E4 solve). If
    `Tj(xDes) ≤ limit ∧ !burnout` → `p = xDes`, binding `'loop'`. DONE (the user's "breaking point
    holds temp" case).
  - Else bisect `y` downward: bracket up from `rect.power` capped at `xDes` (so the LOOP-bound case
    costs ~2 plate solves and the junction/CHF-bound case is a normal plate bisection), then bisect
    the bracket. `bindingConstraint` from the final infeasible upper bracket: `junction` vs `chf`
    (`'loop'` only when the plate is feasible at `xDes`). The cycle converges throughout by
    construction; `Tj` is monotone in load (more heat AND a warmer floated pool).
  - `lo2` (the stage-2 lower bound) = `max(0, tf − Σ others)` — the lowest cycle-convergent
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
    solve at `Q_total` (Σ input powers).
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
    notConverged-with-a-converged-forward-cycle collision (`inspect-forward-honesty` B6) becomes
    unrepresentable — the zero-anchor fallback path disappears.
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
