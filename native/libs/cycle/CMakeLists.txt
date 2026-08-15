# libs/cycle — N2.2 cycle-engine port (chunks 1–2: the pure foundation modules).
#
# File-per-module 1:1 transliteration of src/engine/cycle/{constants,solverUtils,lineLoss,
# compressor,hx,captube}.ts (docs/design/v3alpha-native-foundation.md, binding conventions).
# loopModel/singleStage/cascade land in a later session (after Fable review of solverUtils).
#
#   cryo_cycle : STATIC lib. Links cryo_core_headers (cryo/types.hpp: LineSpec, CompressorParams)
#                PUBLIC so consumers see the contract types. lineLoss.hpp signatures are kept
#                free-standing for the E1 march port (request R3). Strict warnings + strict FP.
#
# Determinism grep-guard (below): the conduction sibling owns the shared pattern; libs/cycle
# carries its own small guard forbidding Date-like / rand-like calls in its sources (the cycle
# modules must be pure functions of their inputs — no wall clock, no RNG).

# --------------------------------------------------------------------------------------------
# cryo_cycle static library
# --------------------------------------------------------------------------------------------
add_library(cryo_cycle STATIC
  src/constants.cpp
  src/solverUtils.cpp
  src/lineLoss.cpp
  src/compressor.cpp
  src/hx.cpp
  src/captube.cpp
  # ---- N2.2 chunks 3–5 (this session): the remaining cycle modules ----
  src/loopModel.cpp
  src/lineSegments.cpp
  src/charge.cpp
  src/report.cpp
  src/resultAnalysis.cpp
  src/warnings.cpp
  src/env.cpp
  src/singleStage.cpp
  src/cascade.cpp
  src/cycle.cpp
  # ---- v0.7 probe-efficiency change set: the cycle warm-start seed seam (tested, UNWIRED) ----
  src/seed.cpp
  # ---- E10γ: Wolf & Pate (2002) cross-check evaluator (native-only; never the flow model) ----
  src/wolf_pate.cpp)
target_include_directories(cryo_cycle PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
# cryo_props_headers is the [F] PropsAPI contract (header-only INTERFACE, always available even
# with COOLPROP OFF) and PUBLIC-links cryo_core_headers, so the pure foundation still sees
# cryo/types.hpp exactly as before. The chunk 3–5 modules take a PropsAPI& (DI, same as TS).
target_link_libraries(cryo_cycle PUBLIC cryo_props_headers)
# cycle.cpp (solveSystem) needs makeCachedProps from cryo_props (libs/props/src/props_cache.hpp).
# That symbol lives in the COOLPROP-guarded cryo_props static lib; PRIVATE-include the props src
# dir for the header and PUBLIC-link cryo_props when present. Because cryo_cycle is a STATIC lib,
# a consumer that never references solveSystem (the pure cycle_* ctests) does NOT pull cycle.cpp's
# object in, so it links cleanly with COOLPROP OFF too (makeCachedProps stays unreferenced).
target_include_directories(cryo_cycle PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/../props/src")
if(CRYO_BUILD_COOLPROP)
  target_link_libraries(cryo_cycle PUBLIC cryo_props)
endif()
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
  src/lineLoss.cpp
  src/compressor.cpp
  src/hx.cpp
  src/captube.cpp
  src/loopModel.cpp
  src/lineSegments.cpp
  src/charge.cpp
  src/report.cpp
  src/resultAnalysis.cpp
  src/warnings.cpp
  src/env.cpp
  src/singleStage.cpp
  src/cascade.cpp
  src/cycle.cpp
  src/seed.cpp
  src/wolf_pate.cpp
  include/cryo/cycle/wolf_pate.hpp
  include/cryo/cycle/constants.hpp
  include/cryo/cycle/solverUtils.hpp
  include/cryo/cycle/lineLoss.hpp
  include/cryo/cycle/compressor.hpp
  include/cryo/cycle/hx.hpp
  include/cryo/cycle/captube.hpp
  include/cryo/cycle/loopModel.hpp
  include/cryo/cycle/lineSegments.hpp
  include/cryo/cycle/charge.hpp
  include/cryo/cycle/report.hpp
  include/cryo/cycle/resultAnalysis.hpp
  include/cryo/cycle/warnings.hpp
  include/cryo/cycle/env.hpp
  include/cryo/cycle/singleStage.hpp
  include/cryo/cycle/cascade.hpp
  include/cryo/cycle/cycle.hpp
  include/cryo/cycle/seed.hpp)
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
  # ---- Pure-module suites (label cpu; no CoolProp needed) ----
  foreach(_t cycle_solver_utils cycle_lineloss cycle_components cycle_result_analysis
             cycle_wolf_pate_applicability)
    add_executable(${_t}_test tests/${_t}_test.cpp)
    target_link_libraries(${_t}_test PRIVATE cryo_cycle cryo_core_headers)
    target_include_directories(${_t}_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    cryo_target_warnings(${_t}_test)
    cryo_fp_strict(${_t}_test)
    add_test(NAME "cycle::${_t}" COMMAND ${_t}_test)
    set_tests_properties("cycle::${_t}" PROPERTIES LABELS "cpu")
  endforeach()

  # ---- props_spot_test (label cpu;coolprop): proves the pure modules compose with cryo_props.
  # COOLPROP-guarded so the target is cleanly ABSENT when the submodule is not built (cryo_props
  # only exists behind CRYO_BUILD_COOLPROP). Uses the cryo_test_support golden loaders. ----
  if(CRYO_BUILD_COOLPROP)
    add_executable(props_spot_test tests/props_spot_test.cpp)
    target_link_libraries(props_spot_test PRIVATE cryo_cycle cryo_props cryo_test_support nlohmann_json)
    target_include_directories(props_spot_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    cryo_target_warnings(props_spot_test)
    cryo_fp_strict(props_spot_test)
    add_test(NAME "cycle::props_spot_test" COMMAND props_spot_test)
    set_tests_properties("cycle::props_spot_test" PROPERTIES
      LABELS "cpu;coolprop"
      ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")

    # ---- cycle_golden_test (label cpu;coolprop;golden): the full Gate C1 cycle parity battery.
    # Parses each cycle-* SystemSpec via cryo_core's json_adapters (transitively through
    # cryo_test_support), solves with cryo::cycle::solveSystem + makeCoolPropBackend, and gates
    # against the committed wasm-cpu goldens. cryo_core (json_adapters.hpp) arrives via
    # cryo_test_support's PUBLIC link; nlohmann_json for the result (de)serialization. ----
    add_executable(cycle_golden_test tests/cycle_golden_test.cpp)
    target_link_libraries(cycle_golden_test PRIVATE
      cryo_cycle cryo_props cryo_core cryo_test_support nlohmann_json)
    target_include_directories(cycle_golden_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    cryo_target_warnings(cycle_golden_test)
    cryo_fp_strict(cycle_golden_test)
    add_test(NAME "cycle::cycle_golden_test" COMMAND cycle_golden_test)
    set_tests_properties("cycle::cycle_golden_test" PROPERTIES
      LABELS "cpu;coolprop;golden"
      ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")

    # ---- cycle_flooded_test (label cpu;coolprop): E4/P4 flooded cycle exit, solver-level.
    # Transliterates the web cycle test additions (flooded ⇒ saturated suction + TXV bypass;
    # non-flooded byte-identity; setpoint-warning gating; cascade low-loop pin). Specs are
    # built in code (cycle.test.ts style) — no golden ledger needed, but json_adapters
    # (via cryo_core + cryo_test_support includes) serialize the byte-identity checks. ----
    add_executable(cycle_flooded_test tests/cycle_flooded_test.cpp)
    target_link_libraries(cycle_flooded_test PRIVATE
      cryo_cycle cryo_props cryo_core cryo_test_support nlohmann_json)
    target_include_directories(cycle_flooded_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    cryo_target_warnings(cycle_flooded_test)
    cryo_fp_strict(cycle_flooded_test)
    add_test(NAME "cycle::cycle_flooded_test" COMMAND cycle_flooded_test)
    set_tests_properties("cycle::cycle_flooded_test" PROPERTIES LABELS "cpu;coolprop")

    # ---- cycle_seed_test (label cpu;coolprop): the v0.7 cycle warm-start seed seam
    # (src/seed.cpp + the singleStage/cascade warm paths + solverUtils' clampProjectPoint).
    # Transliteration of src/engine/cycle/seed.test.ts: absent ⇒ byte-identical, the stash rides
    # back invisibly for both shapes, a nearby seed lands the cold root, garbage is refused and an
    # out-of-box seed is CLAMPED (not rejected). Real CoolProp — the seam is about Newton's start
    # point. NO production caller passes `seed`; this file is what keeps the seam honest. ----
    add_executable(cycle_seed_test tests/cycle_seed_test.cpp)
    target_link_libraries(cycle_seed_test PRIVATE
      cryo_cycle cryo_props cryo_core cryo_test_support nlohmann_json)
    target_include_directories(cycle_seed_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    cryo_target_warnings(cycle_seed_test)
    cryo_fp_strict(cycle_seed_test)
    add_test(NAME "cycle::cycle_seed_test" COMMAND cycle_seed_test)
    set_tests_properties("cycle::cycle_seed_test" PROPERTIES LABELS "cpu;coolprop")

    # ---- cycle_slhx_sweep_test (label cpu;coolprop): E10β refrigerant sweep — the ε-NTU
    # component chain across the FULL curated fluid list (standing decision: never prune;
    # R1234ze(E) membership asserted) plus the auto-scaled solve-tier subset. ----
    add_executable(cycle_slhx_sweep_test tests/cycle_slhx_sweep_test.cpp)
    target_link_libraries(cycle_slhx_sweep_test PRIVATE
      cryo_cycle cryo_props cryo_core cryo_test_support nlohmann_json)
    target_include_directories(cycle_slhx_sweep_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    cryo_target_warnings(cycle_slhx_sweep_test)
    cryo_fp_strict(cycle_slhx_sweep_test)
    add_test(NAME "cycle::cycle_slhx_sweep_test" COMMAND cycle_slhx_sweep_test)
    # TIMEOUT: measured ~6 s; worst case (every fluid exhausting the 8-try bore ladder + 3
    # HX back-offs ≈ 231 solves) still fits well inside 300 s — a pathological never-converging
    # ladder should fast-fail the battery, not silently balloon it (review finding).
    set_tests_properties("cycle::cycle_slhx_sweep_test" PROPERTIES
      LABELS "cpu;coolprop"
      TIMEOUT 300)
  endif()
endif()
