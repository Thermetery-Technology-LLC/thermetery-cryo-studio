# libs/conduction — the deterministic CPU-f64 conduction backend (N1.2).
#
# cryo_conduction: STATIC lib. Assembly (fdm.ts front-half port), the void/face collection
# (voxelize.ts ports), and the deterministic threaded Jacobi-PCG (D-N5). Public surface is
# include/cryo/conduction.hpp. Strict warnings + deterministic FP everywhere.
#
# The N1.3 GPU backend (vk/) lands later behind the same public surface; nothing here depends
# on Vulkan, so this lib builds on the MSVC/GCC portability matrix with no SDK.

# std::jthread + std::latch need a threading backend (pthreads under GCC/w64devkit).
find_package(Threads REQUIRED)

add_library(cryo_conduction STATIC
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

  # Analytic anchors (1-D column + slab) — label cpu.
  cryo_add_conduction_test(conduction_anchor_test tests/conduction_anchor_test.cpp)
  add_test(NAME "cpu::conduction_anchor" COMMAND conduction_anchor_test)
  set_tests_properties("cpu::conduction_anchor" PROPERTIES LABELS "cpu")

  # Determinism: byte-identical T[] + residual history at threads 1/8/16 + reruns — label cpu.
  cryo_add_conduction_test(conduction_determinism_test tests/conduction_determinism_test.cpp)
  add_test(NAME "cpu::conduction_determinism" COMMAND conduction_determinism_test)
  set_tests_properties("cpu::conduction_determinism" PROPERTIES LABELS "cpu")

  # End-to-end golden parity vs plate-e0-sample-200w + faces cross-check vs voxelize goldens.
  cryo_add_conduction_test(conduction_golden_test tests/conduction_golden_test.cpp)
  add_test(NAME "cpu::conduction_golden" COMMAND conduction_golden_test)
  set_tests_properties("cpu::conduction_golden" PROPERTIES
    LABELS "cpu;golden"
    ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")

  # Grep-guard: no nondeterminism sources in the solver sources.
  add_test(NAME "cpu::conduction_grep_guard"
    COMMAND ${CMAKE_COMMAND}
      -DCONDUCTION_SRC_DIR=${CMAKE_CURRENT_SOURCE_DIR}/src
      -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/grep_guard.cmake)
  set_tests_properties("cpu::conduction_grep_guard" PROPERTIES LABELS "cpu")
endif()
