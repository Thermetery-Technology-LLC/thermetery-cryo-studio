## What this changes

The owner asked on 2026-12-11 for a pop-up window during a run with a real (not placebo) progress bar and a button to cancel. This is round 1 of that work.

- **Run window.** While a run is going, a modal window shows the kind of run, the stage, a bar, a detail line ("Iteration 491 · residual 9.9e-04 · target 1e-06") and a Cancel button. It opens when a run is still going after 0.5 s.
- **Everything shown is measured.** The conduction engine now reports each iteration (CPU) or each chunk of iterations (GPU). The bar's value is `max(k/maxIt, ln(r0/min r)/ln(r0/tol))` of the solve in progress: it cannot move backwards, and no clock or animation feeds it. A run with several solves shows "Solve 3 · 63%" and restarts the bar per solve. A run whose number of solves is not known in advance shows the stage and the detail line without a bar.
- **Cancel stops the solve.** A click stops a CPU solve within one iteration and a GPU solve at the next chunk boundary. The worker then frees the memory the run held. The design and the previous result are untouched, and the status bar says "Run cancelled."
- **No placebo bar is left.** The cycling bars of the Plate Lab view, the Loop card and the transient panel are removed, and the status bar no longer shows a percentage. The app has one `ProgressBar` call, behind a helper that clamps a measured fraction; a test fails if another is added.
- **Keys during a run.** Ctrl+N, Ctrl+O, Ctrl+Z, Ctrl+Y and the Workshop's Delete and Backspace are ignored while a run is tracked. Escape does not cancel.
- **A headless cancel probe.** `--plate-cancel-probe fraction:<f> | note:<text> | ms:<n> [,destroy]` on the plate command line starts a run on the worker thread, cancels it at the trigger and prints the time from the request to the stop. It exists so both machines can measure click-to-stop times without a mouse. Exit 0 means the job stopped and published nothing; 1 means it did not; 125 means a GPU run was not on the GPU.

An uncancelled run is unchanged: no golden, fixture, pin or `.sha256` file is edited and the engine version is not bumped.

## What round 1 covers

| Run kind | The window shows | Cancel stops |
|---|---|---|
| Plate, Uniform, CPU or GPU, one solve | stage, bar, detail line | within one iteration (CPU) or one chunk (GPU) |
| Plate with several solves (closures, solve-for) | stage, detail line; a bar per solve where the count is known | within one iteration or chunk of the solve in progress |
| Plate, Adaptive | stage (pass marks), no bar | at the engine's existing polls |
| Loop, coupled | stage, no bar | between stations or probes, as before |
| Transient march | bar = step k of N | after the step in progress, as before |
| Sweep | bar = settled points of N | a plate point as a plate run; a cycle point finishes in the background, as before |
| Run cycle | no window, as before | n/a |

Round 2 adds the cancel inside coupled, loop and transient solves and inside grid preparation.

## Measured: from the click to the stop

On the DGX Spark (aarch64, 20 cores, NVIDIA GB10), with the cancel probe on the build of `b118f4b1`, the sample plate as a Uniform grid, one run at a time. "Stop" is the moment the worker has dropped the job and freed its memory.

| Grid cells | Engine | Whole run | Cancel during the solve | Cancel during preparation | App closed during the solve |
|---|---|---|---|---|---|
| 20,009,723 | CPU, 20 threads | 54.9 s (2,133 iterations) | 0.35 to 0.42 s (3 runs) | 0.05 to 0.21 s (4 runs) | 0.36 s |
| 20,009,723 | GB10 | 7.1 s (150 iterations) | 0.46 to 1.87 s (8 runs) | 0.04 to 0.21 s (4 runs) | 1.96 s |
| 39,720,096 | CPU, 20 threads | 143.7 s (2,834 iterations) | 0.69 to 0.83 s (3 runs) | 0.10 to 0.43 s (4 runs) | 0.83 s |
| 39,720,096 | GB10 | 13.2 s (150 iterations) | 1.33 to 3.77 s (8 runs) | 0.10 to 0.45 s (4 runs) | 3.83 s |

Measured by the Windows session on the i9-10900K with a TITAN RTX (its report, same commit, the same design at 20,009,723 grid cells):

| Engine | Whole run | Cancel during the solve | App closed during the solve |
|---|---|---|---|
| CPU, 20 threads | 165.0 s | 0.24 s (3 runs) | 0.25 s |
| TITAN RTX | 4.1 s | 0.29 to 0.88 s (8 runs) | 0.89 s |

- **CPU.** The engine notices the cancel within one iteration (25 ms and 50 ms at these sizes). Most of the stop time is the release of the run's memory: in the real window at 39.7 million cells the app's resident memory went from 5.34 GB before the click to 0.55 GB 0.9 s after it.
- **GPU.** A chunk of up to 50 iterations cannot be interrupted once it is submitted, so the stop time depends on where in a chunk the click lands; the range above is from clicks at eight different points. Round 2 looks at shortening this.
- **Real window** (CPU, 39.7 million cells, the window rendered by llvmpipe): the click turns the button into a disabled "Cancelling…", the window closes when the worker has stopped, and the status bar says "Run cancelled."

## What it stacks on

This branch sits on `agent/e19/cap-default-voxel-caps` (#175), which removes the default voxel caps. This pull request targets that branch so its diff shows only the run window; it carries one merge of #175's tip.

## Gates

On the DGX Spark at `b118f4b1c4a4799e2a382b7c5f3aa695b63bd4d0`:

- Whole battery: 340 tests registered, 311 run, 0 failed (29 `spirv_current` tests are disabled).
- `ctest -L gpu` on the GB10: 31 of 31 passed.
- No numeric change: 40 repeat dumps of the 0.25 mm probe (20 with the cap keys, 20 without, at 1 thread and at the machine's width) give one hash per set, byte-equal to the dumps taken before this change. `cryostudio::plate_repeat_large` at 10 + 10 runs passed.
- GPU guard runs of #175 repeated: same exit codes and the same dump hashes.
- mingw cross build, fresh: 995 of 995 targets, only the 6 known `-Wstringop-overflow` warnings.
- The diff of fixtures, goldens, `.sha256` files, `validation/`, `docs/`, `src/`, `.github/`, `types.hpp` and `app_state.hpp` against #175's tip is empty, and no existing guard script is changed.

On Windows (i9-10900K, TITAN RTX, GCC 16.1 with `-Werror`), the Windows session's report at `b118f4b1c4a4799e2a382b7c5f3aa695b63bd4d0`:

- Build: exit 0, 443 of 443 steps, 0 warnings.
- Whole battery: 340 of 340 tests passed, the 14 new ones included.
- `scripts/native/run-gpu-gates.ps1`: status pass, 31 of 31 on the TITAN RTX. The three GPU tests that had only run on the GB10 pass on a discrete card.
- `cryostudio::plate_repeat_large` at 10 + 10 runs passed, with the same design hash and the same dump hash as before this change.

The Windows evidence is on the branch `agent/e19/10900k-evidence`.

## Contract headers

- `conduction.hpp`: `SolveIteration`, `SolveMonitor`, `SolveCancelled` and `ConductionBackend::setSolveMonitor` (a default that does nothing). Additions only.
- `plate_panels.hpp`: a comment only. The handoff document's rule asks for a row in a kickoff's contract-header table for this; no E19 kickoff exists on this tree, so the row is owed.
- `types.hpp` and `app_state.hpp` are unchanged.

## Known limits

- **Preparation is not interruptible yet.** A Cancel during voxelization or cavity classification takes effect when that phase ends. Round 2 adds polls inside them.
- **A cancel during a CoolProp table build** waits for the build.
- **After a cancelled Adaptive GPU run** the Adaptive executor's own arena is not freed until the next run.
- **A Cancel in the instant after a run finished** discards the result and says "Run cancelled.", but the engine keeps what it keeps after a finished run.
- **In the 0.5 s before the window opens** the app is not blocked, so an edit (mouse, or Delete in the Builder) is still possible; the run works on its own copy of the input, as before.
- **Tests that are text pins, not behaviour tests:** the Workshop key block (no test target compiles that view), and the shell's lines in `window_app.cpp` that feed the window model have no test at all. The model they feed is tested.
- **The probe** cannot tell that an Adaptive GPU run fell back to the CPU, and with `,destroy` it cannot confirm the engine after the fact.
- **Status bar while stopping.** For the moment the window says "Cancelling…", the status bar already says "engine ready".
- **Not seen in the real window:** Loop, Prepare, Transient and Sweep runs, a GPU run, and the several-solves overlay. They are covered by the model's tests only.

## Documents

No document is edited here. Edits under `docs/` wait for the owner; the app's README is brought up to date in round 2. Stale or incomplete until then:

- `docs/design/e3-native-parity.md` line 28 says indeterminate progress is an ImGui cycling bar. No cycling bar is left.
- `docs/design/e16-ui-adaptation.md` line 97 says the solver thread records the absence of mid-solve cancellation.
- `docs/user/getting-started.md` line 14 does not mention the run window; the status bar no longer shows a percentage.
- `native/apps/cryostudio/README.md`: "The shortcuts work in every view" does not say they are ignored during a run, and the scripting table does not list `--plate-cancel-probe`.
- `docs/design/e17-e18-windows-handoff.md`: the flag list has no `--plate-cancel-probe` entry.

https://claude.ai/code/session_018moSiNogCnuGGqZd1kzH7K
