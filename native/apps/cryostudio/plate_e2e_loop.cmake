# ============================================================================================
# plate_e2e_loop.cmake — driver for the E13/P2 loop-of-plates CLI gate
# (cryostudio::plate_e2e_loop_parallel / cryostudio::plate_e2e_loop_series).
#
# Runs a loop-bearing design through the NEW store path (loadDesign → beginRunPlateLoop →
# preparePlateLoopRun → runPlateLoop → finishRunPlateLoop) TWICE and byte-compares the canonical
# loop dump — the determinism tripwire for the whole lane (D-E13-16 §Determinism). The dump
# carries the spec (resolved inlet + every station's canonical plate input) and the result
# (split bookkeeping, mixed exit, LOOP_* warnings, per-station plate results).
# Requires EXE and FIXTURE; OUT1/OUT2 are the two canonical dump paths.
# ============================================================================================
if(NOT EXE OR NOT FIXTURE)
  message(FATAL_ERROR "plate_e2e_loop: EXE and FIXTURE must be set")
endif()

execute_process(
  COMMAND "${EXE}" --open "${FIXTURE}" --plate-use-sample --run-plate-loop
          --dump-plate-loop-json "${OUT1}"
  RESULT_VARIABLE rc1)
if(NOT rc1 EQUAL 0)
  message(FATAL_ERROR "plate_e2e_loop: first run failed (exit ${rc1})")
endif()

execute_process(
  COMMAND "${EXE}" --open "${FIXTURE}" --plate-use-sample --run-plate-loop
          --dump-plate-loop-json "${OUT2}"
  RESULT_VARIABLE rc2)
if(NOT rc2 EQUAL 0)
  message(FATAL_ERROR "plate_e2e_loop: second run failed (exit ${rc2})")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E compare_files "${OUT1}" "${OUT2}"
  RESULT_VARIABLE cmp)
if(NOT cmp EQUAL 0)
  message(FATAL_ERROR "plate_e2e_loop: non-deterministic dump — ${OUT1} != ${OUT2}")
endif()

message(STATUS "plate_e2e_loop: PASS")
