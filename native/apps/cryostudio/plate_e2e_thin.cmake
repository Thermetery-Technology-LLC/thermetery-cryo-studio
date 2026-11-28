# ============================================================================================
# plate_e2e_thin.cmake — driver for E18 spec 2C acceptance test 9 (cryostudio::plate_e2e_thin).
#
# Opens the thin-fin design (Uniform, 1 mm voxels, allExceptBase, one load rect), imports the
# thin-fin STL (20 x 20 x 3 mm base, 0.4 mm fin at x 9.8-10.2 mm, y 0-20 mm, z 3-9 mm) through the
# real --import-stl path, solves it with --run-plate and writes the canonical dump. Twice. Asserts:
#   - both runs exit 0: THIN_FEATURE_LOST is a Warning (D-E18-4), so plate-e2e stays at exit 0;
#   - the first dump holds THIN_FEATURE_LOST naming the 0.4 mm wall at x = 10 mm (z = 5 mm, so the
#     saved loadFace -z held and the mesh was not turned onto -y), the 1 mm voxel size and the
#     0.2 mm recommendation, at Warning severity, and no other THIN_FEATURE code;
#   - the grid is the unturned 20 x 20 x 9 cells at 1 mm and no warning is critical;
#   - the two dumps are byte-identical (a run compared with a rerun on this machine; no stored
#     expected output).
# COOLPROP-free (manual coolant temperature, E0 path). Requires EXE, FIXTURE, STL, OUT1 and OUT2.
# ============================================================================================
if(NOT EXE OR NOT FIXTURE OR NOT STL OR NOT OUT1 OR NOT OUT2)
  message(FATAL_ERROR "plate_e2e_thin: EXE, FIXTURE, STL, OUT1 and OUT2 must be set")
endif()

foreach(out IN ITEMS "${OUT1}" "${OUT2}")
  file(REMOVE "${out}")
endforeach()

set(run 0)
foreach(out IN ITEMS "${OUT1}" "${OUT2}")
  math(EXPR run "${run} + 1")
  execute_process(
    COMMAND "${EXE}" --open "${FIXTURE}" --import-stl "${STL}" --run-plate --dump-plate-json "${out}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE stdoutText ERROR_VARIABLE stderrText)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "plate_e2e_thin: run ${run} failed (exit ${rc})\n${stdoutText}\n${stderrText}")
  endif()
  if(NOT EXISTS "${out}")
    message(FATAL_ERROR "plate_e2e_thin: run ${run} wrote no dump at ${out}")
  endif()
endforeach()

file(READ "${OUT1}" dump)

# result.warnings, read with CMake's JSON parser (E18 2C.5, [F] ruling 25): a regex over the dump
# text stopped at the first ']' and so misread any warning whose message holds a bracket.
string(JSON warningCount ERROR_VARIABLE jsonError LENGTH "${dump}" result warnings)
if(jsonError)
  message(FATAL_ERROR "plate_e2e_thin: the dump has no result.warnings array: ${jsonError}")
endif()
set(thinCodes "")
set(lostIndices "")
set(criticalCodes "")
if(warningCount GREATER 0)
  math(EXPR lastWarning "${warningCount} - 1")
  foreach(i RANGE ${lastWarning})
    string(JSON code GET "${dump}" result warnings ${i} code)
    string(JSON severity GET "${dump}" result warnings ${i} severity)
    string(JSON text GET "${dump}" result warnings ${i} message)
    message(STATUS "plate_e2e_thin: warning ${i}: ${code} (${severity}) ${text}")
    if(code MATCHES "^THIN_FEATURE_")
      list(APPEND thinCodes "${code}")
    endif()
    if(code STREQUAL "THIN_FEATURE_LOST")
      list(APPEND lostIndices ${i})
    endif()
    if(severity STREQUAL "critical")
      list(APPEND criticalCodes "${code}")
    endif()
  endforeach()
endif()

list(LENGTH lostIndices lostCount)
if(NOT lostCount EQUAL 1)
  message(FATAL_ERROR "plate_e2e_thin: expected exactly one THIN_FEATURE_LOST, got ${lostCount}")
endif()
list(LENGTH thinCodes thinCount)
if(NOT thinCount EQUAL 1)
  message(FATAL_ERROR "plate_e2e_thin: expected no THIN_FEATURE code beside the one LOST: ${thinCodes}")
endif()

string(JSON lostMessage GET "${dump}" result warnings ${lostIndices} message)
string(JSON lostSeverity GET "${dump}" result warnings ${lostIndices} severity)
foreach(pattern IN ITEMS
    "a 0\\.4 mm wall at \\(10, [0-9.]+, 5\\) mm"
    "at a voxel size of 1 mm"
    "A voxel size of 0\\.2 mm or finer resolves it")
  if(NOT lostMessage MATCHES "${pattern}")
    message(FATAL_ERROR "plate_e2e_thin: THIN_FEATURE_LOST does not match '${pattern}': ${lostMessage}")
  endif()
endforeach()
if(NOT lostSeverity STREQUAL "warning")
  message(FATAL_ERROR "plate_e2e_thin: THIN_FEATURE_LOST has severity '${lostSeverity}', expected warning")
endif()

if(NOT criticalCodes STREQUAL "")
  message(FATAL_ERROR "plate_e2e_thin: a critical warning would raise the red banner: ${criticalCodes}")
endif()
if(NOT dump MATCHES "\"grid\":\\{\"dx\":0\\.001,\"nx\":20,\"ny\":20,\"nz\":9,")
  string(REGEX MATCH "\"grid\":\\{[^}]*\\}" grid "${dump}")
  message(FATAL_ERROR "plate_e2e_thin: expected the unturned 20 x 20 x 9 grid at 1 mm: ${grid}")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E compare_files "${OUT1}" "${OUT2}"
  RESULT_VARIABLE cmp)
if(NOT cmp EQUAL 0)
  message(FATAL_ERROR "plate_e2e_thin: non-deterministic dump — ${OUT1} != ${OUT2}")
endif()

message(STATUS "plate_e2e_thin: PASS")
