# ============================================================================================
# plate_e2e_ui.cmake — driver for the N7 plate-lab parity gate (cryostudio::plate_e2e_ui).
#
# Runs the E1 sample design through the NEW UI path (loadDesign → beginRunPlate → shared
# channelsPrep → simulatePlate → finishRunPlate) twice and byte-compares the canonical dump
# (determinism). The first run additionally asserts, via the exe exit code:
#   --check-input-vs-lower : the new-UI-path PlateSimInput == cryo::plate::lowerDesign's, PRE-PREP
#   --plate-async          : the same input through SolverThread::submitPlateAuto byte-matches sync
# Requires EXE and FIXTURE; OUT1/OUT2 are the two canonical dump paths.
# ============================================================================================
if(NOT EXE OR NOT FIXTURE)
  message(FATAL_ERROR "plate_e2e_ui: EXE and FIXTURE must be set")
endif()

execute_process(
  COMMAND "${EXE}" --open "${FIXTURE}" --plate-use-sample --run-plate
          --check-input-vs-lower --plate-async --dump-plate-json "${OUT1}"
  RESULT_VARIABLE rc1)
if(NOT rc1 EQUAL 0)
  message(FATAL_ERROR "plate_e2e_ui: first run failed (exit ${rc1})")
endif()

execute_process(
  COMMAND "${EXE}" --open "${FIXTURE}" --plate-use-sample --run-plate
          --dump-plate-json "${OUT2}"
  RESULT_VARIABLE rc2)
if(NOT rc2 EQUAL 0)
  message(FATAL_ERROR "plate_e2e_ui: second run failed (exit ${rc2})")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E compare_files "${OUT1}" "${OUT2}"
  RESULT_VARIABLE cmp)
if(NOT cmp EQUAL 0)
  message(FATAL_ERROR "plate_e2e_ui: non-deterministic dump — ${OUT1} != ${OUT2}")
endif()

message(STATUS "plate_e2e_ui: PASS")
