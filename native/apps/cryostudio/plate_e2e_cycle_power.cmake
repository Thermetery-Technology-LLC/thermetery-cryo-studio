# Exercise the ordinary plate command after opening a from-cycle design, before a cycle run.
file(READ "${FIXTURE}" design)
file(MAKE_DIRECTORY "${OUT_DIR}")
string(JSON design SET "${design}" plate discretization "{\"version\":1,\"mode\":\"uniform\"}")
file(WRITE "${OUT_DIR}/cascade.json" "${design}")
execute_process(
  COMMAND "${EXE}" --open "${OUT_DIR}/cascade.json" --plate-use-sample --run-plate
          --plate-solve-for die:85 --plate-async --dump-plate-json "${OUT_DIR}/result.json"
  RESULT_VARIABLE rc OUTPUT_VARIABLE output ERROR_VARIABLE errors)
if(NOT rc EQUAL 0 OR NOT output MATCHES "matches sync=1")
  message(FATAL_ERROR "Cycle-backed plate search failed: ${output} ${errors}")
endif()
file(READ "${OUT_DIR}/result.json" result)
string(JSON search GET "${result}" result solveForResult)
string(JSON watts GET "${search}" allowablePower)
string(JSON capacity GET "${search}" loop capacity)
string(JSON cycle_ok GET "${search}" loop cycleConverged)
if(NOT cycle_ok OR NOT watts GREATER 0 OR watts GREATER capacity)
  message(FATAL_ERROR "Accepted die load must fit the converged cascade: ${search}")
endif()

# Removing the refrigeration graph must never turn the same request into a fixed-coolant search.
string(JSON design SET "${design}" nodes "[]")
string(JSON design SET "${design}" edges "[]")
file(WRITE "${OUT_DIR}/no-cycle.json" "${design}")
execute_process(
  COMMAND "${EXE}" --open "${OUT_DIR}/no-cycle.json" --plate-use-sample --run-plate
          --plate-solve-for die:85
  RESULT_VARIABLE rc OUTPUT_VARIABLE output ERROR_VARIABLE errors)
if(rc EQUAL 0 OR NOT errors MATCHES "[Cc]ycle|Builder")
  message(FATAL_ERROR "Missing cycle should prevent an allowable-power result: ${output} ${errors}")
endif()
