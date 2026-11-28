# ============================================================================================
# plate_e2e_generator.cmake — driver for E18 spec 2A acceptance test 8 (step 2A.6), the headless
# end-to-end gate of the parametric cold-plate generator. Two registrations share it:
#
#   cryostudio::plate_e2e_generator_mesh  (SOLVE=OFF, labels cpu;app;plate, no CoolProp)
#     open the generator fixture (a serpentine block, NO embedded geometry, so loadDesign
#     regenerates the plate from its parameters) -> save -> reopen the save -> save again.
#     Checks: both exits 0; the saved design carries plate.generator (kind coldPlate) AND
#     plate.geometry; the embedded mesh spans 80 x 60 x 10 mm (bbox read from the saved
#     positions here, because the CLI returns right after --save-plate-project when no run flag
#     is given, so its --check-plate-mesh is never evaluated on this path); the reopened save is
#     byte-identical to the first save; the first save's SHA-256 equals the pinned one.
#
#   cryostudio::plate_e2e_generator       (SOLVE=ON, labels app;plate;coolprop)
#     Run 1: --open FIXTURE --save-plate-project OUT1.design.json --check-plate-mesh
#            80x60x10,0.001 --run-plate --check-input-vs-lower --dump-plate-json OUT1
#     Run 2: --open OUT1.design.json --run-plate --check-input-vs-lower --dump-plate-json OUT2
#     Checks: every exit 0 (the exe asserts the mesh extents and that the new-UI-path input equals
#     lowerDesign's); OUT1.design.json carries generator and geometry; OUT1 and OUT2 byte-equal;
#     no CHANNEL_PORT_LEAK in the dump; the saved design's and the dump's SHA-256 equal the pins.
#
# Each environment keeps exact design and dump pins. CMake selects the Windows x86-64
# reference on that target; the original Linux aarch64 pins remain unchanged. The generated
# design matches across these environments; the CoolProp-seeded solve differs at floating
# precision. See docs/design/windows-release-blockers.md for the qualification evidence.
# OUT1 == OUT2 is required on every machine; no cross-platform tolerance replaces this check.
# Missing or mismatched references fail closed. Re-pinning requires a reviewed intentional
# change and, for numerical model changes, the corresponding engine version bump.
#
# Requires EXE, FIXTURE, EXPECTED, OUT1 and OUT2. SOLVE (ON/OFF, default OFF) selects the run.
# CMake commands only, so it runs the same on Windows and Linux.
# ============================================================================================
if(NOT EXE OR NOT FIXTURE OR NOT EXPECTED OR NOT OUT1 OR NOT OUT2)
  message(FATAL_ERROR "plate_e2e_generator: EXE, FIXTURE, EXPECTED, OUT1 and OUT2 must be set")
endif()
if(NOT DEFINED SOLVE)
  set(SOLVE OFF)
endif()
set(_tag "plate_e2e_generator")
if(NOT SOLVE)
  set(_tag "plate_e2e_generator_mesh")
endif()

# ---- the pins -------------------------------------------------------------------------------
if(NOT EXISTS "${EXPECTED}")
  message(FATAL_ERROR "${_tag}: expected-pin file ${EXPECTED} is missing")
endif()
file(STRINGS "${EXPECTED}" _pinLines REGEX "^(design|dump) [0-9a-f]+$")
set(_pinDesign "")
set(_pinDump "")
foreach(_line IN LISTS _pinLines)
  if(_line MATCHES "^design ([0-9a-f]+)$")
    set(_pinDesign "${CMAKE_MATCH_1}")
  elseif(_line MATCHES "^dump ([0-9a-f]+)$")
    set(_pinDump "${CMAKE_MATCH_1}")
  endif()
endforeach()
if(NOT _pinDesign MATCHES "^[0-9a-f]+$" OR NOT _pinDump MATCHES "^[0-9a-f]+$")
  message(FATAL_ERROR "${_tag}: ${EXPECTED} must carry a 'design <sha256>' and a 'dump <sha256>' line")
endif()

# A mismatch identifies the selected exact reference; never silently re-mint it.
function(_generator_check_pin what file pin)
  file(SHA256 "${file}" _got)
  if(NOT _got STREQUAL pin)
    message(FATAL_ERROR
      "${_tag}: the ${what} bytes changed: SHA-256 ${_got}, pinned ${pin} (${EXPECTED}).\n"
      "The selected environment reference must match exactly. Investigate the changed bytes; "
      "do not silently re-mint a reference or weaken repeatability.")
  endif()
endfunction()

function(_generator_check_saved_design file)
  if(NOT EXISTS "${file}")
    message(FATAL_ERROR "${_tag}: the save wrote no ${file}")
  endif()
  file(READ "${file}" _doc)
  string(JSON _kind ERROR_VARIABLE _err GET "${_doc}" plate generator kind)
  if(_err OR NOT _kind STREQUAL "coldPlate")
    message(FATAL_ERROR "${_tag}: ${file} has no plate.generator block of kind coldPlate (${_err})")
  endif()
  string(JSON _geomType ERROR_VARIABLE _err TYPE "${_doc}" plate geometry)
  if(_err OR NOT _geomType STREQUAL "OBJECT")
    message(FATAL_ERROR "${_tag}: ${file} embeds no plate.geometry (${_err})")
  endif()
  set(_doc "${_doc}" PARENT_SCOPE)
endfunction()

if(SOLVE)
  # ---- run 1: open the fixture, save, check, solve, compare with lowering, dump -------------
  execute_process(
    COMMAND "${EXE}" --open "${FIXTURE}" --save-plate-project "${OUT1}.design.json"
            --check-plate-mesh "80x60x10,0.001" --run-plate --check-input-vs-lower
            --dump-plate-json "${OUT1}"
    RESULT_VARIABLE rc1 OUTPUT_VARIABLE out1 ERROR_VARIABLE err1)
  if(NOT rc1 EQUAL 0)
    message(FATAL_ERROR "${_tag}: first run failed (exit ${rc1})\n${out1}\n${err1}")
  endif()
  if(NOT out1 MATCHES "check-plate-mesh OK")
    message(FATAL_ERROR "${_tag}: first run did not evaluate --check-plate-mesh\n${out1}")
  endif()
  _generator_check_saved_design("${OUT1}.design.json")

  # ---- run 2: reopen the save (embedded geometry now), solve, compare, dump -----------------
  execute_process(
    COMMAND "${EXE}" --open "${OUT1}.design.json" --run-plate --check-input-vs-lower
            --dump-plate-json "${OUT2}"
    RESULT_VARIABLE rc2 OUTPUT_VARIABLE out2 ERROR_VARIABLE err2)
  if(NOT rc2 EQUAL 0)
    message(FATAL_ERROR "${_tag}: second run failed (exit ${rc2})\n${out2}\n${err2}")
  endif()

  execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files "${OUT1}" "${OUT2}" RESULT_VARIABLE cmp)
  if(NOT cmp EQUAL 0)
    message(FATAL_ERROR "${_tag}: the reopened save solves differently — ${OUT1} != ${OUT2}")
  endif()

  file(READ "${OUT1}" _dump)
  string(FIND "${_dump}" "CHANNEL_PORT_LEAK" _leak)
  if(NOT _leak EQUAL -1)
    message(FATAL_ERROR "${_tag}: the generated serpentine reports CHANNEL_PORT_LEAK (${OUT1})")
  endif()
  string(JSON _ok ERROR_VARIABLE _err GET "${_dump}" result ok)
  if(_err OR NOT _ok)
    message(FATAL_ERROR "${_tag}: the solve did not succeed (result.ok = '${_ok}' ${_err})")
  endif()

  _generator_check_pin("saved design" "${OUT1}.design.json" "${_pinDesign}")
  _generator_check_pin("dump" "${OUT1}" "${_pinDump}")
  message(STATUS "${_tag}: PASS")
  return()
endif()

# ---- mesh only (no CoolProp): open, save, reopen, save, compare ------------------------------
# --check-plate-mesh is passed as spec 2A words it but is NOT evaluated here (plate_e2e_cli.cpp
# returns after a save with no run flag); the extents are checked below from the saved positions.
execute_process(
  COMMAND "${EXE}" --open "${FIXTURE}" --save-plate-project "${OUT1}.design.json"
          --check-plate-mesh "80x60x10,0.001"
  RESULT_VARIABLE rc1 OUTPUT_VARIABLE out1 ERROR_VARIABLE err1)
if(NOT rc1 EQUAL 0)
  message(FATAL_ERROR "${_tag}: open and save failed (exit ${rc1})\n${out1}\n${err1}")
endif()
_generator_check_saved_design("${OUT1}.design.json")

# The extents, read from the embedded positions (metres; the CLI skipped its own check, above).
string(JSON _positions GET "${_doc}" plate geometry positions)
string(REGEX REPLACE "^\\[|\\]$" "" _positions "${_positions}")
string(REGEX REPLACE "[ \n\r\t]" "" _positions "${_positions}")
string(REPLACE "," ";" _positions "${_positions}")
list(LENGTH _positions _count)
math(EXPR _rem "${_count} % 9")
if(_count EQUAL 0 OR NOT _rem EQUAL 0)
  message(FATAL_ERROR "${_tag}: the embedded positions are not whole triangles (${_count} values)")
endif()
set(_min0 1e30)
set(_min1 1e30)
set(_min2 1e30)
set(_max0 -1e30)
set(_max1 -1e30)
set(_max2 -1e30)
set(_axis 0)
foreach(_v IN LISTS _positions)
  if(_v LESS _min${_axis})
    set(_min${_axis} "${_v}")
  endif()
  if(_v GREATER _max${_axis})
    set(_max${_axis} "${_v}")
  endif()
  math(EXPR _axis "(${_axis} + 1) % 3")
endforeach()
# 80 x 60 x 10 mm from the origin, within 1 um (the --check-plate-mesh tolerance of 0.001 mm),
# compared as one-sided bounds because CMake has no float arithmetic.
set(_bounds0 "0.079999;0.080001")
set(_bounds1 "0.059999;0.060001")
set(_bounds2 "0.009999;0.010001")
foreach(_a IN ITEMS 0 1 2)
  if(_min${_a} LESS -0.000001 OR _min${_a} GREATER 0.000001)
    message(FATAL_ERROR "${_tag}: the plate's bbox minimum on axis ${_a} is ${_min${_a}} m, not 0")
  endif()
  list(GET _bounds${_a} 0 _lo)
  list(GET _bounds${_a} 1 _hi)
  if(_max${_a} LESS _lo OR _max${_a} GREATER _hi)
    message(FATAL_ERROR "${_tag}: the plate's bbox maximum on axis ${_a} is ${_max${_a}} m, outside [${_lo}, ${_hi}]")
  endif()
endforeach()

# Reopen the save (embedded geometry now) and save again: the bytes must not move.
execute_process(
  COMMAND "${EXE}" --open "${OUT1}.design.json" --save-plate-project "${OUT2}.design.json"
  RESULT_VARIABLE rc2 OUTPUT_VARIABLE out2 ERROR_VARIABLE err2)
if(NOT rc2 EQUAL 0)
  message(FATAL_ERROR "${_tag}: reopen and save failed (exit ${rc2})\n${out2}\n${err2}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files "${OUT1}.design.json" "${OUT2}.design.json"
                RESULT_VARIABLE cmp)
if(NOT cmp EQUAL 0)
  message(FATAL_ERROR "${_tag}: the reopened design saves different bytes — ${OUT1}.design.json != ${OUT2}.design.json")
endif()

_generator_check_pin("saved design" "${OUT1}.design.json" "${_pinDesign}")
message(STATUS "${_tag}: PASS")
