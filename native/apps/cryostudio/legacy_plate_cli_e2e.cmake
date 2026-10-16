if(NOT DEFINED EXE OR NOT DEFINED OUT_DIR OR NOT DEFINED TRANSFORMED_DESIGN OR
   NOT DEFINED TRANSFORMED_MESH)
  message(FATAL_ERROR "EXE, OUT_DIR, TRANSFORMED_DESIGN, and TRANSFORMED_MESH are required")
endif()
if(NOT DEFINED IDENTITY_IMPORT_DESIGN OR NOT DEFINED FRESH_IMPORT_DESIGN OR
   NOT DEFINED BOX_PLATE_MESH)
  message(FATAL_ERROR "IDENTITY_IMPORT_DESIGN, FRESH_IMPORT_DESIGN, and BOX_PLATE_MESH are required")
endif()

set(_field1 "${OUT_DIR}/legacy_field_1.bmp")
set(_field2 "${OUT_DIR}/legacy_field_2.bmp")
execute_process(COMMAND "${EXE}" --dump-field "${_field1}" RESULT_VARIABLE _field_rc1
                OUTPUT_VARIABLE _field_out1 ERROR_VARIABLE _field_err1)
execute_process(COMMAND "${EXE}" --dump-field "${_field2}" RESULT_VARIABLE _field_rc2
                OUTPUT_VARIABLE _field_out2 ERROR_VARIABLE _field_err2)
if(NOT _field_rc1 EQUAL 0 OR NOT _field_rc2 EQUAL 0)
  message(FATAL_ERROR "field dump failed\n${_field_out1}${_field_err1}\n${_field_out2}${_field_err2}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files "${_field1}" "${_field2}"
                RESULT_VARIABLE _field_compare)
if(NOT _field_compare EQUAL 0)
  message(FATAL_ERROR "field BMP reruns differ")
endif()
file(SIZE "${_field1}" _field_size)
file(READ "${_field1}" _field_header LIMIT 26 HEX)
string(SUBSTRING "${_field_header}" 0 4 _field_signature)
string(SUBSTRING "${_field_header}" 36 8 _field_width)
string(SUBSTRING "${_field_header}" 44 8 _field_height)
if(NOT _field_signature STREQUAL "424d" OR NOT _field_width STREQUAL "3c000000" OR
   NOT _field_height STREQUAL "3c000000" OR NOT _field_size EQUAL 10854)
  message(FATAL_ERROR "field BMP contract drift: sig=${_field_signature} size=${_field_size} "
                      "width=${_field_width} height=${_field_height}")
endif()

set(_surface1 "${OUT_DIR}/legacy_surface_1.bmp")
set(_surface2 "${OUT_DIR}/legacy_surface_2.bmp")
# The camera is pinned to a value IN-RANGE under any historical elevation clamp (P2 viz NOTE-1:
# the old `--cam 42 -10` silently changed its effective elevation from +2 to -10 when the clamp
# widened to permit below-plate orbits, and this gate — determinism + BMP-contract only, no golden
# pixels — could not notice). An explicit in-range camera keeps the gate's rendering independent
# of clamp semantics.
execute_process(COMMAND "${EXE}" --dump-3d "${_surface1}" --cam 42 33
                RESULT_VARIABLE _surface_rc1 OUTPUT_VARIABLE _surface_out1
                ERROR_VARIABLE _surface_err1)
execute_process(COMMAND "${EXE}" --dump-3d "${_surface2}" --cam 42 33
                RESULT_VARIABLE _surface_rc2 OUTPUT_VARIABLE _surface_out2
                ERROR_VARIABLE _surface_err2)
if(NOT _surface_rc1 EQUAL 0 OR NOT _surface_rc2 EQUAL 0)
  message(FATAL_ERROR "3D dump failed\n${_surface_out1}${_surface_err1}\n"
                      "${_surface_out2}${_surface_err2}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files "${_surface1}" "${_surface2}"
                RESULT_VARIABLE _surface_compare)
if(NOT _surface_compare EQUAL 0)
  message(FATAL_ERROR "3D BMP reruns differ")
endif()
file(SIZE "${_surface1}" _surface_size)
file(READ "${_surface1}" _surface_header LIMIT 26 HEX)
string(SUBSTRING "${_surface_header}" 0 4 _surface_signature)
string(SUBSTRING "${_surface_header}" 36 8 _surface_width)
string(SUBSTRING "${_surface_header}" 44 8 _surface_height)
if(NOT _surface_signature STREQUAL "424d" OR NOT _surface_width STREQUAL "84030000" OR
   NOT _surface_height STREQUAL "a3020000" OR NOT _surface_size EQUAL 1822554)
  message(FATAL_ERROR "3D BMP contract drift: sig=${_surface_signature} size=${_surface_size} "
                      "width=${_surface_width} height=${_surface_height}")
endif()

execute_process(COMMAND "${EXE}" --solve-async RESULT_VARIABLE _async_rc
                OUTPUT_VARIABLE _async_out ERROR_VARIABLE _async_err)
string(FIND "${_async_out}" "matches sync=1" _async_match)
if(NOT _async_rc EQUAL 0 OR _async_match EQUAL -1)
  message(FATAL_ERROR "legacy async contract failed\n${_async_out}${_async_err}")
endif()

# `--mesh` is a raw geometry override and must reject saved non-identity meshImport state.
execute_process(
  COMMAND "${EXE}" --dump-field "${OUT_DIR}/legacy_invalid.bmp"
          --open "${TRANSFORMED_DESIGN}" --mesh "${TRANSFORMED_MESH}"
  RESULT_VARIABLE _guard_rc OUTPUT_VARIABLE _guard_out ERROR_VARIABLE _guard_err)
string(FIND "${_guard_err}" "design carries mesh-import transforms" _guard_match)
if(NOT _guard_rc EQUAL 1 OR _guard_match EQUAL -1)
  message(FATAL_ERROR "raw mesh transform guard failed\n${_guard_out}${_guard_err}")
endif()

# D-E14-19 (Q1, owner 2026-09-26): "anything that loads a STL/STEP loads by -y by default."
# IDENTITY_IMPORT_DESIGN carries an EXPLICIT meshImport block spelled "-z" (the identity
# sentinel, meaning "no transform applied" -- untouched by this change). FRESH_IMPORT_DESIGN
# is byte-identical to it except the meshImport block is absent entirely -- a design that has
# never been through the import pipeline. The same --mesh override must now land DIFFERENTLY
# for the two: rotated by -y for the fresh one, untouched for the explicit-"-z" one.
# BOX_PLATE_MESH is a native-owned 60x50x20 mm box (not axis-symmetric in y/z), so a -y
# rotation changes the voxelized grid shape (60x50 -> 60x20) and therefore both the field-slice
# BMP's dimensions and its pixel content; its small footprint load rect (10x20 mm near the
# origin) fits the plate under EITHER orientation, so both solves succeed rather than one
# silently dropping its power off-plate.
execute_process(
  COMMAND "${EXE}" --dump-field "${OUT_DIR}/legacy_identity_import.bmp"
          --open "${IDENTITY_IMPORT_DESIGN}" --mesh "${BOX_PLATE_MESH}"
  RESULT_VARIABLE _identity_rc OUTPUT_VARIABLE _identity_out ERROR_VARIABLE _identity_err)
if(NOT _identity_rc EQUAL 0)
  message(FATAL_ERROR "identity-import (-z) --mesh dump failed\n${_identity_out}${_identity_err}")
endif()

execute_process(
  COMMAND "${EXE}" --dump-field "${OUT_DIR}/legacy_fresh_import.bmp"
          --open "${FRESH_IMPORT_DESIGN}" --mesh "${BOX_PLATE_MESH}"
  RESULT_VARIABLE _fresh_rc OUTPUT_VARIABLE _fresh_out ERROR_VARIABLE _fresh_err)
if(NOT _fresh_rc EQUAL 0)
  message(FATAL_ERROR "fresh-import (no meshImport block) --mesh dump failed\n${_fresh_out}${_fresh_err}")
endif()

# Rerun the fresh case once more: the -y rotation must be deterministic, not merely "different".
execute_process(
  COMMAND "${EXE}" --dump-field "${OUT_DIR}/legacy_fresh_import_2.bmp"
          --open "${FRESH_IMPORT_DESIGN}" --mesh "${BOX_PLATE_MESH}"
  RESULT_VARIABLE _fresh_rc2 OUTPUT_VARIABLE _fresh_out2 ERROR_VARIABLE _fresh_err2)
if(NOT _fresh_rc2 EQUAL 0)
  message(FATAL_ERROR "fresh-import rerun failed\n${_fresh_out2}${_fresh_err2}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files
                "${OUT_DIR}/legacy_fresh_import.bmp" "${OUT_DIR}/legacy_fresh_import_2.bmp"
                RESULT_VARIABLE _fresh_rerun_compare)
if(NOT _fresh_rerun_compare EQUAL 0)
  message(FATAL_ERROR "fresh-import (-y) dump is not deterministic across reruns")
endif()

execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files
                "${OUT_DIR}/legacy_fresh_import.bmp" "${OUT_DIR}/legacy_identity_import.bmp"
                RESULT_VARIABLE _fresh_vs_identity_compare)
if(_fresh_vs_identity_compare EQUAL 0)
  message(FATAL_ERROR "fresh-import (no meshImport block) produced the SAME field dump as the "
                      "explicit \"-z\" identity sentinel -- the D-E14-19 -y default did not apply")
endif()
