# E19 no-cap (S5): --run-plate under a per-run host memory budget the run cannot fit
# (CRYO_HOST_MEMORY_BYTES, set by the ctest's ENVIRONMENT). The CLI must read the budget, refuse
# the run at the app boundary (no claim), print the refused result's own error, and exit 1;
# never the generic "no mesh or engine busy" line.
#
# Inputs: -DEXE=<cryostudio> -DFIXTURE=<design.json>
if(NOT DEFINED EXE OR NOT DEFINED FIXTURE)
  message(FATAL_ERROR "run_plate_host_memory: EXE and FIXTURE are required")
endif()
if(NOT DEFINED ENV{CRYO_HOST_MEMORY_BYTES})
  message(FATAL_ERROR "run_plate_host_memory: CRYO_HOST_MEMORY_BYTES is not set")
endif()

execute_process(
  COMMAND "${EXE}" --open "${FIXTURE}" --plate-use-sample --run-plate
  RESULT_VARIABLE code
  OUTPUT_VARIABLE out
  ERROR_VARIABLE err)
set(all "${out}${err}")

if(NOT code EQUAL 1)
  message(FATAL_ERROR "run_plate_host_memory: exit ${code}, expected 1\n${all}")
endif()
string(FIND "${all}" "plate-e2e: beginRunPlate returned nullopt: Not enough memory for this run"
       refused)
if(refused EQUAL -1)
  message(FATAL_ERROR "run_plate_host_memory: the memory refusal was not printed\n${all}")
endif()
string(FIND "${all}" "no mesh or engine busy" generic)
if(NOT generic EQUAL -1)
  message(FATAL_ERROR "run_plate_host_memory: the generic line was printed\n${all}")
endif()
message(STATUS "run_plate_host_memory: exit 1 with 'Not enough memory for this run'")
