# E19 run window, round 1, on the 10900K: `agent/e19/run-window` at `b118f4b1`

The DGX Spark sent this commit for the Windows checks: `b118f4b1c4a4799e2a382b7c5f3aa695b63bd4d0`, draft pull
request #176. It adds a run window with a measured progress bar and a Cancel, as the owner asked on 2026-12-11. It
is 17 commits on the cap branch at `33f2e0a8`, which `git merge-base --is-ancestor` confirms, and changes 41 files.
None of them is a golden, fixture, `.sha256` or `expected/` file.

The E19 folder was checked out detached at that commit, with a clean tree. Each job ran alone, in the console
session (`query session` before and after each is in the logs). The thread variables were cleared. Nothing was
edited. The PowerShell logs start with a UTF-8 byte-order mark and use CR LF.

**Everything passes. Every cancel stops the run and publishes nothing.**

## Gates

| Step | Result | Log |
|---|---|---|
| Build `dev-w64devkit-full` | Configure exit 0; ninja exit 0 in 133.18 s, 443 steps, last line `[443/443] Linking CXX executable apps\cryostudio\cryostudio_e16_defaults_test.exe`; 0 lines with `warning:` or `error`. `plate_e2e_cli.cpp` (its own `extern "C"` `timeBeginPeriod`/`timeEndPeriod`) compiles with GCC 16.1, and `cryostudio.exe` links with `winmm`. | `logs/configure.log`, `logs/build.log` |
| Battery | `ctest -N` gives `Total Tests: 340`. ctest exit 0 in 623.88 s: "100% tests passed, 0 tests failed out of 340", "Total Test time (real) = 623.86 sec". Nothing skipped or not run, the 14 new tests included. | `logs/ctest-battery.log`, `logs/battery-wrapper-output.txt` |
| `run-gpu-gates.ps1 -BuildDir native\build\dev-w64devkit-full` | Exit 0 in 73.75 s: "100% tests passed, 0 tests failed out of 31", `[gpu-gates] status=pass passed=31 failed=0 skipped=0 - wrote D:\thermetery-wt-e19\validation\reports\gpu-b118f4b1.json`. The report is copied to `logs/gpu-b118f4b1.json` and removed from the E19 folder. | `logs/gpu-gates.log` |
| Repeat test, `CRYO_REPEAT_RUNS=10` | ctest exit 0 in 230.31 s, Passed. Design sha256 `33196ea65b962ebce7fece93d1437e3b0009566801867d342818b1726dc76b44`; "PASSED, 20 dumps (10 at 1 thread, 10 at the machine's width), one hash 5e6468ee919f5c9863cd59ad5644f56c211804b67d73839bf9ac1c208c9306d3". Both hashes are the same as at `33f2e0a8`. | `logs/ctest-repeat10.log` |

The three GPU tests that had run only on the GB10 pass on the TITAN RTX, a discrete card. Their output is in
`logs/gpu-gates.log`:

- `gpu::solver_thread_cancel`: passed in 0.25 s.
- `gpu::plate_cancel_probe`: `-- plate_cancel_probe (gpu, fraction:0.01): plate-probe: stopped after 42.0 ms;
  published=0`. The cancel was requested at iteration 20, with fraction 0.0849.
- `gpu::plate_cancel_probe_fallback` (`CRYO_HOST_MEMORY_BYTES=805306368`): `-- plate_cancel_probe (fallback,
  fraction:0.3): plate-probe: stopped after 29.0 ms; published=0, exit 125`. The engine line shows the GPU path
  refused and the run on the CPU: "gpu solve fell back to cpu: the GPU path needs 742653952 bytes of host memory
  beyond the CPU path; 271335424 bytes are left for this run".

`gpu::cg_monitor` prints `[gpu] report iterations: 0 0 0 10 20 30 40 50 100 150`.

## Click-to-stop times

The design is `e14-vs0p0001224.design.json`: `native/tests/fixtures/plate-e14-die-region.design.json` with only
`voxelSize` changed to 0.0001224, as in round 2 (20,009,723 cells). Every run was `cryostudio.exe --open <design>
--plate-use-sample --run-plate [--plate-backend gpu] --plate-cancel-probe <trigger>`. The program prints its own
times. The wall time and memory come from the sampling wrapper (`logs/run-cryo-sampled.ps1`). Each run's full
output is in `logs/<run>.stdout.txt`.

**CPU** (engine `cpu (20 threads)`). Timeline of the run that went to the end (`fraction:2`):

- voxelizing from 2.0 ms;
- classifying voids 102.0 ms;
- detecting wetted surfaces 220.0 ms;
- applying heat loads 236.0 ms;
- solving conduction (CG) 367.5 ms;
- first iteration 926.5 ms;
- post-processing 164,931.1 ms;
- done 164,971.1 ms;
- finished at 165,043.0 ms.

| Trigger | Exit | Cancel requested | Stop |
|---|---|---|---|
| `fraction:2` | 1 | none: "the job finished before the trigger, t=165043.0 ms; published=1" | n/a |
| `fraction:0.1` | 0 | t=39488.9 ms, iteration 500, fraction 0.1000 | stopped after 240.6 ms; published=0 |
| `fraction:0.5` | 0 | t=114646.0 ms, iteration 1471, fraction 0.5006 | stopped after 241.7 ms; published=0 |
| `fraction:0.9` | 0 | t=147338.2 ms, iteration 1903, fraction 0.9000 | stopped after 240.4 ms; published=0 |
| `fraction:0.5,destroy` | 0 | destroy requested t=114120.4 ms, iteration 1471, fraction 0.5006 | destructor returned after 253.7 ms |

**GPU** (engine `gpu — NVIDIA TITAN RTX [... chunk=twotier f=10 p=50]`). Timeline of the run that went to the end:

- voxelizing 153.2 ms;
- classifying voids 255.2 ms;
- detecting wetted surfaces 380.0 ms;
- applying heat loads 395.2 ms;
- solving conduction (CG) 523.2 ms;
- iteration 0 at 2155.4 ms;
- iteration 20 at 2405.5 ms;
- iteration 40 at 2655.7 ms;
- iteration 50 at 2906.2 ms;
- iteration 100 at 3344.5 ms;
- iteration 150 at 3937.0 ms;
- post-processing 4047.0 ms;
- done 4084.0 ms;
- finished at 4148.0 ms.

The six `ms:` triggers are spaced evenly between iteration 0 and post-processing.

| Trigger | Exit | Cancel requested | Stop |
|---|---|---|---|
| `fraction:2` | 1 | none: "the job finished before the trigger, t=4148.0 ms; published=1" | n/a |
| `fraction:0.1` | 0 | t=2773.5 ms, iteration 50, fraction 0.1489 | stopped after 876.3 ms; published=0 |
| `fraction:0.5` | 0 | t=3361.0 ms, iteration 100, fraction 0.7349 | stopped after 879.6 ms; published=0 |
| `fraction:0.5,destroy` | 0 | destroy requested t=3377.0 ms, iteration 100, fraction 0.7349 | destructor returned after 892.6 ms |
| `ms:2300` | 0 | t=2301.7 ms, iteration 0 | stopped after 290.0 ms; published=0 |
| `ms:2600` | 0 | t=2600.5 ms, iteration 30, fraction 0.0060 | stopped after 354.8 ms; published=0 |
| `ms:2900` | 0 | t=2900.1 ms, iteration 50, fraction 0.1489 | stopped after 762.9 ms; published=0 |
| `ms:3200` | 0 | t=3201.0 ms, iteration 50, fraction 0.1489 | stopped after 473.7 ms; published=0 |
| `ms:3500` | 0 | t=3500.6 ms, iteration 100, fraction 0.7349 | stopped after 756.4 ms; published=0 |
| `ms:3800` | 0 | t=3801.4 ms, iteration 100, fraction 0.7349 | stopped after 440.1 ms; published=0 |

**Timer resolution.** The times do not look quantised to about 15 ms:

- the `ms:` triggers fire 0.1 to 1.7 ms after their target;
- the GPU stop times take values such as 290.0, 354.8, 440.1 and 473.7 ms;
- the three CPU stops are 240.4, 240.6 and 241.7 ms.

The 1 ms timer that `timeBeginPeriod(1)` asks for appears to be in effect.

**Memory.**

| Runs | Peak working set | Largest private bytes |
|---|---|---|
| CPU cancelled runs | about 2.58 GB | about 2.61 GB |
| CPU run to the end | 2,897,960,960 bytes | 2,774,507,520 bytes |
| GPU runs | about 4.50 GB | 6.72 to 7.01 GB |
