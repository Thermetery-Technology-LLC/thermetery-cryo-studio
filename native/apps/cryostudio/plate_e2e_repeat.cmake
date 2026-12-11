# ============================================================================================
# plate_e2e_repeat.cmake — driver for cryostudio::plate_repeat_large, the run-to-run byte repeat
# test above 600,000 solid cells that the E19 cap amendment asks for (docs/PLAN-v2.md, "Amendment
# 2026-12-08 — the default voxel caps rise"; E19 no-cap removed the default caps since). Every
# other rig in the battery sits under 600,000 solid cells, so nothing else would see the run-to-run
# variation recorded at 1.84 million cells (amendment 2026-08-15). A second hash fails the test; no
# tolerance.
#
# The design is built here from the die-region fixture by one exact text replacement,
#   "voxelSize": 0.001,  ->  "voxelSize": 0.00025,
# which must occur exactly once (checked; CRLF line endings do not change it). It carries no cap
# key, so no cell cap applies: 1,607,680 solid cells of 2,304,000. The design is written with LF
# line endings on every platform (file(WRITE) writes CRLF on Windows), and its bytes are checked
# against the text, so the printed design hash is the same on Windows and Linux. Then:
#   1. one proof run of the same design with "maxSolidCells": 600000 inserted: it must exit
#      non-zero and its dump must say "Too many solid voxels" (the design is above 600,000 solid
#      cells);
#   2. N runs with CRYO_HOST_THREADS=1, CRYO_SOLVER_THREADS unset and --cpu-threads 1;
#   3. N runs with both variables unset and --cpu-threads 0 (the machine's width).
# Each run of 2 and 3 must exit 0 and print "run-plate ok=1", and the SHA-256 of every dump must
# equal the first dump's. A dump equal to the first is deleted (the first is kept as reference);
# a differing dump is kept, and on any difference every hash is printed and the test fails.
# CMake commands only (no shell tools, no cmake -E env), so the same ctest runs on Windows.
#
# Required: EXE ($<TARGET_FILE:cryostudio>), FIXTURE (the die-region design), OUT_DIR (a directory
# unique to the test; removed and recreated here). Optional: RUNS (per width, default 5). The
# environment variable CRYO_REPEAT_RUNS, when set, overrides RUNS (a positive whole number;
# anything else fails the test), so an evidence run asks for 10 per width without a rebuild.
# ============================================================================================
cmake_minimum_required(VERSION 3.24)

if(NOT EXE OR NOT FIXTURE OR NOT OUT_DIR)
  message(FATAL_ERROR "plate_e2e_repeat: EXE, FIXTURE and OUT_DIR must be set")
endif()
file(TO_CMAKE_PATH "${EXE}" EXE)
file(TO_CMAKE_PATH "${FIXTURE}" FIXTURE)
file(TO_CMAKE_PATH "${OUT_DIR}" OUT_DIR)

if(NOT DEFINED RUNS)
  set(RUNS 5)
endif()
if(DEFINED ENV{CRYO_REPEAT_RUNS})
  set(RUNS "$ENV{CRYO_REPEAT_RUNS}")
  message(STATUS "plate_e2e_repeat: CRYO_REPEAT_RUNS=${RUNS} from the environment")
endif()
if(NOT RUNS MATCHES "^[1-9][0-9]*$")
  message(FATAL_ERROR "plate_e2e_repeat: the run count '${RUNS}' is not a positive whole number")
endif()

file(REMOVE_RECURSE "${OUT_DIR}")
file(MAKE_DIRECTORY "${OUT_DIR}")

# Replace `old` by `new` in `text`; `old` must occur exactly once. Sets `out` in the caller.
function(replace_once what text old new out)
  string(FIND "${text}" "${old}" first)
  string(FIND "${text}" "${old}" last REVERSE)
  if(first EQUAL -1 OR NOT first EQUAL last)
    message(FATAL_ERROR "plate_e2e_repeat: ${what} must hold '${old}' exactly once "
                        "(first at ${first}, last at ${last})")
  endif()
  string(REPLACE "${old}" "${new}" result "${text}")
  set(${out} "${result}" PARENT_SCOPE)
endfunction()

# Write `text` to `path` with LF line endings on every platform, and check the file holds exactly
# those bytes. file(WRITE) writes CRLF on Windows; file(CONFIGURE ... @ONLY NEWLINE_STYLE LF) does
# not, and with @ONLY it substitutes only @VAR@ patterns, which a design text must not hold.
function(write_lf path text)
  string(FIND "${text}" "@" at)
  if(NOT at EQUAL -1)
    message(FATAL_ERROR "plate_e2e_repeat: ${path}: the text holds '@', which file(CONFIGURE) would read")
  endif()
  file(CONFIGURE OUTPUT "${path}" CONTENT "${text}" @ONLY NEWLINE_STYLE LF)
  file(SHA256 "${path}" fileHash)
  string(SHA256 textHash "${text}")
  if(NOT fileHash STREQUAL textHash)
    file(SIZE "${path}" fileSize)
    string(LENGTH "${text}" textSize)
    message(FATAL_ERROR "plate_e2e_repeat: ${path} does not hold the design's bytes with LF line "
                        "endings (${fileSize} bytes written, ${textSize} expected)")
  endif()
endfunction()

# Run the exe on `design` and write its dump to `dump`. Sets <var>_RC, <var>_OUT, <var>_ERR and
# <var>_SECONDS (wall time, whole seconds) in the caller.
function(run_plate var design threads dump)
  file(REMOVE "${dump}")
  string(TIMESTAMP t0 "%s" UTC)
  execute_process(
    COMMAND "${EXE}" --open "${design}" --plate-use-sample --run-plate --cpu-threads ${threads}
            --dump-plate-json "${dump}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE log ERROR_VARIABLE err)
  string(TIMESTAMP t1 "%s" UTC)
  math(EXPR seconds "${t1} - ${t0}")
  set(${var}_RC "${rc}" PARENT_SCOPE)
  set(${var}_OUT "${log}" PARENT_SCOPE)
  set(${var}_ERR "${err}" PARENT_SCOPE)
  set(${var}_SECONDS "${seconds}" PARENT_SCOPE)
endfunction()

# ---- the design: one exact replacement, no cap key --------------------------------------------
file(READ "${FIXTURE}" fixtureText)
foreach(key maxSolidCells maxTotalCells)
  string(FIND "${fixtureText}" "\"${key}\"" at)
  if(NOT at EQUAL -1)
    message(FATAL_ERROR "plate_e2e_repeat: ${FIXTURE} carries ${key}; the design must carry no cap key")
  endif()
endforeach()
replace_once("${FIXTURE}" "${fixtureText}" "\"voxelSize\": 0.001," "\"voxelSize\": 0.00025," designText)
set(DESIGN "${OUT_DIR}/repeat-0p25mm.design.json")
write_lf("${DESIGN}" "${designText}")
file(SHA256 "${DESIGN}" designHash)
message(STATUS "plate_e2e_repeat: design ${DESIGN} sha256 ${designHash}, ${RUNS} runs per width")

# ---- 1. proof run: the same design under a 600,000 solid-cell cap is refused -------------------
replace_once("the repeat design" "${designText}" "\"voxelSize\": 0.00025,"
             "\"voxelSize\": 0.00025, \"maxSolidCells\": 600000," cappedText)
set(CAPPED "${OUT_DIR}/repeat-0p25mm-cap600k.design.json")
write_lf("${CAPPED}" "${cappedText}")
unset(ENV{CRYO_HOST_THREADS})
unset(ENV{CRYO_SOLVER_THREADS})
run_plate(proof "${CAPPED}" 0 "${OUT_DIR}/refused.json")
message(STATUS "plate_e2e_repeat: proof run under maxSolidCells 600000: exit ${proof_RC}, ${proof_SECONDS} s")
if(proof_RC EQUAL 0 OR proof_OUT MATCHES "run-plate ok=1")
  message(FATAL_ERROR "plate_e2e_repeat: the design under maxSolidCells 600000 was not refused, so it "
                      "is not above 600,000 solid cells (exit ${proof_RC})\n${proof_OUT}\n${proof_ERR}")
endif()
if(NOT EXISTS "${OUT_DIR}/refused.json")
  message(FATAL_ERROR "plate_e2e_repeat: the proof run wrote no dump\n${proof_OUT}\n${proof_ERR}")
endif()
file(READ "${OUT_DIR}/refused.json" refusedDump)
string(JSON refusedError ERROR_VARIABLE jsonError GET "${refusedDump}" result error)
if(jsonError OR NOT refusedError STREQUAL "Too many solid voxels")
  # string(JSON) sets jsonError to NOTFOUND when it read the key; name it only when it did not.
  set(jsonNote "")
  if(jsonError)
    set(jsonNote " (${jsonError})")
  endif()
  message(FATAL_ERROR "plate_e2e_repeat: the proof run's error is '${refusedError}'${jsonNote}, "
                      "expected 'Too many solid voxels' (exit ${proof_RC})\n${proof_OUT}\n${proof_ERR}")
endif()

# ---- 2 and 3. the repeat runs at one thread and at the machine's width ------------------------
set(reference "")
set(referenceFile "")
set(hashes "")
set(differing 0)
set(count 0)
foreach(width IN ITEMS 1 0)
  foreach(i RANGE 1 ${RUNS})
    math(EXPR count "${count} + 1")
    if(width EQUAL 1)
      set(ENV{CRYO_HOST_THREADS} "1")
      unset(ENV{CRYO_SOLVER_THREADS})
      set(name "t1-${i}.json")
    else()
      unset(ENV{CRYO_HOST_THREADS})
      unset(ENV{CRYO_SOLVER_THREADS})
      set(name "tA-${i}.json")
    endif()
    set(dump "${OUT_DIR}/${name}")
    run_plate(run "${DESIGN}" ${width} "${dump}")
    if(NOT run_RC EQUAL 0)
      message(FATAL_ERROR "plate_e2e_repeat: ${name} failed (exit ${run_RC})\n${run_OUT}\n${run_ERR}")
    endif()
    if(NOT run_OUT MATCHES "run-plate ok=1")
      message(FATAL_ERROR "plate_e2e_repeat: ${name} did not print 'run-plate ok=1'\n${run_OUT}\n${run_ERR}")
    endif()
    if(NOT EXISTS "${dump}")
      message(FATAL_ERROR "plate_e2e_repeat: ${name} wrote no dump\n${run_OUT}\n${run_ERR}")
    endif()
    file(SHA256 "${dump}" hash)
    list(APPEND hashes "${name} ${hash}")
    if(reference STREQUAL "")
      set(reference "${hash}")
      set(referenceFile "${dump}")
    elseif(hash STREQUAL reference)
      file(REMOVE "${dump}")
    else()
      math(EXPR differing "${differing} + 1")
    endif()
    message(STATUS "plate_e2e_repeat: ${name} ${hash} (${run_SECONDS} s)")
  endforeach()
endforeach()
unset(ENV{CRYO_HOST_THREADS})

if(differing GREATER 0)
  string(REPLACE ";" "\n  " all "${hashes}")
  message(FATAL_ERROR "plate_e2e_repeat: ${differing} of ${count} dumps differ from ${referenceFile} "
                      "(kept, with every differing dump):\n  ${all}")
endif()
message(STATUS "plate_e2e_repeat: PASSED, ${count} dumps (${RUNS} at 1 thread, ${RUNS} at the "
               "machine's width), one hash ${reference}")
