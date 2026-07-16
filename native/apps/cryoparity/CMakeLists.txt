# ============================================================================================
# apps/cryoparity — the parity-ledger CLI (C1 hardening; design D-N7 + C1-hardening row).
#
# Headless program that builds a fail-closed coverage ledger for every system golden. It executes
# the aggregate cycle/E0 subset and records specialized cases with their registered ctest owner.
# The machine-readable ledger is the release manager's one-view coverage report.
#
# GUARD: the target needs BOTH
#   * cryo_props / cryo_cycle behind CRYO_BUILD_COOLPROP (the cycle-* system solve path), and
#   * cryo_test_support behind CRYO_BUILD_TESTS (the golden loaders + comparators it reuses).
# When either is OFF those libraries do not exist, so we simply do not define the target (and
# skip its smoke ctest). This mirrors how libs/cycle guards cycle_golden_test on COOLPROP and
# how the whole tests block guards on CRYO_BUILD_TESTS. The dev-w64devkit / ci-* presets all set
# CRYO_BUILD_TESTS=ON; CRYO_BUILD_COOLPROP is passed -ON for the release parity build (README).
# ============================================================================================
if(NOT (CRYO_BUILD_COOLPROP AND CRYO_BUILD_TESTS))
  message(STATUS "cryoparity: skipped (needs CRYO_BUILD_COOLPROP=ON AND CRYO_BUILD_TESTS=ON)")
  return()
endif()

add_executable(cryoparity main.cpp)

# cryo_cycle+cryo_props: the cycle-* solve path (solveSystem + makeCoolPropBackend).
# cryo_conduction: the plate-e0 conduction solve path (makeConductionBackend + faces port).
# cryo_core: json_adapters (SystemSpec parse, SystemResult serialize) — also arrives via
#            cryo_test_support's PUBLIC link, listed explicitly for clarity.
# cryo_test_support: the shared golden loaders (loadSystemCase/Expected) + comparators
#                    (compareF64Arrays, compareWarningSets) — the actual shared support the
#                    task says to reuse. nlohmann_json for the ledger (de)serialization.
target_link_libraries(cryoparity PRIVATE
  cryo_cycle
  cryo_props
  cryo_conduction
  cryo_core
  cryo_test_support
  nlohmann_json)

# The conduction plate path needs faces.hpp, which lives in the conduction PRIVATE src dir
# (exactly how conduction_golden_test reaches it). Add that include dir here too.
target_include_directories(cryoparity PRIVATE
  "${CMAKE_SOURCE_DIR}/libs/conduction/src")

# Git sha for the ledger. Computed at configure time by the top-level CMakeLists (CRYO_GIT_SHA,
# "unknown" fallback) and threaded through as a compile definition (design: "-DCRYO_GIT_SHA
# compile definition wired in CMake with a fallback 'unknown'"). The runtime keeps a ../.git
# read as a secondary fallback so a binary built with a stale/unknown define still keys itself.
target_compile_definitions(cryoparity PRIVATE
  "CRYO_GIT_SHA=\"${CRYO_GIT_SHA}\""
  "CRYO_VALIDATION_DIR_DEFAULT=\"${CRYO_VALIDATION_DIR}\""
  # The build root whose generated CTestTestfile.cmake tree lists every registered ctest — the
  # delegated-owner gate (review contracts#4) reads it to fail-closed on an unregistered owner.
  "CRYO_CTEST_MANIFEST_DIR_DEFAULT=\"${CMAKE_BINARY_DIR}\"")

cryo_target_warnings(cryoparity)
cryo_fp_strict(cryoparity)

# ---- ctest: cryoparity::smoke (labels cpu;coolprop;golden) --------------------------------
# Runs the CLI on the CPU backend against a scratch ledger, asserts exit 0 and that the ledger
# parses + has >=5 executed cases all "pass", with every skip explicitly delegated. The assertion
# logic lives in a small pure-CMake
# runner script (portable to MSVC CI — no jq/python dependency; nlohmann is C++-only). The CLI
# itself writes the ledger; the runner greps the summary counts out of it.
add_test(NAME "cryoparity::smoke"
  COMMAND ${CMAKE_COMMAND}
    "-DCRYOPARITY_EXE=$<TARGET_FILE:cryoparity>"
    "-DCRYOPARITY_OUT=${CMAKE_CURRENT_BINARY_DIR}/parity-smoke.json"
    "-DCRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}"
    "-DCRYO_CTEST_MANIFEST_DIR=${CMAKE_BINARY_DIR}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/smoke.cmake")
set_tests_properties("cryoparity::smoke" PROPERTIES
  LABELS "cpu;coolprop;golden"
  ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR};CRYO_CTEST_MANIFEST_DIR=${CMAKE_BINARY_DIR}")
