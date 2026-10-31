# ============================================================================================
# component_authoring_e2e.cmake — driver for the E14/M4 assembly gate
# (cryostudio::component_authoring_e2e).
#
# Opens the committed component-authoring design, imports its two-component assembly STL through
# the REAL import door, and solves it twice — 1 and 64 CPU threads — through the full app path
# (loadDesign → importPlateMesh → separateSourceComponents → beginRunPlate → simulatePlate):
#   run 1  --check-input-vs-lower : the UI input == lowerDesign's, the lowering side re-deriving
#                                   the components from the raw STL itself (plate_e2e_cli.cpp)
#          --plate-async          : SolverThread::submitPlateAuto byte-matches the sync solve
#   run 2  --cpu-threads 64       : the canonical dump is byte-identical to run 1's (D-N5)
# and then pins the documented numbers off run 1's dump, because a mis-bound or unresolved
# component is only a WARNING (SOURCE_BODY_COMPONENT_UNRESOLVED, power dropped) and would
# otherwise pass: the tagged die places 800 component cells with all 100 W, the 60 W region and
# the 30 W +z load land on 100 cells each, and the plate solves 130 W in total.
# COOLPROP-free (the fixture solves E0/allExceptBase). Requires EXE, FIXTURE, STL, OUT1, OUT2.
# ============================================================================================
if(NOT EXE OR NOT FIXTURE OR NOT STL OR NOT OUT1 OR NOT OUT2)
  message(FATAL_ERROR "component_authoring_e2e: EXE, FIXTURE, STL, OUT1 and OUT2 must be set")
endif()

execute_process(
  COMMAND "${EXE}" --open "${FIXTURE}" --import-stl "${STL}" --run-plate
  RESULT_VARIABLE pendingRc ERROR_VARIABLE pendingError OUTPUT_VARIABLE pendingOutput)
if(pendingRc EQUAL 0 OR NOT pendingError MATCHES "Geometry revision needs review")
  message(FATAL_ERROR "component_authoring_e2e: unchecked legacy source bindings must remain unresolved: ${pendingError}")
endif()

execute_process(
  COMMAND "${EXE}" --open "${FIXTURE}" --import-stl "${STL}" --accept-legacy-bindings
          --save-plate-project "${OUT1}.design.json" --check-input-vs-lower
          --run-plate --plate-async --cpu-threads 1 --dump-plate-json "${OUT1}"
  RESULT_VARIABLE rc1)
if(NOT rc1 EQUAL 0)
  message(FATAL_ERROR "component_authoring_e2e: first run failed (exit ${rc1})")
endif()

execute_process(
  COMMAND "${EXE}" --open "${OUT1}.design.json" --run-plate --check-input-vs-lower --cpu-threads 64
          --dump-plate-json "${OUT2}"
  RESULT_VARIABLE rc2)
if(NOT rc2 EQUAL 0)
  message(FATAL_ERROR "component_authoring_e2e: second run failed (exit ${rc2})")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E compare_files "${OUT1}" "${OUT2}"
  RESULT_VARIABLE cmp)
if(NOT cmp EQUAL 0)
  message(FATAL_ERROR "component_authoring_e2e: 1- vs 64-thread dumps differ — ${OUT1} != ${OUT2}")
endif()

file(READ "${OUT1}" dump)
function(expect_equal what actual expected)
  if(NOT "${actual}" STREQUAL "${expected}")
    message(FATAL_ERROR "component_authoring_e2e: ${what} = '${actual}', expected '${expected}'")
  endif()
endfunction()

# The component slots: the plate (index 0) stays plate geometry (null), the die (index 1) resolves.
string(JSON slots LENGTH "${dump}" input sourceBodyComponents)
expect_equal("input.sourceBodyComponents length" "${slots}" "2")
string(JSON slot0 TYPE "${dump}" input sourceBodyComponents 0)
string(JSON slot1 TYPE "${dump}" input sourceBodyComponents 1)
expect_equal("input.sourceBodyComponents[0] type" "${slot0}" "NULL")
expect_equal("input.sourceBodyComponents[1] type" "${slot1}" "OBJECT")

# The tagged die: every cell of the component outline, all of its power.
string(JSON bodies LENGTH "${dump}" result sourceBodies)
expect_equal("result.sourceBodies length" "${bodies}" "1")
string(JSON bodyCells GET "${dump}" result sourceBodies 0 cellCount)
string(JSON bodyPower GET "${dump}" result sourceBodies 0 appliedPower)
string(JSON bodyFidelity GET "${dump}" result sourceBodies 0 fidelity)
expect_equal("die cellCount" "${bodyCells}" "800")
expect_equal("die appliedPower" "${bodyPower}" "100.0")
expect_equal("die fidelity" "${bodyFidelity}" "p1-in-matrix")

# The region and the +z load, matched by kind (the rows' keys are the engine's to qualify).
string(JSON rows LENGTH "${dump}" result loadPlacements)
expect_equal("result.loadPlacements length" "${rows}" "2")
set(sawRegion FALSE)
set(sawRect FALSE)
math(EXPR last "${rows} - 1")
foreach(i RANGE 0 ${last})
  string(JSON kind GET "${dump}" result loadPlacements ${i} kind)
  string(JSON cells GET "${dump}" result loadPlacements ${i} cellCount)
  string(JSON power GET "${dump}" result loadPlacements ${i} appliedPower)
  expect_equal("loadPlacements[${i}] cellCount" "${cells}" "100")
  if(kind STREQUAL "region")
    expect_equal("region appliedPower" "${power}" "60.0")
    set(sawRegion TRUE)
  elseif(kind STREQUAL "rect")
    expect_equal("+z load appliedPower" "${power}" "30.0")
    set(sawRect TRUE)
  endif()
endforeach()
if(NOT sawRegion OR NOT sawRect)
  message(FATAL_ERROR "component_authoring_e2e: expected one region row and one rect row")
endif()

string(JSON total GET "${dump}" result totalPower)
expect_equal("result.totalPower" "${total}" "130.0")
string(JSON ok GET "${dump}" result ok)
expect_equal("result.ok" "${ok}" "ON")

# Nothing may have been dropped or left unresolved on the way.
string(JSON warnings LENGTH "${dump}" result warnings)
if(warnings GREATER 0)
  math(EXPR lastWarning "${warnings} - 1")
  foreach(i RANGE 0 ${lastWarning})
    string(JSON code GET "${dump}" result warnings ${i} code)
    if(code MATCHES "^SOURCE_BODY_" OR code STREQUAL "POWER_DROPPED")
      message(FATAL_ERROR "component_authoring_e2e: unexpected warning ${code}")
    endif()
  endforeach()
endif()

message(STATUS "component_authoring_e2e: PASS")
