## What this changes

The owner asked on 2026-12-11 for a pop-up window during a run with a real (not placebo) progress bar and a button to cancel. Rounds 1 and 2 of that work are on this branch.

- **Run window.** While a run is going, a modal window shows the kind of run, the stage, a bar, a detail line ("Iteration 491 · residual 9.9e-04 · target 1e-06") and a Cancel button. It opens when a run is still going after 0.5 s.
- **Everything shown is measured.** The conduction engine now reports each iteration (CPU) or each chunk of iterations (GPU). The bar's value is `max(k/maxIt, ln(r0/min r)/ln(r0/tol))` of the solve in progress: it cannot move backwards, and no clock or animation feeds it. A run with several solves shows "Solve 3 · 63%" and restarts the bar per solve. A run whose number of solves is not known in advance shows the stage and the detail line without a bar.
- **Cancel stops the work.** A click stops a CPU solve within one iteration and a GPU solve within 10 iterations, in plate, coupled, loop and transient runs alike, and it stops voxelization and cavity classification. The worker then frees the memory the run held. The design and the previous result are untouched; the status bar says "Cancelling…" until the run has stopped and then "Run cancelled."
- **No placebo bar is left.** The cycling bars of the Plate Lab view, the Loop card and the transient panel are removed, and the status bar no longer shows a percentage. The app has one `ProgressBar` call, behind a helper that clamps a measured fraction; a test fails if another is added.
- **Keys during a run.** Ctrl+N, Ctrl+O, Ctrl+Z, Ctrl+Y, and Delete and Backspace in the Workshop and on the Builder canvas, are ignored while a run is tracked. Escape does not cancel.
- **A headless cancel probe.** `--plate-cancel-probe fraction:<f> | note:<text> | ms:<n> [,destroy]` with `--run-plate`, `--run-plate-loop` or `--run-transient` starts the run on the worker thread, cancels it at the trigger and prints the time from the request to the stop. It exists so both machines can measure click-to-stop times without a mouse. Exit 0 means the job stopped (a plate, loop or coupled job published nothing; a march kept only the steps it had finished); 1 means it did not; 125 means a GPU run was not on the GPU.

An uncancelled run is unchanged: no golden, fixture, pin or `.sha256` file is edited and the engine version is not bumped.

## What the window covers

| Run kind | The window shows | Cancel stops |
|---|---|---|
| Plate, Uniform, CPU or GPU, one solve | stage, bar, detail line | within one iteration (CPU) or 10 iterations (GPU) |
| Plate with several solves (closures, solve-for) | stage, detail line; a bar per solve where the count is known | within one iteration or 10 iterations of the solve in progress |
| Plate, Adaptive | stage (pass marks), no bar | at the engine's existing polls |
| Loop, coupled | stage; a bar and detail line for the solve in progress | inside the solve in progress |
| Transient march | bar = step k of N | inside the seed or step solve in progress; the finished steps are kept |
| Sweep | bar = settled points of N | a plate point as a plate run; a cycle point finishes in the background, as before |
| Run cycle | no window, as before | n/a |

Voxelization and cavity classification take the cancel too. Between two solves of one run the window shows the stage alone, and a coupled or loop run no longer shows "Done" before it has ended.

Round 2 is the 17 commits after `b118f4b1`. Every commit has had an independent review. The review of the last three (`22ccc3c6`, `952d9433`, `d64ddacb`) came after the push and found them sound, with the two minor points listed first under Known limits.

## Measured: from the click to the stop

On the DGX Spark (aarch64, 20 cores, NVIDIA GB10), with the cancel probe on the build of `d64ddacb`, one run at a time on a quiet machine. "Stop" is the moment the worker has dropped the job and freed its memory. Round 1's figures (the build of `b118f4b1`) are in brackets.

Plate run, the sample plate as a Uniform grid:

| Grid cells | Engine | Whole run | Cancel during the solve | Cancel during voxelization; cavity classification | App closed during the solve |
|---|---|---|---|---|---|
| 20,009,723 | CPU, 20 threads | 55.3 s | 0.38 to 0.41 s, 3 clicks [0.35 to 0.42 s] | 0.01 s; 0.03 s [0.16 s; 0.08 s] | 0.41 s [0.36 s] |
| 20,009,723 | GB10 | 6.7 s | 0.44 to 0.72 s, 9 clicks [0.46 to 1.87 s] | 0.01 s; 0.03 s [0.17 s; 0.08 s] | 0.81 s [1.96 s] |
| 39,720,096 | CPU, 20 threads | 143.8 s | 0.69 to 0.75 s, 3 clicks [0.69 to 0.83 s] | 0.01 s; 0.07 s [0.29 s; 0.17 s] | 0.81 s [0.83 s] |
| 39,720,096 | GB10 | 13.3 s | 1.05 to 1.46 s, 9 clicks [1.33 to 3.77 s] | 0.02 s; 0.07 s [0.30 s; 0.17 s] | 1.54 s [3.83 s] |

Coupled, loop and transient runs, the sample plate on a 0.175 mm grid, six clicks spread over each run:

| Run | Engine | Whole run | Cancel during a solve | App closed during a solve |
|---|---|---|---|---|
| Transient march, 5 steps | CPU | 32.0 s | 0.03 to 0.07 s | 0.13 s |
| Transient march, 5 steps | GB10 | 3.0 s | 0.06 to 0.14 s | 0.28 s |
| Loop of two plates | CPU | 26.9 s | 0.14 s | 0.14 s |
| Loop of two plates | GB10 | 3.5 s | 0.12 to 0.22 s | 0.35 s |
| Coupled solve-for, more than a dozen solves | CPU | 159.5 s | 0.08 to 0.09 s | 0.10 s |
| Coupled solve-for, more than a dozen solves | GB10 | 11.0 s | 0.08 to 0.17 s | 0.22 s |

Before round 2 a cancel in these runs waited for the solve in progress to end: on the CPU here about 4 to 8 s per time step, 13 s per loop station and 8 to 10 s per coupled solve. A cancelled march keeps the steps it had finished (0 to 5 in these runs).

Measured by the Windows session on the i9-10900K with a TITAN RTX (its report at `d64ddacb`, the plate design at 20,009,723 grid cells; round 1 in brackets):

| Engine | Whole run | Cancel during the solve | App closed during the solve |
|---|---|---|---|
| CPU, 20 threads | 165.2 s | 0.24 to 0.25 s, 3 clicks [0.24 s] | 0.24 s [0.25 s] |
| TITAN RTX | 4.2 s | 0.29 to 0.41 s, 8 clicks [0.29 to 0.88 s] | 0.42 s [0.89 s] |

Its loop, coupled and transient probes on the tests' small designs stopped in 2 to 10 ms on both engines.

- **CPU.** The engine notices the cancel within one iteration (25 ms and 50 ms at these sizes). Most of the stop time is the release of the run's memory: in the real window at 39.7 million cells (round 1's build) the app's resident memory went from 5.34 GB before the click to 0.55 GB 0.9 s after it.
- **GPU.** A cancel is taken every 10 iterations, which is about 0.29 s at 20 million cells and 0.59 s at 40 million on the GB10. The rest of the stop time is the release of host and device memory.
- **What the 10-iteration cancel points cost a run that is not cancelled.** Round-1 binary against round-2 binary, alternately, five runs each: on the GB10 6.71 s before and 6.66 s after at 20 million cells, and 0.81 s both before and after on a 0.25 mm grid; on the TITAN RTX (the Windows session's report) 4.181 s before and 4.197 s after at 20 million cells, a difference of 0.4% that is inside the spread of either binary.
- **Real window** (round 1's build, CPU, 39.7 million cells, the window rendered by llvmpipe): the click turns the button into a disabled "Cancelling…", the window closes when the worker has stopped, and the status bar says "Run cancelled."

## What it stacks on

This branch sits on `agent/e19/cap-default-voxel-caps` (#175), which removes the default voxel caps. This pull request targets that branch so its diff shows only the run window; it carries one merge of #175's tip.

## Gates

On the DGX Spark at `d64ddacb5e160bdc4219e9236108e6a18917cbb1` (round 2):

- Whole battery: 350 tests registered, 321 run, 0 failed (29 `spirv_current` tests are disabled).
- `ctest -L gpu` on the GB10: 34 of 34 passed. `gpu::cg_monitor` also passes on llvmpipe alone and reports at iterations 0, 10, 20 and so on to 150.
- No numeric change: 40 repeat dumps of the 0.25 mm probe (20 with the cap keys, 20 without, at 1 thread and at the machine's width) give one hash per set, byte-equal to the dumps taken before this change. `cryostudio::plate_repeat_large` at 10 + 10 runs passed.
- GPU guard runs of #175 repeated: same exit codes and the same dump hashes.
- mingw cross build, fresh: 999 of 999 targets, only the 6 known `-Wstringop-overflow` warnings.
- The diff of fixtures, goldens, `.sha256` files, `validation/`, `docs/`, `src/`, `.github/`, `types.hpp` and `app_state.hpp` against #175's tip is empty, and no existing guard script is changed.

On Windows (i9-10900K, TITAN RTX, GCC 16.1 with `-Werror`), the Windows session's report at `d64ddacb5e160bdc4219e9236108e6a18917cbb1` (it passed round 1 at `b118f4b1` as well):

- Build: exit 0, 470 of 470 steps, 0 warnings.
- Whole battery: 350 of 350 tests passed (no test is disabled there).
- `scripts/native/run-gpu-gates.ps1`: status pass, 34 of 34 on the TITAN RTX. `gpu::cg_monitor` reports at iterations 0, 10, 20 and so on to 150.
- `cryostudio::plate_repeat_large` at 10 + 10 runs passed, with the same design hash and the same dump hash as before this change.

The Windows evidence is on the branch `agent/e19/10900k-evidence`.

## Contract headers

- `conduction.hpp`: `SolveIteration`, `SolveMonitor`, `SolveCancelled` and `ConductionBackend::setSolveMonitor` (a default that does nothing). Additions only.
- Round 2, additions only: `voxelize.hpp` and `channels/label.hpp` gain a trailing `cancelled` parameter with a default; `simulate.hpp` gains the constant `kDoneProgressNote`; `conduction.hpp`, `transient.hpp`, `coupled.hpp` and `plate_loop.hpp` change in comments only.
- `plate_panels.hpp`: a comment only. The handoff document's rule asks for a row in a kickoff's contract-header table for this; no E19 kickoff exists on this tree, so the row is owed.
- `types.hpp` and `app_state.hpp` are unchanged.

## Known limits

- **A GPU solve that falls back to the CPU in mid-solve** is counted as a second solve, so a single-solve run then shows "Solve 2 · NN%" and loses its bar at post-processing. Found by reading; not reproduced.
- **A coupled run with an Adaptive grid** shows "Cycle-coupled adaptive pool complete" between its probe solves while the search is still going. Found by reading; whether the window can start such a run was not traced.
- **A cancel during a CoolProp table build** waits for the build.
- **After a cancelled Adaptive GPU run** the Adaptive executor's own arena (up to 512 MiB) is not freed until the next run.
- **A Cancel in the instant after a run finished** discards the result and says "Run cancelled.", but the engine keeps what it keeps after a finished run.
- **In the 0.5 s before the window opens** the app is not blocked, so an edit with the mouse is still possible; the run works on its own copy of the input, as before.
- **GPU cancel points.** With `CRYO_GPU_CHUNK=uniform` the chunks stay 50 iterations long, so the cancel points are 50 apart there. The extra submits of the 10-iteration points cost an uncancelled run nothing visible on the GB10 and about 0.4% on the TITAN RTX at 20 million cells (see the measurements).
- **Cancel inside voxelization.** In the column pass only the calling thread's block polls the cancel, so a cancel can wait for the other blocks when that block finishes early. The test for that path is statistical (8 attempts, at least half must show no finished worker block).
- **Late preparation stages.** A cancel while the wetted surfaces are detected or the heat loads are applied waits for that stage: up to 0.09 s and 0.45 s at 40 million cells.
- **Engine line.** Once the GPU arena has been built for a small grid, the engine line carries a note about a degenerate Chebyshev setting. It is the same after a completed run, and it is not cleared when the arena is released.
- **Tests that are text pins, not behaviour tests:** the Workshop and Builder key blocks and the status bar's feed (no test target compiles those views), and `plate::single_solve_note_pin`. The shell's lines in `window_app.cpp` that feed the window model have no test at all. The model they feed is tested.
- **The probe** cannot tell that an Adaptive GPU run fell back to the CPU, and with `,destroy` it cannot confirm the engine after the fact.
- **Not seen in the real window:** Loop, Prepare, Transient and Sweep runs, a GPU run, and the several-solves overlay. They are covered by the model's tests only.

## Documents

The app's README (`native/apps/cryostudio/README.md`) is up to date with round 2. Nothing under `docs/` is edited yet; the owner allowed those edits on 2026-12-12 and they follow in a later commit. Stale or incomplete until then:

- `docs/design/e3-native-parity.md` line 28 says indeterminate progress is an ImGui cycling bar. No cycling bar is left.
- `docs/design/e16-ui-adaptation.md` line 97 says the solver thread records the absence of mid-solve cancellation.
- `docs/user/getting-started.md` line 14 does not mention the run window; the status bar no longer shows a percentage.
- `docs/design/e17-e18-windows-handoff.md`: the flag list has no `--plate-cancel-probe` entry.

https://claude.ai/code/session_018moSiNogCnuGGqZd1kzH7K
