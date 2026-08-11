# Executable-level ownership gate for the GLFW/Vulkan/ImGui shell. Each case must reach the
# common RAII teardown and print `shutdown clean`; failures retain stdout/stderr for diagnosis.
if(NOT DEFINED EXE OR NOT DEFINED OPEN_DESIGN OR NOT DEFINED OPEN_MESH)
  message(FATAL_ERROR "EXE, OPEN_DESIGN, and OPEN_MESH are required")
endif()

function(run_window_case name expected_stdout expected_stderr)
  execute_process(
    COMMAND "${EXE}" ${ARGN}
    RESULT_VARIABLE _rc
    OUTPUT_VARIABLE _stdout
    ERROR_VARIABLE _stderr
    TIMEOUT 20)

  if(NOT "${_rc}" STREQUAL "0")
    message(FATAL_ERROR "${name}: exit ${_rc}\nstdout:\n${_stdout}\nstderr:\n${_stderr}")
  endif()
  string(FIND "${_stdout}" "rendered " _rendered)
  if(_rendered EQUAL -1)
    message(FATAL_ERROR "${name}: rendered-frame marker missing\n${_stdout}")
  endif()
  string(FIND "${_stdout}" "shutdown clean" _shutdown)
  if(_shutdown EQUAL -1)
    message(FATAL_ERROR "${name}: clean-shutdown marker missing\n${_stdout}\n${_stderr}")
  endif()
  if(NOT "${expected_stdout}" STREQUAL "")
    string(FIND "${_stdout}" "${expected_stdout}" _stdout_match)
    if(_stdout_match EQUAL -1)
      message(FATAL_ERROR "${name}: stdout marker '${expected_stdout}' missing\n${_stdout}")
    endif()
  endif()
  if(NOT "${expected_stderr}" STREQUAL "")
    string(FIND "${_stderr}" "${expected_stderr}" _stderr_match)
    if(_stderr_match EQUAL -1)
      message(FATAL_ERROR "${name}: stderr marker '${expected_stderr}' missing\n${_stderr}")
    endif()
  endif()
  string(FIND "${_stdout}" "workshop renderer unavailable" _renderer_failure)
  if(NOT _renderer_failure EQUAL -1)
    message(FATAL_ERROR "${name}: shared-device WorkshopRenderer was not created\n${_stdout}")
  endif()
endfunction()

function(run_window_failure name expected_stderr)
  execute_process(
    COMMAND "${EXE}" ${ARGN}
    RESULT_VARIABLE _rc
    OUTPUT_VARIABLE _stdout
    ERROR_VARIABLE _stderr
    TIMEOUT 20)

  if(NOT "${_rc}" STREQUAL "1")
    message(FATAL_ERROR "${name}: expected exit 1, got ${_rc}\n${_stdout}\n${_stderr}")
  endif()
  string(FIND "${_stderr}" "${expected_stderr}" _stderr_match)
  if(_stderr_match EQUAL -1)
    message(FATAL_ERROR "${name}: stderr marker '${expected_stderr}' missing\n${_stderr}")
  endif()
endfunction()

run_window_case(basic "rendered 2 frames" "" --frames 2)
run_window_case(workshop "ws-demo: staged the Workshop view" ""
                --load-demo r290-chiller-1kw --ws-demo --frames 2)
run_window_case(open_design "open: staged" ""
                --open "${OPEN_DESIGN}" --mesh "${OPEN_MESH}" --frames 2)
# The windowed shell now HONORS --plate-backend gpu (per-context conduction dispatch retired
# the volk global-table constraint — vk/context.hpp). The case asserts the new acknowledgement
# note; the deeper coexistence physics gate is gpu::context_coexist in libs/conduction.
run_window_case(gpu_honored "rendered 2 frames" "GPU conduction engine requested"
                --plate-backend gpu --frames 2)
run_window_case(active_worker "demo-run: Run fired" ""
                --demo-run r290-chiller-1kw --frames 60)
run_window_failure(staging_error "demo-run: unknown demo id"
                   --demo-run __cryostudio_missing_demo__ --frames 2)
run_window_failure(open_error "open: cannot open design file"
                   --open __cryostudio_missing_design__ --frames 2)
run_window_failure(staging_conflict "window startup: choose at most one"
                   --demo-run r290-chiller-1kw --load-demo r290-chiller-1kw --frames 2)
