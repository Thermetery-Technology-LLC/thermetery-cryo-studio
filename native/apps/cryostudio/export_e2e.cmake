# ============================================================================================
# export_e2e.cmake — driver for the headless export tests (E17 1C.3, spec 1C tests 10 and 11):
# cryostudio::export_e2e_plate and cryostudio::export_e2e_cycle.
#
# The headless twin of File > Export: --export-dir / --export-time on --run-plate and --run-cycle
# write the result tables (and, for a plate, temperature_field.vtk) through the same builders the
# menu uses. CMake commands only (no shell tools), so the same ctest runs on Windows.
#
# Required: EXE ($<TARGET_FILE:cryostudio>), OUT_ROOT (a directory unique to the test; it is
# removed and recreated here), MODE (plate | cycle).
#   plate: FIXTURE_E1, FIXTURE_E0
#   cycle: FIXTURE_CYCLE
# ============================================================================================
if(NOT EXE OR NOT OUT_ROOT OR NOT MODE)
  message(FATAL_ERROR "export_e2e: EXE, OUT_ROOT and MODE must be set")
endif()

file(REMOVE_RECURSE "${OUT_ROOT}")
file(MAKE_DIRECTORY "${OUT_ROOT}")

set(EXPORT_TIME "2026-01-01T00:00:00Z")

# The value of the first "# <key>: " stamp line of a CSV, read from the whole file so a ';' in a
# value (engine_version joins components with ';') is never split as a CMake list. The first line
# starts with the UTF-8 BOM, so the match is anchored on the line start or on the BOM bytes.
function(stamp_value file key out)
  file(READ "${file}" text)
  string(REGEX MATCH "(^|[\r\n])[^\n#]*# ${key}: ([^\r\n]*)" matched "${text}")
  if(NOT matched)
    message(FATAL_ERROR "export_e2e: no '# ${key}:' stamp line in ${file}")
  endif()
  set(${out} "${CMAKE_MATCH_2}" PARENT_SCOPE)
endfunction()

function(run_export name)
  execute_process(
    COMMAND "${EXE}" ${ARGN}
    RESULT_VARIABLE rc
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "export_e2e: ${name} failed (exit ${rc})\n${out}\n${err}")
  endif()
endfunction()

function(require_files dir)
  foreach(table ${ARGN})
    if(NOT EXISTS "${dir}/${table}.csv")
      message(FATAL_ERROR "export_e2e: ${dir}/${table}.csv was not written")
    endif()
  endforeach()
endfunction()

if(MODE STREQUAL "plate")
  if(NOT FIXTURE_E1 OR NOT FIXTURE_E0)
    message(FATAL_ERROR "export_e2e: plate mode needs FIXTURE_E1 and FIXTURE_E0")
  endif()
  set(tables plate_summary plate_channel_march plate_sources)
  foreach(run e1_a e1_b e0)
    file(MAKE_DIRECTORY "${OUT_ROOT}/${run}")
  endforeach()
  run_export("e1 run a" --open "${FIXTURE_E1}" --plate-use-sample --run-plate
             --export-dir "${OUT_ROOT}/e1_a" --export-time "${EXPORT_TIME}")
  run_export("e1 run b" --open "${FIXTURE_E1}" --plate-use-sample --run-plate
             --export-dir "${OUT_ROOT}/e1_b" --export-time "${EXPORT_TIME}")
  run_export("e0 run" --open "${FIXTURE_E0}" --plate-use-sample --run-plate
             --export-dir "${OUT_ROOT}/e0" --export-time "${EXPORT_TIME}")
  foreach(run e1_a e1_b e0)
    require_files("${OUT_ROOT}/${run}" ${tables})
  endforeach()
  # Determinism: with --export-time fixed, two runs of one design give the same bytes.
  foreach(table ${tables})
    execute_process(
      COMMAND "${CMAKE_COMMAND}" -E compare_files
              "${OUT_ROOT}/e1_a/${table}.csv" "${OUT_ROOT}/e1_b/${table}.csv"
      RESULT_VARIABLE cmp)
    if(NOT cmp EQUAL 0)
      message(FATAL_ERROR "export_e2e: ${table}.csv differs between the two e1 runs")
    endif()
  endforeach()
  # The input hash: equal across the e1 runs, different for the e0 design, never "unavailable".
  stamp_value("${OUT_ROOT}/e1_a/plate_summary.csv" input_hash hash_a)
  stamp_value("${OUT_ROOT}/e1_b/plate_summary.csv" input_hash hash_b)
  stamp_value("${OUT_ROOT}/e0/plate_summary.csv" input_hash hash_e0)
  if(NOT hash_a STREQUAL hash_b)
    message(FATAL_ERROR "export_e2e: input_hash differs between e1 runs: ${hash_a} vs ${hash_b}")
  endif()
  if(hash_a STREQUAL hash_e0)
    message(FATAL_ERROR "export_e2e: e1 and e0 share input_hash ${hash_a}")
  endif()
  foreach(hash "${hash_a}" "${hash_e0}")
    if(hash STREQUAL "unavailable" OR NOT hash MATCHES "^fnv1a64:[0-9a-f]+$")
      message(FATAL_ERROR "export_e2e: input_hash '${hash}' is not an fnv1a64 value")
    endif()
  endforeach()
  stamp_value("${OUT_ROOT}/e1_a/plate_summary.csv" exported_utc utc)
  if(NOT utc STREQUAL EXPORT_TIME)
    message(FATAL_ERROR "export_e2e: exported_utc '${utc}' is not the --export-time value")
  endif()
  # temperature_field.vtk (step 1C.4, [F] ruling 3). require_files appends ".csv", so it is checked
  # here. The file is legacy VTK with a binary payload that holds NUL bytes: it is never read as
  # text. file(STRINGS ... LIMIT_COUNT 4) reads the four text header lines and stops there.
  foreach(run e1_a e1_b e0)
    if(NOT EXISTS "${OUT_ROOT}/${run}/temperature_field.vtk")
      message(FATAL_ERROR "export_e2e: ${OUT_ROOT}/${run}/temperature_field.vtk was not written")
    endif()
  endforeach()
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -E compare_files
            "${OUT_ROOT}/e1_a/temperature_field.vtk" "${OUT_ROOT}/e1_b/temperature_field.vtk"
    RESULT_VARIABLE cmp)
  if(NOT cmp EQUAL 0)
    message(FATAL_ERROR "export_e2e: temperature_field.vtk differs between the two e1 runs")
  endif()
  foreach(run e1_a e0)
    file(STRINGS "${OUT_ROOT}/${run}/temperature_field.vtk" vtk_head LIMIT_COUNT 4)
    list(LENGTH vtk_head vtk_head_n)
    if(NOT vtk_head_n EQUAL 4)
      message(FATAL_ERROR "export_e2e: ${run} temperature_field.vtk has no four-line text header")
    endif()
    list(GET vtk_head 0 vtk_line1)
    list(GET vtk_head 3 vtk_line4)
    if(NOT vtk_line1 STREQUAL "# vtk DataFile Version 3.0")
      message(FATAL_ERROR "export_e2e: ${run} temperature_field.vtk line 1 is '${vtk_line1}'")
    endif()
    if(NOT vtk_line4 STREQUAL "DATASET STRUCTURED_POINTS")
      message(FATAL_ERROR "export_e2e: ${run} temperature_field.vtk line 4 is '${vtk_line4}', not DATASET STRUCTURED_POINTS")
    endif()
  endforeach()
  # Line 2 ties the field to the tables of the same run: <releaseLine()> <input_hash> units=m,C.
  file(STRINGS "${OUT_ROOT}/e1_a/temperature_field.vtk" vtk_head LIMIT_COUNT 4)
  list(GET vtk_head 1 vtk_title)
  string(LENGTH "${hash_a}" hash_a_len)
  string(LENGTH " units=m,C" units_len)
  string(LENGTH "${vtk_title}" title_len)
  math(EXPR tail_len "${hash_a_len} + ${units_len}")
  if(title_len LESS tail_len)
    message(FATAL_ERROR "export_e2e: temperature_field.vtk title '${vtk_title}' is too short")
  endif()
  math(EXPR tail_start "${title_len} - ${tail_len}")
  string(SUBSTRING "${vtk_title}" ${tail_start} ${tail_len} vtk_title_tail)
  if(NOT vtk_title_tail STREQUAL "${hash_a} units=m,C")
    message(FATAL_ERROR
      "export_e2e: temperature_field.vtk title '${vtk_title}' does not end with '${hash_a} units=m,C'")
  endif()
  message(STATUS "export_e2e plate: PASS (input_hash ${hash_a})")

elseif(MODE STREQUAL "cycle")
  if(NOT FIXTURE_CYCLE)
    message(FATAL_ERROR "export_e2e: cycle mode needs FIXTURE_CYCLE")
  endif()
  set(dir "${OUT_ROOT}/cycle")
  set(json "${OUT_ROOT}/cycle_results.json")
  file(MAKE_DIRECTORY "${dir}")
  # No --export-time: the wall-clock path runs here (the POSIX side of the _WIN32 branch).
  run_export("cycle run" --open "${FIXTURE_CYCLE}" --run-cycle
             --dump-results-json "${json}" --export-dir "${dir}")
  require_files("${dir}" cycle_state_points cycle_summary)

  # State points in the result dump, over every loop.
  file(READ "${json}" results)
  string(JSON loopCount LENGTH "${results}" loops)
  set(expected 0)
  math(EXPR last "${loopCount} - 1")
  foreach(i RANGE ${last})
    string(JSON n LENGTH "${results}" loops ${i} statePoints)
    math(EXPR expected "${expected} + ${n}")
  endforeach()

  # Data rows of the CSV: the lines after the column header, without the '#' stamp lines (line 1
  # carries the BOM before its '#') and without the empty string after the final LF. CMake splits
  # lists on ';' and reads '[' and ']' as bracket groups, and stamp values can hold ';' (the
  # engine_version components), so those three characters are replaced before the file is split
  # into lines. Only the line structure matters here.
  file(READ "${dir}/cycle_state_points.csv" csv)
  string(REPLACE "\r" "" csv "${csv}")
  string(REPLACE ";" "<semi>" csv "${csv}")
  string(REPLACE "[" "<lbr>" csv "${csv}")
  string(REPLACE "]" "<rbr>" csv "${csv}")
  string(REPLACE "\n" ";" lines "${csv}")
  set(rowCount 0)
  set(sawHeader FALSE)
  set(sawLoop0 FALSE)
  set(sawLoop1 FALSE)
  foreach(line IN LISTS lines)
    if(line STREQUAL "")
      continue()  # the empty string after the final LF
    endif()
    if(NOT sawHeader)
      if(line MATCHES "#")
        continue()  # a stamp line (line 1 carries the BOM before its '#'); only before the header
      endif()
      if(NOT line MATCHES "^loop_index,")
        message(FATAL_ERROR "export_e2e: the column header is not first after the stamp: ${line}")
      endif()
      set(sawHeader TRUE)
      continue()
    endif()
    math(EXPR rowCount "${rowCount} + 1")
    if(line MATCHES "^0,")
      set(sawLoop0 TRUE)
    elseif(line MATCHES "^1,")
      set(sawLoop1 TRUE)
    endif()
  endforeach()
  if(NOT sawHeader)
    message(FATAL_ERROR "export_e2e: cycle_state_points.csv has no column header")
  endif()
  if(NOT rowCount EQUAL expected)
    message(FATAL_ERROR
      "export_e2e: cycle_state_points.csv has ${rowCount} data rows, the result has ${expected} state points")
  endif()
  if(NOT sawLoop0 OR NOT sawLoop1)
    message(FATAL_ERROR "export_e2e: loop_index does not take both 0 and 1 (loop0=${sawLoop0} loop1=${sawLoop1})")
  endif()
  stamp_value("${dir}/cycle_state_points.csv" input_hash hash)
  if(NOT hash MATCHES "^fnv1a64:[0-9a-f]+$")
    message(FATAL_ERROR "export_e2e: cycle input_hash '${hash}' is not an fnv1a64 value")
  endif()
  message(STATUS "export_e2e cycle: PASS (${rowCount} state points, ${loopCount} loops)")

else()
  message(FATAL_ERROR "export_e2e: MODE must be plate or cycle, got '${MODE}'")
endif()
