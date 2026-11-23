# Executable-level ownership gate for the GLFW/Vulkan/ImGui shell. Each case must reach the
# common RAII teardown and print `shutdown clean`; failures retain stdout/stderr for diagnosis.
if(NOT DEFINED EXE OR NOT DEFINED OPEN_DESIGN OR NOT DEFINED OPEN_MESH)
  message(FATAL_ERROR "EXE, OPEN_DESIGN, and OPEN_MESH are required")
endif()

# E17 1A.3: every case below runs with APPDATA, XDG_STATE_HOME and HOME pointing into a scratch
# folder, so no case can write into the developer's real state folder if the frame-limited rule
# regresses. The folder name is random per run, so concurrent runs from one build tree do not wipe
# each other; it is removed at the end, and a failed run leaves only its own folder behind.
string(RANDOM LENGTH 8 ALPHABET "0123456789abcdef" _env_suffix)
set(_env_root "${CMAKE_CURRENT_BINARY_DIR}/window-env-${_env_suffix}")
file(REMOVE_RECURSE "${_env_root}")
file(MAKE_DIRECTORY "${_env_root}/appdata" "${_env_root}/xdg" "${_env_root}/home")
# An X11 session may authenticate through ~/.Xauthority; keep it reachable once HOME moves.
if(NOT DEFINED ENV{XAUTHORITY} AND EXISTS "$ENV{HOME}/.Xauthority")
  set(ENV{XAUTHORITY} "$ENV{HOME}/.Xauthority")
endif()
set(ENV{APPDATA} "${_env_root}/appdata")
set(ENV{XDG_STATE_HOME} "${_env_root}/xdg")
set(ENV{HOME} "${_env_root}/home")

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

# E17 1A.2 (spec 1A acceptance test 9, close cases): hidden --simulate-close-at N raises a window
# close request once N frames are presented. The shell withdraws it and queues Close through the
# document session: a modified design (here --open --mesh, which starts modified) opens the
# 'Save changes?' prompt and keeps rendering until --frames ends; a clean one (--open alone)
# exits at once. `required` and `forbidden` are ;-lists of stdout markers.
function(run_window_close_case name required forbidden)
  execute_process(
    COMMAND "${EXE}" ${ARGN}
    RESULT_VARIABLE _rc
    OUTPUT_VARIABLE _stdout
    ERROR_VARIABLE _stderr
    TIMEOUT 20)
  if(NOT "${_rc}" STREQUAL "0")
    message(FATAL_ERROR "${name}: exit ${_rc}\nstdout:\n${_stdout}\nstderr:\n${_stderr}")
  endif()
  foreach(_marker IN LISTS required)
    string(FIND "${_stdout}" "${_marker}" _found)
    if(_found EQUAL -1)
      message(FATAL_ERROR "${name}: stdout marker '${_marker}' missing\n${_stdout}\n${_stderr}")
    endif()
  endforeach()
  foreach(_marker IN LISTS forbidden)
    string(FIND "${_stdout}" "${_marker}" _found)
    if(NOT _found EQUAL -1)
      message(FATAL_ERROR "${name}: unexpected stdout marker '${_marker}'\n${_stdout}")
    endif()
  endforeach()
endfunction()

run_window_close_case(close_unsaved
                      "close: unsaved prompt;rendered 8 frames;shutdown clean"
                      "close: clean exit"
                      --open "${OPEN_DESIGN}" --mesh "${OPEN_MESH}" --frames 8 --simulate-close-at 2)
run_window_close_case(close_clean
                      "close: clean exit;shutdown clean"
                      "close: unsaved prompt;rendered 8 frames"
                      --open "${OPEN_DESIGN}" --frames 8 --simulate-close-at 2)

# E17 1A.3: staged Open records a path only when the frame-limited run opts into session state.
string(RANDOM LENGTH 12 ALPHABET 0123456789abcdef _recent_id)
set(_recent_root "${CMAKE_CURRENT_BINARY_DIR}/window-recent-${_recent_id}")
set(_recent_override "${_recent_root}/récent 状態")
if(EXISTS "${_recent_root}")
  message(FATAL_ERROR "Recent state fixture path already exists: ${_recent_root}")
endif()
run_window_case(open_without_recent_state "open: staged" ""
                --open "${OPEN_DESIGN}" --frames 2)
run_window_case(open_with_recent_state "open: staged" ""
                --state-dir "${_recent_override}" --open "${OPEN_DESIGN}" --frames 2)
file(READ "${_recent_override}/recent.json" _recent_json)
string(JSON _recent_count LENGTH "${_recent_json}")
string(JSON _recent_path GET "${_recent_json}" 0)
file(TO_CMAKE_PATH "${_recent_path}" _recent_path)
cmake_path(NORMAL_PATH OPEN_DESIGN OUTPUT_VARIABLE _recent_expected)
if(NOT _recent_count EQUAL 1 OR NOT "${_recent_path}" STREQUAL "${_recent_expected}")
  message(FATAL_ERROR "Staged Open did not record its path in the state override: ${_recent_json}")
endif()
file(REMOVE_RECURSE "${_recent_root}")
# No case, frame-limited without --state-dir, may have created a state folder at any default.
foreach(_ambient "${_env_root}/appdata/CryoStudio" "${_env_root}/xdg/CryoStudio"
                 "${_env_root}/home/.local/state/CryoStudio" "${_env_root}/home/CryoStudio")
  if(EXISTS "${_ambient}")
    message(FATAL_ERROR "A frame-limited run wrote to ambient recent state: ${_ambient}")
  endif()
endforeach()
file(REMOVE_RECURSE "${_env_root}")
