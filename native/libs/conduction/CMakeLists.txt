# libs/conduction — the deterministic CPU-f64 conduction backend (N1.2) + the N1.3 Vulkan
# GPU CG engine (src/vk/) behind the same public surface.
#
# cryo_conduction: STATIC lib. Assembly (fdm.ts front-half port), the void/face collection
# (voxelize.ts ports), the deterministic threaded Jacobi-PCG (D-N5), and — when CRYO_BUILD_GPU
# — the chunked GPU PCG (shaders/CG_KERNELS.md; geometric-multigrid-preconditioned by default,
# Chebyshev–Jacobi below the coarsening floor and on the CRYO_GPU_PRECOND rollback path)
# with the makeConductionBackend() degradation ladder. Public surface is include/cryo/conduction.hpp (no Vulkan types leak: GpuFieldHandle
# stays opaque there). Strict warnings + deterministic FP everywhere except the vendored VMA
# implementation TU (third-party warning policy).
#
# With CRYO_BUILD_GPU=OFF the lib builds exactly as in N1.2 (no Vulkan anywhere) and
# makeConductionBackend(Gpu) degrades to the CPU engine with a build-level reason.

# std::jthread + std::latch need a threading backend (pthreads under GCC/w64devkit).
find_package(Threads REQUIRED)

add_library(cryo_conduction STATIC
  src/adaptive_gpu.cpp
  src/adaptive_mesh.cpp
  src/adaptive_diffusion.cpp
  src/adaptive_transient.cpp
  src/assemble.cpp
  src/faces.cpp
  src/cg_cpu.cpp
  src/solve.cpp)
target_include_directories(cryo_conduction
  PUBLIC  "${CMAKE_CURRENT_SOURCE_DIR}/include"
  PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(cryo_conduction PUBLIC Threads::Threads)
cryo_target_warnings(cryo_conduction)
cryo_fp_strict(cryo_conduction)

if(CRYO_BUILD_GPU)
  # VMA implementation TU (vendored code): its own static lib so the third-party warning
  # policy applies to it alone, never to our vk/ sources.
  add_library(cryo_vma_impl STATIC src/vk/vma_impl.cpp)
  target_link_libraries(cryo_vma_impl PUBLIC volk vma)
  cryo_thirdparty_warnings(cryo_vma_impl)

  target_sources(cryo_conduction PRIVATE
    src/mg_hierarchy.cpp
    src/vk/context.cpp
    src/vk/cg_gpu.cpp
    src/vk/csr_gpu.cpp)
  # PRIVATE: only the gpu ctests reach into src/vk/ headers (they link volk/vma themselves);
  # ordinary consumers see the Vulkan-free public surface.
  target_link_libraries(cryo_conduction PRIVATE volk vma cryo_vma_impl)
  target_compile_definitions(cryo_conduction PRIVATE
    CRYO_HAS_VULKAN=1
    "CRYO_SPV_DIR_DEFAULT=\"${CMAKE_SOURCE_DIR}/shaders/compiled\"")
endif()

# ---- ctests (labels: cpu; +golden on the parity suites) -------------------------------------
if(CRYO_BUILD_TESTS)
  # Test binaries link the lib + the shared golden support (for the golden parity suites). The
  # validation/ root is exported per-test via CRYO_VALIDATION_DIR (D-N7).
  function(cryo_add_conduction_test name src)
    add_executable(${name} ${src})
    target_link_libraries(${name} PRIVATE cryo_conduction cryo_test_support nlohmann_json)
    target_include_directories(${name} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    cryo_target_warnings(${name})
    cryo_fp_strict(${name})
  endfunction()

  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/adaptive_mesh_test.cpp")
    cryo_add_conduction_test(adaptive_mesh_test tests/adaptive_mesh_test.cpp)
    add_test(NAME "cpu::adaptive_mesh" COMMAND adaptive_mesh_test)
    set_tests_properties("cpu::adaptive_mesh" PROPERTIES LABELS "cpu;adaptive")
  endif()

  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/adaptive_diffusion_test.cpp")
    cryo_add_conduction_test(adaptive_diffusion_test tests/adaptive_diffusion_test.cpp)
    add_test(NAME "cpu::adaptive_diffusion" COMMAND adaptive_diffusion_test)
    set_tests_properties("cpu::adaptive_diffusion" PROPERTIES LABELS "cpu;adaptive")
  endif()

  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/adaptive_transient_test.cpp")
    cryo_add_conduction_test(adaptive_transient_test tests/adaptive_transient_test.cpp)
    add_test(NAME "cpu::adaptive_transient" COMMAND adaptive_transient_test)
    set_tests_properties("cpu::adaptive_transient" PROPERTIES LABELS "cpu;adaptive")
  endif()

  cryo_add_conduction_test(adaptive_execution_test tests/adaptive_execution_test.cpp)
  add_test(NAME "cpu::adaptive_execution" COMMAND adaptive_execution_test)
  set_tests_properties("cpu::adaptive_execution" PROPERTIES LABELS "cpu;adaptive")

  # Analytic anchors (1-D column + slab) — label cpu.
  cryo_add_conduction_test(conduction_anchor_test tests/conduction_anchor_test.cpp)
  add_test(NAME "cpu::conduction_anchor" COMMAND conduction_anchor_test)
  set_tests_properties("cpu::conduction_anchor" PROPERTIES LABELS "cpu")

  # E13/P1 per-face operator (D-E13-4/6/7): two-material + TIM column closed form, uniform cellK
  # vs scalar, interfaces-only ≡ cellK+interfaces (bit), thread byte-replay, cache rebuild — cpu.
  cryo_add_conduction_test(conduction_perface_test tests/conduction_perface_test.cpp)
  add_test(NAME "cpu::conduction_perface" COMMAND conduction_perface_test)
  set_tests_properties("cpu::conduction_perface" PROPERTIES LABELS "cpu")

  # Pool lifecycle + exact-once generation handoff, including workless workers at width 64.
  cryo_add_conduction_test(thread_pool_test tests/thread_pool_test.cpp)
  add_test(NAME "cpu::thread_pool" COMMAND thread_pool_test)
  set_tests_properties("cpu::thread_pool" PROPERTIES LABELS "cpu" TIMEOUT 60)

  # E19 run window: the solve-monitor contract (types, defaulted virtual, the default-width
  # wrapper's forwarding); the engine report and cancel cases join it in later steps.
  cryo_add_conduction_test(conduction_monitor_test tests/conduction_monitor_test.cpp)
  add_test(NAME "cpu::conduction_monitor" COMMAND conduction_monitor_test)
  set_tests_properties("cpu::conduction_monitor" PROPERTIES LABELS "cpu;determinism")

  cryo_add_conduction_test(conduction_workspace_test tests/conduction_workspace_test.cpp)
  add_test(NAME "cpu::conduction_workspace" COMMAND conduction_workspace_test)
  set_tests_properties("cpu::conduction_workspace" PROPERTIES LABELS "cpu")

  # The Uniform memory model (cryo/conduction_memory.hpp): pinned constants, the evidence table
  # of every measured run, and the GPU arena plan checks — label cpu.
  cryo_add_conduction_test(conduction_memory_test tests/conduction_memory_test.cpp)
  add_test(NAME "cpu::memory_model" COMMAND conduction_memory_test)
  set_tests_properties("cpu::memory_model" PROPERTIES LABELS "cpu")

  cryo_add_conduction_test(cpu_threads_test tests/cpu_threads_test.cpp)
  add_test(NAME "cpu::thread_budget" COMMAND cpu_threads_test)
  set_tests_properties("cpu::thread_budget" PROPERTIES LABELS "cpu")
  add_test(NAME "cpu::thread_budget_environment" COMMAND cpu_threads_test --environment)
  set_tests_properties("cpu::thread_budget_environment" PROPERTIES
    LABELS "cpu" ENVIRONMENT "CRYO_SOLVER_THREADS=5")

  # Determinism: byte-identical T[] + residual history at threads 1/8/16/32/64 + reruns — cpu.
  cryo_add_conduction_test(conduction_determinism_test tests/conduction_determinism_test.cpp)
  add_test(NAME "cpu::conduction_determinism" COMMAND conduction_determinism_test)
  set_tests_properties("cpu::conduction_determinism" PROPERTIES LABELS "cpu")

  # AssemblyCache byte-identity: cached topology reuse must be bit-equal to a fresh assemble()
  # across value moves, topology moves, bypasses, and early-outs — label cpu.
  cryo_add_conduction_test(conduction_assembly_cache_test tests/conduction_assembly_cache_test.cpp)
  add_test(NAME "cpu::conduction_assembly_cache" COMMAND conduction_assembly_cache_test)
  set_tests_properties("cpu::conduction_assembly_cache" PROPERTIES LABELS "cpu")

  # Component exclusion: the parallel flood-fill fast path must produce the SERIAL fill's keep
  # mask bit for bit (both partitions), the topology half must agree end-to-end across a
  # fast/slow-path pair, the order-sensitive rigs must stay off the fast path, and the digest
  # must be byte-identical at CRYO_HOST_THREADS 1/3/20 (re-exec — the width latches per
  # process) — label cpu.
  cryo_add_conduction_test(conduction_floodfill_test tests/conduction_floodfill_test.cpp)
  add_test(NAME "cpu::conduction_floodfill" COMMAND conduction_floodfill_test)
  # CRYO_HOST_THREADS is PINNED for this suite rather than inherited from the runner's core
  # count. The fills under test only take a multi-block partition when hostParallelWidth() > 1,
  # so on a 1-vCPU runner an unpinned suite would run the union-find merge ZERO times and still
  # report green (review finding). The suite asserts the block count it got, and re-pins itself
  # to the same value if this is ever dropped.
  set_tests_properties("cpu::conduction_floodfill" PROPERTIES
    LABELS "cpu"
    ENVIRONMENT "CRYO_HOST_THREADS=4")

  # GPU-multigrid hierarchy invariants (host-side, GPU-path-only consumer; mg_hierarchy.cpp is
  # only compiled under CRYO_BUILD_GPU, so the test registers there too): dense Galerkin
  # identity per level, direct-from-fine diag cross-check at depth, per-level Gershgorin bound
  # with strict diag > 0, parent/child bijection, byte-deterministic rebuild — label cpu (no
  # Vulkan anywhere in the hierarchy code; runs on every builder, GPU or not).
  if(CRYO_BUILD_GPU)
    cryo_add_conduction_test(conduction_mg_hierarchy_test tests/conduction_mg_hierarchy_test.cpp)
    add_test(NAME "cpu::conduction_mg_hierarchy" COMMAND conduction_mg_hierarchy_test)
    set_tests_properties("cpu::conduction_mg_hierarchy" PROPERTIES LABELS "cpu")
  endif()

  # End-to-end golden parity vs plate-e0-sample-200w + faces cross-check vs voxelize goldens.
  cryo_add_conduction_test(conduction_golden_test tests/conduction_golden_test.cpp)
  add_test(NAME "cpu::conduction_golden" COMMAND conduction_golden_test)
  set_tests_properties("cpu::conduction_golden" PROPERTIES
    LABELS "cpu;golden"
    ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")

  # E9/α (D-E9-3): mass-term primitive gates — single-cell closed form, absent-field bit
  # identity, thread-count determinism with the term active, and native-owned fdm
  # reference fixtures (native/tests/fixtures/modules/fdm/*).
  cryo_add_conduction_test(conduction_transient_test tests/conduction_transient_test.cpp)
  add_test(NAME "cpu::conduction_transient" COMMAND conduction_transient_test)
  set_tests_properties("cpu::conduction_transient" PROPERTIES
    LABELS "cpu;golden"
    ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")

  # Grep-guard: no nondeterminism sources in the solver sources.
  add_test(NAME "cpu::conduction_grep_guard"
    COMMAND ${CMAKE_COMMAND}
      -DCONDUCTION_SRC_DIR=${CMAKE_CURRENT_SOURCE_DIR}/src
      -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/grep_guard.cmake)
  set_tests_properties("cpu::conduction_grep_guard" PROPERTIES LABELS "cpu")

  # ---- N1.3 gpu ctests (label gpu) -----------------------------------------------------------
  # Compiled on the whole matrix (CRYO_BUILD_GPU is ON in every preset); EXECUTED only where a
  # shaderFloat64 device exists. Each binary self-checks the device at startup and exits 125
  # (SKIP_RETURN_CODE) when the GPU path is unavailable, so CI runners without a discrete GPU
  # register SKIPPED rather than FAILED. Local runner: scripts/native/run-gpu-gates.ps1.
  if(CRYO_BUILD_GPU)
    function(cryo_add_gpu_test name ctestname src)
      add_executable(${name} ${src})
      target_link_libraries(${name} PRIVATE cryo_conduction cryo_test_support nlohmann_json volk vma)
      target_include_directories(${name} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
      cryo_target_warnings(${name})
      cryo_fp_strict(${name})
      add_test(NAME "${ctestname}" COMMAND ${name})
      set_tests_properties("${ctestname}" PROPERTIES
        LABELS "gpu"
        SKIP_RETURN_CODE 125
        ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")
    endfunction()

    cryo_add_gpu_test(gpu_adaptive_csr_test "gpu::adaptive_csr" tests/gpu_adaptive_csr_test.cpp)

    # GPU vs CPU + golden parity: anchors + plate-e0 (|ΔT|∞ ≤ 1e-3 K, Rjc ±0.05%).
    cryo_add_gpu_test(gpu_cg_parity_test "gpu::cg_parity" tests/gpu_cg_parity_test.cpp)
    # E13/P1 per-face fine kernels: GPU vs CPU on the TIM column + TIM-plane slab, byte-rerun,
    # scalar→per-face→scalar arena switching on one backend.
    cryo_add_gpu_test(gpu_cg_perface_test "gpu::cg_perface" tests/gpu_cg_perface_test.cpp)
    # Byte-identity: in-process rerun + cross-process re-exec bit-compare.
    cryo_add_gpu_test(gpu_cg_determinism_test "gpu::cg_determinism" tests/gpu_cg_determinism_test.cpp)
  cryo_add_gpu_test(gpu_cg_cheb_test "gpu::cg_cheb" tests/gpu_cg_cheb_test.cpp)
    # Geometric-multigrid V-cycle gate on the 500k slab (c = 2 under the shipped floor
    # kMgMinCoarseN = 30000: 500000 → 62500 → 8125, stop): achieved hierarchy shape + recorded
    # dispatch count as gated facts, CPU parity, in-process and cross-process byte identity
    # under the mg latch, a positive non-default latch-inheritance proof, the grammar REJECT
    # fuzz, the iteration improvement pin, and the degenerate (c = 0 ⇒ plain Chebyshev) path.
    cryo_add_gpu_test(gpu_cg_mg_test "gpu::cg_mg" tests/gpu_cg_mg_test.cpp)
    # E19 no-cap: the Uniform GPU buffer guard — range, allocation size, device heap and host
    # headroom checked before the arena allocates (and the MG pools after the hierarchy), a miss
    # finishing on the CPU with T bitwise the CpuBackend's; limits lowered through
    # setDeviceLimitsForTesting, so it runs on any device. Also retainedHostBytes/releaseRetained.
    cryo_add_gpu_test(gpu_cg_buffer_guard_test "gpu::cg_buffer_guard"
                      tests/gpu_cg_buffer_guard_test.cpp)
    # R3 two-tier chunk-schedule gate: ≥50-boundary preservation (byte-identical vs the uniform
    # rollback latch on a >100-iteration solve), fine-exit resolution on warm resumes, the rr0
    # no-longer-frozen pin, warm rerun byte identity, the CRYO_GPU_CHUNK dev grammar + REJECT
    # fuzz, and cross-process latch inheritance.
    cryo_add_gpu_test(gpu_cg_chunk_test "gpu::cg_chunk" tests/gpu_cg_chunk_test.cpp)
    # E19 run window: the solve monitor on the GPU engine (set-up polls, iteration 0 and the
    # chunk boundaries, byte neutrality, cancel at every point with reuse of the same backend,
    # and the CPU fallback's reports).
    cryo_add_gpu_test(gpu_cg_monitor_test "gpu::cg_monitor" tests/gpu_cg_monitor_test.cpp)
    # ~500k-cell slab, timestamped coarse chunks (two-tier fine prefix excluded), ≤ 2 ms/iter.
    cryo_add_gpu_test(gpu_cg_perf_test "gpu::cg_perf" tests/gpu_cg_perf_test.cpp)
    # Per-context dispatch coexistence (the in-app GPU enabler): a volk-driven "window" device
    # stays live and bit-identical while the conduction context creates, solves twice, and
    # tears down beside it.
    cryo_add_gpu_test(gpu_context_coexist_test "gpu::context_coexist"
                      tests/gpu_context_coexist_test.cpp)
  endif()
endif()
