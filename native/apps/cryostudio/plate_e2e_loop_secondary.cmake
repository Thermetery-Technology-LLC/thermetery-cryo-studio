# ============================================================================================
# plate_e2e_loop_secondary.cmake — driver for the E15/M1 secondary-loop CLI gate
# (cryostudio::plate_e2e_loop_secondary_setpoint).
#
# Runs the library-IPA setpoint-sink loop fixture (owner decision 2026-10-30: IPA so the freeze
# point is not a blocker for the headline demo at -15 C) through the store path (loadDesign →
# beginRunPlateLoop → preparePlateLoopRun with the loop's own fluid → runPlateLoop → the
# secondary driver → finishRunPlateLoop) at CRYO_HOST_THREADS=1 / --cpu-threads 1 and =4 / 4 and
# byte-compares the canonical loop dumps (acceptance (x): thread byte-replay), then asserts the
# dump's shape: the `secondary` block is present with closureIterations 1, the fluid is the library
# name, no SP_BOILING_ONSET / SP_HIGH_EXIT_DT leaked (dome-less table: the 300 K IPA ceiling is
# crossed by the 200 W plate and must surface as COOLANT_TABLE_CEILING on the station). Requires EXE and
# FIXTURE; OUT1/OUT2 are the two dump paths.
# ============================================================================================
if(NOT EXE OR NOT FIXTURE)
  message(FATAL_ERROR "plate_e2e_loop_secondary: EXE and FIXTURE must be set")
endif()

set(ENV{CRYO_HOST_THREADS} "1")
execute_process(
  COMMAND "${EXE}" --open "${FIXTURE}" --plate-use-sample --run-plate-loop --cpu-threads 1
          --dump-plate-loop-json "${OUT1}"
  RESULT_VARIABLE rc1 OUTPUT_VARIABLE log1)
if(NOT rc1 EQUAL 0)
  message(FATAL_ERROR "plate_e2e_loop_secondary: first run failed (exit ${rc1})\n${log1}")
endif()

set(ENV{CRYO_HOST_THREADS} "4")
execute_process(
  COMMAND "${EXE}" --open "${FIXTURE}" --plate-use-sample --run-plate-loop --cpu-threads 4
          --dump-plate-loop-json "${OUT2}"
  RESULT_VARIABLE rc2 OUTPUT_VARIABLE log2)
if(NOT rc2 EQUAL 0)
  message(FATAL_ERROR "plate_e2e_loop_secondary: second run failed (exit ${rc2})\n${log2}")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E compare_files "${OUT1}" "${OUT2}"
  RESULT_VARIABLE cmp)
if(NOT cmp EQUAL 0)
  message(FATAL_ERROR "plate_e2e_loop_secondary: thread byte-replay FAILED — ${OUT1} != ${OUT2}")
endif()

file(READ "${OUT1}" dump)
if(NOT dump MATCHES "\"secondary\":")
  message(FATAL_ERROR "plate_e2e_loop_secondary: the dump carries no `secondary` block")
endif()
if(NOT dump MATCHES "\"closureIterations\":1[,}]")
  message(FATAL_ERROR "plate_e2e_loop_secondary: closureIterations is not 1 on the setpoint sink")
endif()
if(NOT dump MATCHES "\"closureConverged\":true")
  message(FATAL_ERROR "plate_e2e_loop_secondary: closureConverged is not true")
endif()
if(NOT dump MATCHES "\"fluid\":\"IPA\"")
  message(FATAL_ERROR "plate_e2e_loop_secondary: the dump does not name the library fluid IPA")
endif()
if(dump MATCHES "SP_BOILING_ONSET")
  message(FATAL_ERROR "plate_e2e_loop_secondary: SP_BOILING_ONSET leaked onto a dome-less table")
endif()
if(dump MATCHES "SP_HIGH_EXIT_DT")
  message(FATAL_ERROR "plate_e2e_loop_secondary: SP_HIGH_EXIT_DT leaked onto a dome-less table")
endif()
if(NOT dump MATCHES "COOLANT_TABLE_CEILING")
  message(FATAL_ERROR "plate_e2e_loop_secondary: the 200 W plate crosses IPA's 300 K validity ceiling and must raise COOLANT_TABLE_CEILING on the station")
endif()
if(dump MATCHES "COOLANT_BELOW_FREEZE" OR dump MATCHES "COOLANT_FREEZE_MARGIN")
  message(FATAL_ERROR "plate_e2e_loop_secondary: no freeze row may fire 74 K above IPA's freeze point")
endif()
if(NOT dump MATCHES "\"freezeT\":184\.0")
  message(FATAL_ERROR "plate_e2e_loop_secondary: the library table's freezeT (184 K) is not in the dump")
endif()

# The freeze REFUSAL arm: the same design with the setpoint AT IPA's freeze point (184 K) must
# refuse at the prep with COOLANT_BELOW_FREEZE named FIRST (a builder clip row must not mask it).
file(READ "${FIXTURE}" design)
string(REPLACE "\"supplyT\": 258.15" "\"supplyT\": 184" design "${design}")
string(REPLACE "\"temperature\": 258.15" "\"temperature\": 184" design "${design}")
set(frozen "${OUT1}.frozen.design.json")
file(WRITE "${frozen}" "${design}")
execute_process(
  COMMAND "${EXE}" --open "${frozen}" --plate-use-sample --run-plate-loop
  RESULT_VARIABLE rc3 OUTPUT_VARIABLE out3 ERROR_VARIABLE err3)
if(rc3 EQUAL 0)
  message(FATAL_ERROR "plate_e2e_loop_secondary: the -15 C setpoint below freezeT did not refuse")
endif()
if(NOT "${err3}" MATCHES "run-plate-loop: Coolant IPA: the chiller setpoint 184.000000 K is at or below the fluid's freezing point 184.000000 K")
  message(FATAL_ERROR "plate_e2e_loop_secondary: the refusal does not name COOLANT_BELOW_FREEZE first:\n${err3}")
endif()
string(REGEX MATCH "run-plate-loop ok=1[^\n]*" verdict "${log1}")
message(STATUS "plate_e2e_loop_secondary: PASS (byte-replay threads 1 vs 4 = MATCH) ${verdict}")
