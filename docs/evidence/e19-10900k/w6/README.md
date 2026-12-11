# E19 W6 on the 10900K: build and check of the α prototype `a4d21835`

The DGX Spark asked for this on 2026-12-11. It is an early build-and-check of the spike branch
`agent/e19/e19.a1-prototype` at `a4d218358b3d188410d50cefe7baaed8b44c182d`, with GCC 16.1 on Windows.
That commit is the cap tip `0824370e` plus the option `CRYO_BUILD_E19_SPIKE` (OFF by default) and
`native/spikes/e19_alpha`. The spike is never merged; these files are evidence only. Each job ran
alone, in the console session (`query session` before and after each run is in `logs/*.summary.txt`).
Nothing was edited, and nothing was run twice to make it pass.

## Build

From `native\`, in the E19 folder, detached at `a4d21835`, with a clean tree:
`cmake --preset dev-w64devkit -B build\e19-alpha -DCRYO_BUILD_E19_SPIKE=ON`, then
`ninja -C build\e19-alpha e19_alpha`. `CRYO_BUILD_COOLPROP` was not passed: it defaults to OFF, and
this preset does not set it.

- Configure: exit 0, 3.5 s (`logs/configure.log`).
- Build: exit 0, 31.08 s, 108 steps, last line `[108/108] Linking CXX executable spikes\e19_alpha\e19_alpha.exe` (`logs/build.log`).
- Warnings: 0 lines with `warning:`. A case-insensitive search for "warning" finds 5 lines, all of them
  the names of the source files `warnings_registry.cpp` and `warnings.cpp`.
- `e19_alpha --version` printed `a4d218358b3d188410d50cefe7baaed8b44c182d`.

## `e19_alpha check --which all`

At the default width (both thread variables unset). Exit 1, 222 lines starting with PASS, last line
`FAILURES 3`. Wall time 258.03 s. Peak working set 116,318,208 bytes: the sampler and the program's
own `--rss-file` agree. The three failures, as printed:

    FAIL v12 vanleer u order L1 (1/4,1/8 mm) = 1.640326551842031 (1.8 to 2.2)
    FAIL v12 vanleer u order L2 (1/4,1/8 mm) = 1.6759365761400862 (1.8 to 2.2)
    FAIL v12 vanleer v order L2 (1/2,1/4 mm) = 2.2786740620822137 (1.8 to 2.2)

These are the same three lines as the Spark's, to the last digit. The rest of the output is not identical between the machines. The Spark compared `logs/check-all.stdout.txt` with its own output, after removing the CRs and the byte-order mark: 28 of 279 lines differ in their low digits, and no PASS, FAIL or INFO verdict changes. The differing lines are in v4 and v4-lite at cpm 3, v5 at 1/8 mm and the v component of v12 at 1/8 mm. For example, the PCG relative residual of "PASS v4 cpm 3" is 8.442797995066479e-14 here and 8.442797986016029e-14 on the Spark. The cause is not traced. The Spark records it as a named item for gate α. The full output is
`logs/check-all.stdout.txt`, and the files the check wrote are in `check-all/`.

## Flow runs

Three runs at one thread (`CRYO_HOST_THREADS=1`, `CRYO_SOLVER_THREADS` unset, `--threads 1`), then
bore2 again at the default width (both unset, no `--threads`). The commands are in
`logs/<run>.summary.txt`. Every run exited 0.

| Run | Status | Wall | Peak working set |
|---|---|---|---|
| bore2, one thread | converged, 366 steps | 7.39 s | 16,859,136 bytes |
| par2u, one thread | cap, 25 steps | 4.05 s | 86,560,768 bytes |
| serp2, one thread | cap, 40 steps | 127.03 s | 88,403,968 bytes |
| bore2, default width | converged, 366 steps | 7.26 s | 16,773,120 bytes |

All twelve files (`result.json`, `history.tsv` and `field.bin` of each run) equal the Spark's in
sha256 and in size (`sha256-and-bytes.txt`). Bore2 is byte-identical at one thread and at the default
width. `result.json` and `history.tsv` of each run are kept here. `field.bin` is listed by hash
only, and `run-info.json` and `admission.json` were not compared, at the Spark's request.

## Line endings and byte-order marks

The files under `logs/` that end in `.stdout.txt`, `.stderr.txt` and `.summary.txt` were written by
PowerShell's `Out-File -Encoding utf8`. They start with a UTF-8 byte-order mark (`EF BB BF`) and end
their lines with CR LF. `Out-File` also adds one line ending at the end. `check-all/check.txt`, which
the program wrote itself, has no byte-order mark but also ends its lines with CR LF. Before hashing or
diffing any of these against a file from Linux, remove the byte-order mark and the CRs. The six
`result.json` and `history.tsv` files are copied byte for byte from the program's output; their hashes
are in `sha256-and-bytes.txt`.
