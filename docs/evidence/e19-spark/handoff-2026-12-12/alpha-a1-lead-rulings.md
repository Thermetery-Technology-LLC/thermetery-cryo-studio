# E19 α: the lead's rulings on the open choices (2026-12-11)

These rulings are [F]'s, the lead of this session. They answer
`/home/jiachengliu/e19-scratch/alpha/a1-open-choices.md` (revision 2), item by item, and they bind
the builders of `/home/jiachengliu/e19-scratch/alpha/a1-plan.md`. Where a ruling departs from the
plan's text, the ruling wins. Where a ruling is marked "owner", the owner decides at gate α and the
builder only records the evidence.

## Where the work happens (replaces the plan's "worktree" in B0 and 1.1)

- The spike is built in the E19 folder, `/home/jiachengliu/cryo-wt/e19`, the only folder the E19
  worker uses (runbook section 4). The lead creates the branch `agent/e19/e19.a1-prototype` there
  from the cap tip `0824370e682e3b52a1d90b979a89302b69cd7948` before the first builder starts. No
  second worktree.
- Build folders: `native/build/e19-alpha` and `native/build/e19-alpha-mingw`, as the plan says. Do
  not build in, clean or reconfigure `native/build/dev-linux-gcc` or `native/build/check-mingw-cross`
  for the spike: they hold the cap branch's binaries, which other steps still use. The one exception
  is the battery in the last build step, see below.
- One E19 job at a time: no two builds or timed runs at once in this folder.
- Builders commit and never push. The lead pushes after the review.
- Every commit message ends with the line
  `Claude-Session: https://claude.ai/code/session_018moSiNogCnuGGqZd1kzH7K`.

## The items

1. Where the spike lives: as recommended. `native/spikes/e19_alpha/`, branch
   `agent/e19/e19.a1-prototype`, option `CRYO_BUILD_E19_SPIKE` (OFF by default), never merged, no
   pull request. The lead pushes the branch after the review, so that the Windows machine can build it.
2. "Above 600,000 cells" counts total grid cells, with no exemption. The checks and the calibration
   runs above that size are in the repeat set. Their repeats may run after the measurement
   campaigns; they do not hold up the calibration decision.
3. Repeat coverage: the kickoff's literal protocol (R1) is the rule, because a narrower one is a
   deviation from the kickoff that only the owner can accept. The order of the repeat queue is:
   first S1, S3 and F3 (10 + 10 full), then the 1/3 mm runs, then the `bore cpm 4` runs and C17,
   C18, then the 1/4 mm serpentine flows. Before the full 10 + 10 of the 1/4 mm serpentine flows
   starts, the builder reports the measured wall times of the first passes to the lead, who puts R1
   against R2 to the owner with measured numbers. Until the owner answers, the queue goes on in
   order under R1. A byte difference anywhere stops α: keep every output, report, no tolerance, no
   re-run to make it pass.
4. Packed byte-check repeats: yes, as recommended. The first one-thread run and the first
   default-width run of every label run alone and are the timing evidence. The remaining one-thread
   repeats share one queue eight wide, each with `CRYO_HOST_THREADS=1`. Default-width repeats run
   one at a time. Packed runs are byte evidence only and are never quoted as times.
5. Pseudo-time step rule: calibrate both rules in B12, as recommended. The builder reports the
   weighted-work table; the lead confirms the frozen rule before the a2 campaign starts.
6. Energy deferred correction: converged inside every evaluation, plus the one lagged information
   run S5L at 1/2 mm, as recommended.
7. Extra seam runs S5 to S10: yes.
8. a4 grid coverage: all four flow steps at all three grids. Order: all of 1/2 mm, then all of
   1/3 mm, then 1/4 mm from the highest step that converged at 1/3 mm downwards, then the rest.
9. A third re-run at `\Delta\tau/4` for a step whose upwind re-run also does not end steady: yes.
10. Constant `k_f` and `c_p` at `T_{in}` in the energy prototype: yes. It is a named deviation from
    the kickoff (plan section 9, item 7) and goes to gate α as such.
11. Parallel plate: equal split per bore: yes.
12. Pressure reference: shift at output so the extrapolated outflow-face mean is zero: yes. That δ
    must fix the reference in the solver goes to gate α.
13. Per-phase timing: no clock in the program: yes, as recommended.
14. Windows subset: as recommended (F1, F3, F4, F6, the envelope run of the published step, S5,
    BP1 to BP3, P2; once at one thread, once at the default width; reported, not gated). The lead
    sends the task to the Windows session after the branch is pushed. The runbook says "same cases";
    the subset is the lead's reading of "where available" and is told to the owner.
15. Decision rules for the gate: owner. The builder records the evidence each rule needs (the
    `coupled` run's wall time and peak RSS, the phase shares, the cold and warm Poisson counts,
    `evalsProduction` per a3 run, the P1 to P3 numbers, seconds per fluid cell). No rule is applied
    by a builder.
16. Pseudo-time convergence is not steadiness: option (b), the two time-accurate probes TA1 and TA2
    at 1/2 mm. The a4 map is labelled "pseudo-time convergent" wherever it is written.
17. Stall detector: option (b). Record `firstStallStep`, go on until the plateau rule or the cap,
    classify after the run, report both labels.
18. Envelope run: one `coupled` process per flow step (E2, E3, E4 at 1/2 mm): yes.
19. Energy tolerance `10^{-12}` in S1 to S10, `10^{-10}` in the envelope runs: yes, a named deviation.

## Rules that come from the runbook and the session, for every builder

- Nothing under `native/libs`, `native/apps`, `native/tests`, `validation/`, `src/` or `docs/`
  changes. The only edit outside `native/spikes/e19_alpha/` is the option block in
  `native/CMakeLists.txt`.
- No golden, fixture, `.sha256` file, pin or engine version changes. No tolerance is added anywhere.
- Kickoff and code disagree, or a check of the plan cannot pass as written: stop that step, report
  both sides, do not work around it. A step that fails twice is a stop with both attempts reported.
- Never stop a process by a name pattern (no `pkill -f`, no `killall`). Stop only your own process,
  by its process id.
- Never `git stash`, never amend or rebase, never push, never touch another branch.
- Before every timed run: the load average and the process list
  (`ps -eo pid,etimes,pcpu,args --sort=-pcpu | grep -E 'cryostudio|e19_alpha|ctest|ninja|cmake|cc1plus|mingw|collect2' | grep -v grep`)
  go into the run's `load.txt`. A time taken with another heavy process running is marked "loaded".
- The Windows machine has 32 GiB of memory and builds with GCC 16.1 and `-Werror`.
- The last build step (B17) also shows that the default build is unchanged: in
  `native/build/dev-linux-gcc`, `ninja -C build/dev-linux-gcc -j 8` and the whole battery
  (`ctest --test-dir build/dev-linux-gcc --output-on-failure`) on the spike branch's tip with the
  option OFF. Expected: 313 registered, 0 failed, 29 not run (`spirv_current::*`).
- Report only what a command printed. An estimate is called an estimate.

## Rulings after part 1 (build steps B0 to B10 and their review), 2026-12-11

These are [F]'s. They answer the stop of B7, the builders' named deviations and the two findings of
the numerics review that the review left to the lead. They bind the builders of B11 to B17.

20. **V12 (the stop of B7).** The stop was right. The three failing van Leer conditions come from the
    fields, not from the operator: the cos fields have curvature at the inflow and outflow planes,
    where plan 2.5 states a first-order treatment (the half-cell ghost and the fold). The builder's
    truncation table and the reviewer's independent run agree. Ruling:
    - The gated fields of V12 become the reviewer's profile
      `F(s) = 1 - \frac{1}{2}(6s^5 - 15s^4 + 10s^3)` in place of `\cos(\pi s)` in `x` and `y`
      (`F' = F'' = 0` at both planes, `F(1) = \frac{1}{2}`, so the outflow fold still carries a
      non-zero value). The bands do not change (upwind 0.8 to 1.2, van Leer 1.8 to 2.2, L1 and L2,
      both components). The reviewer's code is in
      `/home/jiachengliu/e19-scratch/alpha/review1/numerics/rv/review_extra.inc` (`rv-v12s`).
    - The cos fields stay in the check as INFO lines, with their orders printed and not gated,
      under the heading "boundary-limited order of plan 2.5".
    - The check must still fail on the reviewer's four mutants (lateral sign, wall factor, half the
      correction, Dirichlet-0 fold); the builder shows this once in a scratch copy and records it.
    - This is a change of a check after it failed. It is recorded as such and goes to gate α as a
      named item: with fields that curve at the inflow and outflow planes the momentum operator of
      plan 2.5 shows orders 1.64 to 2.28, so G8's band for E19.g2 needs second-order boundary
      closures or a restriction of its fields. The owner decides there. No tolerance is added.
21. **Status `oscillating` against `cap` (review finding 6).** The status rule of plan 2.10 and
    ruling 17 stays as written, because it is the prototype of a production warning and a change of
    it is a gate-α matter. Added to `result.json` of every flow run: for each probe the swing
    (maximum minus minimum) over each of the last two windows, and one boolean, true when every
    probe's swing in the last window is smaller than in the window before. The a4 map prints the
    status and this boolean side by side.
22. **V6.** Case (b) with a cap of 4,000 steps: accepted (`0.995^n` reaches `10^{-8}` at step 3,675;
    the plan's cap was an arithmetic slip). Cases (c) and (d) assert the stop step that the plateau
    rule itself gives, computed independently, and print the offset from the plateau's start as
    INFO: accepted (the plan's sentence "two windows after the plateau starts" misdescribed its own
    rule). No tolerance was added.
23. **`--save-field`** is a flag without a value that writes `DIR/field.bin`: accepted.
24. **Pseudo-time step of V7** (`visc`, `c = 0.03`): accepted for V7 and for the checks of later
    build steps. It is not the frozen rule; ruling 5 stands.
25. **Calibration (B12), changed because part 1 measured far more pseudo-steps than plan 2.10
    assumed** (bore 366 / 721 / 1,207 at 1/2, 1/3, 1/4 mm; `par cpm 2` at TW-R02 reached the cap of
    3,000; `serp cpm 2` at SP3 stopped as oscillating at 1,400):
    - C1 to C16 run packed, eight at a time, each at `--threads 1` with `CRYO_HOST_THREADS=1`. The
      selection uses iteration counts weighted by B11's rates, not wall times, and the outputs are
      byte-identical at every width, so a packed run loses nothing. Packed runs are never quoted as
      times.
    - Added: C19 to C26, `serp cpm 2` at SP2 (2 g/s), the same eight variants, packed the same way.
      Reason: SP3 may not converge under van Leer at any step size, and a selection needs a
      serpentine case that does.
    - The selection rule of plan 6.5 is applied over the calibration cases on which at least one
      variant converges. A case on which no variant converges is reported with its table and is
      not used for the selection. If no variant converges on `par cpm 2` or on both serpentine
      cases, the builder does not select: it reports the tables and goes on to B13 with ruling 24's
      step for the checks.
    - C17 and C18 (`serp cpm 3`) do not run in B12. They run after B17, as the first step of the
      campaigns, through the B16 scripts, one at a time at the default width, each with a limit of
      6 hours (stopped by its own process id, reported as stopped). B12 therefore records a
      preliminary selection from the 1/2 mm cases; the lead confirms the frozen rule after C17 and
      C18 (ruling 5). They are above 600,000 total cells; their repeats come later (ruling 2).
26. **The review's blocking findings 1 to 3 and finding 4** (the one-step projection identity, the
    per-step mass gate in V8, the rotated and reversed frames of V5, the section-mean mode in V4)
    were applied by the fix agent in commit `a4d21835`. The lead checks its report before B11
    starts.
27. **The fix commit `a4d21835`, checked by the lead from its report.** Accepted as built:
    the new check `proj` (one-step projection identity, conditions (a) to (f)); V8's mass bound
    gated at every step `n \geq 1` (stronger than the plan's "at convergence"); the rotated and
    reversed frames added to V5 with their tighter solve controls; the section-mean field added to
    V4 and `v4-lite` as a second gated condition beside the plan's field, which stays. `proj` joins
    the smoke list of B17 (plan: v1, v2, v3, v4-lite, v6, v9).
28. **Ruling 21, as built:** `probeSwingLast` and `probeSwingPrev` are already in `result.json`
    (`extra`). The boolean of ruling 21 is derived from them by `summarize.py` (B16); the program
    does not need to write it.
29. **First run on the Windows machine (i9-10900K, GCC 16.1, `a4d21835`), 2026-12-11.** The Windows
    session's report, with its files at `agent/e19/10900k-evidence` `4f3c3ad0`
    (`docs/evidence/e19-10900k/w6/`): the spike builds with 0 warnings under `-Werror`;
    `check --which all` gives 222 PASS and the same three V12 FAIL lines, to the last digit; the
    three 1/2 mm flow runs (bore converged at 366 steps, `par` 25 steps, `serp` 40 steps) give
    `result.json`, `history.tsv` and `field.bin` byte-identical to this machine's, at one thread and
    at the default width. The lead's own comparison of the pushed check output with this machine's
    (`/home/jiachengliu/e19-scratch/alpha/push1/check-all-win-vs-spark.diff`): 28 of 279 lines
    differ in their low digits, none changes PASS, FAIL or INFO. They are in V4 and `v4-lite` at
    cpm 3 (the residual of the Poisson solve and, for the mean-mode field, the errors and orders),
    V5 at 1/8 mm and V12 at 1/8 mm (`v` component). Every flow output compared is identical. The
    cause is not traced. Ruling:
    - The kickoff's byte rule is between runs on one machine; this is not a stop.
    - It is a named item for gate α: equality between the two machines holds for the three flow
      runs compared and does not hold for some manufactured-solution checks.
    - The determinism reviewer of part 2 states, from the source, which quantities enter those
      lines and not the flow outputs (the manufactured fields use library functions such as `cos`;
      whether that is the cause is a hypothesis until a value-by-value comparison is made), and
      proposes the smallest two-machine comparison that would settle it. No source change for it
      without a ruling.
30. **`check.txt` on Windows has CR LF line endings** (the Windows session's report of 2026-12-11:
    `check-all/check.txt`, written by the program itself, 279 lines, no byte-order mark, CR LF),
    while `result.json` and `history.tsv` are byte-identical to this machine's. So the check
    writer opens its file in text mode. Ruling: the builder of B16 and B17 opens every file the
    program writes in binary mode, so that the form of a file does not depend on the machine, and
    shows it with the mingw cross build's source reading (no Windows run is available to a
    builder). `check.txt` is not one of the kickoff's compared outputs, so nothing is re-run.
