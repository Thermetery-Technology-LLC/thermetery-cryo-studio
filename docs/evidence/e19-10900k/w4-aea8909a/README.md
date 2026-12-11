# E19 W4 on the 10900K, round 2: the no-cap branch at `aea8909a`

The DGX Spark sent this commit after the owner's W5 answers of 2026-12-11: `agent/e19/cap-default-voxel-caps`
at `aea8909abdc9e7c9941942878b7d789b38d6bff4`. It has no default cell cap, admits a run against host memory,
and guards the Uniform GPU buffers with a CPU fallback. The E19 folder was checked out detached at that commit,
with a clean tree. Each job ran alone, in the console session (`query session` before and after each is in the
logs). The thread variables were cleared. Nothing was edited, and no failure was worked around.

The logs written by PowerShell (`Out-File -Encoding utf8`) start with a UTF-8 byte-order mark and use CR LF.

## Result in short

- The build is clean.
- The battery has one failure: `gpu::cg_buffer_guard`. It failed twice, the same way each time; the cause is in
  the test.
- The repeat test passes, with one hash for 20 dumps.
- The GPU gate script exits 1 twice and writes no report. That is a defect in the script that was already there;
  this failure exposes it.
- The 20M-cell runs agree with the Spark. The GPU run's largest private bytes are above the model's host estimate.
- The budget run is refused as "Voxel grid too large", not by the memory check, because 0.02 mm is past the
  structural ceiling.

## 1. Build

`cmake --preset dev-w64devkit-full` exited 0 and `ninja -C build\dev-w64devkit-full` exited 0, in 249.14 s together
(`logs/configure.log`, `logs/build.log`). The last line is `[780/780] Linking CXX executable apps\cryostudio\cryostudio.exe`.
There are 0 lines with `warning:` and 0 lines with `error`.

## 2. Battery

`ctest --test-dir build\dev-w64devkit-full --output-on-failure` (`logs/ctest-battery.log`, `logs/battery-wrapper-output.txt`)
gave:

- `ctest -N` last line `Total Tests: 326`;
- ctest exit 8 in 598.24 s of wall time;
- "99% tests passed, 1 tests failed out of 326";
- "Total Test time (real) = 598.19 sec".

The one failure is `#66 gpu::cg_buffer_guard`. Nothing was skipped or not run. `cryostudio::crash_dump`, which failed
in round 1, now passes.

## 3. The named tests

`ctest -V -R` on the 14 names, in 17.61 s, gave ctest exit 8 (`logs/ctest-named-v.log`). This was the second run of
`gpu::cg_buffer_guard`. 13 tests pass:

- `cpu::memory_model`, `app::host_memory`, `app::host_memory_environment`, `plate::host_memory_admission`;
- `cryostudio::run_plate_host_memory`, `cryostudio::run_transient_host_memory`, `cryostudio::solver_thread`;
- the six GPU fallback tests.

On the TITAN RTX, a discrete card, the six fallback tests print:

| Test | Line |
|---|---|
| `gpu::plate_gpu_fallback_skip` | `-- plate_gpu_fallback_skip (plate): exit 125 after the solve, dump equal to the cpu dump (f6ebfce2ef85cb3eec12a3d0d6a93a56e8f63b05f3a85571a3e673753597394c)` |
| `gpu::plate_loop_gpu_fallback_skip` | `-- plate_gpu_fallback_skip (loop): exit 125 after the solve, dump equal to the cpu dump (43c38881cc227567cff04e32006c643dab1f566cbe6f1b1941be0e3a2d40397f)` |
| `gpu::plate_gpu_fallback_degraded` | `-- plate_gpu_fallback_skip (degraded): exit 1, FAIL before the SKIP` |
| `gpu::plate_loop_gpu_fallback_degraded` | `-- plate_gpu_fallback_skip (degraded-loop): exit 1, FAIL before the SKIP` |
| `gpu::transient_gpu_fallback_skip` | `-- transient_gpu_fallback_skip (skip): exit 125 after the march, dump equal to the cpu dump (23f1e93958f256d1b72cedebe43dcabce1eaa37c0958c6f3a0acff90f0012402); control exit 0` |
| `gpu::transient_gpu_fallback_dumpfail` | `-- transient_gpu_fallback_skip (dumpfail): exit 1, FAIL before the SKIP` |

`gpu::cg_buffer_guard` printed the same lines on both runs:

    [gpu] device=NVIDIA TITAN RTX (vendorID 0x10de, deviceID 0x1e02, timestamps yes)
    [gpu] limits: maxStorageBufferRange 4294967295, maxMemoryAllocationSize 18446744073709551615, largest device-local heap 25433210880, unified 0
    FAIL: the allocation size and the heap are read from the device, not left at 'no limit'

This driver (621.24) reports `maxMemoryAllocationSize` as `0xffffffffffffffff`; `vulkaninfo` shows the same. The
test's check at `gpu_cg_buffer_guard_test.cpp:132` treats `UINT64_MAX` as "not read". The Spark agrees the defect is
in the test and will fix it in the test alone. Every other check in the test passed.

## 4. Repeat test

`CRYO_REPEAT_RUNS=10 ctest -V -R "^cryostudio::plate_repeat_large$"`: ctest exit 0, 232.22 s, Passed
(`logs/ctest-repeat10.log`). It printed `design ... sha256 33196ea65b962ebce7fece93d1437e3b0009566801867d342818b1726dc76b44`,
equal to the Spark's. At `0824370e` the hash differed here because of CR LF. It also printed "PASSED, 20 dumps
(10 at 1 thread, 10 at the machine's width), one hash 5e6468ee919f5c9863cd59ad5644f56c211804b67d73839bf9ac1c208c9306d3".

## 5. GPU gate script

`scripts/native/run-gpu-gates.ps1 -BuildDir native\build\dev-w64devkit-full`, run from Windows PowerShell
5.1.19041.1682, exited 1 twice: 67.81 s the first time and 67.39 s the second (`logs/gpu-gates.log`,
`logs/gpu-gates-run2.log`). Neither run wrote a JSON report, so there is no status and no report path. The script
stops at line 88 with "ctest.exe : Errors while running CTest".

The script sets `$ErrorActionPreference = 'Stop'` (line 30) and captures `& ctest ... -L gpu -V 2>&1` (line 88). In
Windows PowerShell 5.1, ctest's stderr line becomes an error record, and that ends the script before it counts the
results or writes the report. ctest writes that line whenever a GPU test fails, so every failing gpu test ends the
script the same way, without a report. The script is unchanged since `0f73e22c`, so the defect was already there;
`gpu::cg_buffer_guard` exposes it. The script was not run any other way. The gpu-labelled tests themselves ran in the
battery, where `gpu::cg_buffer_guard` is the only failure.

## 6. About 20 million cells

`e14-vs0p0001224.design.json` is `native/tests/fixtures/plate-e14-die-region.design.json` with only
`"voxelSize": 0.001` changed to `0.0001224`, and no cap keys. Both runs used `--plate-use-sample --run-plate
--cpu-threads 0`; the GPU run added `--plate-backend gpu`. Memory was sampled every 100 ms (`logs/run-cryo-sampled.ps1`).

| Run | Exit | Line | Wall | Peak working set | Largest private bytes | Model estimate (host) |
|---|---|---|---|---|---|---|
| CPU | 0 | `ok=1 Tmax 293.43 K Rjc 0.1034 K/W 2133 iters` | 172.08 s | 2,901,516,288 | 3,266,584,576 | 4,028,778,376 |
| GPU | 0 | `ok=1 Tmax 293.43 K Rjc 0.1034 K/W 150 iters` | 10.99 s | 4,500,602,880 | 7,179,972,608 | 6,306,367,368 |

Both runs have grid 491 × 491 × 83, 20,009,723 cells in all and 13,599,360 solid, as expected. The largest
`|T_{CPU} - T_{GPU}|` is 0.0001678466796875 K (`logs/e14-20m-compare.txt`); the Spark reported 0.000168. The dump
sha256s are in `sha256.txt`.

The GPU run's largest private bytes (7,179,972,608) are above the model's host estimate for the GPU path
(6,306,367,368), by 873,605,264 bytes. Its peak working set (4,500,602,880) is below the estimate. At 0.175 mm in
round 1 the GPU run had the same pattern: private bytes 2,498,179,072 against a working set of 1,686,122,496. On
this Windows driver, private bytes seem to include memory the driver commits for the device. That is a reading,
not traced.

## 7. Budget

`e14-vs0p00002.design.json` is the same fixture with `voxelSize` 0.00002.

- As given (`--open <copy> --run-plate --dump-plate-json <out>`): exit 1 in 0.13 s, stderr `plate-e2e:
  beginRunPlate returned nullopt (no mesh or engine busy; pass --plate-use-sample)`. The fixture has no mesh of its
  own.
- With `--plate-use-sample` added: exit 1 in 0.12 s, stdout `plate-e2e: run-plate ok=0 Tmax nan K Rjc nan K/W 0 iters`,
  stderr `plate-e2e: FAIL — solve degraded (ok=0 critical=1 channels expected=0 present=0)`. The dump has
  `error: Voxel grid too large`, the warning `GRID_TOO_LARGE` (critical), and a grid of 0 × 0 × 0
  (`logs/e14-budget-refusal.txt`, `e14-budget-0p02mm-sample.json`).

This run was refused before any grid was built, but not by the memory check. At 0.02 mm the grid would be about
3005 × 3005 × 508, about 4.59e9 cells. That is above `MAX_STRUCTURAL_CELLS` = 2,147,483,647. `memoryStageARefusal`
(`libs/plate/src/simulate_prep.hpp`) returns early past that ceiling and leaves the refusal to `voxelize`, which says
"Voxel grid too large". So "Not enough memory for this run" and the machine's figure of 29.9 GB were not seen. A
voxel size that is past the budget but under the ceiling would show them. I did not choose one myself.
