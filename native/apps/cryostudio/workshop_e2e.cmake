# workshop_e2e.cmake — driver for cryostudio::workshop_e2e (N8 gate infra; the
# plate_e2e_import.cmake model). Runs the pinned --ws-e2e-dump gesture script twice and
# byte-gates: run1 == run2 (determinism) AND run1 == the COMMITTED fixture (the gesture
# script + every store/router layer under it is byte-stable), then round-trips the fixture
# through the document-preserving save path (--save-roundtrip).
#
# Inputs: -DEXE -DFIXTURE -DOUT1 -DOUT2 -DRT

foreach(_v EXE FIXTURE OUT1 OUT2 RT)
  if(NOT DEFINED ${_v})
    message(FATAL_ERROR "workshop_e2e: missing -D${_v}")
  endif()
endforeach()

execute_process(COMMAND "${EXE}" --load-demo r290-chiller-1kw --ws-e2e-dump "${OUT1}"
                RESULT_VARIABLE _rc1)
if(NOT _rc1 EQUAL 0)
  message(FATAL_ERROR "workshop_e2e: run 1 failed (${_rc1})")
endif()

execute_process(COMMAND "${EXE}" --load-demo r290-chiller-1kw --ws-e2e-dump "${OUT2}"
                RESULT_VARIABLE _rc2)
if(NOT _rc2 EQUAL 0)
  message(FATAL_ERROR "workshop_e2e: run 2 failed (${_rc2})")
endif()

execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files "${OUT1}" "${OUT2}"
                RESULT_VARIABLE _det)
if(NOT _det EQUAL 0)
  message(FATAL_ERROR "workshop_e2e: NONDETERMINISTIC — run 1 != run 2")
endif()

execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files "${OUT1}" "${FIXTURE}"
                RESULT_VARIABLE _fix)
if(NOT _fix EQUAL 0)
  message(FATAL_ERROR "workshop_e2e: output != committed fixture (regenerate + [F] review)")
endif()

execute_process(COMMAND "${EXE}" --save-roundtrip "${FIXTURE}" "${RT}"
                RESULT_VARIABLE _rt)
if(NOT _rt EQUAL 0)
  message(FATAL_ERROR "workshop_e2e: fixture save-roundtrip failed (${_rt})")
endif()

message(STATUS "workshop_e2e: determinism + fixture byte-gate + roundtrip PASS")
