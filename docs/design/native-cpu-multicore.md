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

1. Compute the scalar or per-face stencil and the `p^{\mathsf T}q` partials together.
2. Update `x` and `r`, form Jacobi `z`, and compute independent `r^{\mathsf T}r` and
   `r^{\mathsf T}z` partials.
3. Update the search direction `p`.

The fused reductions keep the same 256 contiguous blocks, ascending summation within each
block, and fixed combine tree. Each stencil row keeps its original face order. The second pass
also computes scratch `z` on the terminating iteration; convergence, returned fields, residual
history, breakdown checks, and iteration accounting keep their existing meaning. No
preconditioner change is included.

`CpuWorkspace` reuses `x/r/z/p/q` allocations for equal active sizes under the backend's solve
mutex. On a size change, all capacity-mismatched buffers are released before any replacement
allocation. This prevents geometric growth and releases a previous larger solve's scratch;
assembly early-outs release the workspace too. Each solve assigns the explicit initial guess
and overwrites scratch values before reading them, so reuse does not introduce an implicit
warm start. Standalone and GPU fallback calls retain local workspace ownership. Pools are
retained at their effective width and replaced when that width changes.

Pool shutdown explicitly stops, wakes, and joins workers while the job slot and atomics remain
alive, including partial-construction unwinding. The worker vector is also declared last so it
is destroyed before shared state. These changes repair a lifetime hazard; they do not establish
the cause of previously observed numerical repeatability failures.

## Thread selection

The effective CPU solver width follows this precedence:

1. A positive per-call `solve(..., threadCount)` override.
2. A positive backend/session default, including `--cpu-threads N` or the Plate Lab field.
3. A valid positive `CRYO_SOLVER_THREADS` process default, latched on first use.
4. Automatic sizing keeps grids below 16,384 active cells serial. At that threshold it admits
   a small pool of up to four workers, and takes the larger of this width and the original
   wider-pool budget `\lceil N_{\mathrm{active}}/32768\rceil`. Round the wider budget down to a power of two
   below its CPU cap; retain the full cap when reached. Both tiers respect
   `\min(N_{\mathrm{logical}},32)`; an unavailable hardware count resolves to one.
   A 32k-cell grid can use four workers. The large-grid selections remain 16 workers at 500k/600k
   active cells and 32 at 4M on the 64-thread reference workstation.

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

Equal-size scratch reuse keeps roughly 40 bytes per current active cell of `x/r/z/p/q` capacity
(about 610 MiB at 16M cells). The regression fix releases mismatched capacities on the next
size change, and releases all scratch on an assembly early-out or backend destruction. The
initial implementation retained the largest capacity, including geometric growth on a small
grid increase; the follow-up below records why this was changed. PR #69's extra conductance/
diagonal storage is separate and unchanged. No NUMA placement, affinity, branch-level
parallelism, or GPU kernel tuning is included.

### Initial validation evidence and open gates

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

At this initial audit snapshot, the strict determinism gate remained open. These measurements
were not a claim of fully clean release validation. The later integrated validation below
records the current candidate separately from these historical observations.

Raw local evidence is under `cryo-multicore-audit/optimization/`: `baseline.csv`,
`optimized.csv`, `auto-final.csv`, `summary.json`, `tests-final.log`, `tests-full-details.log`,
`baseline-tests.log`, `equivalence.json`, and `large-capture-comparison.json`. The initial
`optimized.csv` automatic rows used the earlier eight-worker policy; only `auto-final.csv`
represents the final automatic policy. All explicit-width rows remain applicable. Capture
binaries are retained for the mismatch. `bench.cpp`, `run_compare.py`, `final_auto.py`,
`check_equivalence.py`, and `compare_large_capture.py` record the exact local harnesses.

## Regression follow-up (2026-10-16)

Review on an overclocked i7-8086K with overclocked RAM, 16 GiB system memory, and an RTX 3070 Ti
found two resource-policy regressions in the original optimization. A 32k-cell solve was forced
serial even when a four-worker pool was profitable. Persistent vectors also grew geometrically
when the grid grew slightly and retained that excess after a smaller solve.

The small-pool tier above fixes the serial cutoff while keeping the established large-grid
budgets. No timing enters the runtime decision. Scratch now reuses allocations only at the
current active size; all mismatched allocations are released before any replacement scratch
is allocated. An assembly early-out clears scratch under the same solve mutex. The topology
cache and worker-pool lifetime are unchanged.

Small-grid timing used matched CMake Release libraries (GCC 16.2,
`-O3 -DNDEBUG -ffp-contract=off`) and process affinity restricted to one, two, or four logical
CPUs. The 32k fixture is a 40 x 40 x 20 solid grid with a 200 W bottom load and a top Robin
boundary of 5000 W/m²K at 250 K; the per-face variant uses 130/390 W/mK material halves.
Each case has nine converged solves in forward order and nine in reverse order. These are
simulated process-affinity CPU budgets, not measurements on physically different processors.
The first cold call in each process is included in the 18-sample median; no sample is discarded.
PR #70 receives the corresponding explicit default width, while the
original PR uses its automatic one-worker selection. The fixed one/two-CPU cases receive
their selected widths; the fixed four-CPU case exercises the automatic setting itself.
Medians across both orders were:

| CPU budget | Operator | PR #70 (ms) | Original PR #72 (ms) | Fixed (ms) |
| --- | --- | ---: | ---: | ---: |
| 1 | Scalar | 33.182 | 25.493 | 24.605 |
| 1 | Per-face | 34.682 | 26.304 | 25.892 |
| 2 | Scalar | 26.547 | 25.930 | 18.497 |
| 2 | Per-face | 31.093 | 26.278 | 22.467 |
| 4 | Scalar | 17.332 | 24.675 | 11.898 |
| 4 | Per-face | 18.984 | 25.812 | 13.357 |

A separate size ladder compared every allowed width from 1/2/4 on each simulated budget for
both operators at 1,024, 2,048, 4,096, 8,192, 16,384, 32,000, 32,768, and 65,536 cells. Each
profile warmed the backend before nine measurements, then the entire order was reversed
(192 profiles). Ladder comparisons use the mean of the forward/reverse profile medians.
The provisional 4,096-cells-per-worker rule was rejected: at 8,192 cells,
two workers slowed the two-CPU scalar/per-face cases by 7.4%/8.5% relative to serial.
At 16,384 cells, two workers improved those cases by 16%/13%; four workers improved the
four-CPU cases by 41%/36%. The final activation threshold therefore keeps the smaller grids
serial and admits the bounded pool at 16,384 cells. No timings or material values enter the
runtime policy. All field hashes, iteration counts, and final residuals agree across the
compared builds and widths; the numerical byte contract is also checked by the native tests.
Raw CSVs and summaries are under `C:/Users/Administrator/tmp/cryo-policy-clean-results`,
with harness sources `cryo-policy-ladder.cpp` and `cryo-policy-auto-compare.cpp` in its parent
directory; `method.json` records affinity masks, build paths, and sample handling. No compiler,
other native tests, or GPU workload was active during these timings.

After rebuilding the final threshold, a boundary replay at 8,192, 16,383, 16,384, and 32,000
cells passes all 216 field/history byte comparisons with cold single-thread solves across
both operators and simulated one/two/four-CPU budgets. It also checks selected widths,
iteration counts, and final residuals, exercising the actual automatic backend where its
host-selected width fits the simulated budget. The remaining cases use the selected explicit
width; policy unit tests separately cover each available-CPU count.

A separate large-grid control compares the original PR #72 with the fixed Release library
at twelve workers, using the checked-in `cpu_scaling` harness. Each process performs an
unmeasured two-iteration warm-up followed by three solves of 100 fixed iterations; reversing
the build order provides six samples per build and fixture. Assembly and pool startup are
outside the measured interval, while local scratch allocation and field scatter are inside.
No competing compiler, test, or benchmark process was detected during the control.

| Operator | Active cells | Original PR #72 (ms) | Fixed (ms) | Change |
| --- | ---: | ---: | ---: | ---: |
| Scalar | 4,000,000 | 3106.0 | 3041.5 | -2.08% |
| Per-face | 4,000,000 | 3775.4 | 3798.0 | +0.60% |
| Scalar | 16,000,000 | 12087.6 | 11880.4 | -1.71% |

These results preserve large-grid throughput; they do not establish a new kernel speedup.
The per-face sample ranges overlap substantially (3734.8–3944.3 ms original,
3719.9–4058.2 ms fixed), so its 0.60% median difference is within the observed variation.
All 36 timed samples agree on field hashes and final residuals within each fixture.
`C:/Users/Administrator/tmp/cryo-pr72-fixed-large-control.json` records the commands,
binary hashes, timings, process CPU use, and load guard, with adjacent raw CSVs. The later
small-grid threshold revision does not affect these explicit-width benchmark paths.

Resource replay used the original PR head and fixed CMake Release libraries (GCC 16.2,
`-O3 -DNDEBUG -ffp-contract=off`), twelve solver workers, and the active-size sequence
4,000,000 → 4,080,000 → 1,000,000. Two CG iterations touch every scratch vector. These runs
were resource checks during other build activity, so their elapsed time and working set are
not used as performance evidence. Process-local private commitment after releasing the final
fixture was:

| Operator | Original PR | Fixed | Reduction |
| --- | ---: | ---: | ---: |
| Scalar | 314.42 MiB | 77.10 MiB | 237.32 MiB |
| Per-face | 314.25 MiB | 77.31 MiB | 236.94 MiB |

The fixed total includes roughly 38 MiB of scratch for the current 1M active cells plus the
existing topology cache. A subsequent no-Robin job also releases approximately 153 MiB of
scratch after a 4M-cell solve. Backend destruction releases the remaining cache. Private
commitment is distinct from resident RAM; changing topology can still overlap assembly
temporaries with the previous solve's scratch before the new active count is known.

The focused workspace test checks scalar and per-face growth, shrink, regrowth, equal-size
allocation reuse, changed inputs, and full field/history byte parity with cold single-thread
solves. Policy tests cover serial and unavailable hardware, uneven CPU caps, transition
boundaries, monotonic widths, saturation, and existing override precedence. Against the
untouched PR these tests fail twelve capacity checks and six small-pool checks; their
focused fixed builds pass. The determinism test also covers warm → assembly early-out → warm
recovery. This follow-up does not diagnose the earlier Threadripper large-case determinism
caveat.

The follow-up Release build succeeds with GPU and native tests enabled and CoolProp disabled.
The final full configured native run passes 187 of 188 tests in 111.80 seconds, with none
disabled. All 133 CPU-labeled tests pass, including the new workspace and CPU determinism
tests; numerical GPU tests and all 27 shader recompilation byte checks pass too. Its only failure is
`gpu::window_lifecycle`: the cycle-demo assertion requires a ready properties engine, which
is unavailable with CoolProp disabled. Relinking the application against the untouched PR
conduction library reproduces the same failure and engine-boot message. Shader checks use
exact glslang 16.3.0. CoolProp-specific tests were not configured in this follow-up build.
The complete run is recorded in `C:/Users/Administrator/tmp/cryo-pr72-fix-final-ctest.log`.

Local resource evidence is `C:/Users/Administrator/tmp/cryo-pr72-memory-fix-summary.json`, with
the corresponding `cryo-pr72-memory-fix-{sizes,earlyout}-{original,fixed}-{scalar,perface}.csv`
files. Numerical comparisons in those large probes are diagnostic field/history hashes and
reported residual equality; the focused unit test performs full byte comparisons.

## Integrated merge validation (2026-10-16)

After PR #71 merged, this PR was retargeted to `main` and integrated
`4b46b3cac3effc2b14586faae143e8188ff195d4` in merge commit
`b2445624a09ee1bf720f2f734ce9cfa9e49f9b4c`. The sole conflict was the SolverThread test
include list; the resolution preserves both suites' includes. Independent integration review
confirmed CPU-setting propagation and the E14 load-placement/import/advisor paths were retained.
The resulting PR delta is native code and its documentation.

The integrated CMake Release build uses w64devkit GCC 16.2.0, `-O3 -DNDEBUG`, strict FP
contraction disabled, CoolProp enabled, GPU enabled, and exact glslang 16.3.0. All **221 native
tests pass**, with zero disabled or skipped tests. Labels overlap: 153 CPU, 15 GPU, 30 CoolProp,
and all 27 shader source/SPIR-V byte checks. This supersedes the earlier CoolProp-disabled
follow-up's window-lifecycle failure. The complete correctness run overlapped the external
large replay, so its 527.85-second duration is not performance evidence.

An external strict replay independently links each revision against its own headers and actual
CMake Release library. It uses one immutable assembled system per fixture, hashes every
assembled numeric/topology array before and after each solve, compares complete temperature
and residual-history arrays with `memcmp`, and compares iteration counts, final residual bits,
status/error, and excluded-cell/power summaries exactly.

| Fixture | Candidate fixed-iteration solves | Candidate converged solves | Baseline fixed-iteration solves |
| --- | --- | --- | --- |
| 16,000,000-cell scalar | 1/12/32/64 workers twice each, then 32 again; 100 iterations | 1 worker twice, then 32/64; 1084 iterations each | 1 worker twice, then 12/32/64; 100 iterations |
| 4,000,000-cell per-face | Same schedule; 100 iterations | Same widths; 567 iterations each | Same schedule; 100 iterations |

All **36 solves pass**, including **32 full-field/history byte comparisons**. Candidate
`b2445624` and untouched pre-optimization baseline `4b9a45e22b2484c56441b0f589549542ad11e0e6`
have identical assembled-input hashes and fixed-iteration reference fields/histories/summaries.
Candidate replay covers retained workspace and 32-to-64-to-32 pool replacement. Baseline
cross-build comparison covers 100 fixed iterations; full convergence is checked within the
candidate. Peak candidate process-private commitment is 1.764 GiB scalar and 0.685 GiB per-face;
the memory guard never aborts. These are correctness/resource checks, with no timing claim.

The dedicated GPU run initially fails only the coupled GPU-versus-CPU wall-time comparison
while the baseline replay is competing for CPU resources; numerical and repeated-field checks
pass. The failed run is retained. After all competing workloads finish, an isolated run passes
**15/15 GPU gates**, with zero failures or skips. CPU and GPU `cryoparity --check-determinism`
both pass byte-identical ledger replay with actual backends `cpu` and `gpu`, no GPU fallback,
and zero case failures (7 native cases, 41 delegated by the ownership manifest on each backend).
No gate or tolerance was changed for this integration.

These results establish merge readiness for the current tested build on the overclocked
i7-8086K/16 GiB/RTX 3070 Ti host. Its 32/64-worker checks are oversubscribed on 12 logical CPUs;
they do not reproduce Threadripper hardware. Historical GCC 16.1 Threadripper captures and the
exact historical harness are unavailable here, so those earlier observations remain
undiagnosed. Passing current gates must not be described as finding or fixing their cause.
Release packaging subsequently runs the clean-clone native release lane from the exact merged
commit, independently of this development build.

Local audit artifacts are `C:/Users/Administrator/tmp/cryo-pr72-strict-replay-summary.json`,
the adjacent candidate/baseline method and per-fixture reports and full binary captures,
`cryo-pr72-integrated-ctest.log`, `cryo-pr72-integrated-gpu-first-failure.log`, and
`cryo-pr72-integrated-isolated-reports/` with its GPU and CPU/GPU parity ledgers.
