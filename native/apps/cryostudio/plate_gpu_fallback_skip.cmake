# E19 no-cap (S9): --run-plate --plate-backend gpu when the solve falls back to the CPU DURING
# the run. The ctest's ENVIRONMENT sets a per-run host budget (CRYO_HOST_MEMORY_BYTES) that
# admits the CPU run but leaves less host headroom than the GPU path needs, so the Uniform GPU
# buffer guard sends the solve to the CPU. The CLI must notice that after the solve, print
# "plate-e2e: SKIP — gpu solve fell back to cpu: ...", still write the dump, and exit 125; the
# dump must equal the --plate-backend cpu dump byte for byte (a fallback adds nothing to the
# result). Without a usable GPU the CLI SKIPs at backend construction ("gpu unavailable"); this
# script then reports SKIPPED-NO-GPU, which the ctest maps to a skip. MODE=loop runs the same
# check through --run-plate-loop (its own copy of the SKIP). MODE=degraded runs --run-plate on a
# copy of FIXTURE whose first source carries POWER watts, a run that falls back AND ends with a
# Critical warning: the degraded-solve gate outranks the SKIP, so it must exit 1 with
# "plate-e2e: FAIL — solve degraded" and no SKIP line (a real failure is never hidden as a skip).
# MODE=degraded-loop does the same through --run-plate-loop ("FAIL — loop degraded").
#
# Inputs: -DEXE=<cryostudio> -DFIXTURE=<design.json> -DOUT=<directory for the two dumps>
#         -DMODE=plate|loop|degraded|degraded-loop (default plate), -DPOWER=<W> (degraded modes)
if(NOT DEFINED EXE OR NOT DEFINED FIXTURE OR NOT DEFINED OUT)
  message(FATAL_ERROR "plate_gpu_fallback_skip: EXE, FIXTURE and OUT are required")
endif()
if(NOT DEFINED MODE)
  set(MODE plate)
endif()
if(MODE STREQUAL "loop")
  set(run_flag --run-plate-loop)
  set(dump_flag --dump-plate-loop-json)
  set(solved_marker "plate-e2e: run-plate-loop ok=1")
else()
  set(run_flag --run-plate)
  set(dump_flag --dump-plate-json)
  set(solved_marker "plate-e2e: run-plate ok=1")
endif()
if(NOT DEFINED ENV{CRYO_HOST_MEMORY_BYTES})
  message(FATAL_ERROR "plate_gpu_fallback_skip: CRYO_HOST_MEMORY_BYTES is not set")
endif()
file(MAKE_DIRECTORY "${OUT}")
if(MODE STREQUAL "degraded" OR MODE STREQUAL "degraded-loop")
  if(NOT DEFINED POWER)
    message(FATAL_ERROR "plate_gpu_fallback_skip: MODE=${MODE} needs POWER")
  endif()
  if(MODE STREQUAL "degraded-loop")
    set(degraded_run --run-plate-loop)
    set(degraded_fail "plate-e2e: FAIL — loop degraded")
  else()
    set(degraded_run --run-plate)
    set(degraded_fail "plate-e2e: FAIL — solve degraded")
  endif()
  file(READ "${FIXTURE}" design)
  string(JSON design SET "${design}" plate load sources 0 power "${POWER}")
  set(hot "${OUT}/plate_gpu_fallback_skip_${MODE}.design.json")
  file(WRITE "${hot}" "${design}")
  execute_process(
    COMMAND "${EXE}" --open "${hot}" --plate-use-sample ${degraded_run} --plate-backend gpu
    RESULT_VARIABLE code
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err)
  set(all "${out}${err}")
  string(FIND "${all}" "plate-e2e: SKIP — gpu unavailable" no_gpu)
  if(NOT no_gpu EQUAL -1)
    message(STATUS "plate_gpu_fallback_skip: SKIPPED-NO-GPU\n${all}")
    return()
  endif()
  string(FIND "${all}" "${degraded_fail}" degraded)
  string(FIND "${all}" "plate-e2e: SKIP — " skip_line)
  if(NOT code EQUAL 1 OR degraded EQUAL -1 OR NOT skip_line EQUAL -1)
    message(FATAL_ERROR "plate_gpu_fallback_skip: a degraded fallback run must exit 1 with the "
                        "degraded FAIL and no SKIP; exit ${code}\n${all}")
  endif()
  message(STATUS "plate_gpu_fallback_skip (${MODE}): exit 1, FAIL before the SKIP")
  return()
endif()
set(gpu_dump "${OUT}/plate_gpu_fallback_skip_${MODE}_gpu.json")
set(cpu_dump "${OUT}/plate_gpu_fallback_skip_${MODE}_cpu.json")
file(REMOVE "${gpu_dump}" "${cpu_dump}")

execute_process(
  COMMAND "${EXE}" --open "${FIXTURE}" --plate-use-sample ${run_flag} --plate-backend gpu
          ${dump_flag} "${gpu_dump}"
  RESULT_VARIABLE code
  OUTPUT_VARIABLE out
  ERROR_VARIABLE err)
set(all "${out}${err}")

string(FIND "${all}" "plate-e2e: SKIP — gpu unavailable" no_gpu)
if(NOT no_gpu EQUAL -1)
  message(STATUS "plate_gpu_fallback_skip: SKIPPED-NO-GPU\n${all}")
  return()
endif()
if(NOT code EQUAL 125)
  message(FATAL_ERROR "plate_gpu_fallback_skip: exit ${code}, expected 125\n${all}")
endif()
string(FIND "${all}"
       "plate-e2e: SKIP — gpu solve fell back to cpu: the GPU path needs" skip_line)
if(skip_line EQUAL -1)
  message(FATAL_ERROR "plate_gpu_fallback_skip: the post-solve SKIP line was not printed\n${all}")
endif()
string(FIND "${all}" "${solved_marker}" solved)
if(solved EQUAL -1)
  message(FATAL_ERROR "plate_gpu_fallback_skip: the run did not solve before the SKIP\n${all}")
endif()
if(NOT EXISTS "${gpu_dump}")
  message(FATAL_ERROR "plate_gpu_fallback_skip: the dump was not written before the SKIP\n${all}")
endif()

execute_process(
  COMMAND "${EXE}" --open "${FIXTURE}" --plate-use-sample ${run_flag} --plate-backend cpu
          ${dump_flag} "${cpu_dump}"
  RESULT_VARIABLE cpu_code
  OUTPUT_VARIABLE cpu_out
  ERROR_VARIABLE cpu_err)
if(NOT cpu_code EQUAL 0)
  message(FATAL_ERROR "plate_gpu_fallback_skip: the cpu run exited ${cpu_code}\n${cpu_out}${cpu_err}")
endif()
file(SHA256 "${gpu_dump}" gpu_hash)
file(SHA256 "${cpu_dump}" cpu_hash)
if(NOT gpu_hash STREQUAL cpu_hash)
  message(FATAL_ERROR "plate_gpu_fallback_skip: the fallback dump (${gpu_hash}) differs from the "
                      "cpu dump (${cpu_hash})")
endif()
message(STATUS "plate_gpu_fallback_skip (${MODE}): exit 125 after the solve, dump equal to the cpu dump "
               "(${cpu_hash})")
