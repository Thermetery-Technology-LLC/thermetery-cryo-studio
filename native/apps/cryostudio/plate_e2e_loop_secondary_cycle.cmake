# ============================================================================================
# plate_e2e_loop_secondary_cycle.cmake — driver for the E15/M3 fromCycle CLI gate
# (cryostudio::plate_e2e_loop_secondary_cycle).
#
# Runs the MCA-28 % brine fromCycle-sink loop fixture (the M1 loop — 30 L/min, 2 × 6 m of 19 mm
# line — bound to a single-stage R404A chiller in the Builder graph: a 3 cm³/rev compressor, an
# air condenser, a THERMAL Evaporator (UA 150 W/K) and a 7 K TXV) through the store path
# (loadDesign → the cycle pre-solve the blocker demands → beginRunPlateLoop with the compiled
# cycle spec → preparePlateLoopRun anchored at the imposed-load Te − 5 K → runSecondaryLoop with
# the cycle door → the closure re-solving the cycle per iterate → finishRunPlateLoop) at
# CRYO_HOST_THREADS=1 / --cpu-threads 1 and =4 / 4 and byte-compares the canonical loop dumps
# (acceptance (vi): thread byte-replay), then asserts the dump's shape: the `secondary` block
# carries the `cycle` readout, `closureIterations` is EXACTLY the pinned EXPECT_ITER (a realized
# `==` pin), `closureConverged` true, no LOOP_CLOSURE_NOT_CONVERGED, the fluid is the demo brine,
# and the 200 W plate stays inside the brine's validity range (NO COOLANT_TABLE_CEILING; owner
# decision 2026-10-30: "We need a functional demo"). The first run also carries
# --apply-loop-to-evaporator: the CLI applies the result into the Evaporator part, re-solves the
# cycle and checks the ARCHITECTURE-v2 §1.2 energy invariant across the seam (acceptance (i),
# exit 1 on a miss; the "OK" tokens are asserted here). Requires EXE, FIXTURE and EXPECT_ITER;
# OUT1/OUT2 are the two dump paths.
# ============================================================================================
if(NOT EXE OR NOT FIXTURE OR NOT EXPECT_ITER)
  message(FATAL_ERROR "plate_e2e_loop_secondary_cycle: EXE, FIXTURE and EXPECT_ITER must be set")
endif()

set(ENV{CRYO_HOST_THREADS} "1")
execute_process(
  COMMAND "${EXE}" --open "${FIXTURE}" --plate-use-sample --run-plate-loop --cpu-threads 1
          --apply-loop-to-evaporator --dump-plate-loop-json "${OUT1}"
  RESULT_VARIABLE rc1 OUTPUT_VARIABLE log1)
if(NOT rc1 EQUAL 0)
  message(FATAL_ERROR "plate_e2e_loop_secondary_cycle: first run failed (exit ${rc1})\n${log1}")
endif()

set(ENV{CRYO_HOST_THREADS} "4")
execute_process(
  COMMAND "${EXE}" --open "${FIXTURE}" --plate-use-sample --run-plate-loop --cpu-threads 4
          --dump-plate-loop-json "${OUT2}"
  RESULT_VARIABLE rc2 OUTPUT_VARIABLE log2)
if(NOT rc2 EQUAL 0)
  message(FATAL_ERROR "plate_e2e_loop_secondary_cycle: second run failed (exit ${rc2})\n${log2}")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E compare_files "${OUT1}" "${OUT2}"
  RESULT_VARIABLE cmp)
if(NOT cmp EQUAL 0)
  message(FATAL_ERROR "plate_e2e_loop_secondary_cycle: thread byte-replay FAILED — ${OUT1} != ${OUT2}")
endif()

# The seam (acceptance (i)) and the apply (acceptance (ii)) as the CLI reported them.
if(NOT log1 MATCHES "plate-e2e: pre-solve cycle ok=1")
  message(FATAL_ERROR "plate_e2e_loop_secondary_cycle: the cycle pre-solve did not report ok\n${log1}")
endif()
if(NOT log1 MATCHES "plate-e2e: apply-loop-to-evaporator ok mediumInletT=[0-9.]+ K mediumFlowCapacity=[0-9.]+ W/K cycleStale=1")
  message(FATAL_ERROR "plate_e2e_loop_secondary_cycle: the apply did not report ok with the two written values and a stale cycle\n${log1}")
endif()
if(NOT log1 MATCHES "plate-e2e: cycle re-solve ok=1 .* seam=[0-9.e+-]+ OK ledger=[0-9.e+-]+ OK closureIterations=${EXPECT_ITER}")
  message(FATAL_ERROR "plate_e2e_loop_secondary_cycle: the re-solved cycle did not close the energy invariant across the seam within 0.2 %\n${log1}")
endif()

file(READ "${OUT1}" dump)
if(NOT dump MATCHES "\"secondary\":")
  message(FATAL_ERROR "plate_e2e_loop_secondary_cycle: the dump carries no `secondary` block")
endif()
if(NOT dump MATCHES "\"closureIterations\":${EXPECT_ITER}[,}]")
  string(REGEX MATCH "\"closureIterations\":[0-9]+" got "${dump}")
  message(FATAL_ERROR "plate_e2e_loop_secondary_cycle: closureIterations is not the pinned ${EXPECT_ITER} (got ${got})")
endif()
if(NOT dump MATCHES "\"closureConverged\":true")
  message(FATAL_ERROR "plate_e2e_loop_secondary_cycle: closureConverged is not true")
endif()
if(dump MATCHES "LOOP_CLOSURE_NOT_CONVERGED" OR dump MATCHES "LOOP_SINK_INCAPABLE" OR dump MATCHES "LOOP_TABLE_RANGE")
  message(FATAL_ERROR "plate_e2e_loop_secondary_cycle: the demo must converge inside the table band")
endif()
if(NOT dump MATCHES "\"cycle\":{\"COP\":[0-9.]+,\"Qcond\":[0-9.]+,\"Qevap\":[0-9.]+,\"Te\":[0-9.]+,\"Wcomp\":[0-9.]+,\"cycleSolves\":${EXPECT_ITER},\"massFlow\":[0-9.e+-]+}")
  message(FATAL_ERROR "plate_e2e_loop_secondary_cycle: the `cycle` readout block is missing or malformed (one cycle solve per evaluation)")
endif()
foreach(key sinkCapacityRate sinkEffectiveness closureResidualK)
  if(NOT dump MATCHES "\"${key}\":")
    message(FATAL_ERROR "plate_e2e_loop_secondary_cycle: the field `${key}` is missing from the dump")
  endif()
endforeach()
if(NOT dump MATCHES "\"kind\":\"fromCycle\"")
  message(FATAL_ERROR "plate_e2e_loop_secondary_cycle: the spec echo does not carry the fromCycle sink")
endif()
if(NOT dump MATCHES "\"fluid\":\"INCOMP::MCA-28%\"")
  message(FATAL_ERROR "plate_e2e_loop_secondary_cycle: the dump does not name the demo brine INCOMP::MCA-28%")
endif()
if(NOT dump MATCHES "\"freezeT\":234.17")
  # Swarm review (14): the fromCycle table must carry the brine's freeze point like the other two.
  message(FATAL_ERROR "plate_e2e_loop_secondary_cycle: the MCA-28% table's freezeT (234.17 K) is not in the dump")
endif()
if(dump MATCHES "SP_BOILING_ONSET")
  message(FATAL_ERROR "plate_e2e_loop_secondary_cycle: SP_BOILING_ONSET leaked onto a dome-less brine table")
endif()
if(dump MATCHES "COOLANT_TABLE_CEILING")
  message(FATAL_ERROR "plate_e2e_loop_secondary_cycle: the functional demo must keep the plate wall inside the brine's property-validity range (COOLANT_TABLE_CEILING present)")
endif()
if(dump MATCHES "COOLANT_BELOW_FREEZE" OR dump MATCHES "COOLANT_FREEZE_MARGIN")
  message(FATAL_ERROR "plate_e2e_loop_secondary_cycle: no freeze row may fire on the demo; the brine sits well above its freeze point")
endif()

# The REFUSAL arm (acceptance (iv)): the same design with the Evaporator part swapped for a DX
# cold plate must refuse at the loop admission (loopRunBlocker) naming
# SECONDARY_LOOP_NEEDS_THERMAL_EVAPORATOR — before any table or solve (no dump is written).
file(READ "${FIXTURE}" design)
string(REPLACE "\"type\": \"evaporator\"" "\"type\": \"coldplate\"" design "${design}")
string(REGEX REPLACE "\"kind\": \"evaporator\",[ \t\r\n]*\"UA\": 150,[ \t\r\n]*\"mediumInletT\": 285.15,[ \t\r\n]*\"mediumFlowCapacity\": 300"
       "\"kind\": \"coldplate\", \"Q\": 200, \"linkedToPlateLab\": false, \"evapDP\": 0" design "${design}")
set(dx "${OUT1}.dx.design.json")
file(WRITE "${dx}" "${design}")
set(dxDump "${OUT1}.dx.json")
file(REMOVE "${dxDump}")  # swarm review (5): the EXISTS check below must see THIS run
execute_process(
  COMMAND "${EXE}" --open "${dx}" --plate-use-sample --run-plate-loop
          --dump-plate-loop-json "${dxDump}"
  RESULT_VARIABLE rc3 OUTPUT_VARIABLE out3 ERROR_VARIABLE err3)
if(rc3 EQUAL 0)
  message(FATAL_ERROR "plate_e2e_loop_secondary_cycle: a DX cold-plate absorber did not refuse")
endif()
if(NOT "${err3}" MATCHES "plate-e2e: --run-plate-loop: from-cycle sink needs a thermal Evaporator part as the cold loop's heat absorber \\(SECONDARY_LOOP_NEEDS_THERMAL_EVAPORATOR\\)")
  message(FATAL_ERROR "plate_e2e_loop_secondary_cycle: the DX refusal did not name SECONDARY_LOOP_NEEDS_THERMAL_EVAPORATOR:\n${err3}")
endif()
if(EXISTS "${dxDump}")
  message(FATAL_ERROR "plate_e2e_loop_secondary_cycle: the DX refusal must happen before any run (a dump was written)")
endif()

# The evaporatorUA + apply arm (swarm review (10)): the same Builder graph with the loop's sink
# set to evaporatorUA (UA 1200 W/K, Tsat 251.15 K). The apply writes the part and the cycle
# re-solves at its OWN Te, so the seam is not an invariant here — it must print as INFO, the
# cycle's own ledger must still gate OK, and the run must exit 0.
file(READ "${FIXTURE}" uaSrc)
string(REPLACE "\"kind\": \"fromCycle\"" "\"kind\": \"evaporatorUA\",\n        \"UA\": 1200,\n        \"Tsat\": 251.15" uaDesign "${uaSrc}")
if(uaDesign STREQUAL uaSrc)
  message(FATAL_ERROR "plate_e2e_loop_secondary_cycle: the UA arm did not rewrite the sink")
endif()
file(WRITE "${OUT1}.ua.design.json" "${uaDesign}")
set(ENV{CRYO_HOST_THREADS} "1")
execute_process(
  COMMAND "${EXE}" --open "${OUT1}.ua.design.json" --plate-use-sample --run-plate-loop --cpu-threads 1
          --apply-loop-to-evaporator
  RESULT_VARIABLE rc4 OUTPUT_VARIABLE log4 ERROR_VARIABLE err4)
if(NOT rc4 EQUAL 0 OR NOT log4 MATCHES "plate-e2e: apply-loop-to-evaporator ok " OR
   NOT log4 MATCHES "plate-e2e: cycle re-solve ok=1 .* seam=[0-9.e+-]+ INFO ledger=[0-9.e+-]+ OK ")
  message(FATAL_ERROR "plate_e2e_loop_secondary_cycle: the evaporatorUA apply arm did not report the seam as INFO with the ledger OK (exit ${rc4})\n${log4}\n${err4}")
endif()

string(REGEX MATCH "plate-e2e: cycle re-solve[^\n]*" verdict "${log1}")
message(STATUS "plate_e2e_loop_secondary_cycle: PASS (byte-replay threads 1 vs 4 = MATCH, closureIterations == ${EXPECT_ITER}) ${verdict}")
