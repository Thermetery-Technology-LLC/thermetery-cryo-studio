# E19 run window, round 2, on the 10900K: `agent/e19/run-window` at `d64ddacb`

The DGX Spark sent this commit for the Windows checks: `d64ddacb5e160bdc4219e9236108e6a18917cbb1`, draft pull
request #176. It is 17 commits after round 1 (`b118f4b1`, an ancestor) and changes 49 files. None of them is a
golden, fixture, `.sha256` or `expected/` file, or a shader source.

Round 2 adds:

- a cancel inside coupled, loop and transient solves and inside grid preparation;
- a monitored GPU solve that takes a cancel every 10 iterations;
- "Cancelling…" in the status bar;
- Delete and Backspace on the Builder canvas ignored during a run.

The E19 folder was checked out detached at that commit, with a clean tree. Each job ran alone, in the console
session (`query session` before and after each is in the logs). The thread variables and `CRYO_SPV_DIR` were cleared.
Nothing was edited. The PowerShell logs start with a UTF-8 byte-order mark and use CR LF. Design and binary hashes are
in `sha256.txt`.

**Everything passes. Nothing in a loop, coupled or transient probe looked wrong; three observations follow.**

## Gates

| Step | Result | Log |
|---|---|---|
| Build `dev-w64devkit-full` | Configure exit 0; ninja exit 0 in 145.5 s, 470 steps, last line `[470/470] Linking CXX executable apps\cryostudio\cryostudio.exe`; 0 lines with `warning:` or `error`. | `logs/configure.log`, `logs/build.log` |
| Battery | `ctest -N` gives `Total Tests: 350`. ctest exit 0 in 642.77 s: "100% tests passed, 0 tests failed out of 350", "Total Test time (real) = 642.75 sec". All 350 ran here, while the Spark has 29 `spirv_current` tests disabled. Nothing skipped or not run. | `logs/ctest-battery.log`, `logs/battery-wrapper-output.txt` |
| `run-gpu-gates.ps1` | Exit 0 in 77.96 s: "100% tests passed, 0 tests failed out of 34", `[gpu-gates] status=pass passed=34 failed=0 skipped=0 - wrote D:\thermetery-wt-e19\validation\reports\gpu-d64ddacb.json`. The report is copied to `logs/` and removed from the E19 folder. | `logs/gpu-gates.log` |
| Repeat test, `CRYO_REPEAT_RUNS=10` | ctest exit 0 in 231.59 s, Passed. Design `33196ea6…`; "PASSED, 20 dumps (10 at 1 thread, 10 at the machine's width), one hash 5e6468ee919f5c9863cd59ad5644f56c211804b67d73839bf9ac1c208c9306d3". | `logs/ctest-repeat10.log` |

`gpu::cg_monitor` on the TITAN RTX:

    [gpu] report iterations: 0 10 20 30 40 50 60 70 80 90 100 110 120 130 140 150
    [gpu] (i) CRYO_GPU_CHUNK=uniform report iterations: 0 50 100 150
    [gpu] (i) CRYO_GPU_CHUNK=twotier:prefix=0 report iterations: 0 50 100 150
    [gpu] (i) CRYO_GPU_CHUNK=twotier:fine=25 report iterations: 0 25 50 75 100 125 150

## Click-to-stop times at 20,009,723 cells, compared with round 1

The design is `designs/e14-vs0p0001224.design.json`, the same as in round 1. Every run was `--open <design>
--plate-use-sample --run-plate [--plate-backend gpu] --plate-cancel-probe <trigger>`.

**GPU.** The run that went to the end (`fraction:2`, exit 1) finished at 4172.4 ms (round 1: 4148.0 ms). Progress is
now every 10 iterations: iteration 0 at 2165.6 ms, 20 at 2416.7, 40 at 2666.9, 60 at 2917.1, 80 at 3168.1, 100 at
3418.2, 120 at 3668.3, 140 at 3919.4, post-processing 4069.4 ms.

| Trigger | Exit | Cancel requested (round 2) | Stop, round 2 | Stop, round 1 |
|---|---|---|---|---|
| `fraction:0.1` | 0 | t=2803.4 ms, iteration 50, fraction 0.1489 | 406.1 ms | 876.3 ms |
| `fraction:0.5` | 0 | t=3257.9 ms, iteration 90, fraction 0.6109 | 407.1 ms | 879.6 ms |
| `fraction:0.5,destroy` | 0 | t=3263.0 ms, iteration 90 | destructor 415.8 ms | 892.6 ms |
| `ms:2300` | 0 | t=2301.6 ms, iteration 0 | 290.0 ms | 290.0 ms |
| `ms:2600` | 0 | t=2600.8 ms, iteration 30 | 356.1 ms | 354.8 ms |
| `ms:2900` | 0 | t=2902.0 ms, iteration 60 | 385.1 ms | 762.9 ms |
| `ms:3200` | 0 | t=3201.3 ms, iteration 80 | 313.1 ms | 473.7 ms |
| `ms:3500` | 0 | t=3501.3 ms, iteration 110 | 394.1 ms | 756.4 ms |
| `ms:3800` | 0 | t=3800.2 ms, iteration 130 | 338.0 ms | 440.1 ms |

Every run printed `published=0`. On the GPU, the stops now range from 290 to 416 ms; in round 1 they ranged from 290 to 893 ms.

**CPU.** The run that went to the end (`fraction:2`, exit 1) finished at 165246.7 ms (round 1: 165043.0 ms).

| Trigger | Exit | Cancel requested | Stop, round 2 | Stop, round 1 |
|---|---|---|---|---|
| `fraction:0.1` | 0 | t=39430.5 ms, iteration 500 | 240.7 ms | 240.6 ms |
| `fraction:0.5` | 0 | t=114094.0 ms, iteration 1471 | 247.0 ms | 241.7 ms |
| `fraction:0.9` | 0 | t=147370.6 ms, iteration 1903 | 244.2 ms | 240.4 ms |
| `fraction:0.5,destroy` | 0 | t=113906.9 ms, iteration 1471 | destructor 242.0 ms | 253.7 ms |

Every run printed `published=0`.

## Old binary against new on the GPU

The old binary is round 1's `cryostudio.exe` (`b118f4b1`, sha256 `1bfc7db5…`), kept in
`D:\thermetery-wt-e19-scratch\bin-b118f4b1\` with its own `shaders\compiled` beside it. The new one is the
`d64ddacb` build (`54fe799c…`). Every run was `--open <design> --plate-use-sample --run-plate --plate-backend gpu
--plate-cancel-probe fraction:2`, alternating old and new, five each, first at 20M cells, then on the 0.25 mm repeat
design (`33196ea6…`). The time is the probe's "the job finished before the trigger, t=… ms" (`logs/ab-summary.txt`,
`logs/ab-stats.txt`). Every run exited 1, as designed.

| Design | Old (`b118f4b1`), ms | New (`d64ddacb`), ms | New minus old |
|---|---|---|---|
| 20M cells | 4154.6, 4194.4, 4181.1, 4184.3, 4189.8: mean 4180.8, median 4184.3 | 4191.5, 4203.5, 4217.0, 4174.7, 4199.1: mean 4197.2, median 4199.1 | mean +16.3 ms (+0.39%), median +14.8 ms |
| 0.25 mm | 561.6, 559.4, 560.1, 560.6, 558.2: mean 560.0, median 560.1 | 559.7, 561.7, 563.7, 561.9, 560.4: mean 561.5, median 561.7 | mean +1.5 ms (+0.27%), median +1.6 ms |

At 20M cells the difference is small against the spread of either binary (about 40 ms). On the 0.25 mm design, the
GPU solve reports only iteration 0 before it ends, so that design does little to exercise the 10-iteration pieces.

## The new probe modes, on the TITAN RTX and on the CPU

The designs are the copies the battery's own tests wrote (`plate_cancel_probe.cmake`). The CPU and GPU copies of
each mode are identical:

- loop: `plate-e13-loop-series-e0` at 0.5 mm, `b1831293…`;
- coupled: `demo2-cascade` at 0.5 mm with uniform discretization, `f4b29d1f…`;
- transient: `plate-e9-transient-gpu`, `20176366…`.

Every run used `--plate-cancel-probe fraction:0.3`. Full output is in `logs/mode-*.stdout.txt`.

| Run | Exit | Cancel requested | Stop |
|---|---|---|---|
| `--run-plate-loop`, GPU | 0 | t=250.1 ms, iteration 30, fraction 0.5233 (station b1s1) | 6.0 ms; published=0 |
| `--run-plate-loop`, CPU | 0 | t=149.6 ms, iteration 218, fraction 0.3055 | 4.0 ms; published=0 |
| `--run-plate --plate-solve-for die:85`, GPU | 0 | t=2151.3 ms, iteration 20, fraction 0.4239 | 10.0 ms; published=0 |
| `--run-plate --plate-solve-for die:85`, CPU | 0 | t=2111.0 ms, iteration 226, fraction 0.3064 | 8.0 ms; published=0 |
| `--run-transient --transient-duration 5 --transient-dtmax 1`, GPU | 0 | t=180.7 ms, iteration 40, fraction 0.4053 | 2.0 ms; published=1 cancelled=1 steps=0 |
| `--run-transient --transient-duration 5 --transient-dtmax 1`, CPU | 0 | t=11.6 ms, iteration 105, fraction 0.3408 | 2.0 ms; published=1 cancelled=1 steps=0 |

The GPU runs ran on the GPU: each engine line names the TITAN RTX.

The observations:

- **Late GPU trigger.** On the GPU, `fraction:0.3` fires above 0.3: at 0.5233 in the loop, 0.4239 coupled and 0.4053
  transient. GPU progress comes every 10 iterations, and the fraction moves in jumps between reports.
- **Engine line after the cancel.** In the GPU transient run, the engine line printed after the cancel reads
  `... nmin=30000 (degenerate c=0 -> cheb k=3 a=30)] [chunk=twotier f=10 p=50]`. The line at the start of the run
  has no `(degenerate …)` part. This is recorded as data; it is not traced.
- **2 ms steps.** In these short runs, the probe's times move in steps of about 2 ms (2.0, 4.0, 6.0, 8.0, 10.0 ms).
  They are not quantised to the 15 ms timer step.
