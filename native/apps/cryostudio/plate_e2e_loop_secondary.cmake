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
# inside the brine's validity range (NO COOLANT_TABLE_CEILING). Two derived arms follow: the 230 K
# freeze refusal, and a library-IPA rerun whose station must carry exactly one COOLANT_TABLE_CEILING
# (the loop-station remap's positive half). Requires EXE and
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
# The loop-station ceiling REMAP arm (swarm review (4)): the same design with library IPA (300 K
# validity ceiling, dome-less) and each body raised from 100 W to 300 W puts the wall above the
# ceiling, so the station must carry exactly ONE COOLANT_TABLE_CEILING and none of the
# dome-referenced SP_* rows — the positive half of remapLoopCoolantWarnings, which the functional
# MCA demos never reach. E18 2D.6: under the 2D duct and entrance model (e7-sp-native-1.0.0) the
# 200 W IPA station peaks at 298.15 K (die), under the ceiling, so the arm raises the load (the
# spec 2D rule for the ceiling fixture); at 600 W the peak wall is 340.81 K (2026-11-24, Linux).
file(READ "${FIXTURE}" ipaSrc)  # fresh: the freeze arm above rewrote `design`
string(REPLACE "\"kind\": \"incomp\",\n        \"name\": \"MCA\",\n        \"massFraction\": 0.28" "\"kind\": \"library\",\n        \"name\": \"IPA\"" ipaDesign "${ipaSrc}")
if(ipaDesign STREQUAL ipaSrc)
  message(FATAL_ERROR "plate_e2e_loop_secondary: the IPA remap arm did not rewrite the fluid")
endif()
set(ipaFluidOnly "${ipaDesign}")
string(REPLACE "\"power\": 100," "\"power\": 300," ipaDesign "${ipaFluidOnly}")
if(ipaDesign STREQUAL ipaFluidOnly)
  message(FATAL_ERROR "plate_e2e_loop_secondary: the IPA remap arm did not raise the body power")
endif()
set(ipa "${OUT1}.ipa.design.json")
file(WRITE "${ipa}" "${ipaDesign}")
file(REMOVE "${OUT1}.ipa.json")
set(ENV{CRYO_HOST_THREADS} "1")
execute_process(
  COMMAND "${EXE}" --open "${ipa}" --plate-use-sample --run-plate-loop --cpu-threads 1
          --dump-plate-loop-json "${OUT1}.ipa.json"
  RESULT_VARIABLE rc4 OUTPUT_VARIABLE log4 ERROR_VARIABLE err4)
if(NOT rc4 EQUAL 0 OR NOT EXISTS "${OUT1}.ipa.json")
  message(FATAL_ERROR "plate_e2e_loop_secondary: the IPA remap arm failed (exit ${rc4})\n${log4}\n${err4}")
endif()
file(READ "${OUT1}.ipa.json" ipaDump)
string(REGEX MATCHALL "\"code\":\"COOLANT_TABLE_CEILING\"" ceilings "${ipaDump}")
list(LENGTH ceilings nCeil)
if(NOT nCeil EQUAL 1)
  message(FATAL_ERROR "plate_e2e_loop_secondary: the IPA loop station must carry exactly one COOLANT_TABLE_CEILING (got ${nCeil})")
endif()
if(ipaDump MATCHES "SP_BOILING_ONSET" OR ipaDump MATCHES "SP_HIGH_EXIT_DT")
  message(FATAL_ERROR "plate_e2e_loop_secondary: the loop-station remap left an SP_* dome row on the IPA table")
endif()

string(REGEX MATCH "run-plate-loop ok=1[^\n]*" verdict "${log1}")
message(STATUS "plate_e2e_loop_secondary: PASS (byte-replay threads 1 vs 4 = MATCH) ${verdict}")
