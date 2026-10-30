# ============================================================================================
# plate_e2e_loop_secondary_ua.cmake — driver for the E15/M2 evaporator-UA CLI gate
# (cryostudio::plate_e2e_loop_secondary_ua).
#
# Runs the MCA-28 % brine evaporatorUA-sink loop fixture (the M1 loop — 30 L/min, 2 × 6 m of 19 mm
# line — with a 1.2 kW/K evaporator at -22 C = 251.15 K) through the store path (loadDesign →
# beginRunPlateLoop → preparePlateLoopRun anchored at Tsat → runPlateLoop → the secondary driver's
# damped Picard + secant closure → finishRunPlateLoop) at CRYO_HOST_THREADS=1 / --cpu-threads 1
# and =4 / 4 and byte-compares the canonical loop dumps (acceptance (iv)/(vi): the iteration count
# and every byte are thread-stable), then asserts the dump's shape: the `secondary` block carries
# the UA fields, `closureIterations` is EXACTLY the pinned EXPECT_ITER (a realized `==` pin),
# `closureConverged` true, no LOOP_CLOSURE_NOT_CONVERGED, the fluid is the demo brine, and the
# 200 W plate stays inside the brine's validity range (NO COOLANT_TABLE_CEILING; owner
# decision 2026-10-30: "We need a functional demo"). Requires EXE, FIXTURE and EXPECT_ITER; OUT1/OUT2 are the
# two dump paths.
# ============================================================================================
if(NOT EXE OR NOT FIXTURE OR NOT EXPECT_ITER)
  message(FATAL_ERROR "plate_e2e_loop_secondary_ua: EXE, FIXTURE and EXPECT_ITER must be set")
endif()

set(ENV{CRYO_HOST_THREADS} "1")
execute_process(
  COMMAND "${EXE}" --open "${FIXTURE}" --plate-use-sample --run-plate-loop --cpu-threads 1
          --dump-plate-loop-json "${OUT1}"
  RESULT_VARIABLE rc1 OUTPUT_VARIABLE log1)
if(NOT rc1 EQUAL 0)
  message(FATAL_ERROR "plate_e2e_loop_secondary_ua: first run failed (exit ${rc1})\n${log1}")
endif()

set(ENV{CRYO_HOST_THREADS} "4")
execute_process(
  COMMAND "${EXE}" --open "${FIXTURE}" --plate-use-sample --run-plate-loop --cpu-threads 4
          --dump-plate-loop-json "${OUT2}"
  RESULT_VARIABLE rc2 OUTPUT_VARIABLE log2)
if(NOT rc2 EQUAL 0)
  message(FATAL_ERROR "plate_e2e_loop_secondary_ua: second run failed (exit ${rc2})\n${log2}")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E compare_files "${OUT1}" "${OUT2}"
  RESULT_VARIABLE cmp)
if(NOT cmp EQUAL 0)
  message(FATAL_ERROR "plate_e2e_loop_secondary_ua: thread byte-replay FAILED — ${OUT1} != ${OUT2}")
endif()

file(READ "${OUT1}" dump)
if(NOT dump MATCHES "\"secondary\":")
  message(FATAL_ERROR "plate_e2e_loop_secondary_ua: the dump carries no `secondary` block")
endif()
if(NOT dump MATCHES "\"closureIterations\":${EXPECT_ITER}[,}]")
  string(REGEX MATCH "\"closureIterations\":[0-9]+" got "${dump}")
  message(FATAL_ERROR "plate_e2e_loop_secondary_ua: closureIterations is not the pinned ${EXPECT_ITER} (got ${got})")
endif()
if(NOT dump MATCHES "\"closureConverged\":true")
  message(FATAL_ERROR "plate_e2e_loop_secondary_ua: closureConverged is not true")
endif()
if(dump MATCHES "LOOP_CLOSURE_NOT_CONVERGED")
  message(FATAL_ERROR "plate_e2e_loop_secondary_ua: the demo must converge (LOOP_CLOSURE_NOT_CONVERGED present)")
endif()
foreach(key sinkCapacityRate sinkEffectiveness closureResidualK)
  if(NOT dump MATCHES "\"${key}\":")
    message(FATAL_ERROR "plate_e2e_loop_secondary_ua: the UA field `${key}` is missing from the dump")
  endif()
endforeach()
if(NOT dump MATCHES "\"kind\":\"evaporatorUA\"")
  message(FATAL_ERROR "plate_e2e_loop_secondary_ua: the spec echo does not carry the evaporatorUA sink")
endif()
if(NOT dump MATCHES "\"fluid\":\"INCOMP::MCA-28%\"")
  message(FATAL_ERROR "plate_e2e_loop_secondary_ua: the dump does not name the demo brine INCOMP::MCA-28%")
endif()
if(dump MATCHES "SP_BOILING_ONSET")
  message(FATAL_ERROR "plate_e2e_loop_secondary_ua: SP_BOILING_ONSET leaked onto a dome-less brine table")
endif()
if(dump MATCHES "COOLANT_TABLE_CEILING")
  message(FATAL_ERROR "plate_e2e_loop_secondary_ua: the functional demo must keep the plate wall inside the brine's property-validity range (COOLANT_TABLE_CEILING present)")
endif()
if(dump MATCHES "COOLANT_BELOW_FREEZE" OR dump MATCHES "COOLANT_FREEZE_MARGIN")
  message(FATAL_ERROR "plate_e2e_loop_secondary_ua: no freeze row may fire on the demo; the brine sits well above its freeze point")
endif()
if(NOT dump MATCHES "\"freezeT\":234.17")
  message(FATAL_ERROR "plate_e2e_loop_secondary_ua: the MCA-28% table's freezeT (234.17 K) is not in the dump")
endif()

# The capability REFUSAL arm (acceptance (ii), UA → 0): the same design with UA = 1e-6 W/K must
# refuse at the DRIVER (the prep builds the table; the engine's validation refuses before any
# solve) with LOOP_SINK_INCAPABLE as the FIRST warning row, `ok` false, `plateSolves` 0 and NO
# `secondary` block — never iterate to a runaway return. A driver refusal is reported by the CLI
# as "loop degraded" with the canonical dump written first (plate_e2e_cli.cpp), so the dump is
# the proof.
file(READ "${FIXTURE}" design)
string(REPLACE "\"UA\": 1200" "\"UA\": 1e-6" design "${design}")
set(incapable "${OUT1}.incapable.design.json")
file(WRITE "${incapable}" "${design}")
set(incapableDump "${OUT1}.incapable.json")
execute_process(
  COMMAND "${EXE}" --open "${incapable}" --plate-use-sample --run-plate-loop
          --dump-plate-loop-json "${incapableDump}"
  RESULT_VARIABLE rc3 OUTPUT_VARIABLE out3 ERROR_VARIABLE err3)
if(rc3 EQUAL 0)
  message(FATAL_ERROR "plate_e2e_loop_secondary_ua: UA = 1e-6 W/K did not refuse")
endif()
if(NOT "${err3}" MATCHES "loop degraded \\(ok=0 critical=1\\)")
  message(FATAL_ERROR "plate_e2e_loop_secondary_ua: the UA = 1e-6 run did not degrade with one critical row:\n${err3}")
endif()
file(READ "${incapableDump}" refused)
if(NOT refused MATCHES "\"warnings\":\\[{\"code\":\"LOOP_SINK_INCAPABLE\",\"message\":\"evaporator-UA sink cannot hold the loop: with UA = 1e-06 W/K")
  message(FATAL_ERROR "plate_e2e_loop_secondary_ua: LOOP_SINK_INCAPABLE is not the FIRST warning row of the refused dump")
endif()
if(NOT refused MATCHES "\"ok\":false" OR NOT refused MATCHES "\"plateSolves\":0[,}]")
  message(FATAL_ERROR "plate_e2e_loop_secondary_ua: the refusal must leave ok false and plateSolves 0")
endif()
if(refused MATCHES "\"closureIterations\":")
  message(FATAL_ERROR "plate_e2e_loop_secondary_ua: a refusal must leave the `secondary` block ABSENT")
endif()
string(REGEX MATCH "run-plate-loop ok=1[^\n]*" verdict "${log1}")
message(STATUS "plate_e2e_loop_secondary_ua: PASS (byte-replay threads 1 vs 4 = MATCH, closureIterations == ${EXPECT_ITER}) ${verdict}")
