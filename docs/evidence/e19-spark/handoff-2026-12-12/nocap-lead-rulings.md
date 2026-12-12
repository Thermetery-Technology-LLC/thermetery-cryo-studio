# No-cap change: the lead's rulings on the plan (2026-12-11)

These are [F]'s, the lead of this session. They bind every builder and reviewer of
`/home/jiachengliu/e19-scratch/w5/nocap/plan.md` (the judge's plan; `plan.json` is the same content,
`maps.json` and `designs.json` are its sources). Where a ruling departs from the plan, the ruling wins.

## The owner's words (2026-12-11, verbatim)

"1. Yes to all
2. Yes to all. I see no point of even having an enforced cap anymore, as long as the hardware can physically take it (cf. 3)
3. Add it now please
4. As long as the hardware can take it, I don't want to see a cap
5. Yes to PR,m. By the end of E19, every PR should merge cleanly into main. Interim merges can be done at liberty."

The five decisions they answer are in `/home/jiachengliu/e19-scratch/w5/w5-package.md`.

## Rulings

1. **The plan is the build specification**, steps S1 to S10, with the changes below. The design
   section, the decisions, the texts of section 9 and the estimate constants are taken as written.
2. **S0 is done by the lead before the first builder starts**: `origin/agent/e17/wave30` is merged
   into the cap branch (it carries the 1A.11 fix). The lineage of `agent/e19/kickoff-draft` is NOT
   merged now.
3. **S11 is not built. No builder edits, creates or deletes anything under `docs/`**, and that
   includes `docs/RELEASE-NOTES.md` and `docs/PLAN-v2.md`. An edit under `docs/` needs the owner in
   the lead's chat, and the lead has asked. If a test fails because a document and the code now
   disagree (`cryostudio::help_docs`), stop that step and report both sides; do not edit the
   document and do not weaken the test.
4. **S12 (the runs above the measured envelope) is the lead's**, after the build. The builder of S1
   writes the evidence-table test from the measurements that exist.
5. **The plan's five owner questions: the builders take the plan's defaults.** The lead tells the
   owner. They are: the module-fixture loops of `voxelize_test.cpp` pass the web caps (2,500,000 /
   600,000); the budget is installed physical memory minus `max(2 GiB, P/8)`; a cap field is shown
   only for a design that carries the key, with "Remove cap"; the Adaptive and transient budgets do
   not change; work on the UI thread is bounded at a fixed 10,000,000 grid cells.
6. **No engine-version bump, no golden, fixture, `.sha256` file or pin edited, no tolerance added.**
   No existing refusal text is reworded. If a step cannot pass without one of these, stop and report.
7. **Texts for the user stay short.** The owner said of this app: "Intimidatingly verbose text is
   also bad user experience". Use the texts of plan section 9 and section 8 as written. Do not add
   explanatory sentences, tooltips or notes that the plan does not list.
8. **The contract headers** (`native/libs/core/include/cryo/types.hpp`,
   `native/libs/app/include/cryo/app/app_state.hpp`,
   `native/libs/conduction/include/cryo/conduction.hpp`) are [F]'s. A builder changes in them only
   what the plan names, and lists every changed line of these three files in its report. The lead
   reads those diffs.
9. **Solver knowledge never goes into a UI file.** The memory constants live in
   `conduction_memory.hpp` only; a UI file calls a function and never repeats a constant. Nothing
   in `native/libs/plate` reads the machine. The determinism grep guards must stay green and must
   not be edited.
10. **The exit code 125 after a GPU fallback** (`plate_e2e_cli`, plan section 7): before changing
    it, the builder of S9 lists every ctest that runs the app with `--plate-backend gpu` (grep the
    CMake files) and states for each what it does today when the solve falls back, and what it will
    do after the change. If any of them would turn from pass to fail on a machine without a
    discrete GPU for a reason other than the new guard, stop and report.
11. **Retained backend state** (`retainedHostBytes`, `releaseRetained`): built as planned. If it
    cannot be made correct and tested within its step, the builder stops and reports; the lead then
    decides whether it is dropped (the GPU guard, the admission and the defaults do not depend on it).

## How every builder works

- Folder: `/home/jiachengliu/cryo-wt/e19`, branch `agent/e19/cap-default-voxel-caps`. It is the only
  folder. Build folders: `native/build/dev-linux-gcc` (preset `dev-linux-gcc`) and
  `native/build/check-mingw-cross` (preset `check-mingw-cross`). Do not touch
  `native/build/e19-alpha` or `native/build/e19-alpha-mingw`. Read the tree in this folder, not the
  export under `/home/jiachengliu/e19-scratch/w5/cap-tree` (that export is the tip before the merge;
  the plan's line numbers refer to it and may have moved by a few lines).
- One job at a time: never two builds or test runs at once. `ninja -C native/build/dev-linux-gcc -j 8`.
- One commit per step (S7 may be two, as the plan's risk note says, but every commit must build and
  the last commit of a step must pass the whole battery). Each commit message says what changed and
  why in plain words, and ends with the line
  `Claude-Session: https://claude.ai/code/session_018moSiNogCnuGGqZd1kzH7K`.
- Before each commit: the step's named tests, then the whole battery
  (`ctest --test-dir native/build/dev-linux-gcc --output-on-failure`), 0 failed. Save each battery
  log under `/home/jiachengliu/e19-scratch/w5/nocap/logs/` with a new name each time (never reuse a
  log name) and write the commit, `git status --porcelain` and the exit code into it.
- The mingw cross build (`cmake --preset check-mingw-cross` once, then
  `cmake --build --preset check-mingw-cross -j 8`, from `native/`) after every step that touches
  platform code, a header used by the app, or the Vulkan code (S2, S3, S5, S9), and once at the end
  of each builder's work. Only the 6 known `-Wstringop-overflow` warnings in `primitives.cpp` are
  allowed. The Windows compiler is GCC 16.1 with `-Wall -Wextra -Werror`; write code that is clean
  under both.
- Mutation evidence: for every new or changed test, apply the mutants the plan lists for that step,
  one at a time, build, run the named test, see it fail, and restore the files with
  `git checkout -- <files>` (never `git stash`). Record per mutant: the edit, the test, the failing
  line. A mutant that survives is a finding: strengthen the test, do not drop the mutant.
- GPU tests run on this machine's NVIDIA GB10 (`ctest -L gpu`). The llvmpipe device is selected with
  `VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json` (then the device list shows llvmpipe alone).
- Never: push, pull, fetch, merge, rebase, amend, `git stash`, touch another branch, edit under
  `docs/`, `src/`, `validation/` or `.github/`, run `npm`, stop a process by a name pattern
  (`pkill -f`, `killall`). Stop only your own process, by its process id.
- Plan and code disagree, or a test of the plan cannot pass as written: stop that step and report
  both sides with file and line; do not work around it. A step that fails twice is a stop.
- Report only what a command printed. An estimate is called an estimate. Keep your own context
  small: read the plan's section for your step and the files it names, not the whole tree.

## Rulings after the build (steps S1 to S10), 2026-12-11

These are [F]'s. They answer the one stop of the build (S10 (c), the budget half) and two points the
builders left to the lead. They bind the reviewers and the fixer.

12. **S10 (c), "a budget of 1" at a preset load: the plan's test text was wrong; design section 6
    stands.** What the editor shows before Run (the card, a preset load, apply) does not depend on
    this machine's memory: those checks are bounded by `kInteractiveGridCells` and never read the
    budget. Only a Run-time check holds under the budget. So the sub-check "with a budget of 1 the
    preset refusal does not appear" is dropped. In its place the fixer adds the opposite assertion
    to `app::cold_plate_state`: with `hostMemoryBudget = 1` a preset load gives the same outcome as
    with no budget (the coarse `ln2-pot` and `waterblock` presets are still refused for their
    cavities), and shows that the mutant "the preset path passes the budget as a Run would" fails
    it. An edit-time caller that hands a budget to a check that ignores it (`checkGeneratedVoids`,
    `atRun = false`) passes `std::nullopt` instead, so that the code says what it does.
13. **A design's own cap key is answered before the memory admission.** A refusal that follows
    from the design file alone must read the same on every machine. Today stage A
    (`memoryStageARefusal`) runs before `voxelize`, so a design whose explicit `maxTotalCells` is
    below its grid gets `GRID_TOO_LARGE` on a large machine and the memory refusal on a small one.
    Ruling: stage A returns no refusal when the design carries `maxTotalCells` and the estimated
    total is above it (then `voxelize` refuses with `GRID_TOO_LARGE` before it allocates, as
    before the change). The same order holds wherever both could fire: a cap refusal of an
    augmentation (`GRID_CAP_EXCEEDED_AFTER_AUGMENT`, `GRID_CAP_UNSUPPORTED`) before its memory
    refusal, and `TOO_MANY_SOLID_CELLS` before stage B. The structural ceiling stays first of all.
    The app's stage A calls the same function, so it follows. The fixer builds this with tests in
    `plate::host_memory_admission` (key below the grid and a budget of 1: the cap's code and text,
    no `HOST_MEMORY_EXCEEDED`) and in `app::app_state` or `app::cold_plate_state` for the app
    boundary, each with its mutant. Reviewers: check that no allocation of the size of the grid
    can happen between the skipped stage A and the cap refusal.
14. **`beginPlateJob` runs the app's stage A only when `!preparing`** (builder 5 did not trace
    it). The app reviewer traces every caller that passes `preparing = true` and says whether a
    Uniform solve can start from one without any admission having run on its grid (the engine's
    own stage A and B in `preparePlate` still run inside the solve; the question is whether the
    app does grid-sized work on the UI thread before that).
15. **The limit of ruling 13 (answering the engine reviewer's two findings on it).** Ruling 13
    covers the cap refusals that can be decided without building the grid: a key above the
    structural ceiling (`GRID_CAP_UNSUPPORTED`, either key) and a `maxTotalCells` below the
    estimated grid (`GRID_TOO_LARGE`). Stage A returns no refusal in those three cases. Where a
    cap refusal needs the grid itself (the solid count for `TOO_MANY_SOLID_CELLS`; an augmented
    total for `GRID_CAP_EXCEEDED_AFTER_AUGMENT` when the key lies between the grid before and
    after the augmentation), a machine that cannot hold the grid cannot evaluate the cap, so the
    memory refusal may come first there. That is accepted and is not built around: no analytic
    augmented total is computed ahead of `voxelize`. Where both are known at the same point
    (inside an augmentation; after `voxelize`), the cap refusal comes first, as built.

## Rulings after the review fixes (tip 4fbf029e), 2026-12-11

These are [F]'s. They answer the eight points the fixer left for the lead
(`/home/jiachengliu/e19-scratch/w5/nocap/fixer-report.json`, `left_for_lead`).

16. **A cap key that needs the grid (ruling 13 residual).** Already answered by ruling 15: accepted,
    recorded in the pull request as a known limit. Nothing is built.
17. **The transient frame term stays the design's whole frame budget.** `transientExtraBytes(T, F)`
    is `48T + F` as planned: the admission counts what the design allows the march to hold. With
    the default budget of 512 MiB the over-estimate is at most 512 MiB; a design that sets a larger
    frame budget is asking for it. Recorded as a known over-estimate. Nothing is built.
18. **`transient_cli` gets the same rule as `plate_e2e_cli`: a run that fell back from the GPU to
    the CPU is not GPU evidence.** After the march, its dump and every FAIL gate, a
    `--plate-backend gpu` run whose solve fell back prints `transient: SKIP — <reason>` and exits
    125; a FAIL still wins over the SKIP (as fixed in `plate_e2e_cli` by e2646b15). Every ctest
    that runs the march on the GPU gets `SKIP_RETURN_CODE 125`. A ctest in the pattern of
    `gpu::plate_gpu_fallback_skip` shows it (a budget that lets the march run and makes the guard
    fall back), with the mutant "no SKIP after a fallback". CPU runs and GPU runs without a
    fallback keep their output bytes and exit codes.
19. **Release order of retained backend state: accepted risk.** The retained state of the previous
    run is released after `preparePlate` when the admitted bytes plus the retained bytes exceed
    the budget; the overlap during preparation is recorded beside "retained window results". A
    failed allocation is caught and reported as `HOST_MEMORY_EXCEEDED`. Nothing is built.
20. **`GpuBackend::retainedHostBytes` above the guard's need on a unified device: recorded.** It
    costs a rebuild of the arena in a narrow band and changes no result. Nothing is built.
21. **The advisor never prints a memory figure beside the structural-limit line.** When the
    projection is past the structural limit, the memory clause is dropped (the figure is a
    saturated number, so it is false). No new text; the existing line is shorter in that case.
    The model test pins both cases, with the mutant "the clause is kept".
22. **A machine with 2 GiB of memory or less has a budget of 0: accepted.** The owner has said this
    app is for capable machines. Recorded in the pull request. Nothing is built.
23. **The post-hierarchy GPU check tests the whole real arena against all four limits
    (commit 7da78da3): confirmed.** It is the same guard at the real sizes.

## Rulings after the second fix pass (tip aea8909a), 2026-12-11

24. **Past the structural limit the advisor's cell figures are the saturated value
    ("grid ≈ 2,147.48 M cells") beside the limit line: recorded, not changed.** Such a grid is
    past every machine's budget long before; a better wording is a text decision for a later
    change. Listed in the pull request.
25. **A dump whose write fails only at flush or close is not reported as a failure
    (`transient_cli`, `plate_e2e_cli`; older than this branch): not part of this change.**
    Recorded for a later change, because the fix changes a CPU run's exit code.
26. **`fallbackReason()` is the last solve's only (rulings 10 and 18):** a run whose early solves
    fell back and whose last solve ran on the GPU gets no SKIP. Recorded as a known limit of the
    GPU evidence rule; closing it needs a per-run record in `libs/plate`.

## Rulings after the Windows session's W4 report on `aea8909a`, 2026-12-11

All four are the lead's, not the owner's. The Windows figures are that session's report.

27. **`gpu::cg_buffer_guard` failed on the TITAN RTX: a defect of the test, fixed in `33f2e0a8`.**
    The NVIDIA Windows driver reports `UINT64_MAX` as `maxMemoryAllocationSize`, a legal value
    that is also `DeviceLimits`' "no limit" default, and the test required the two to differ.
    The check now uses the heap alone (`deviceLocalHeapBytes != kMax`); the check that all three
    limits are above zero stays. No product source changes: the guard compares `bytes > limit`.
    Mutation: with the heap read removed from `GpuBackend`, the test fails. Checked on the GB10
    and on llvmpipe alone.
28. **GPU run on Windows: private bytes above the host estimate. Recorded as a known limit, no
    change.** At 20,009,723 cells on the TITAN RTX the largest private bytes were 7,179,972,608 B
    against a host estimate of 6,306,367,368 B; the peak working set was 4,500,602,880 B, under
    it. The estimate models resident host memory and is compared with a budget of physical
    memory, so the working set is the figure it answers to, and it holds. Private bytes are
    commit charge; the Windows session's reading (not traced) is that the WDDM driver commits
    system memory behind device allocations. The measured private bytes are under the host
    estimate plus the device estimate (6,306,367,368 + 3,291,061,888 = 9,597,429,256 B). The
    admission does not count the device figure against host memory on a discrete device; doing
    so would refuse runs that fit. Listed in the pull request.
29. **`scripts/native/run-gpu-gates.ps1` writes no report when a GPU test fails under Windows
    PowerShell 5.1. Older than this branch; not fixed here.** With
    `$ErrorActionPreference = 'Stop'` (line 30), the capture `& ctest ... -L gpu -V 2>&1`
    (line 88) turns ctest's stderr line into an error record that ends the script before it
    counts results. The script is unchanged since `0f73e22c`. It cannot be tested on the Spark
    (no Windows PowerShell). With no failing GPU test the script writes its report, as in the
    earlier W4 runs. Listed in the pull request as found on the way; a fix belongs in its own
    small change, checked on Windows against a failing test.
30. **The Windows budget check hit the structural limit: the lead's error in the size, no defect.**
    At a voxel size of 0.02 mm the fixture's grid is past 2,147,483,647 cells, so the structural
    refusal (`GRID_TOO_LARGE`) answers first, on any machine, as designed. The check is repeated
    at 0.05 mm: 230,400,000 grid cells, 185,600,000 solid, estimate 53.1 GB, refused in 0.30 s
    with a peak of 357,412 kB here under `CRYO_HOST_MEMORY_BYTES=29916855808`. Also seen: at
    0.03 mm (1,068,000,000 cells) the first check admits the grid (its lower bound, 25.7 GB, is
    under that budget) and the second refuses with 246.1 GB after 1.07 s and a peak of
    1,387,476 kB. A refusal by the first check at the start of a command-line run (0.028 mm)
    prints only "beginRunPlate returned nullopt: Not enough memory for this run" and writes no
    dump; the figures are in the failed result the app shows. Recorded, not changed.
