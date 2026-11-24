# ============================================================================================
# plate_e2e_coolant.cmake — driver for the E15/M0 coolant-fluid CLI gate
# (cryostudio::plate_e2e_coolant_meg30).
#
# Runs the single-phase MEG-30 % channels fixture through the store path (loadDesign →
# beginRunPlate → preparePlateRun with the authored CoolantFluidSpec → simulatePlate →
# remapCoolantWarnings) at CRYO_HOST_THREADS=1 and =4 and byte-compares the canonical dumps
# (acceptance (ix): thread byte-replay), then asserts the dump's warning shape (acceptance (vii)):
# no SP_BOILING_ONSET / SP_HIGH_EXIT_DT on a dome-less table, and the input's refrigerant string
# is the INCOMP display name. Requires EXE and FIXTURE; OUT1/OUT2 are the two dump paths.
# ============================================================================================
if(NOT EXE OR NOT FIXTURE)
  message(FATAL_ERROR "plate_e2e_coolant: EXE and FIXTURE must be set")
endif()

set(ENV{CRYO_HOST_THREADS} "1")
execute_process(
  COMMAND "${EXE}" --open "${FIXTURE}" --plate-use-sample --run-plate --cpu-threads 1
          --dump-plate-json "${OUT1}"
  RESULT_VARIABLE rc1 OUTPUT_VARIABLE log1)
if(NOT rc1 EQUAL 0)
  message(FATAL_ERROR "plate_e2e_coolant: first run failed (exit ${rc1})\n${log1}")
endif()

set(ENV{CRYO_HOST_THREADS} "4")
execute_process(
  COMMAND "${EXE}" --open "${FIXTURE}" --plate-use-sample --run-plate --cpu-threads 4
          --dump-plate-json "${OUT2}"
  RESULT_VARIABLE rc2 OUTPUT_VARIABLE log2)
if(NOT rc2 EQUAL 0)
  message(FATAL_ERROR "plate_e2e_coolant: second run failed (exit ${rc2})\n${log2}")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E compare_files "${OUT1}" "${OUT2}"
  RESULT_VARIABLE cmp)
if(NOT cmp EQUAL 0)
  message(FATAL_ERROR "plate_e2e_coolant: thread byte-replay FAILED — ${OUT1} != ${OUT2}")
endif()

# E15 swarm review (2): the plate-auto worker mailbox with the AUTHORED coolant must reproduce the
# sync solve byte for byte (--plate-async compares the two canonical results in-process).
set(ENV{CRYO_HOST_THREADS} "1")
execute_process(
  COMMAND "${EXE}" --open "${FIXTURE}" --plate-use-sample --run-plate --plate-async --cpu-threads 1
  RESULT_VARIABLE rcA OUTPUT_VARIABLE logA ERROR_VARIABLE errA)
if(NOT rcA EQUAL 0 OR NOT logA MATCHES "plate-e2e: async ok=1; matches sync=1")
  message(FATAL_ERROR "plate_e2e_coolant: the async (worker) solve with the authored coolant is not byte-identical to sync (exit ${rcA})\n${logA}\n${errA}")
endif()

file(READ "${OUT1}" dump)
if(EXPECT_CEILING)
  if(NOT dump MATCHES "COOLANT_TABLE_CEILING")
    message(FATAL_ERROR "plate_e2e_coolant: the 1200 W twin (2 x 600 W at 0.04 kg/s) did not raise COOLANT_TABLE_CEILING")
  endif()
elseif(dump MATCHES "COOLANT_TABLE_CEILING")
  message(FATAL_ERROR "plate_e2e_coolant: COOLANT_TABLE_CEILING fired on the 200 W fixture (wall below Tmax)")
endif()
if(dump MATCHES "SP_BOILING_ONSET")
  message(FATAL_ERROR "plate_e2e_coolant: SP_BOILING_ONSET leaked onto a dome-less table")
endif()
if(dump MATCHES "SP_HIGH_EXIT_DT")
  message(FATAL_ERROR "plate_e2e_coolant: SP_HIGH_EXIT_DT leaked onto a dome-less table")
endif()
if(dump MATCHES "SP_PROPS_RANGE")
  # The clamp (info) form would mean the span did not cover the bulk; the critical form would
  # mean the table never built. Either is a gate failure on this fixture.
  message(FATAL_ERROR "plate_e2e_coolant: SP_PROPS_RANGE present — the MEG table did not carry the run")
endif()
if(NOT dump MATCHES "INCOMP::MEG-30%")
  message(FATAL_ERROR "plate_e2e_coolant: the dump does not name INCOMP::MEG-30% as the refrigerant")
endif()
if(NOT dump MATCHES "\"phase\": *\"singlePhase\"")
  message(FATAL_ERROR "plate_e2e_coolant: the run did not solve single-phase")
endif()
string(REGEX MATCH "run-plate ok=1[^\n]*" verdict "${log1}")
message(STATUS "plate_e2e_coolant: PASS (byte-replay threads 1 vs 4 = MATCH) ${verdict}")
