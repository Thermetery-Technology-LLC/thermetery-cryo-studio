# ============================================================================================
# plate_e2e_import.cmake — driver for the E4/P1 mesh-import gate (cryostudio::plate_e2e_import).
#
# Runs the cpu-evap import design through the REAL import pipeline (loadDesign → importPlateMesh
# with the saved meshImport transforms → beginRunPlate → simulatePlate → finishRunPlate) twice
# and byte-compares the canonical dump (determinism). The first run additionally asserts, via
# the exe exit code:
#   --check-plate-mesh 66x66x79,2.5 : the derived merged mesh's bbox extents (mm) — holds ONLY
#                                     when the -y load face was baked AND the mounting frame is
#                                     hidden (raw envelope 110x139x90; unrotated pot 66x75x66)
#   --check-input-vs-lower          : new-UI-path PlateSimInput == lowerDesign's, given the
#                                     derived merged mesh as the lowering geometry
#   --plate-async                   : SolverThread::submitPlateAuto byte-matches the sync solve
# COOLPROP-free (the fixture solves E0/allExceptBase). Requires EXE, FIXTURE and STL; OUT1/OUT2
# are the two canonical dump paths.
# ============================================================================================
if(NOT EXE OR NOT FIXTURE OR NOT STL)
  message(FATAL_ERROR "plate_e2e_import: EXE, FIXTURE and STL must be set")
endif()

execute_process(
  COMMAND "${EXE}" --open "${FIXTURE}" --import-stl "${STL}" --run-plate
  RESULT_VARIABLE pendingRc ERROR_VARIABLE pendingError OUTPUT_VARIABLE pendingOutput)
if(pendingRc EQUAL 0 OR NOT pendingError MATCHES "Geometry revision needs review")
  message(FATAL_ERROR "plate_e2e_import: legacy indices must require explicit migration review: ${pendingError}")
endif()

execute_process(
  COMMAND "${EXE}" --open "${FIXTURE}" --import-stl "${STL}" --accept-legacy-bindings
          --save-plate-project "${OUT1}.design.json" --check-plate-mesh "66x66x79,2.5"
          --run-plate --check-input-vs-lower --plate-async --dump-plate-json "${OUT1}"
  RESULT_VARIABLE rc1)
if(NOT rc1 EQUAL 0)
  message(FATAL_ERROR "plate_e2e_import: first run failed (exit ${rc1})")
endif()

execute_process(
  COMMAND "${EXE}" --open "${OUT1}.design.json" --run-plate --check-input-vs-lower
          --dump-plate-json "${OUT2}"
  RESULT_VARIABLE rc2)
if(NOT rc2 EQUAL 0)
  message(FATAL_ERROR "plate_e2e_import: second run failed (exit ${rc2})")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E compare_files "${OUT1}" "${OUT2}"
  RESULT_VARIABLE cmp)
if(NOT cmp EQUAL 0)
  message(FATAL_ERROR "plate_e2e_import: non-deterministic dump — ${OUT1} != ${OUT2}")
endif()

message(STATUS "plate_e2e_import: PASS")
