# ============================================================================================
# plate_cancel_probe.cmake — driver for cryostudio::plate_cancel_probe,
# cryostudio::plate_cancel_probe_no_trigger and gpu::plate_cancel_probe (E19 run window, lead
# ruling 30) and for the loop and coupled lanes' probes (ruling 41). It writes a copy of FIXTURE
# whose plate.voxelSize is VOXEL when VOXEL is set (the die-region fixture at 0.25 mm solves in a
# few seconds on one machine's CPU, and in several GPU chunks), then runs
#   EXE --open <copy> --plate-use-sample <RUN arguments> [--plate-backend BACKEND]
#       --plate-cancel-probe TRIGGER
# and checks the probe's exit code and lines. No time is asserted (the probe itself bounds the
# stop at 120 s). RUN selects the run form and so the worker's lane:
#   plate   (default): --run-plate, the plate-auto lane;
#   loop             : --run-plate-loop, the loop lane (a loop-of-plates design);
#   coupled          : --run-plate --plate-solve-for die:85 on a design with a refrigeration
#                      graph, with plate.discretization set to Uniform in the copy (as
#                      plate_e2e_cycle_power.cmake does), the coupled lane.
#   EXPECT=stopped  : exit 0, a "plate-probe: cancel requested" line and
#                     "plate-probe: stopped after <X> ms; published=0". With BACKEND=gpu, exit 125
#                     (no usable device, or the solve fell back to the CPU) prints
#                     "plate_cancel_probe: SKIPPED-NO-GPU" for the ctest's SKIP_REGULAR_EXPRESSION
#                     (cmake -P cannot exit 125 before CMake 3.29).
#   EXPECT=finished : exit 1 and "plate-probe: the job finished before the trigger" (a trigger
#                     that never fires: the probe FAILS).
#   EXPECT=fallback : BACKEND=gpu under a CRYO_HOST_MEMORY_BYTES budget that admits the CPU run
#                     but not the GPU path, so the solve falls back to the CPU: the cancel still
#                     stops it ("stopped after <X> ms; published=0"), and the probe exits 125 with
#                     "plate-probe: SKIP — cpu (degraded from gpu". Without a usable device the
#                     worker builds a CPU engine ("gpu unavailable"): SKIPPED-NO-GPU.
# CMake commands only, so the same ctest runs on Windows.
#
# Required: EXE, FIXTURE, OUT_DIR (unique to the test), TRIGGER, EXPECT.
# Optional: BACKEND (cpu, the default, or gpu), VOXEL, RUN (plate, the default, loop or coupled),
# NOTE (EXPECT=stopped only: a text that must appear in one of the probe's note lines, which shows
# that the job ran on the intended lane).
# ============================================================================================
cmake_minimum_required(VERSION 3.24)

foreach(var EXE FIXTURE OUT_DIR TRIGGER EXPECT)
  if(NOT DEFINED ${var} OR "${${var}}" STREQUAL "")
    message(FATAL_ERROR "plate_cancel_probe: ${var} must be set")
  endif()
endforeach()
if(NOT DEFINED BACKEND)
  set(BACKEND cpu)
endif()
if(NOT DEFINED RUN OR RUN STREQUAL "")
  set(RUN plate)
endif()
if(RUN STREQUAL "plate")
  set(run_args --run-plate)
elseif(RUN STREQUAL "loop")
  set(run_args --run-plate-loop)
elseif(RUN STREQUAL "coupled")
  set(run_args --run-plate --plate-solve-for die:85)
else()
  message(FATAL_ERROR "plate_cancel_probe: RUN must be plate, loop or coupled, got '${RUN}'")
endif()
file(TO_CMAKE_PATH "${EXE}" EXE)
file(TO_CMAKE_PATH "${FIXTURE}" FIXTURE)
file(TO_CMAKE_PATH "${OUT_DIR}" OUT_DIR)
file(REMOVE_RECURSE "${OUT_DIR}")
file(MAKE_DIRECTORY "${OUT_DIR}")

file(READ "${FIXTURE}" design)
if(DEFINED VOXEL AND NOT VOXEL STREQUAL "")
  string(JSON design SET "${design}" plate voxelSize "${VOXEL}")
endif()
if(RUN STREQUAL "coupled")
  string(JSON design SET "${design}" plate discretization "{\"version\":1,\"mode\":\"uniform\"}")
endif()
set(copy "${OUT_DIR}/plate-cancel-probe.design.json")
file(WRITE "${copy}" "${design}")

set(backend_args)
if(BACKEND STREQUAL "gpu")
  set(backend_args --plate-backend gpu)
endif()
execute_process(
  COMMAND "${EXE}" --open "${copy}" --plate-use-sample ${run_args} ${backend_args}
          --plate-cancel-probe "${TRIGGER}"
  RESULT_VARIABLE code
  OUTPUT_VARIABLE out
  ERROR_VARIABLE err)
set(all "${out}${err}")

if(EXPECT STREQUAL "stopped")
  if(BACKEND STREQUAL "gpu" AND code EQUAL 125)
    message(STATUS "plate_cancel_probe: SKIPPED-NO-GPU\n${all}")
    return()
  endif()
  string(FIND "${all}" "plate-probe: cancel requested t=" requested)
  string(REGEX MATCH "plate-probe: stopped after [0-9]+\\.[0-9] ms; published=0" stopped "${all}")
  if(NOT code EQUAL 0 OR requested EQUAL -1 OR stopped STREQUAL "")
    message(FATAL_ERROR "plate_cancel_probe: expected exit 0, the cancel request and "
                        "\"stopped after ... ms; published=0\"; exit ${code}\n${all}")
  endif()
  if(DEFINED NOTE AND NOT NOTE STREQUAL "")
    string(FIND "${all}" "note=\"${NOTE}" lane_note)
    if(lane_note EQUAL -1)
      message(FATAL_ERROR "plate_cancel_probe: expected a note line starting \"${NOTE}\"\n${all}")
    endif()
  endif()
  message(STATUS "plate_cancel_probe (${RUN}, ${BACKEND}, ${TRIGGER}): ${stopped}\n${all}")
elseif(EXPECT STREQUAL "fallback")
  string(FIND "${all}" "gpu unavailable" no_gpu)
  if(NOT no_gpu EQUAL -1)
    message(STATUS "plate_cancel_probe: SKIPPED-NO-GPU\n${all}")
    return()
  endif()
  string(REGEX MATCH "plate-probe: stopped after [0-9]+\\.[0-9] ms; published=0" stopped "${all}")
  string(FIND "${all}" "plate-probe: SKIP — cpu (degraded from gpu" skip_line)
  if(NOT code EQUAL 125 OR stopped STREQUAL "" OR skip_line EQUAL -1)
    message(FATAL_ERROR "plate_cancel_probe: expected exit 125 after the stop, with the SKIP line "
                        "of a CPU fallback; exit ${code}\n${all}")
  endif()
  message(STATUS "plate_cancel_probe (fallback, ${TRIGGER}): ${stopped}, exit 125\n${all}")
elseif(EXPECT STREQUAL "finished")
  string(FIND "${all}" "plate-probe: the job finished before the trigger" finished)
  if(NOT code EQUAL 1 OR finished EQUAL -1)
    message(FATAL_ERROR "plate_cancel_probe: expected exit 1 and \"the job finished before the "
                        "trigger\"; exit ${code}\n${all}")
  endif()
  message(STATUS "plate_cancel_probe (${BACKEND}, ${TRIGGER}): exit 1, the job finished first\n${all}")
else()
  message(FATAL_ERROR "plate_cancel_probe: EXPECT must be stopped, finished or fallback, got "
                      "'${EXPECT}'")
endif()
