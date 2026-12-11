# E19 W4 on the i9-10900K: the cap branch on Windows (2026-12-11)

Runbook `268ff53365549ccc4fea9ad851435f6c0b7fd41d`, step W4, plus the requests of the DGX Spark
worker for W5. The machine and toolchain are as in `../README.md` (i9-10900K, downclocked; TITAN RTX,
driver 621.24; GCC 16.1.0). Every value is this session's own. The only other process was PID 10160
(the owner-accepted app from the wave-30 checkout). `query session` before and after the GPU runs
always printed `>console Administrator 1 Active`.

## Tree

`git ls-remote --heads origin agent/e19/cap-default-voxel-caps` printed
`0824370e682e3b52a1d90b979a89302b69cd7948`. `git checkout --detach` at that SHA; `git log -1` gives
the same SHA, "Guard the caps' path into the void check and name the proof run's output (E19 cap
review)". There are two commits on the base `546ef465` (`806afb31`, `0824370e`). `git diff --stat`
lists 19 files and no golden, `.sha256` file or fixture.

## Build and tests

| Item | Result | Log |
|---|---|---|
| Build (incremental, the W1 folder) | exit 0, 234.8 s (the log ends at `[736/737]`), no `warning:` line | `logs/build.log` |
| `ctest -N` | "Total Tests: 313" (W1: 312; the new test is `cryostudio::plate_repeat_large`) | |
| Runbook `-R "voxelize\|voxel_advisor\|plate_panel_model\|app_state\|e16_defaults\|golden" -V` | 15 of 15 passed, 151.47 s; `plate::singlephase_golden_test` "byte-match (699169 bytes)"; `cryostudio::e16_defaults` 135.37 s | `logs/ctest-named.log` |
| `app::cold_plate_state`, `cryostudio::region_editor_model` | both passed (0.77 s, 0.09 s) | `logs/ctest-extra.log` |
| Battery | exit 8, "99% tests passed, 1 tests failed out of 313", "Total Test time (real) = 592.83 sec"; nothing skipped or not run | `logs/ctest-cap.log` |
| The one failure | `cryostudio::crash_dump`, 16 `LEAK` lines, the same failure as W1 (the base has no 1A.11 fix); filtered dump 31074 bytes, flags 0x1028; control dump 107896 bytes, flags 0x1060 | `logs/ctest-cap.log` |
| Failure set against W1 | the same, by name | |
| `cryostudio::plate_repeat_large` in the battery (N = 5) | passed, 117.60 s | `logs/ctest-cap.log` |
| GPU gate script | exit 0, 58.28 s, `status=pass passed=20 failed=0 skipped=0`, `gpu-0824370e.json` | `logs/gpu-gates.log` |

## The committed repeat test, 10 + 10 (`logs/ctest-repeat10.log`)

`CRYO_REPEAT_RUNS=10 ctest -R "^cryostudio::plate_repeat_large$" -V`: exit 0, passed in 249.81 s.

- "proof run under maxSolidCells 600000: exit 1, 0 s"
- "PASSED, 20 dumps (10 at 1 thread, 10 at the machine's width), one hash
  5e6468ee919f5c9863cd59ad5644f56c211804b67d73839bf9ac1c208c9306d3". That is the hash the DGX Spark
  reported for its run.
- Runs at one thread took 13 to 19 s; runs at the machine's width took 9 to 10 s.
- The test prints design sha256 `7dd24f40a0965cc49af8b309a82907b84df6250375faa8e216ac986ede9fc448`,
  where the Spark prints `33196ea6…`. The design CMake writes on this machine
  (`repeat-0p25mm.design.as-written.json`) has CRLF line endings (84 CR bytes), although the fixture
  in the checkout is LF (`eol=lf`, no CR). With the CR bytes removed it hashes to
  `33196ea65b962ebce7fece93d1437e3b0009566801867d342818b1726dc76b44`, and as JSON it equals
  `probe-0p25mm-nokeys.design.json`. The dumps are the same on both machines, so only the printed
  design hash depends on the platform.

## W2 repeated with the cap binary (`dump-sha256.txt`, `logs/w2-repeat-times.txt`)

The runbook's W2 commands: ten runs at one thread, then ten at the default width.

| Design | sha256 | Hash groups | Times |
|---|---|---|---|
| W2 probe with the two cap keys | `2321181329e2bcb6…` | one, `288ddbd04d7b98205cfb30587c05d4779c1375321b9d0b693feed0bc00f97a83`, 20 of 20, the same as W2 at the base | 1 thread 13.09 to 15.95 s, default 9.49 to 9.66 s |
| The same without the cap keys (`probe-0p25mm-nokeys.design.json`) | `896d18d70f781171e6a7e65b9ef86f26fcd6b39ca9c7fdbbc090c0c7502daa63` | one, `5e6468ee919f5c9863cd59ad5644f56c211804b67d73839bf9ac1c208c9306d3`, 20 of 20 | 1 thread 13.15 to 13.93 s, default 9.48 to 9.64 s |

The no-keys dump (37,259,663 bytes) is byte-equal to the keys dump (37,259,712 bytes) once the
texts `"maxSolidCells":5000000,` and `"maxTotalCells":10000000,` are removed from the latter. No stop
rule was hit.

## Near the new cap: 0.175 mm (for the owner's number, runbook 10.10)

The design is `probe-0p175mm.design.json` (sha256
`b66464456592d2b519e2e16695515dd712d6af61692968b35552a0fe4069eb6e`): the die-region fixture at
0.175 mm with no cap keys. The command is `cryostudio.exe --open <design> --plate-use-sample
--run-plate --cpu-threads 0 [--plate-backend gpu] --dump-plate-json <out>`, with the thread
variables cleared. Grid 343 × 343 × 58: 6,823,642 total cells, of which 4,732,838 are solid (the sum
of `result.solid`). The defaults admit it without any override.

| Run | Exit | Line | Wall | Peak working set | Dump sha256 |
|---|---|---|---|---|---|
| CPU, first | 0 | `plate-e2e: run-plate ok=1 Tmax 293.53 K Rjc 0.1040 K/W 1474 iters` | 41.82 s | not read | `d84ff266bcc4a13164f370aebb700c2527c71de8d8b7251c66b2895514cdae08` |
| CPU, second | 0 | the same | 41.60 s | 1,017,393,152 bytes (sampled every 100 ms; largest private bytes seen 919,179,264) | the same |
| GPU (`--plate-backend gpu`) | 0 | `plate-e2e: run-plate ok=1 Tmax 293.53 K Rjc 0.1040 K/W 100 iters` | 3.89 s | 1,686,122,496 bytes (largest private bytes seen 2,498,179,072) | `c21d2fe84a9bb3a2f279731f4453f2ff9db17994834e47ef5b099c3830112455` |

The GPU run did not fall back to the CPU. A fallback in this path prints `plate-e2e: SKIP — <reason>`
and exits 125 (`plate_e2e_cli.cpp`), and the output has no such line. The iteration count (100,
against 1474 on the CPU) and the field also differ from the CPU run. CPU against GPU: `T_{max}`
293.5287721917328 K against 293.52879688694225 K, and the largest `|T_{CPU} - T_{GPU}|` over the
field is 1.526e-04 K. The wall times include start-up, voxelization and the dump write of each
process.
