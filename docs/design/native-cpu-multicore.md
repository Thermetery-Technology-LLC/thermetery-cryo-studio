# Native CPU multicore optimization

This first pass reduces CPU solver synchronization and memory traffic, reuses scratch storage,
and exposes a CPU thread setting. It targets useful solver throughput on the 32-core/64-thread
workstation; using every logical processor is not itself a performance goal.

## Dependency review snapshot

The open PRs were reviewed as a dependency stack on 2026-10-14. The implementation starts from
the pinned PR #70 head, so comparisons include the same source-body and loop features.

| PR | Reviewed head | Relevant effect |
| --- | --- | --- |
| [#67](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/pull/67) | `2363f0d54541bc020e7c01b2a7b90dd1b661f7fe` | Linux/arm64 native build support; preserve portable C++20 code and existing floating-point settings. |
| [#68](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/pull/68) | `62bbab1f50aade3b0c800b434f031635e016fbb6` | Source-body geometry enlarges the solid domain and changes realistic workload sizes. |
| [#69](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/pull/69) | `2f5f2e590e4388dd757b1c98bacdb07186fe57bf` | Per-cell materials and in-matrix contact interfaces add the per-face operator. |
| [#70](https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio/pull/70) | `4b9a45e22b2484c56441b0f589549542ad11e0e6` | Loops of plates add repeated station solves, ordered coolant propagation, flow splitting, and cancellation. |

PR #69 adds `Gf`, six doubles per active cell (48 bytes), and `diagScalar`, one double per active
cell (8 bytes). A material field or interface enables this representation for the whole active
domain. The stencil consequently reads additional conductances, so scalar-only timings cannot
describe every source-body workload. `diagScalar` is assembled for GPU preconditioners and is
unused by CPU Jacobi. GPU fine kernels use the true diagonal; their preconditioners keep the
scalar-family diagonal.

The scalar and per-face arithmetic remain separate. `G * degree` is not interchangeable with
six ordered additions of equal conductances under the byte contract. Interface updates remain
serial in input order and write the same computed conductance to both half-faces. Conductances,
diagonals, and transient mass are values rebuilt for each solve, even when topology is reused.

PR #70 does not make naive branch parallelism safe. Stations within a branch propagate coolant
state in order. Branch evaluation also shares a conduction backend with mutable solver/GPU
state, progress, cancellation, and ordered result aggregation. This pass retains that execution
order and improves the solver used by each station. Independent branch execution would require
an explicit backend ownership and scheduling design.

## Implementation

An ordinary nonterminating CPU CG iteration now uses three pool dispatches:

1. Compute the scalar or per-face stencil and the `p dot q` partials together.
2. Update `x` and `r`, form Jacobi `z`, and compute independent `r dot r` and `r dot z` partials.
3. Update the search direction `p`.

The fused reductions keep the same 256 contiguous blocks, ascending summation within each
block, and fixed combine tree. Each stencil row keeps its original face order. The second pass
also computes scratch `z` on the terminating iteration; convergence, returned fields, residual
history, breakdown checks, and iteration accounting keep their existing meaning. No
preconditioner change is included.

`CpuWorkspace` retains `x/r/z/p/q` capacity in the CPU backend under its existing solve mutex.
Each solve assigns the explicit initial guess and overwrites scratch values before reading them;
capacity reuse does not introduce an implicit warm start. Standalone and GPU fallback calls
retain local workspace ownership. Pools are retained at their effective width and replaced when
that width changes.

Pool shutdown explicitly stops, wakes, and joins workers while the job slot and atomics remain
alive, including partial-construction unwinding. The worker vector is also declared last so it
is destroyed before shared state. These changes repair a lifetime hazard; they do not establish
the cause of previously observed numerical repeatability failures.

## Thread selection

The effective CPU solver width follows this precedence:

1. A positive per-call `solve(..., threadCount)` override.
2. A positive backend/session default, including `--cpu-threads N` or the Plate Lab field.
3. A valid positive `CRYO_SOLVER_THREADS` process default, latched on first use.
4. Automatic sizing: start from `ceil(activeCells / 32768)`, round down to a power of two
   for balanced fixed-block reductions, and cap at `min(available logical processors, 32)`.
   If that hardware cap is reached, retain its full width. An unavailable hardware count
   resolves to one. This selects 16 workers at 500k/600k active cells and 32 at 4M on the
   64-thread reference workstation after fusion.

The CLI/session setting accepts integers from 0 through 256; zero uses the process default or
automatic sizing. Malformed or missing CLI values exit with status 2. Invalid environment values
fall back to automatic sizing. These are execution settings and are not saved in design files.
`CRYO_HOST_THREADS` still controls separate host preprocessing work.

The windowed setting applies on the next plate, coupled, loop, transient, or scrub job. An
injected backend keeps its caller-owned settings. GPU creation and solve failures receive the
configured CPU fallback width. Headless plate/loop/transient paths propagate the same setting;
the transient command retains its one-thread reference march and default four-thread replay,
with a positive CLI setting replacing the replay width.

## Invariants and validation gates

- Preserve CPU field and residual-history bytes across thread counts, repeated calls, pool
  replacement, and changing problem sizes. Include explicit 32/64-thread cases for both scalar
  and per-face operators, alongside existing smaller widths.
- Preserve fixed reduction shape, floating-point contraction settings, scalar/per-face branch
  selection, topology/value separation, corruption checks, and all solver failure paths.
- Exercise pool startup, immediate shutdown, mixed-size generations, and workless workers;
  every scheduled element must complete exactly once before dispatch returns.
- Check thread-budget boundaries and precedence, strict CLI parsing, next-job setting changes,
  and the existing application, transient, loop, source-body, and GPU compatibility gates.
- Compare the optimized executable with the pinned PR #70 baseline at the same explicit
  widths. Thread-count replay alone cannot prove equivalence to the previous implementation.

The earlier audit at commit `58eeba1` reported CPU repeatability differences at 32/64 threads
and a GPU coupled-repeatability test failure. Those observations remain a separate validation
caveat until reproduced and explained. Passing the gates above would establish their tested
scope, not a diagnosis of those earlier failures.

## Benchmark protocol

The audit binaries, CSV files, and logs live outside the repository in its `optimization/`
directory. The portable fixed-work harness is checked in as `native/bench/cpu_scaling.cpp`;
`cpu_scaling_bench` is excluded from default builds and is not a ctest. Build it explicitly from
the repository root after configuring the native tree:

```powershell
cmake --build native/build/dev-w64devkit --target cpu_scaling_bench
$env:CRYO_HOST_THREADS = '8'
Remove-Item Env:CRYO_SOLVER_THREADS -ErrorAction SilentlyContinue
native/build/dev-w64devkit/cpu_scaling_bench.exe scalar 32 100 100 50 100 3
native/build/dev-w64devkit/cpu_scaling_bench.exe perface 32 200 200 100 100 3
```

Use the corresponding build path and omit `.exe` on Linux. Arguments are
`scalar|perface THREADS NX NY NZ ITERATIONS REPEATS`; threads must be positive (1 through 256),
the grid is capped at 32 million cells, iterations at one million, and repeats at one thousand.
The harness assembles once, retains a pool, warms it with two iterations, then times the existing
`solveAssembled(A, problem, pool)` overload with local scratch per call, matching the audit's
fixed-work path. It reports wall/process CPU time, iterations, residual, and a field hash;
`ok=0` at the requested limit is expected with zero tolerance. It does not measure DRAM traffic
or retained-backend workspace benefits.

Compile the same harness against the untouched PR #70 baseline and optimized library builds with
the same compiler, flags, feature configuration, fixture construction, and hardware. Pin both
to the PR #70 dependency snapshot above; comparing against the earlier audit revision would
mix feature changes with optimization effects.

Run the binaries sequentially, holding host preprocessing at `CRYO_HOST_THREADS=8` and clearing
`CRYO_SOLVER_THREADS`. Use scalar and per-face cases at 500,000 and 4,000,000 active cells, widths
1/8/16/32/64, a warm-up, and three measured samples of 100 fixed iterations. Add 16,000,000-cell
scalar cases at 32/64 threads and complete converged backend solves at automatic and explicit
widths. Keep fixed-work timing separate from assembly, convergence, and retained-workspace
benefits in complete repeated solves.

Record wall time, process CPU time, iterations, residual, result hashes, and peak working set.
Check field/history bytes across widths and between builds independently of timing. Summarize
medians and retain raw samples and errors. Estimated array-stream GB/s is a useful-data model,
not a measurement of physical DRAM traffic; cache reuse, write allocation, validation, and
setup/scatter need explicit treatment. Without memory-controller counters, do not claim
measured DRAM saturation.

## Workstation results (2026-10-14 to 2026-10-15)

Reference machine: Ryzen Threadripper 3970X, 32 cores / 64 logical processors, 32 GiB
quad-channel DDR4-3600, RTX 5080, Windows 11 Enterprise, Balanced power plan, NVIDIA 617.14.
Both builds use the same w64devkit GCC 16.1.0, Release library settings, strict FP contraction
policy, GPU/CoolProp configuration, and PR #70 snapshot. No compiler or test suite ran during
the performance sweeps. These are synthetic slab measurements, not a promise for every design.

The following fixed-work entries are medians of three solves of 100 iterations. Pool startup
and assembly are outside the interval; scratch allocation and field scatter remain inside.

| Operator | Active cells | Workers | PR #70 (ms) | Optimized (ms) | Speedup |
| --- | ---: | ---: | ---: | ---: | ---: |
| Scalar | 500,000 | 16 | 124.9 | 85.0 | 1.47x |
| Scalar | 500,000 | 64 | 293.4 | 140.5 | 2.09x |
| Scalar | 4,000,000 | 32 | 977.6 | 780.9 | 1.25x |
| Per-face | 500,000 | 16 | 174.0 | 127.8 | 1.36x |
| Per-face | 4,000,000 | 32 | 1217.2 | 1056.2 | 1.15x |
| Scalar | 16,000,000 | 32 | 4187.0 | 3374.0 | 1.24x |

A separate final automatic-setting comparison includes assembly, the retained backend's
scratch/pool behavior, and convergence to `1e-8`. Each entry is the median of three consecutive
solves on one backend, including its first cold call. The final automatic policy selects 16
workers here; the old default selected all 64. Scalar iteration counts stayed 332 and per-face
counts stayed 331; output hashes and reported residuals agree across builds for these samples.

| Operator | Active cells | PR #70 automatic (ms) | Optimized automatic (ms) | Speedup |
| --- | ---: | ---: | ---: | ---: |
| Scalar | 500,000 | 979.3 | 265.3 | 3.69x |
| Per-face | 500,000 | 1019.6 | 405.3 | 2.52x |

This combined gain includes a better default width; the fixed-width table isolates the kernel
improvement more closely. The small serial scalar case regresses from 326.6 to 345.0 ms
(5.6%); the serial per-face case regresses 2.4%. The automatic policy and explicit-width escape
hatch retain the tradeoff instead of adding a separate serial algorithm in this pass.

### Bandwidth and core use

The earlier contiguous triad audit plateaued near 66 GB/s of useful array traffic at 32 workers;
64 gave no useful gain. The optimized 16M scalar solve similarly takes 3374.0 ms at 32 workers
and 3401.6 ms at 64, although average process CPU consumption rises from 26.3 to 53.1 logical
CPUs. At 4M, scalar 64 workers are slower than 32 (839.3 vs 780.9 ms); per-face 64 are also
slower (1110.3 vs 1056.2 ms). More occupied logical processors do not improve these cases.

Fusion reduces the useful contiguous-array stream model from 184 to 136 bytes/cell/iteration
for scalar and 232 to 184 for per-face (26% and 21% respectively), and ordinary pool dispatches
from seven to three. This model assumes neighbor-vector cache reuse and excludes write
allocation, cache-line traffic, setup/scatter, and periodic validation. Neither the triad nor
this solver model measures memory-controller traffic; DRAM saturation has not been proved.
The results support avoiding SMT oversubscription and reducing redundant vector passes.

Retaining scratch storage keeps roughly 40 bytes per active cell of `x/r/z/p/q` capacity until
the backend is released (about 610 MiB at 16M cells). It avoids repeated allocation and clearing
but increases idle retained memory after a large solve. PR #69's extra conductance/diagonal
storage is separate and unchanged. No NUMA placement, affinity, branch-level parallelism, or
GPU kernel tuning is included.

### Validation evidence and open gates

- Full native build and the explicitly requested benchmark target succeed.
- Final full native ctest run: **214/215 pass**, no disabled tests, 222.06 seconds. All 27 shader
  recompilation byte checks pass using official glslang 16.3.0, including the three new `_gf`
  kernels. The CPU width/environment, pool lifetime, 32/64 replay, per-face, source-body,
  transient, loop, CLI, and GPU wrapper gates pass.
- The remaining `cryostudio::solver_thread` failure contains two existing CHF ratio assertions.
  Both assertions reproduce on a separately built, untouched PR #70 worktree. Assertion labels
  print pinned expected numbers; they are not measurements of the failed run's actual ratios.
- `gpu::plate_couple_parity` failed its strict repeated-field byte check in the first full run
  and on untouched PR #70, then passed in the final full run. It remains an intermittent
  repeatability issue. The failing run's CPU/GPU tolerance comparison was within its 1 mK gate.
- A stronger old/new capture comparison includes complete temperature fields, residual
  histories, iteration counts, and final residuals. Scalar and per-face cases at 500k and 4M
  match the untouched single-thread baseline at 1/8/32/64 workers (16/16 comparisons). The 16M
  scalar case matches at 64 but differs in one retained 32-worker capture: **17/18 overall**.
  Its maximum field difference is `8.158143145919894e-5 K`; histories first differ after
  iteration 36. Untouched baseline timing runs also produced intermittent large-case hash
  changes. The cause is unresolved; the shutdown repair must not be presented as its fix.
- The independent adversarial review found no blocking static defect in fusion, reduction
  ordering, workspace ownership, shutdown, or width rounding. A stale API comment and the
  benchmark's final-iteration failure check were corrected following that review.

The strict determinism gate remains open. This optimization is reviewable with measured
performance gains, but is not a claim of fully clean release validation.

Raw local evidence is under `cryo-multicore-audit/optimization/`: `baseline.csv`,
`optimized.csv`, `auto-final.csv`, `summary.json`, `tests-final.log`, `tests-full-details.log`,
`baseline-tests.log`, `equivalence.json`, and `large-capture-comparison.json`. The initial
`optimized.csv` automatic rows used the earlier eight-worker policy; only `auto-final.csv`
represents the final automatic policy. All explicit-width rows remain applicable. Capture
binaries are retained for the mismatch. `bench.cpp`, `run_compare.py`, `final_auto.py`,
`check_equivalence.py`, and `compare_large_capture.py` record the exact local harnesses.
