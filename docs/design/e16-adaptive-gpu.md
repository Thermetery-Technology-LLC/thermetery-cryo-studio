# E16 Adaptive GPU CSR executor

The Vulkan backend executes the already assembled/eliminated physical HMM CSR system in f64.
It does not map Adaptive leaves onto the Uniform seven-point stencil, run geometric multigrid on
an unrelated grid, change the mesh, or fabricate a Uniform field. Geometry, assembly and physical
publication remain the same CPU-owned stages. Runtime execution ownership is not persisted in a
design or included in a physical-model fingerprint.

## Device isolation and ownership

The existing `CgContext` already loads Vulkan entry points privately from the OS loader into its
own `VkFns` table and supplies those pointers to VMA. The CSR executor reuses that isolation.
It never calls `volkLoadInstance`, `volkLoadDevice` or another process-global dispatcher update.
A dedicated `createCsr` entry builds the additional pipelines; ordinary Uniform context creation
continues to require only its existing shader set. Creating, solving and destroying the CSR
context beside a live volk-driven window device is an executed test, not an inferred promise.

The shared `DiffusionExecutionBackend` owns its context and reusable buffers and serializes calls
with a mutex. The CSR input is synchronous and immutable for the call. Same-shape matrices reuse
storage while uploading every row offset, column, value, RHS and diagonal. A changed shape frees
completed command buffers/buffers and builds a fresh arena. No bare app/window pointer is retained.

The CSR-specific descriptor roles are row offsets at binding 7, column indices at 11 and f64
values at 12. Those last two roles are inactive multigrid storage roles in the Uniform pipeline;
CSR never dispatches multigrid. Existing f64 vector, Jacobi and fixed-reduction kernels are reused.
Two new shaders provide the canonical-row matvec/residual and guarded PCG scalars. Index buffers
use validated 32-bit integers; physical arithmetic, vectors and reductions remain f64.

## Numerical and failure contract

The producer supplies an SPD physical system. The executor independently validates dimensions,
finite sorted unique CSR entries, explicit symmetry and a positive finite Jacobi diagonal. Positive
finite device curvature is checked; these checks are not an expensive general-purpose SPD proof.
A symmetric indefinite counterexample must refuse rather than return a converged field.

Dispatch and reduction shapes are fixed at 1,024 groups of 256 lanes, with the existing fixed
partial/tree order and no atomics. Each CSR row accumulates columns in canonical order with
`precise` arithmetic. Work is submitted in deterministic ten-iteration chunks and one-iteration
tail chunks without exceeding the authored iteration budget. Iteration counts report dispatched
work, including any inert remainder after exact convergence; they are not an exact first-hit count.

A recursive residual does not authorize publication. The GPU recomputes `r=b-Ax`, reduces its
true norm and downloads the candidate; the executor independently audits the CSR residual on the
host using an overflow/underflow-safe fixed-order `std::hypot` reduction. It uses an internal half-target margin without relaxing the caller's target. The root HMM
solver independently rechecks the returned candidate again before accepting GPU execution. If a
recursive stop fails the true audit, residual replacement and a Jacobi-PCG restart use only the
remaining original iteration budget. There is no tolerance increase or hidden pin.

The deterministic working-buffer cap is 512 MiB, and each storage buffer must fit the actual
device `maxStorageBufferRange`. DOF/nonzero/index limits are checked before allocation. That cap
covers device/staging buffers and the host diagonal; candidate/output and host-audit vectors, context/pipeline overhead and caller CSR are additional. It is not total process RAM or a universal
VRAM estimate. Resource allocation failure, device failure or unavailability returns a typed
reason for a CPU retry on the same Adaptive physical problem. Cancellation never triggers a CPU
retry or publishes a partial free-temperature vector. Host acceptance rejects invalid candidates.

Cancellation is checked before setup, during row validation, between fixed chunks and before
publication. Context creation and a submitted Vulkan chunk/fence remain atomic. This is
cooperative cancellation, not a hard real-time guarantee for a hung driver/device.

## Shader provenance

No shader compiler was installed in the configured local toolchain. Khronos glslang 16.3.0 was
built from its pinned official source release, with optimizer/tests disabled, outside the repo.
Source archive SHA-256: `622c6c3b119421b9612a58b3e0376ca1e5e70ef2333980c2be47649763b41521`.
This is the same version recorded for the existing committed shaders. The canonical command is
`glslang -V --target-env vulkan1.2 -S comp input.comp -o output.comp.spv`.

All 29 shaders (the existing 27 plus the two CSR shaders) were independently rebuilt and compared
byte-for-byte; all matched their committed SPIR-V. No existing SPIR-V was regenerated to conceal
compiler drift. The coordinated CMake build then enabled the actual freshness tests with
`CRYO_GLSLANG=ON`. The compiler is a local build tool, not a new shipped runtime dependency.

## Executed real-GPU checks

Local strict GCC build: full 625-step Ninja build passed. Device reported by the actual new
executor: AMD Radeon RX 9070 XT. `gpu::adaptive_csr` and `gpu::context_coexist` passed, no skips,
0.38 seconds combined. Log: `native/build/dev-w64devkit/e16-gpu-csr-tests.log`.

The new test covers:

- A 257-unknown manufactured SPD CSR solve on the device, 80 dispatched iterations, independently
  audited residual 5.03973e-11 and maximum solution error 4.55656e-11 against the manufactured
  field. CPU reference tolerance in the test is 1e-7 K; no CPU fallback is accepted as a GPU sample.
- Same-device repeated and fresh-process exact temperature bytes, including arena reuse,
  coefficient/RHS changes and restoration of the original exact result.
- Positive-diagonal/asymmetry admission, bounded nonzero refusal, negative curvature of an
  indefinite matrix, cancellation after an actual ten-iteration chunk, and recovery on a later job.
- The actual HMM path with heterogeneous conductivity, a contact interface, volumetric source,
  Dirichlet/Robin boundaries and backward-Euler mass, compared with the CPU field to 1e-7 K.
- Fixed-mesh generic transient execution and exact replay retaining the GPU executor and matching
  completed GPU temperature bytes.
- Creation/reuse/destruction of CSR execution while a separate volk-driven window-style device
  remains alive. Every snapshotted global dispatcher pointer stays identical and the window-style
  device remains usable through those globals.

The first test run exposed only a Windows child-process quoting bug in the test harness. It was
fixed with `CreateProcessW` and `CREATE_NO_WINDOW`; numerical executor code was unchanged between
that run and the passing repeat. Cross-process equality is now an executed result.

These checks establish numerical and lifetime behavior on this device. They do not establish a
speedup, every-device equality, exhaustive allocation fault injection, or a GPU performance budget.
The mandatory complete local GPU gate battery, final CPU/shader regression and actual windowed
Adaptive GPU workflow are recorded by the main status ledger after integration; this report does
not independently close those [F] gates. CPU fallback must remain visible as actual CPU execution
with its reason, and cannot be reported as a completed GPU solve.

Machine-readable source/compiler/shader/test binding: [e16-adaptive-gpu-evidence.json](e16-adaptive-gpu-evidence.json).

## Independent audit follow-up: tiny residual underflow

A concrete direct-executor counterexample used `A=[1]`, `b=[10^{-200}]` and a requested residual
of `10^{-210}`. Squared GPU reductions and the original squared host reduction could both
underflow to zero and falsely accept the zero solution. The outer HMM host certificate already
used a safe norm and prevented publication of that invalid physical field, but the direct executor
contract still required correction.

The executor's independent host audit now uses `std::hypot` in its fixed block/tree order.
A zero device norm with a larger host residual returns `NotConverged`, reports the actual host
residual and exposes no free-temperature vector; it does not spend the remaining budget on
underflowed restart directions. The tiny-SPD regression requires the refused result at zero
iterations and the honest 1e-200 residual. No tolerance was loosened. The source and focused target
compile passed. The actual-GPU follow-up then passed `gpu::adaptive_csr` and `gpu::context_coexist`
with no skips (0.36 seconds combined) while the human interactive Vulkan window remained open
and untouched. This is functional concurrency evidence, not a performance measurement. Log:
`native/build/dev-w64devkit/e16-gpu-csr-underflow-tests.log`.

The final resource audit also moved the shared deterministic working-buffer estimate before host
diagonal allocation and context creation. A valid caller-owned 4.5-million-unknown diagonal CSR
fits its explicit index/DOF limits but exceeds the 512 MiB working estimate; it now returns
`AllocationFailed` with an empty field and empty device name before those extra allocations.
`ensureArena` uses the same estimate, so the policy is not duplicated. Both focused test executables
were relinked against the final library and passed again, no skips (0.39 seconds combined), with
the human window left untouched. This is functional/resource-admission evidence, not a GPU speed
benchmark or exhaustive allocator fault injection. Log: `e16-gpu-csr-final-audit-tests.log` under the
same build directory. Source is frozen after these concrete audit fixes.

## Integrated acceptance and observed cost

The full non-GPU battery passes 253 tests in 90.04 seconds, including all 29 actual shader
freshness byte checks; none is disabled. The mandatory local GPU script passes all 19 tests,
zero skips/failures, in 23.15 seconds (`e16-gpu-final-gates.log`). Existing 27 SPIR-V files remain
unchanged. The later direct-executor audit fixes are covered by the final GPU battery.

An actual Adaptive E0 `--run-plate --plate-async --plate-backend gpu` journey on the curved
fixture returns GPU/device provenance, 688 physical leaves and byte-identical synchronous/worker
canonical results. A deliberately missing shader directory exercises the legacy factory's CPU
floor; Adaptive retains its mesh and records actual CPU execution with `E16_GPU_CPU_FALLBACK`.
The timing harness explicitly rejects that fallback as a successful GPU sample. The strict GPU
CLI gate separately keeps its existing exit-125 unavailable behavior.

[Performance observations](e16-gpu-performance-observations.json) record three cold processes
per method/case, exact input/output identities and the measured executable hash. The reviewer
window remained open, so these are interactive observations rather than an isolated hardware
budget. On the automatic sample, identical policy and mesh (22,465 leaves, TargetMet on both)
gave median total paths of 3,502.436 ms CPU and 1,087.592 ms GPU. The largest cell-temperature
difference was 4.0194e-10 K; same-device canonical outputs repeated exactly.

GPU overhead matters: fixed 1 mm sample medians were 183.076 / 162.879 ms CPU/GPU; the small
320-leaf contact assembly was 7.675 / 79.048 ms and the 688-leaf curve was 22.194 / 92.103 ms.
Those pairs used identical inputs and mesh fingerprints and agreed within 2e-10 K. This is why
GPU is an explicit session option, with CPU retained as the default, rather than an unconditional
claim of acceleration for every model. Geometry/assembly remain CPU work in either case.

The object-card layout was visually checked in the real application. Human input interrupted
the remaining GPU-checkbox interaction; automated input stopped and the window was left
untouched. No unperformed live solve is claimed. The actual GPU worker/CLI, renderer coexistence,
retained-executor lifetime and replay checks supply the executable integration evidence.
