## What this changes

The owner ruled on 2026-12-11 that there is no default voxel cell cap any more: a run is refused only when the machine cannot hold it.

- **No default cap.** `MAX_TOTAL_CELLS` and `MAX_SOLID_CELLS` are gone. The only fixed limit left is the structural one (2,147,483,647 cells, the index width).
- **A design's own cap keys are still honoured.** `maxTotalCells` and `maxSolidCells` in a design file refuse as before, and they are answered before the memory check, so the same file reads the same on every machine.
- **Memory admission.** Before a Uniform run builds its grid, and again after it, the engine compares an estimate of the run's memory with this machine's budget. The budget is the physical memory the operating system reports, minus the larger of 2 GiB and one eighth of it. A run past the budget is refused with "Not enough memory for this run" and the code `HOST_MEMORY_EXCEEDED`, naming the need and the budget.
- **GPU guard.** The Uniform GPU path checks its buffers against the device's limits (largest storage buffer, largest allocation, device heap, host headroom) before it allocates. Past a limit it falls back to the CPU and says why.
- **A fallback is not GPU evidence.** `--plate-backend gpu` runs of the plate and transient command lines exit 125 (skip) after a fallback, and a failed gate still exits 1.
- **Out of memory is caught.** A failed allocation during a run is reported as `HOST_MEMORY_EXCEEDED` instead of ending the app.
- **Work on the UI thread stays bounded.** Checks that run while editing (the cavity check, the placement preview, the Sweep window's refusal) stop at 10,000,000 grid cells and are finished when the run starts.
- **Plate Lab.** A cap field is shown only for a design that carries the key, with "Remove cap". The voxel advisor shows the estimated memory of a run.

No numeric result changes: no golden, fixture, pin or `.sha256` file is edited and the engine version is not bumped.

## Estimate against measurement

The estimate is 64 MiB + 24 B per grid cell + 256 B per solid cell on the CPU path; the GPU path adds 512 MiB + 128 B per unknown of host memory, plus its device buffers.

Measured on the DGX Spark (aarch64, 128 GiB unified memory, NVIDIA GB10) with the build of `f3ae4652` (1 GB is 1,000,000,000 bytes):

| Run | Grid cells | Solid cells | Peak resident memory | Estimate | Wall time |
|---|---|---|---|---|---|
| CPU | 20,009,723 | 13,599,360 | 3.01 GB | 4.03 GB | 1 min 0 s |
| GB10 | 20,009,723 | 13,599,360 | 4.73 GB | 6.31 GB (host) | 11 s |
| CPU | 39,720,096 | 27,288,556 | 5.95 GB | 8.01 GB | 2 min 34 s |
| GB10 | 39,720,096 | 27,288,556 | 9.21 GB | 12.04 GB (host) | 23 s |

The estimate is 1.31 to 1.35 times the measured peak in these four runs. CPU and GB10 temperatures differ by at most 0.00017 K.

Measured by the Windows session on the i9-10900K with a TITAN RTX (its report, build of `aea8909a`, same design at 20,009,723 grid cells):

| Run | Peak working set | Largest private bytes | Estimate | Wall time |
|---|---|---|---|---|
| CPU | 2.90 GB | 3.27 GB | 4.03 GB | 2 min 52 s |
| TITAN RTX | 4.50 GB | 7.18 GB | 6.31 GB (host) | 11 s |

CPU and TITAN RTX temperatures differ by at most 0.00017 K. The GPU run's private bytes are above the host estimate; see the known limits.

## What it stacks on

This branch sits on `agent/e17/wave30`, which sits on `preview/plate-lab-redesign` (#174) and `release/e17-e18-preview-20261127` (#173). Until those merge, the diff against `main` shows their commits too. The commits of this change are the 24 after `agent/e17/wave30`.

## Gates

On the DGX Spark at `33f2e0a866126ce12d2f32a6e73e4a8478d38321`:

- Whole battery: 326 tests registered, 297 run, 0 failed (29 `spirv_current` tests are disabled).
- `ctest -L gpu` on the GB10: 27 of 27 passed.
- Repeat dumps of the 0.25 mm probe: 20 with the cap keys and 20 without, at 1 thread and at the machine's width. One hash in each set, byte-equal to the dumps taken before this change. `cryostudio::plate_repeat_large` at 10 + 10 runs passed.
- GPU guard: on llvmpipe a 0.175 mm grid falls back (buffer `GF` needs 227,176,224 B; the device allows 134,217,728 B per storage buffer), the run exits 125 and its dump is byte-equal to the CPU dump. On the GB10 the same grid runs on the GPU.
- mingw cross build: 973 of 973 targets, only the 6 known `-Wstringop-overflow` warnings.
- The diff of fixtures, goldens, `.sha256` files, `validation/`, `docs/`, `src/` and `.github/` against the merge base of this change is empty.

On Windows (i9-10900K, TITAN RTX, GCC 16.1 with `-Werror`), the Windows session's report at `33f2e0a866126ce12d2f32a6e73e4a8478d38321`:

- Build: exit 0, 0 warnings (780 of 780 targets in the full build one commit earlier).
- Whole battery: 326 of 326 tests passed.
- The six GPU fallback tests pass on the TITAN RTX, a discrete card (they had only run on the GB10 before).
- `cryostudio::plate_repeat_large` at 10 + 10 runs passed, with the same design hash and the same dump hash as the Spark.
- `scripts/native/run-gpu-gates.ps1`: status pass, 27 of 27 on the TITAN RTX.
- Memory refusal: a 0.05 mm grid (230,400,000 cells) is refused in under a second with "This run needs about 53.1 GB of memory (230400000 grid cells, 185600000 solid); this machine can give one run 29.9 GB." Windows reports 34,190,692,352 B of physical memory as visible (the installed modules total 34,359,738,368 B), so the budget it read is the visible memory minus one eighth.

One commit earlier (`aea8909a`) the Windows battery had one failure, `gpu::cg_buffer_guard`. It was a defect of the test: the TITAN's driver reports an unlimited `maxMemoryAllocationSize`, and the test took that value to mean the limit had not been read. The tip commit fixes the test; no product source changes.

The Windows evidence is on the branch `agent/e19/10900k-evidence`.

## Known limits

- A machine with 2 GiB of memory or less has a budget of 0, so every Uniform run is refused there.
- A time march is charged its whole frame budget (512 MiB by default), even when it keeps fewer frames.
- A cap key that can only be checked once the grid is built (`maxSolidCells`; a `maxTotalCells` between the grid before and after a source-body augmentation) may be answered by the memory refusal first on a small machine.
- The previous run's retained backend memory is released only after the next run's preparation, so the two overlap for that time.
- After a GPU fallback the skip reads the backend's last solve only: a run whose early solves fell back and whose last solve ran on the GPU is not skipped.
- Past the structural limit the voxel advisor still shows the saturated cell count beside the limit line.
- A dump whose write fails only at close is not reported as a failure (older than this branch).
- On Windows with a discrete GPU, the process's private bytes (its commit charge) can be above the host estimate: 7.18 GB against 6.31 GB at 20 million cells, while the working set (4.50 GB) is under it. The estimate models resident memory against a budget of physical memory. The Windows session's reading, not traced, is that the driver commits system memory behind device allocations; the measured figure is under the host estimate plus the device estimate (9.60 GB).
- A run refused by the first memory check at the start of a command-line run prints the refusal's title only and writes no dump.

## Found on the way

`scripts/native/run-gpu-gates.ps1` writes no JSON report when a GPU test fails under Windows PowerShell 5.1: with `$ErrorActionPreference = 'Stop'`, capturing ctest's output with `2>&1` turns its stderr line into an error that ends the script. It is older than this branch and is not changed here. It showed at `aea8909a`, where one GPU test failed; with every GPU test passing the script writes its report.

## Documents

Nothing under `docs/` is edited here; that waits for the owner. Stale until then: `docs/PLAN-v2.md` and `docs/RELEASE-NOTES.md` (they describe the old caps), and the user-guide lines that name the caps.

https://claude.ai/code/session_018moSiNogCnuGGqZd1kzH7K
