# Run window (real progress and Cancel): the lead's rulings on the plan (2026-12-11)

These are [F]'s, the lead of this session. They bind every builder and reviewer of
`/home/jiachengliu/e19-scratch/runwin/plan.md` (the judge's plan; `plan.json` is the same content,
`maps.json` and `designs.json` are its sources). Where a ruling departs from the plan, the ruling wins.

## The owner's words (2026-12-11, verbatim, typos theirs)

"Excellent. This is exactly what I wanted. Although, if we can have a PO up window with a real (not
placebo) progress bar, plus a button to cancel, it'd be breat"

That is: a pop-up window with a real progress bar and a Cancel button. Requirements R1 to R7 at the
top of the plan are the lead's reading of it; the owner has been told them and has not yet answered.

## Rulings

1. **The plan is the build specification**, steps P0 to P9 with the gates G1 and G2, with the
   changes below. Round 1 is P0 to P6, round 2 is P7 to P9. Both rounds are built on one branch.
2. **Branch.** `agent/e19/run-window`, created by the lead from the tip of
   `agent/e19/cap-default-voxel-caps` after the no-cap round's review fixes. The plan's line numbers
   were read while those fixes were still landing: always check a line against the tree and go by
   the function name.
3. **The plan's twelve owner questions: the builders take the plan's defaults, with one change
   (ruling 4).** The lead tells the owner. In short: the window is modal; it opens only when a run
   is still going after 0.5 s; Escape does not cancel; no elapsed time is shown; after a cancelled
   plate run the engine's retained memory is freed; Ctrl+N, Ctrl+O, Ctrl+Z and Ctrl+Y are ignored
   while a run is shown and Ctrl+S still saves; the stage-mark percentage leaves the status bar;
   "Run cycle" gets no window in this change; a Cancel clicked just as the run finishes discards
   the result, as today.
4. **A bar wherever a measured fraction exists (changes the plan's design section 6 "Bar" and
   decision D-4).** The owner asked for a progress bar, so a run window with text only is the
   exception, not the rule. For a run with more than one conduction solve (closures, solve-for,
   coupled, loop, a sweep's plate point) the bar shows the fraction of the solve in progress, and
   its overlay names it: `Solve %lld · NN%` (the solve's 1-based index from `SolveProgress`). It
   starts again with each solve; within one solve it never moves backwards. The single-solve run
   keeps the plan's bar and overlay (`NN%`). Transient and sweep keep the plan's bars (step k of
   N; points settled of N). Where nothing measured exists yet (before the first solve report,
   Adaptive, Prepare) no bar is drawn, as planned. The model test pins: the overlay text for both
   cases; that the shown fraction of solve k never decreases; that a new solve index may start
   lower; and the mutant "overlay without the solve index on a multi-solve run" fails it. This is
   the lead's choice and is put to the owner; the alternative (text only for multi-solve runs) is
   the plan's original default.
5. **No engine-version bump, no golden, fixture, `.sha256` file or pin edited, no tolerance
   added.** A run that is not cancelled gives today's bytes at every thread width; if a step
   cannot keep that, stop and report.
6. **Nothing under `docs/`, `src/`, `validation/` or `.github/` is edited.** The documents that
   become stale are listed in the builder's report instead. If `cryostudio::help_docs` fails
   because a document and the code now disagree, stop that step and report both sides.
7. **Contract headers.** `native/libs/conduction/include/cryo/conduction.hpp` changes exactly as
   the plan's "Contract headers" section writes it. `types.hpp` and `app_state.hpp` do not change.
   Any other change to these three files is a stop. `plate_panels.hpp` changes as a comment only,
   as the plan says. Every changed line of a named header is listed in the builder's report.
8. **Solver knowledge never goes into a UI file.** The fraction lives in
   `apps/cryostudio/run_progress.{hpp,cpp}` and the single-solve declaration in `libs/plate`. The
   determinism grep guards stay green and unedited: before adding an atomic, a clock or a thread
   call to a guarded file, read the guard's source and list what it forbids there.
9. **Texts stay short**, as in the plan's "Texts" table plus ruling 4's overlay. No tooltip, no
   explanatory sentence, no confirmation dialog.
10. **GPU gates.** P2 changes `native/libs/conduction/src/vk`. Its builder runs
    `ctest --test-dir native/build/dev-linux-gcc -L gpu --output-on-failure` on the GB10 and the
    llvmpipe run the plan names; the Windows machine runs `scripts/native/run-gpu-gates.ps1`
    after the lead pushes. No shader is edited.
11. **Evidence runs of G1 and G2 (click-to-stop times at 40M cells and above) are the lead's**,
    on a quiet machine after each round. A builder measures nothing above 5M cells.

## How every builder works

- Folder: `/home/jiachengliu/cryo-wt/e19`, branch `agent/e19/run-window`. Check with
  `git branch --show-current` before writing anything; another branch is a stop. Build folders:
  `native/build/dev-linux-gcc` (preset `dev-linux-gcc`) and `native/build/check-mingw-cross`
  (preset `check-mingw-cross`). Do not touch `native/build/e19-alpha` or
  `native/build/e19-alpha-mingw`.
- One job at a time: never two builds or test runs at once.
  `ninja -C native/build/dev-linux-gcc -j 8`.
- One commit per step. Each commit message says what changed and why in plain words and ends with
  the line `Claude-Session: https://claude.ai/code/session_018moSiNogCnuGGqZd1kzH7K`.
- Before each commit: the step's named tests, then the whole battery
  (`ctest --test-dir native/build/dev-linux-gcc --output-on-failure`), 0 failed. Save each battery
  log under `/home/jiachengliu/e19-scratch/runwin/logs/` with a new name each time (never reuse a
  log name) and write the commit, `git status --porcelain` and the exit code into it.
- The mingw cross build (`cmake --preset check-mingw-cross` once, then
  `cmake --build --preset check-mingw-cross -j 8`, from `native/`) after every step that touches
  the conduction contract, the Vulkan code, the solver thread or the window (P0, P2, P4, P5, P6,
  P7, P8) and once at the end of each builder's work. Only the 6 known `-Wstringop-overflow`
  warnings in `primitives.cpp` are allowed. The Windows compiler is GCC 16.1 with
  `-Wall -Wextra -Werror`: no unused parameter or variable in any branch, exact format-string
  types (`%lld` takes `long long`: cast), no signed and unsigned comparison, no shadowing, no
  possibly-uninitialised variable, `windows.h` only under `_WIN32`.
- Mutation evidence: for every new or changed test, apply the mutants the plan lists for that
  step, one at a time, build, run the named test, see it fail, and restore the files with
  `git checkout -- <files>` (never `git stash`). Record per mutant: the edit, the test, the
  failing line. A mutant that survives is a finding: strengthen the test, do not drop the mutant.
- GPU tests run on this machine's NVIDIA GB10 (`ctest -L gpu`). llvmpipe is selected with
  `VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json`.
- Never: push, pull, fetch, merge, rebase, amend, `git stash`, touch another branch, edit under
  `docs/`, `src/`, `validation/` or `.github/`, run `npm`, stop a process by a name pattern
  (`pkill -f`, `killall`). Stop only your own process, by its process id.
- Plan and code disagree, or a test of the plan cannot pass as written: stop that step and report
  both sides with file and line; do not work around it. A step that fails twice is a stop.
- Report only what a command printed. An estimate is called an estimate. Keep your own context
  small: read the plan's section for your step and the files it names, not the whole tree.

## Rulings added before the build

12. **A cancel throw never leaves a thread that is not the job's own, never crosses a `noexcept`
    function and never starts in a destructor.** Before P4 turns `onProgress` into a throwing
    callback, its builder lists every call site of a progress callback that a plate-auto job can
    reach (`libs/plate`, `libs/coupled`, the Adaptive code in `libs/conduction`), each with file,
    function, and whether it sits inside a pool body (`parallelFor`, `run`), a `std::thread`, a
    destructor or a `noexcept` function. Any such site is a stop for P4: report it and the lead
    decides. P4 also adds a test that records the thread of every `onProgress` call on the
    fixtures E0, bath, TEC, solve-for, channels and Adaptive and requires the calling thread
    (test code only; no guarded file gets a thread call).
13. **`SolveCancelled` is never turned into a result the user sees.** A cancelled job publishes
    nothing; no warning code, no error text and no log line is added for it apart from the
    notices of the plan's "Texts" table.
14. **The command-line runs.** No CLI passes a cancel and none changes its output. The existing
    `--plate-async` gates are the byte proof of the monitored path (plan decision D-10); a builder
    who sees one of them change stops.
15. **Detail of ruling 4.** The multi-solve bar uses the same shown value as the single-solve
    bar, `min(fraction, 0.99)`: the window never shows a full bar while the run is going. The
    overlay is built as `Solve %lld · %d%%` with the middle dot the plan's detail line uses.
    `RunWindowView` needs no new field; the model decides from `SolveProgress::singleSolve` and
    `solveIndex`. The plan's P5 test line "Plate without solve, or with `singleSolve == false`,
    gives no fraction" becomes: without `solve`, no fraction; with `singleSolve == false`, the
    fraction of that solve and the overlay with its index. The plan's P5 mutant "Fraction 0
    instead of nullopt for multi-solve" becomes "Fraction 0 instead of nullopt when there is no
    solve report".

## Rulings from the throw-safety inventory (2026-12-11)

Two readers mapped, read-only, where a cancel throw can start, what it unwinds through and what
state outlives a cancelled job: `/home/jiachengliu/e19-scratch/runwin/throw-safety.json` (two
entries; fields `throw_sites`, `surviving_state`, `catch_sites`, `noexcept_on_path`,
`advice_for_builders`). Neither found a blocker for round 1. Every builder reads the
`advice_for_builders` lines that name its step, in both entries; they bind like the plan.

16. **P1.** The set-up poll goes after the early-out return and after the pool replacement, under
    the existing lock. The reports go right after the two `residualHistory.push_back` lines,
    never inside a pool body. Test (e) uses a problem with a non-zero right-hand side. Test (g)
    is widened: after a throw at each point (set-up poll, iteration 0, report 1, report 5, the
    last report), a solve of the same problem on the SAME backend with NO `releaseRetained()` is
    byte-identical to a fresh backend's; then the same with a problem of another size. This is
    the test that shows the caches are sound after a throw; a test that releases first cannot.
17. **P2.** The poll after `ensureArena` goes before the staging copy; `arenaFreshlyBuilt_` is not
    cleared earlier than today. No report inside `publishField` or the one-shot upload of
    `ensureArena`. Test (d) also covers: a throw at the post-`ensureArena` poll on a fresh
    backend (the first solve of a topology), then a monitor-free solve on the same backend with
    no release, byte-identical to a fresh backend's.
18. **`fallbackReason()` after a cancel (corrects plan design section 1).** A throw from
    `solveOnDevice` leaves the reason empty, as planned. A throw from the CPU fallback leaves the
    reason set, because that solve did fall back: it stays, and the engine line may show the
    degraded text until the next solve clears it. No catch is added inside `GpuBackend::solve`.
    Test (f) asserts the reason is non-empty after a cancel during the fallback.
19. **P4.** `catch (const cryo::conduction::SolveCancelled&)` goes on BOTH plate-auto `try`
    blocks, each with its own `MonitorScope` inside its `try`; the tracker and the note string
    are declared before the `try`. An Adaptive job whose engine returns its own cancelled result
    before `onProgress` throws stays dropped (ruling 13). The thread-recording test of ruling 12
    covers an Adaptive fixture and a channels fixture.
20. **Known gap, recorded:** after a cancelled Adaptive GPU run the Adaptive executor's own arena
    (up to 512 MiB) is not freed, because `GpuBackend::releaseRetained` does not touch it. Not
    built in round 1.
21. **P3, the single-solve declaration (corrects plan design section 3).** The doc line of
    `kSingleSolveProgressNote` says what is true: inside `simulatePlate` only the plain Uniform
    forward path reports this note before its first conduction solve; a caller that runs
    `simulatePlate` as a probe (the coupled run cache, the cycle heat-transfer probe) reports it
    once per probe. Round 1 is not affected (the coupled lane has no monitor yet). In round 2
    the coupled and loop lanes pass `startsAsSingleSolve = false`.

## Notes for round 2 (P7 to P9), from the same inventory

- P8: the catch must leave the step loop; `solveWaterStep`'s hand-written set and reset of
  `args.tecFold` and `args.prevT` gets a small RAII restorer; the transient lane gets a
  `SolveCancelled` catch as a backstop; `onSetupPhase` and `onStep` stay non-throwing; tests run
  something on the same backend after a mid-step cancel. The lead rules, before P8, what a
  cancel during the seed keeps as the scrub context.
- P9: the throw starts only after `columns.run` has returned (a throw inside a pool body, block 0
  included, breaks the pool); in `classifyVoids` the poll is only in the serial seed loop and
  the DFS. The legacy plate lane gets a `SolveCancelled` catch (or passes no predicate) before
  P9 makes `preparePlate` throw.
- P7: never widen `runCoupledPlate`'s catch; never pass a throwing callback into the stage-1
  thread's work.

## Rulings after builder 1 (P0 and P3 are on the branch), 2026-12-11

22. **The doc comment of `SolveMonitor` in `conduction.hpp` is corrected by the builder of P2**, as
    ruling 18 requires. In place of "which solve() propagates with no CPU fallback, no published
    field and fallbackReason() empty" it says: "which solve() propagates: a cancel never causes a
    CPU fallback and no field is published; fallbackReason() stays as that solve left it (empty,
    unless the solve had already fallen back to the CPU)". This comment change in the contract
    header is approved by [F]; nothing else in that header changes after P0.
23. **The branch carries a merge of the no-cap branch.** After P0 and P3 were committed, the
    no-cap branch got one more commit (`33f2e0a8`, a fix of the test `gpu::cg_buffer_guard` for a
    driver that reports an unlimited allocation size; one test file, no product source), and the
    lead merged it into `agent/e19/run-window`. `git diff aea8909a..HEAD` therefore also shows
    `native/libs/conduction/tests/gpu_cg_buffer_guard_test.cpp`; that file is not part of this
    change and is not edited here. The workflow was stopped for this between builder 1 and
    builder 2 and then resumed; nothing of builder 1's work was changed.
24. **Restoring a mutant** (builder 1's lesson): stage your real edit first (`git add`), then
    `git checkout -- <file>` restores the staged version. A checkout of an unstaged, uncommitted
    edit loses it.

## Ruling for round 2, made before P8, 2026-12-11

25. **What a cancel during a time march's seed keeps.** Today a cancel that fires inside
    `runTransient`'s set-up (`buildMarchContext` refuses and the predicate is true,
    `transient.cpp:524-530`) returns ok, cancelled and an empty series, and the worker's lane
    treats that result like any other march result: it becomes the retained scrub context, and a
    scrub on it returns the empty field (`remarchFieldAtStep`: `result.timeS.empty()`). P8's
    seed cancel returns that same shape, and **P8 does not change the lane's retention rule**:
    the lane keeps what it keeps today for that shape, the previous march's context is
    replaced as today, and nothing is freed. The lane's own `SolveCancelled` catch is only a
    backstop (`runTransient` and `runAdaptivePlateTransient` catch first): if it ever fires it
    builds the lane's "cancelled during setup" result (ok, cancelled, empty) and retains
    nothing, like the lane's existing set-up cancel. A cancel inside a step keeps the completed
    steps, exactly as today's cancel between steps.

## Rulings after round 1's review and fix pass (branch tip `3cb2d607`), 2026-12-12

The first workflow ended with five builders, three reviewers and one fixer; the fixer confirmed
and fixed eleven findings and left four points for the lead. These are the lead's rulings on
them, plus one addition.

26. **Delete and Backspace in the Workshop view under the run window: fixed, with the header
    change.** `WorkshopViewDeps` (`ui/workshop/workshop_view.hpp`) gains
    `bool documentKeysBlocked{false};`; the shell feeds it from the same value that gates
    Ctrl+N/O/Z/Y (`RunWindowTracker::blocksDocumentKeys(live)`), and `drawWorkshopView` skips its
    Delete/Backspace handling while it is set. This also covers the half second before the
    window opens. The lead ([F]) approves this change of that header; nothing else in it
    changes. A test pins the gate (in the pattern of the tests that already compile the view or
    its model; if none can reach the key handling without the real window, a source-scan test
    in the pattern of `progress_bar_guard.cmake`, and say so). The save and recovery prompts
    are not part of this change.
27. **The shell's feed lines stay without a ctest in round 1: recorded.** After the fixer moved
    the decisions into the model, `window_app.cpp` still holds the lines that feed it
    (`stoppingJobLive`, `sessionBusy`, `recoveryPending`, the token passed to `cancelSent`, the
    use of `blocksDocumentKeys`, the kind guards), and no test target compiles that file. This
    is accepted for round 1 and listed in the pull request. What covers them once: the real
    window run on the Spark (screenshots), the lead's G1 runs, and the headless probe of
    ruling 30 for the worker side.
28. **New source-scan tests are fine.** G1's line "every grep-guard script absent from the diff"
    means no EXISTING guard is edited. `cryostudio::progress_bar_guard` and
    `plate::single_solve_note_pin` are new tests and stay.
29. **The fixer's design change is confirmed:** the stopping token lives in `RunWindowTracker`,
    and every Cancel (the top bar, the run window, the transient panel, the Sweep window) goes
    through `cancelPlateRun`, `cancelTransientRun` or `cancelSweepRun` and tells the tracker.
30. **A headless cancel probe in the plate command line (new, the lead's addition).** Reasons:
    the click-to-stop times at 20 and 40 million cells must be measured on both machines, the
    Windows session cannot click in a window, and nothing in ctest runs a cancel through the
    real command-line wiring (design file, `AppState`, the worker's OWN backend). Shape:
    - One option of the plate command line, `--plate-cancel-probe <trigger>`, used with
      `--open <design> [--plate-use-sample] --run-plate [--plate-backend gpu] [--cpu-threads n]`.
      In this mode the synchronous solve is skipped. The command builds a `SolverThread` with
      the chosen backend preference (the worker's own backend, nothing injected), submits the
      prepared input as a TOKENED plate-auto job, and polls `progressSnapshot()` about once per
      millisecond.
    - Triggers: `fraction:<f>` (the first poll whose solve fraction is at least f),
      `note:<text>` (the first poll whose note contains the text; for preparation phases),
      `ms:<n>` (n milliseconds after the submit). An optional suffix `,destroy` destroys the
      `SolverThread` at the trigger instead of calling `requestPlateCancel` (the app-close
      case).
    - Output on stdout, one line each, all times in milliseconds from the submit by a steady
      clock: a line whenever the note changes (`plate-probe: t=… note="…"`), a line at the
      first report of each solve and then at most every 250 ms while a solve reports
      (`plate-probe: t=… solve=K iteration=N fraction=F residual=R`), the trigger
      (`plate-probe: cancel requested t=… …` or `destroy requested`), and the end
      (`plate-probe: stopped after X ms; published=0` or
      `plate-probe: destructor returned after X ms`). The stop is the first poll at which
      `plateJobLive(token)` is false.
    - Exit codes: 0 when the trigger fired, the job stopped and nothing was published; 1 when
      the job finished before the trigger, a result was published after the cancel, the stop
      took longer than 120 s, or the run was refused; 125 when `--plate-backend gpu` has no
      usable device or the solve fell back to the CPU.
    - It writes no dump and never touches the design. Wall time appears only in this option's
      output; nothing in the engine, the worker or the window reads a clock because of it.
      Every existing command line keeps its bytes and its exit codes.
    - ctests: `cryostudio::plate_cancel_probe` (CPU, a fixture copy small enough for a few
      seconds, trigger `fraction:0.3`; passes on exit 0 and the "stopped after" line) and
      `gpu::plate_cancel_probe` (the same with `--plate-backend gpu`, label gpu,
      `SKIP_RETURN_CODE 125`), plus one that the probe FAILS (exit 1) when the trigger can
      never fire (`fraction:2`). Timing is never asserted beyond the 120 s bound.

## Rulings after the closing pass of round 1 (branch tip `b118f4b1`), 2026-12-12

These are the lead's, not the owner's. The closing pass (workflow `wf_41a23c59-aeb`: one reviewer of
the first fixer's commits, one builder of rulings 26 and 30, one reviewer of that, one fixer) left
seven points. Results: `/home/jiachengliu/e19-scratch/runwin/round1-close-results.json`.

31. **A late trigger of the probe exits 0: kept.** A trigger on the last notes or on fraction 1.0
    still stops the job at its next cancel point and publishes nothing, which is what ruling 30's
    exit 0 says. The "cancel requested" line carries the note, the iteration and the fraction at
    the trigger, so a reader sees where it fired. G1 quotes only stops whose trigger line shows a
    solve fraction below 1 or a preparation note. No engine note literal goes into the CLI.
32. **`,destroy` on a GPU run cannot confirm the engine: accepted, paired runs.** After the
    destructor the worker's engine line is gone. G1 pairs every `,destroy` run on the GPU with a
    run of the same design and trigger without `,destroy`, and quotes the destroy time only when
    the paired run exited 0. No new output line or exit code.
33. **A trigger before the job is admitted (`ms:0`) counts as a stop: accepted.** A cancel of a
    queued job is a stop. G1 quotes only runs whose output shows a note of the job before the
    request. The ctests use `fraction:` triggers, which need a solve report, so the engine line
    exists by then and the 125 path holds for them.
34. **Adaptive designs in the probe: accepted for round 1, recorded.** The probe's off-GPU check
    reads a line that starts with "cpu"; an Adaptive engine line does not. G1 uses Uniform
    designs only. Round 2 decides whether the probe refuses Adaptive designs or learns the line.
35. **No "since last report" or "poll gap" lines.** A stop time X is exact to one poll (about
    1 ms on a quiet machine; not bounded under load). GPU latency depends on where in a chunk the
    request lands, and a `fraction:` trigger lands right after a report, which is close to the
    worst case; G1 therefore samples the GPU with several `ms:` triggers as well and reports the
    range, not one figure.
36. **A Cancel that lands after the worker published and before the shell took the result:
    accepted as ruling 3's "discards the result, as today".** The shell drops the result and says
    "Run cancelled."; the backend keeps what it keeps after a completed run. The pull request
    says "a cancelled job frees its memory" only for a cancel the worker accepted.
37. **Ruling 27 also covers the closing pass's two shell feed lines** (`in.transientRunning`, and
    `cancelTransientRun` calling `cancelSent(Transient)` without the kind guard): no ctest
    compiles `window_app.cpp`; recorded for the pull request.
38. **Builder canvas, recorded (the builder's observation):** `ui/builder/builder_canvas.cpp`
    handles Delete and Backspace only while the canvas is hovered. Once the modal is open, hover
    is blocked. In the 0.5 s before it opens, those keys still edit, exactly as a mouse edit can
    in that half second; the run works on its own copy of the input, as before this change.
    Round 2 feeds the Builder the same `documentKeysBlocked` value for consistency.

## Round 1 is closed: gates, measurements, push (2026-12-12)

The lead's gates passed on `b118f4b1c4a4799e2a382b7c5f3aa695b63bd4d0`
(`/home/jiachengliu/e19-scratch/runwin/gates/gates-g1.log`): ctest -N 340; battery 311 run, 0
failed; `ctest -L gpu` 31 of 31 on the GB10; 20 + 20 repeat dumps byte-equal to the dumps taken
before the change; fresh mingw cross build 995 of 995 with the 6 known warnings. The branch is
pushed (`origin/agent/e19/run-window`), draft pull request #176 against
`agent/e19/cap-default-voxel-caps`. The Windows session has the SHA and its list.

Click-to-stop, measured with the probe (`/home/jiachengliu/e19-scratch/runwin/g1/g1-m1.log`,
40 runs, every one exit 0 except the four timeline runs, which exit 1 by design):

| grid cells | engine | whole run | cancel during the solve | cancel during preparation | destructor |
|---|---|---|---|---|---|
| 20,009,723 | CPU 20 threads | 54.9 s, 2133 iterations | 354, 411, 417 ms | 45 to 212 ms | 364 ms |
| 20,009,723 | GB10 | 7.1 s, 150 iterations | 457 to 1867 ms (8 runs) | 36 to 207 ms | 1959 ms |
| 39,720,096 | CPU 20 threads | 143.7 s, 2834 iterations | 694, 828, 787 ms | 97 to 435 ms | 827 ms |
| 39,720,096 | GB10 | 13.2 s, 150 iterations | 1328 to 3774 ms (8 runs) | 103 to 452 ms | 3828 ms |

What they say. On the CPU the engine notices within one iteration (25 ms, 50 ms); the rest is the
release of the run's memory (real window at 39.7M cells: resident memory 5.34 GB before the
click, 0.55 GB 0.9 s after; `g1/shots/cancelling40b.log`). On the GPU a coarse chunk of 50
iterations takes 1.45 s at 20M and 2.9 s at 40M and cannot be interrupted; that is the largest
wait a user sees. Preparation phases are short for the sample plate (80 triangles); an imported
mesh with many triangles was not measured.

Seen in the real window (CPU, 39.7M cells): "Cancelling…" on a disabled button, then the window
closes and the status bar says "Run cancelled.". Also seen: while the window says "Cancelling…"
the status bar's engine segment already says "engine ready".

## Rulings for round 2 (2026-12-12)

These are the lead's, not the owner's. Round 2 is P10 (new), P7, P8, P9 and a small UI step, in
that order, one builder each, then three reviewers and a fixer.

39. **P10, new: on the GPU a coarse chunk is submitted as fine sub-chunks when a monitor is
    installed.** `cg_gpu.cpp` already records a fine command buffer (`chunkFineCb`, `fineK_`
    iterations, with its own 8-byte `rr` copy-out) and states that a fine chunk is
    bit-equivalent to the first `fineK_` iterations of a coarse one.
    - When: a monitor is installed AND the fine command buffer exists (two-tier latch with a
      non-zero prefix). Otherwise the loop is exactly as today (one coarse submission). The
      choice is a pure function of (monitor installed, the construction latch); no clock and no
      device data feeds it.
    - How: in the coarse phase the chunk's `kChunkIterations` iterations are submitted as
      `kChunkIterations / fineK_` submissions of the fine command buffer. After each of them
      except the last, the engine reads `rr` and gives the monitor a report (iteration, relative
      residual); the monitor may throw `SolveCancelled`. NO exit test (convergence, non-finite,
      the iteration bound) is evaluated at a sub-boundary, nothing is pushed to
      `residualHistory`, and `stats_` counts the coarse chunk once (`chunkIters` 50, `chunkMs`
      the sum of its sub-submissions). After the last sub-submission the code continues exactly
      as today: the same `rr` readback, report and exit tests at the coarse boundary.
    - What must hold, with tests: on the same backend and problem, a solve with a monitor that
      never throws and a solve without a monitor give bitwise equal temperatures, the same
      iteration count, the same `residualHistory` and the same chunk statistics; the reports
      with a monitor come at 0, 10, 20, 30, 40, 50, 60, 70, …; a throw at the report of
      iteration 70 stops the solve with no further submission; with `CRYO_GPU_CHUNK=uniform`
      the reports stay at multiples of 50. Run the GPU tests on the GB10 and
      `gpu::cg_monitor` also on llvmpipe alone.
    - Contract: a GPU report between exit tests can show a residual at or below the tolerance
      before the solve ends. The doc comment of `SolveMonitor` in `conduction.hpp` gains one
      sentence saying so ([F] approves that comment change; nothing else in the header
      changes), and `run_progress.hpp`'s "1 only on that solve's last report" is corrected. The
      window already caps the shown value at 99% until the run is done.
    - The header comments of `cg_gpu.cpp` / `cg_gpu.hpp` that say the only device-to-host
      traffic between chunks is the `rr` readback for the convergence test are brought up to
      date. `native/shaders/CG_KERNELS.md` is edited only if a sentence in it becomes untrue.
    - If bit-equality with and without a monitor cannot be shown, P10 is dropped: revert it and
      report.
40. **P9 stays, last among the engine steps, with a drop rule.** The measured preparation
    phases are short for the sample plate, so P9's benefit is for large meshes and very large
    grids. It must leave every uncancelled result byte-identical (its tests (a), (d), (e)). If
    a test of P9 shows a changed byte in an uncancelled run and the cause is not found within
    the step, P9 is reverted and reported; the other steps stand.
41. **The probe learns the other lanes.** `--plate-cancel-probe <trigger>` may be combined
    with the command-line forms that describe a transient march, a loop run and a coupled run
    (the builders of P8 and P7 find the forms; today they are usage errors). In such a mode the
    job goes to the lane the app uses for that kind, on the worker's own backend. The trigger
    grammar, the `plate-probe:` prefix and the plate mode's lines and exit codes are unchanged
    (the Windows session is using them). A lane whose cancel publishes a result (a march keeps
    its completed steps) ends with
    `plate-probe: stopped after X ms; published=1 cancelled=1 steps=K`, and exit 0 then
    requires `cancelled=1`. Each new mode gets a CPU ctest (and a `gpu::` one with skip code
    125 where the lane can run on the GPU) with a trigger that fires inside a solve; no test
    asserts a time. If a lane cannot be driven headlessly at reasonable cost, the builder says
    why and leaves that mode out.
42. **Small UI step (after P7 and P8).** (a) The Builder canvas ignores Delete and Backspace
    while a run is tracked, fed from the same value as the Workshop (ruling 38), with the
    text pin extended. (b) While the tracker is stopping, the status bar's engine segment does
    not say "engine ready": it shows "Cancelling…" (the model's existing text) until the stop
    is confirmed. The decision is made in the ImGui-free model and tested there. (c) The Loop
    and the Transient windows show the detail line of the solve in progress once P7 and P8
    publish it (plan table, the bracketed round-2 entries). (d)
    `native/apps/cryostudio/README.md` is brought up to date (the run window, the keys ignored
    during a run, `--plate-cancel-probe` in the scripting table). It is not under `docs/`.
    Nothing under `docs/` is edited.
43. **The Adaptive executor's arena after a cancel (ruling 20's gap)** goes to the builder of
    P7, who is in the worker's lanes anyway: if the executor has, or can get inside
    `apps/cryostudio`, a release that is safe on the worker after a cancel, call it from
    `releaseAfterCancel()` and test it; if it needs a new interface in a library, leave it and
    report.
44. **Documents under `native/`** (the app's README, `CG_KERNELS.md`) may be edited by the
    builder whose change makes a sentence in them untrue or incomplete. Documents under `docs/`
    are listed, never edited.
45. **Order and independence.** P10, P7 and P8 are independent of each other. P9 needs P7 and
    P8 (coupled probes and march preparation now throw). The UI step needs P7 and P8 for (c)
    only. A step that stops does not stop the steps that do not need it.

## Rulings during round 2 (2026-12-12)

46. **The doc comment of `SolveIteration` in `conduction.hpp` is brought up to date** (P10's
    builder found it incomplete and rightly left it: "one report per CPU iteration or per GPU
    chunk boundary … each right after the residual is appended to residualHistory and before
    the convergence test"). With P10 a monitored GPU solve also reports at sub-boundaries, where
    nothing is appended and no test follows. [F] approves a comment-only correction of those
    lines, to be made by the fixer of round 2 (by the lead if no fixer runs). No declaration in
    the header changes.
47. **Round 1 on Windows (the Windows session's report, 2026-12-12 03:31Z, evidence branch
    `agent/e19/10900k-evidence` at `b20dccad`):** at `b118f4b1` the GCC 16.1 `-Werror` build is
    clean (443 steps, 0 warnings), the battery passes 340 of 340, `run-gpu-gates.ps1` passes 31
    of 31 on the TITAN RTX, the repeat test keeps its hashes, and the probe's 1 ms polls are
    real there (not quantised). Click-to-stop at 20,009,723 cells: CPU 240 ms (3 runs),
    destructor 254 ms; TITAN RTX 290 to 880 ms (8 runs), destructor 893 ms; whole runs 165.0 s
    and 4.1 s. Its `gpu::cg_monitor` line at that commit was
    "[gpu] report iterations: 0 0 0 10 20 30 40 50 100 150"; after P10 the reports come every
    10 iterations, so `run-gpu-gates.ps1` is owed again on round 2's SHA.

## Rulings after round 2's review and fix pass (branch tip `e21a81eb`, then `919df506`), 2026-12-12

These are the lead's, not the owner's. Round 2 (workflow `wf_c9137af3-98e`: five builders, three
reviewers, one fixer) is on the branch, 13 commits after `b118f4b1`; the agents' reports are in
`/home/jiachengliu/e19-scratch/runwin/round2-results.json`. The fixer left five points.

48. **Ruling 46 is done by the lead:** commit `919df506` corrects `SolveIteration`'s comment
    (comment only).
49. **A finished solve's bar and detail line do not stay on screen under the next stage
    (reviewer finding 4): fixed in the worker, option (a).** When a lane publishes a note that
    differs from the snapshot's current note, under the same token, and the snapshot's solve is
    not a single solve, the solve is dropped from the snapshot; the next finite report of the
    job puts the new solve in. A single solve keeps its bar through post-processing (the window
    caps it at 99% until the run is done). Nothing is hidden by the fraction's value: after
    P10 a GPU report can reach fraction 1 before the solve ends, and the bar must not vanish
    there. Tests in `cryostudio::solver_thread` (the snapshot after a note change, for a
    multi-solve job and for a single solve) and a model-level check that the window then shows
    the stage alone.
50. **A coupled or loop run does not say "Done" while it is still going.** The engine's forward
    solves end with the note "done", and a cycle-backed solve-for passes the lane's callback
    into every probe, so the stage line read "Done" between probes. The coupled and the loop
    lane do not publish that note; the job's end is what closes the window. The literal gets a
    name next to `kSingleSolveProgressNote` in the plate library's public header
    (`kDoneProgressNote`), used at the engine's emit sites and by the lanes' filter; no emitted
    byte changes. The plate-auto lane and the probe's plate mode keep the note (the Windows
    session reads those lines). If a closure run on the plate-auto lane also shows "Done"
    between its solves, that is reported, not changed here.
51. **The transient probe's exit rule is confirmed:** a cancelled march that still holds its
    whole series stopped nothing, so the probe exits 1 (the fixer's commit `a38bd134`).
52. **Recorded, not changed:** `plate::single_solve_note_pin` stays a text pin; the voxelize
    check that the other blocks stop after a cancel is statistical (8 attempts, at least half
    with no worker block finished; the mutant failed 5 of 5, the real code passed 80 of 80),
    because a deterministic check would need a test seam in `voxelize.cpp`; the legacy plate
    lane's catch has no guard against a coalescing submit that reuses the token, and no caller
    in the tree passes that lane a token; a cancel inside the voxelize column pass is polled
    by the calling thread's block only, so it can wait for the other blocks' columns when that
    block finishes early.
53. **To be traced (the UI reviewer could not):** whether a plate run can be started, by a key or
    any path that the modal does not block, while a cancelled march or plate job is still
    stopping, and what the tracker then says. If it can and the window or the status bar then
    says something untrue, it is fixed in the model with a test; if it cannot, the reason is
    recorded.

## Rulings after the review of the last three commits (`22ccc3c6`, `952d9433`, `d64ddacb`), 2026-12-12

These are the lead's, not the owner's. The review (workflow `wf_bfc9467e-47b`, one reviewer,
read-only; its report is `review-last-three-results.json`) found the three commits sound, with
two minor findings, both made by reading and neither reproduced.

54. **A single GPU solve that fails on the device partway and falls back to the CPU is counted as
    a second solve,** so the window shows "Solve 2 · NN%" (older than these commits) and, since
    `22ccc3c6`, loses its bar at "post-processing". Recorded as a known limit. The fix goes into
    the next batch with a test: the tracker keeps a solve single when it restarts with no stage
    note between the two iteration-0 reports.
55. **A cycle-coupled run with an Adaptive grid shows "Cycle-coupled adaptive pool complete"
    between its probes** while the search is still going: the symptom ruling 50 removed for
    "done", on a path that ruling did not name. Recorded as a known limit. The fix goes into the
    next batch: a named constant for that note and the same filter in the coupled lane. Whether
    the window can start such a run was not traced; trace it first.
56. **The Windows session's observation is expected.** The "(degenerate …)" part of the engine
    line is set when the device arena is built for a small problem, and the first engine line is
    printed before any arena exists; a completed run prints the same. One cosmetic gap is
    recorded and not changed: the note is not cleared when the arena is released, so after a
    cancel release or a CPU fallback the label can name an arena that no longer exists, until the
    next build.
57. **One batch.** The two fixes and the document edits on the run-window branch go through one
    gate run (a new tag) and one new SHA for the Windows session.
