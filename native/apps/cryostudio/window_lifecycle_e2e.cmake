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
    TIMEOUT 60)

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
    TIMEOUT 60)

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
    TIMEOUT 60)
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
# E17 1A.9: with no crash-recovery.txt the option is on, as before the option existed: the
# session made its autosave folder (for its lock), a clean exit left it empty, and nothing wrote
# the setting.
file(GLOB _recent_autosave_left "${_recent_override}/autosave/*")
if(NOT IS_DIRECTORY "${_recent_override}/autosave" OR NOT "${_recent_autosave_left}" STREQUAL ""
   OR EXISTS "${_recent_override}/crash-recovery.txt")
  message(FATAL_ERROR "open_with_recent_state: expected an empty autosave folder and no "
                      "crash-recovery.txt, found: ${_recent_autosave_left}")
endif()
file(REMOVE_RECURSE "${_recent_root}")

# E17 1A.4 (spec 1A acceptance test 9, recovery case). An orphan triple (autosave, meta, lock) of
# a dead session is planted in a --state-dir with non-ASCII characters, beside an unpaired autosave
# with a .cryo-tmp-* leftover. Run 1 (modified: --open --mesh) must report one candidate, keep the
# recovery modal behind the save prompt the simulated close opens, and render all 8 frames. The
# planted triple must be byte-for-byte untouched (the scan held its lock and released it at exit),
# the unpaired files deleted, and no file of run 1's own session left (a clean exit deletes its
# lock; nothing was autosaved within 8 frames). Run 2 (clean, no --state-dir) exits at once.
string(RANDOM LENGTH 12 ALPHABET 0123456789abcdef _autosave_id)
set(_autosave_root "${CMAKE_CURRENT_BINARY_DIR}/window-autosave-${_autosave_id}")
set(_autosave_state "${_autosave_root}/état 自動保存")
set(_autosave_dir "${_autosave_state}/autosave")
if(EXISTS "${_autosave_root}")
  message(FATAL_ERROR "Autosave state fixture path already exists: ${_autosave_root}")
endif()
file(MAKE_DIRECTORY "${_autosave_dir}")
set(_orphan "session-4242-1700000000000")
file(COPY_FILE "${OPEN_DESIGN}" "${_autosave_dir}/${_orphan}.autosave.cryostudio.json")
file(WRITE "${_autosave_dir}/${_orphan}.meta.json"
     "{\n  \"originalPath\": \"${OPEN_DESIGN}\",\n  \"savedAt\": \"2026-11-25T00:00:00Z\"\n}\n")
file(WRITE "${_autosave_dir}/${_orphan}.lock" "")
file(WRITE "${_autosave_dir}/session-5151-1.autosave.cryostudio.json" "{}")
file(WRITE "${_autosave_dir}/session-5151-1.autosave.cryostudio.json.cryo-tmp-5151-1" "{}")
set(_orphan_files
    "${_orphan}.autosave.cryostudio.json" "${_orphan}.lock" "${_orphan}.meta.json")
foreach(_file IN LISTS _orphan_files)
  file(SHA256 "${_autosave_dir}/${_file}" "_hash_${_file}")
endforeach()
# E17 1A.9: no crash-recovery.txt here, so the option is on ("crash recovery is on").
set(_recovery_scan_required "crash recovery is on" "recovery: 1 candidate"
    "close: unsaved prompt" "rendered 8 frames" "shutdown clean")
run_window_close_case(recovery_scan
                      "${_recovery_scan_required}"
                      "close: clean exit;autosave:"
                      --open "${OPEN_DESIGN}" --mesh "${OPEN_MESH}" --frames 8 --simulate-close-at 2
                      --state-dir "${_autosave_state}")
file(GLOB _autosave_left RELATIVE "${_autosave_dir}" "${_autosave_dir}/*")
list(SORT _autosave_left)
if(NOT "${_autosave_left}" STREQUAL "${_orphan_files}")
  message(FATAL_ERROR "recovery_scan: the autosave folder should hold exactly the planted orphan "
                      "triple, found: ${_autosave_left}")
endif()
foreach(_file IN LISTS _orphan_files)
  file(SHA256 "${_autosave_dir}/${_file}" _hash_after)
  if(NOT "${_hash_after}" STREQUAL "${_hash_${_file}}")
    message(FATAL_ERROR "recovery_scan: the planted ${_file} was changed")
  endif()
endforeach()
run_window_close_case(recovery_clean
                      "close: clean exit;shutdown clean"
                      "close: unsaved prompt;rendered 8 frames;recovery:"
                      --open "${OPEN_DESIGN}" --frames 8 --simulate-close-at 2)
file(REMOVE_RECURSE "${_autosave_root}")
# E17 1A.9 ([F] ruling 61): crash-recovery.txt says off. A modified design (--open --mesh) in a
# --state-dir with no autosave folder: the scan finds nothing, no autosave folder is created, and
# the setting file is left as it was.
string(RANDOM LENGTH 12 ALPHABET 0123456789abcdef _off_id)
set(_off_root "${CMAKE_CURRENT_BINARY_DIR}/window-crash-off-${_off_id}")
set(_off_state "${_off_root}/état off")
if(EXISTS "${_off_root}")
  message(FATAL_ERROR "Crash recovery fixture path already exists: ${_off_root}")
endif()
file(MAKE_DIRECTORY "${_off_state}")
file(WRITE "${_off_state}/crash-recovery.txt" "off")
set(_off_required "crash recovery is off" "recovery: 0 candidates" "rendered 2 frames"
    "shutdown clean")
run_window_close_case(crash_recovery_off
                      "${_off_required}"
                      "autosave:"
                      --open "${OPEN_DESIGN}" --mesh "${OPEN_MESH}" --frames 2
                      --state-dir "${_off_state}")
if(EXISTS "${_off_state}/autosave")
  message(FATAL_ERROR "crash_recovery_off: the autosave folder was created with the option off")
endif()
file(READ "${_off_state}/crash-recovery.txt" _off_setting)
if(NOT "${_off_setting}" STREQUAL "off")
  message(FATAL_ERROR "crash_recovery_off: crash-recovery.txt changed: '${_off_setting}'")
endif()
file(REMOVE_RECURSE "${_off_root}")
# No case, frame-limited without --state-dir, may have written a recent list or an autosave folder
# at any default state location. The folder itself may exist: on Windows the crash handler and the
# ImGui settings file always create %APPDATA%\CryoStudio (crashes/, imgui.ini).
foreach(_ambient "${_env_root}/appdata/CryoStudio" "${_env_root}/xdg/CryoStudio"
                 "${_env_root}/home/.local/state/CryoStudio" "${_env_root}/home/CryoStudio")
  foreach(_state_name recent.json autosave)
    if(EXISTS "${_ambient}/${_state_name}")
      message(FATAL_ERROR "A frame-limited run wrote ${_state_name} to ambient state: "
                          "${_ambient}/${_state_name}")
    endif()
  endforeach()
endforeach()
file(REMOVE_RECURSE "${_env_root}")
