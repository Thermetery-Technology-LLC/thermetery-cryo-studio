# libs/coupled — v0.5 coupled solve-for-power (D-V5-1). 1:1 transliteration of
# src/engine/coupled/index.ts (runCoupledPlate): re-solves the cycle at each candidate load so the
# reported allowable is LOOP-limited (bindingConstraint may be 'loop'), for a From-cycle flooded pool.
#
# CoolProp LANE: uses buildSatTable (cryo_props) + solveSystem (cryo_cycle) + simulatePlate
# (cryo_plate) + the single-sourced solve-for feasibility helpers (cryo/plate/solve_for.hpp). The
# whole lib is CRYO_BUILD_COOLPROP-gated because cryo_props (buildSatTable's home) only exists behind
# that option. The app-dev preset (dev-w64devkit-full) has CoolProp ON.

if(CRYO_BUILD_COOLPROP)
  add_library(cryo_coupled STATIC src/coupled.cpp src/cycle_htc.cpp src/transient_pool.cpp src/plate_loop.cpp
    src/adaptive_station.cpp # E16: fixed physical mesh across full station/secondary iteration
    src/secondary_loop.cpp   # E15/M1: the secondary coolant loop closure driver
    src/cycle_sink.cpp)      # E15/M3: withThermalEvaporator + the memoised cycle-sink evaluator
  target_include_directories(cryo_coupled
    PUBLIC  "${CMAKE_CURRENT_SOURCE_DIR}/include"
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(cryo_coupled PUBLIC cryo_core cryo_conduction cryo_cycle cryo_plate cryo_props)
  # coupled.cpp (runCoupledPlate) needs makeCachedProps from cryo_props (libs/props/src/props_cache.hpp)
  # — the same PRIVATE-include idiom cryo_cycle uses for its per-solve wrap.
  target_include_directories(cryo_coupled PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../props/src")
  cryo_target_warnings(cryo_coupled)
  cryo_fp_strict(cryo_coupled)

  if(CRYO_BUILD_TESTS)
    set(_coupled_test_env "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")
    add_executable(coupled_adaptive_station_test tests/adaptive_station_test.cpp)
    target_link_libraries(coupled_adaptive_station_test PRIVATE cryo_coupled)
    cryo_target_warnings(coupled_adaptive_station_test)
    cryo_fp_strict(coupled_adaptive_station_test)
    add_test(NAME "coupled::adaptive_station" COMMAND coupled_adaptive_station_test)
    set_tests_properties("coupled::adaptive_station" PROPERTIES LABELS "cpu;coupled")

    add_executable(coupled_adaptive_test tests/adaptive_coupled_test.cpp)
    target_link_libraries(coupled_adaptive_test PRIVATE cryo_coupled cryo_props)
    cryo_target_warnings(coupled_adaptive_test)
    cryo_fp_strict(coupled_adaptive_test)
    add_test(NAME "coupled::adaptive" COMMAND coupled_adaptive_test)
    set_tests_properties("coupled::adaptive" PROPERTIES LABELS "cpu;coupled;coolprop;adaptive")

    # D-V5-6 unit gate: the cascade CHF rig (loop-limited), infeasible-at-zero, loop-generous
    # single-stage, and determinism — REAL CoolProp (makeCoolPropBackend), the real run path. Needs
    # the plate stl primitives (parseSTL/scaleMesh/rotateMesh90/splitComponents) on the plate public
    # include path, already visible via cryo_plate.
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/coupled_test.cpp")
      add_executable(coupled_coupled_test tests/coupled_test.cpp)
      target_link_libraries(coupled_coupled_test PRIVATE cryo_coupled cryo_props cryo_test_support nlohmann_json)
      target_include_directories(coupled_coupled_test PRIVATE
        "${CMAKE_SOURCE_DIR}/libs/conduction/src")
      cryo_target_warnings(coupled_coupled_test)
      cryo_fp_strict(coupled_coupled_test)
      add_test(NAME "coupled::coupled" COMMAND coupled_coupled_test)
      set_tests_properties("coupled::coupled" PROPERTIES
        LABELS "cpu;coupled;coolprop"
        ENVIRONMENT "${_coupled_test_env}")
    endif()

    # D-V5-6 SYSTEM parity gate (Lane D): every coupled-* golden the ownership manifest delegates to
    # coupled::coupled_golden re-solved through cryo::coupled::runCoupledPlate on REAL CoolProp and
    # gated against the web (wasm-cpu) oracle (tolerance + exact discrete fields — the
    # plate::flooded_coolprop precedent). Parses the attached SystemSpec through cryo_core's
    # json_adapters (on cryo_coupled's PUBLIC include path) and the plate seed from the generator.
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/coupled_golden_test.cpp")
      add_executable(coupled_golden_test tests/coupled_golden_test.cpp)
      target_link_libraries(coupled_golden_test PRIVATE cryo_coupled cryo_props cryo_test_support nlohmann_json)
      cryo_target_warnings(coupled_golden_test)
      cryo_fp_strict(coupled_golden_test)
      add_test(NAME "coupled::coupled_golden" COMMAND coupled_golden_test)
      set_tests_properties("coupled::coupled_golden" PROPERTIES
        LABELS "cpu;coupled;coolprop;golden"
        ENVIRONMENT "${_coupled_test_env}")
    endif()

    # v0.7.2 (Lane C) PARALLEL-STAGE-1 equivalence gate: every coupled-* case the ownership manifest
    # delegates to coupled::coupled_golden, solved TWICE on REAL CoolProp — sequentially (auxProps
    # absent) and in parallel (auxProps = a second makeCoolPropBackend()) — with the two results
    # compared EXACTLY (f32 field, warning list incl. text, every solveForResult field). Also prints
    # per-case sequential-vs-parallel wall times, the only place that speedup is measurable: the
    # headless CLI stays sequential so the CLI byte-determinism gate keeps covering that path.
    # Same deps/labels as coupled_golden (cases + SystemSpec ADL + real CoolProp).
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/coupled_parallel_test.cpp")
      add_executable(coupled_parallel_test tests/coupled_parallel_test.cpp)
      target_link_libraries(coupled_parallel_test PRIVATE cryo_coupled cryo_props cryo_test_support nlohmann_json)
      cryo_target_warnings(coupled_parallel_test)
      cryo_fp_strict(coupled_parallel_test)
      add_test(NAME "coupled::coupled_parallel" COMMAND coupled_parallel_test)
      set_tests_properties("coupled::coupled_parallel" PROPERTIES
        LABELS "cpu;coupled;coolprop"
        ENVIRONMENT "${_coupled_test_env}")
    endif()

    # E13/P2 (D-E13-8 amended, D-E13-12..16) LANE gate: cryo::coupled::runPlateLoop over a
    # "branches of series stations" spec. The synthetic cases drive runPlateLoopWith's injected
    # evaluator (no CoolProp call at all — the stage1_cancel synthetic-predicate precedent); the
    # identity / bookkeeping / real-split cases run the REAL path on REAL CoolProp
    # (makeCoolPropBackend + buildSatTable), which is why the binary lives inside this guard.
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/plate_loop_test.cpp")
      add_executable(coupled_plate_loop_test tests/plate_loop_test.cpp)
      target_link_libraries(coupled_plate_loop_test PRIVATE cryo_coupled cryo_props cryo_test_support nlohmann_json)
      target_include_directories(coupled_plate_loop_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src")
      cryo_target_warnings(coupled_plate_loop_test)
      cryo_fp_strict(coupled_plate_loop_test)
      add_test(NAME "coupled::plate_loop" COMMAND coupled_plate_loop_test)
      set_tests_properties("coupled::plate_loop" PROPERTIES
        LABELS "cpu;coupled;coolprop"
        ENVIRONMENT "${_coupled_test_env}")
    endif()

    # E15/M1 (D-E15-16) LANE gate: cryo::coupled::runSecondaryLoopWith — the closure driver over
    # the shipped loop. The analytic cases drive the injected evaluator on a hand-built constant-cp
    # table (NO CoolProp call); the MEG-30 % / MPG-40 % / Water cases build REAL INCOMP / HEOS
    # tables through buildCoolantTable (cryo_props). RECORDED DEVIATION from D-E15-16's "registered
    # outside the guard": cryo_coupled itself only exists behind CRYO_BUILD_COOLPROP, so the driver
    # has no CoolProp-free link target; the binary therefore lives inside this guard.
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/secondary_loop_test.cpp")
      add_executable(coupled_secondary_loop_test tests/secondary_loop_test.cpp)
      target_link_libraries(coupled_secondary_loop_test PRIVATE cryo_coupled cryo_props cryo_test_support nlohmann_json)
      target_include_directories(coupled_secondary_loop_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src")
      cryo_target_warnings(coupled_secondary_loop_test)
      cryo_fp_strict(coupled_secondary_loop_test)
      add_test(NAME "coupled::secondary_loop" COMMAND coupled_secondary_loop_test)
      set_tests_properties("coupled::secondary_loop" PROPERTIES
        LABELS "cpu;coupled;coolprop"
        ENVIRONMENT "${_coupled_test_env}")
    endif()

    # Determinism grep-guard: no time()/rand()/std::random/std::chrono in coupled sources (D-V5-6,
    # mirror of libs/plate). Always registered (pure cmake, no CoolProp needed).
    add_test(NAME "coupled::determinism_guard"
             COMMAND "${CMAKE_COMMAND}"
                     -DCOUPLED_SRC_DIR=${CMAKE_CURRENT_SOURCE_DIR}/src
                     -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/DeterminismGuard.cmake")
    set_tests_properties("coupled::determinism_guard" PROPERTIES LABELS "determinism;coupled")
  endif()
endif()

# Issue #62: synthetic stage-1 predicates pin cooperative cancellation between capacity /
# turndown probes without paying for a real CoolProp search. Keep the pure helper checks in the
# ordinary CPU lane; a full build additionally exercises the public cancellation result shape.
if(CRYO_BUILD_TESTS)
  add_executable(coupled_stage1_cancel_test tests/stage1_cancel_test.cpp)
  target_include_directories(coupled_stage1_cancel_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src")
  if(CRYO_BUILD_COOLPROP)
    target_link_libraries(coupled_stage1_cancel_test PRIVATE cryo_coupled)
  else()
    target_compile_definitions(coupled_stage1_cancel_test PRIVATE
      CRYO_STAGE1_CANCEL_HELPERS_ONLY=1)
    target_link_libraries(coupled_stage1_cancel_test PRIVATE cryo_cycle cryo_plate)
  endif()
  cryo_target_warnings(coupled_stage1_cancel_test)
  cryo_fp_strict(coupled_stage1_cancel_test)
  add_test(NAME "coupled::stage1_cancel" COMMAND coupled_stage1_cancel_test)
  set_tests_properties("coupled::stage1_cancel" PROPERTIES LABELS "cpu;coupled")

  # E13/P2 (D-E13-15): the parallel-BRANCH split is header-only and COOLPROP-FREE, so its module
  # gate is registered OUTSIDE the CoolProp guard (beside stage1_cancel) — the split algorithm
  # keeps a gate on a CoolProp-off build. Reads native/tests/fixtures/modules/plateLoopSplit.
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/plate_loop_split_test.cpp")
    add_executable(coupled_plate_loop_split_test tests/plate_loop_split_test.cpp)
    target_include_directories(coupled_plate_loop_split_test PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(coupled_plate_loop_split_test PRIVATE cryo_core cryo_test_support nlohmann_json)
    cryo_target_warnings(coupled_plate_loop_split_test)
    cryo_fp_strict(coupled_plate_loop_split_test)
    add_test(NAME "coupled::plate_loop_split" COMMAND coupled_plate_loop_split_test)
    set_tests_properties("coupled::plate_loop_split" PROPERTIES LABELS "cpu;coupled")
  endif()
endif()
