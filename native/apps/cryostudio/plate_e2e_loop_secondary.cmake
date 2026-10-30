# ============================================================================================
# plate_e2e_loop_secondary.cmake — driver for the E15/M1 secondary-loop CLI gate
# (cryostudio::plate_e2e_loop_secondary_setpoint).
#
# Runs the MCA-28 % brine setpoint-sink loop fixture (owner decisions 2026-10-30: first IPA, then a brine for a
# functional demo at -15 C) through the store path (loadDesign →
# beginRunPlateLoop → preparePlateLoopRun with the loop's own fluid → runPlateLoop → the
# secondary driver → finishRunPlateLoop) at CRYO_HOST_THREADS=1 / --cpu-threads 1 and =4 / 4 and
# byte-compares the canonical loop dumps (acceptance (x): thread byte-replay), then asserts the
# dump's shape: the `secondary` block is present with closureIterations 1, the fluid is the demo
# brine, no SP_BOILING_ONSET / SP_HIGH_EXIT_DT leaked (dome-less table), and the 200 W plate stays
# inside the brine's validity range (NO COOLANT_TABLE_CEILING). Requires EXE and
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
if(NOT dump MATCHES "\"fluid\":\"INCOMP::MCA-28%\"")
  message(FATAL_ERROR "plate_e2e_loop_secondary: the dump does not name the demo brine INCOMP::MCA-28%")
endif()
if(dump MATCHES "SP_BOILING_ONSET")
  message(FATAL_ERROR "plate_e2e_loop_secondary: SP_BOILING_ONSET leaked onto a dome-less brine table")
endif()
if(dump MATCHES "SP_HIGH_EXIT_DT")
  message(FATAL_ERROR "plate_e2e_loop_secondary: SP_HIGH_EXIT_DT leaked onto a dome-less brine table")
endif()
if(dump MATCHES "COOLANT_TABLE_CEILING")
  message(FATAL_ERROR "plate_e2e_loop_secondary: the functional demo must keep the plate wall inside the brine's property-validity range (COOLANT_TABLE_CEILING present)")
endif()
if(dump MATCHES "COOLANT_BELOW_FREEZE" OR dump MATCHES "COOLANT_FREEZE_MARGIN")
  message(FATAL_ERROR "plate_e2e_loop_secondary: no freeze row may fire on the demo; the brine sits well above its freeze point")
endif()
if(NOT dump MATCHES "\"freezeT\":234.17")
  message(FATAL_ERROR "plate_e2e_loop_secondary: the MCA-28% table's freezeT (234.17 K) is not in the dump")
endif()

# The freeze REFUSAL arm: the same design with the setpoint at 230 K, below the MCA-28% freeze point (234.17 K), must
# refuse at the prep with COOLANT_BELOW_FREEZE named FIRST (a builder clip row must not mask it).
file(READ "${FIXTURE}" design)
string(REPLACE "\"supplyT\": 258.15" "\"supplyT\": 230" design "${design}")
string(REPLACE "\"temperature\": 258.15" "\"temperature\": 230" design "${design}")
set(frozen "${OUT1}.frozen.design.json")
file(WRITE "${frozen}" "${design}")
execute_process(
  COMMAND "${EXE}" --open "${frozen}" --plate-use-sample --run-plate-loop
  RESULT_VARIABLE rc3 OUTPUT_VARIABLE out3 ERROR_VARIABLE err3)
if(rc3 EQUAL 0)
  message(FATAL_ERROR "plate_e2e_loop_secondary: the 230 K setpoint below freezeT did not refuse")
endif()
if(NOT "${err3}" MATCHES "run-plate-loop: Coolant INCOMP::MCA-28%: the chiller setpoint 230.000000 K is at or below the fluid's freezing point 234.174997 K")
  message(FATAL_ERROR "plate_e2e_loop_secondary: the refusal does not name COOLANT_BELOW_FREEZE first:\n${err3}")
endif()
string(REGEX MATCH "run-plate-loop ok=1[^\n]*" verdict "${log1}")
message(STATUS "plate_e2e_loop_secondary: PASS (byte-replay threads 1 vs 4 = MATCH) ${verdict}")
