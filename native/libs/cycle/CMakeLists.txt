# libs/cycle — N2.2 cycle-engine port (chunk 1: constants + solverUtils, the foundation).
#
# File-per-module 1:1 transliteration of src/engine/cycle/{constants,solverUtils}.ts
# (docs/design/v3alpha-native-foundation.md, binding conventions). The remaining chunk-2 pure
# modules (lineLoss/compressor/hx/captube) and the props_spot_test land in the next commit;
# loopModel/singleStage/cascade in a later session (after Fable review of solverUtils).
#
#   cryo_cycle : STATIC lib. Links cryo_core_headers (cryo/types.hpp) PUBLIC so consumers see the
#                contract types. Strict warnings + strict FP.
#
# Determinism grep-guard (below): the conduction sibling owns the shared pattern; libs/cycle
# carries its own small guard forbidding Date-like / rand-like calls in its sources (the cycle
# modules must be pure functions of their inputs — no wall clock, no RNG).

# --------------------------------------------------------------------------------------------
# cryo_cycle static library
# --------------------------------------------------------------------------------------------
add_library(cryo_cycle STATIC
  src/constants.cpp
  src/solverUtils.cpp)
target_include_directories(cryo_cycle PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(cryo_cycle PUBLIC cryo_core_headers)
cryo_target_warnings(cryo_cycle)
cryo_fp_strict(cryo_cycle)

# --------------------------------------------------------------------------------------------
# Determinism grep-guard (libs/cycle-local). Pure-CMake (portable to MSVC CI — no grep binary):
# read each of our sources and FATAL_ERROR if any forbidden Date-like / rand-like token appears.
# Runs at configure time so a violation blocks the build immediately.
# --------------------------------------------------------------------------------------------
set(_cycle_guard_sources
  src/constants.cpp
  src/solverUtils.cpp
  include/cryo/cycle/constants.hpp
  include/cryo/cycle/solverUtils.hpp)
# Forbidden non-determinism sources. Word-ish anchors so ordinary identifiers don't false-trip.
set(_cycle_forbidden
  "std::rand"
  "[^a-zA-Z_]rand[ \t]*\\("
  "srand"
  "random_device"
  "mt19937"
  "std::time"
  "[^a-zA-Z_]time[ \t]*\\("
  "system_clock"
  "steady_clock"
  "high_resolution_clock"
  "::now[ \t]*\\(")
foreach(_src ${_cycle_guard_sources})
  file(READ "${CMAKE_CURRENT_SOURCE_DIR}/${_src}" _contents)
  foreach(_pat ${_cycle_forbidden})
    if(_contents MATCHES "${_pat}")
      message(FATAL_ERROR
        "libs/cycle determinism guard: forbidden non-deterministic token matching /${_pat}/ "
        "found in ${_src}. The cycle modules must be pure functions of their inputs "
        "(no wall clock, no RNG).")
    endif()
  endforeach()
endforeach()

# --------------------------------------------------------------------------------------------
# ctests
# --------------------------------------------------------------------------------------------
if(CRYO_BUILD_TESTS)
  # ---- solverUtils unit tests (label cpu; no CoolProp needed) ----
  foreach(_t cycle_solver_utils)
    add_executable(${_t}_test tests/${_t}_test.cpp)
    target_link_libraries(${_t}_test PRIVATE cryo_cycle cryo_core_headers)
    target_include_directories(${_t}_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    cryo_target_warnings(${_t}_test)
    cryo_fp_strict(${_t}_test)
    add_test(NAME "cycle::${_t}" COMMAND ${_t}_test)
    set_tests_properties("cycle::${_t}" PROPERTIES LABELS "cpu")
  endforeach()
endif()
