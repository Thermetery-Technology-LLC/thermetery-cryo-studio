# E19 no-cap (ruling 18): --run-transient --plate-backend gpu when the march falls back to the CPU
# DURING the run. The ctest's ENVIRONMENT sets a per-run host budget (CRYO_HOST_MEMORY_BYTES) that
# admits the march but leaves less host headroom than the GPU path needs, so the Uniform GPU
# buffer guard sends every step to the CPU. The CLI must notice that after the march, print
# "transient: SKIP — gpu solve fell back to cpu: ...", still write the dump, and exit 125; the
# dump must equal the --plate-backend cpu dump byte for byte. The same design at CONTROL_BUDGET
# (above the GPU path's need) runs on the GPU: exit 0 and no SKIP line. MODE=dumpfail runs the
# fallback march with a dump path that cannot be opened: that FAIL outranks the SKIP, so it must
# exit 1 with "transient: cannot open --dump-transient-json" and no SKIP line. Without a usable
# GPU the CLI SKIPs at backend construction ("SKIP GPU compare"); this script then reports
# SKIPPED-NO-GPU, which the ctest maps to a skip.
#
# Inputs: -DEXE=<cryostudio> -DFIXTURE=<design.json> -DOUT=<directory for the dumps>
#         -DMODE=skip|dumpfail (default skip), -DCONTROL_BUDGET=<bytes> (MODE=skip)
if(NOT DEFINED EXE OR NOT DEFINED FIXTURE OR NOT DEFINED OUT)
  message(FATAL_ERROR "transient_gpu_fallback_skip: EXE, FIXTURE and OUT are required")
endif()
if(NOT DEFINED MODE)
  set(MODE skip)
endif()
if(NOT DEFINED ENV{CRYO_HOST_MEMORY_BYTES})
  message(FATAL_ERROR "transient_gpu_fallback_skip: CRYO_HOST_MEMORY_BYTES is not set")
endif()
file(MAKE_DIRECTORY "${OUT}")
set(march --plate-use-sample --run-transient --transient-duration 5 --transient-dtmax 1)
set(skip_prefix "transient: SKIP — ")

if(MODE STREQUAL "dumpfail")
  # A directory is not a writable file: the dump's open fails after the march.
  execute_process(
    COMMAND "${EXE}" --open "${FIXTURE}" ${march} --plate-backend gpu
            --dump-transient-json "${OUT}"
    RESULT_VARIABLE code
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err)
  set(all "${out}${err}")
  string(FIND "${all}" "transient: SKIP GPU compare — " no_gpu)
  if(NOT no_gpu EQUAL -1)
    message(STATUS "transient_gpu_fallback_skip: SKIPPED-NO-GPU\n${all}")
    return()
  endif()
  string(FIND "${all}" "transient: CPU-vs-GPU |ΔTmax|=0 K" fell_back)
  string(FIND "${all}" "transient: cannot open --dump-transient-json" dump_fail)
  string(FIND "${all}" "${skip_prefix}" skip_line)
  if(NOT code EQUAL 1 OR fell_back EQUAL -1 OR dump_fail EQUAL -1 OR NOT skip_line EQUAL -1)
    message(FATAL_ERROR "transient_gpu_fallback_skip: a fallback march whose dump cannot be "
                        "written must exit 1 with the dump FAIL and no SKIP; exit ${code}\n${all}")
  endif()
  message(STATUS "transient_gpu_fallback_skip (dumpfail): exit 1, FAIL before the SKIP")
  return()
endif()

if(NOT DEFINED CONTROL_BUDGET)
  message(FATAL_ERROR "transient_gpu_fallback_skip: MODE=skip needs CONTROL_BUDGET")
endif()
set(gpu_dump "${OUT}/transient_gpu_fallback_skip_gpu.json")
set(cpu_dump "${OUT}/transient_gpu_fallback_skip_cpu.json")
set(control_dump "${OUT}/transient_gpu_fallback_skip_control.json")
file(REMOVE "${gpu_dump}" "${cpu_dump}" "${control_dump}")

execute_process(
  COMMAND "${EXE}" --open "${FIXTURE}" ${march} --plate-backend gpu
          --dump-transient-json "${gpu_dump}"
  RESULT_VARIABLE code
  OUTPUT_VARIABLE out
  ERROR_VARIABLE err)
set(all "${out}${err}")
string(FIND "${all}" "transient: SKIP GPU compare — " no_gpu)
if(NOT no_gpu EQUAL -1)
  message(STATUS "transient_gpu_fallback_skip: SKIPPED-NO-GPU\n${all}")
  return()
endif()
if(NOT code EQUAL 125)
  message(FATAL_ERROR "transient_gpu_fallback_skip: exit ${code}, expected 125\n${all}")
endif()
string(FIND "${all}" "${skip_prefix}gpu solve fell back to cpu: the GPU path needs" skip_line)
if(skip_line EQUAL -1)
  message(FATAL_ERROR "transient_gpu_fallback_skip: the post-march SKIP line was not printed\n${all}")
endif()
string(FIND "${all}" "transient: ok=1 cancelled=0" marched)
string(FIND "${all}" "transient: CPU-vs-GPU |ΔTmax|=0 K" fell_back)
if(marched EQUAL -1 OR fell_back EQUAL -1)
  message(FATAL_ERROR "transient_gpu_fallback_skip: the march was not admitted, or did not run "
                      "on the CPU\n${all}")
endif()
if(NOT EXISTS "${gpu_dump}")
  message(FATAL_ERROR "transient_gpu_fallback_skip: the dump was not written before the SKIP\n${all}")
endif()

execute_process(
  COMMAND "${EXE}" --open "${FIXTURE}" ${march} --plate-backend cpu
          --dump-transient-json "${cpu_dump}"
  RESULT_VARIABLE cpu_code
  OUTPUT_VARIABLE cpu_out
  ERROR_VARIABLE cpu_err)
if(NOT cpu_code EQUAL 0)
  message(FATAL_ERROR "transient_gpu_fallback_skip: the cpu run exited ${cpu_code}\n${cpu_out}${cpu_err}")
endif()
file(SHA256 "${gpu_dump}" gpu_hash)
file(SHA256 "${cpu_dump}" cpu_hash)
if(NOT gpu_hash STREQUAL cpu_hash)
  message(FATAL_ERROR "transient_gpu_fallback_skip: the fallback dump (${gpu_hash}) differs from "
                      "the cpu dump (${cpu_hash})")
endif()

# Control: a budget above the GPU path's need, so no step falls back.
set(ENV{CRYO_HOST_MEMORY_BYTES} "${CONTROL_BUDGET}")
execute_process(
  COMMAND "${EXE}" --open "${FIXTURE}" ${march} --plate-backend gpu
          --dump-transient-json "${control_dump}"
  RESULT_VARIABLE control_code
  OUTPUT_VARIABLE control_out
  ERROR_VARIABLE control_err)
set(control_all "${control_out}${control_err}")
string(FIND "${control_all}" "${skip_prefix}" control_skip)
if(NOT control_code EQUAL 0 OR NOT control_skip EQUAL -1)
  message(FATAL_ERROR "transient_gpu_fallback_skip: the control march at ${CONTROL_BUDGET} bytes "
                      "must run on the GPU and exit 0 with no SKIP; exit ${control_code}\n"
                      "${control_all}")
endif()
message(STATUS "transient_gpu_fallback_skip (skip): exit 125 after the march, dump equal to the "
               "cpu dump (${cpu_hash}); control exit 0")
