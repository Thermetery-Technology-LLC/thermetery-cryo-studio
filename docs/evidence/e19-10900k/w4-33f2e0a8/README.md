# E19 W4 on the 10900K, round 3: the cap branch at `33f2e0a8`

The DGX Spark sent this commit as the fix of the `gpu::cg_buffer_guard` test from round 2:
`agent/e19/cap-default-voxel-caps` at `33f2e0a866126ce12d2f32a6e73e4a8478d38321`. It is `aea8909a` plus one
commit that changes one file, `native/libs/conduction/tests/gpu_cg_buffer_guard_test.cpp` (5 lines added, 2
removed). `git ls-remote` showed that SHA on origin. The E19 folder was checked out detached at it, with a clean
tree. Each job ran alone, in the console session (`query session` before and after each is in the logs). The
thread variables were cleared. Nothing was edited. The PowerShell logs start with a UTF-8 byte-order mark and use
CR LF.

**Everything passes on this machine.**

| Step | Result | Log |
|---|---|---|
| Build `dev-w64devkit-full` | Configure exit 0; ninja exit 0 in 9.31 s, 26 steps, incremental on the round-2 build of `aea8909a`; 0 lines with `warning:` or `error`. | `logs/configure.log`, `logs/build.log` |
| Battery | `ctest -N` gives `Total Tests: 326`. ctest exit 0 in 595.95 s: "100% tests passed, 0 tests failed out of 326", "Total Test time (real) = 595.93 sec". Nothing skipped or not run. | `logs/ctest-battery.log`, `logs/battery-wrapper-output.txt` |
| The 14 named tests, `-V` | ctest exit 0 in 17.57 s; 14 of 14 pass. `gpu::cg_buffer_guard` passes. The six fallback tests print the same lines as in round 2. | `logs/ctest-named-v.log` |
| Repeat test, `CRYO_REPEAT_RUNS=10` | ctest exit 0 in 229.71 s, Passed. Design sha256 `33196ea65b962ebce7fece93d1437e3b0009566801867d342818b1726dc76b44`; "PASSED, 20 dumps (10 at 1 thread, 10 at the machine's width), one hash 5e6468ee919f5c9863cd59ad5644f56c211804b67d73839bf9ac1c208c9306d3". | `logs/ctest-repeat10.log` |
| `run-gpu-gates.ps1 -BuildDir native\build\dev-w64devkit-full` | Exit 0 in 68.04 s: `[gpu-gates] status=pass passed=27 failed=0 skipped=0 - wrote D:\thermetery-wt-e19\validation\reports\gpu-33f2e0a8.json`. The report is copied to `logs/gpu-33f2e0a8.json` and removed from the E19 folder. | `logs/gpu-gates.log` |
| Budget check at 0.05 mm, CPU | See below. | `logs/e14-budget-0p05mm.*`, `e14-budget-0p05mm.json` |

`gpu::cg_buffer_guard` prints the same limits line as in round 2:

    [gpu] limits: maxStorageBufferRange 4294967295, maxMemoryAllocationSize 18446744073709551615, largest device-local heap 25433210880, unified 0

The report `gpu-33f2e0a8.json` has status `pass`, device `NVIDIA TITAN RTX`, 27 tests with 27 passed,
`ctestExit` 0, and perf `msPerIter` 0.5655 (gate 2) at 500000 cells.

With no failing GPU test, the gate script writes its report. Round 2's report-less exit happens only when a GPU
test fails under Windows PowerShell 5.1. That defect stays, as the Spark ruled: it is older than this branch and
is listed in its pull request #175.

## Budget check at 0.05 mm

`e14-vs0p00005.design.json` is `native/tests/fixtures/plate-e14-die-region.design.json` with only
`"voxelSize": 0.001` changed to `0.00005`. The run was `cryostudio --open <copy> --plate-use-sample --run-plate
--cpu-threads 0 --dump-plate-json <out>`, with `CRYO_HOST_MEMORY_BYTES` not set, so the machine read its memory
itself.

- Exit 1 in 0.47 s; peak working set 392,781,824 bytes.
- stdout `plate-e2e: run-plate ok=0 Tmax nan K Rjc nan K/W 0 iters`; stderr `plate-e2e: FAIL — solve degraded
  (ok=0 critical=1 channels expected=0 present=0)`.
- The dump has `error: Not enough memory for this run`, a grid of 0 × 0 × 0, and the critical warning
  `HOST_MEMORY_EXCEEDED`:

      This run needs about 53.1 GB of memory (230400000 grid cells, 185600000 solid); this machine can give one run 29.9 GB. Use a coarser voxel size or Adaptive meshing.

That is the Spark's expected text, word for word. Windows reports `TotalVisibleMemorySize` 33,389,348 KiB, that
is 34,190,692,352 bytes. Less one eighth, that gives 29,916,855,808 bytes, or 29.9 GB.
