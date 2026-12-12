# E19 run window: the single-solve declaration is one call site (plate::single_solve_note_pin).
# The worker shows a plain "NN%" bar for solve 1 of a job only when the engine reported
# kSingleSolveProgressNote right before it. plate::single_solve_note pins the paths it has
# fixtures for; this scan pins every path: across the plate, coupled and conduction sources and
# public headers the note's text appears once (its definition in simulate.hpp), and the name
# appears exactly twice: that definition, and one report in simulate.cpp's plain Uniform branch
# written as progress(..., kSingleSolveProgressNote). So no alias, no helper in a header and no
# second report can carry it. A closure, a probe or a new path that reported the note (by name, by
# an alias or by the same text) before its first solve would show a bar that restarts.
# Usage: cmake -DSRC_ROOT=<native/libs> -P single_solve_note_pin.cmake
if(NOT SRC_ROOT)
  message(FATAL_ERROR "single_solve_note_pin: SRC_ROOT is not set")
endif()
set(text_hits "")
set(name_hits "")
set(report_sites 0)
foreach(lib plate coupled conduction)
  file(GLOB_RECURSE files "${SRC_ROOT}/${lib}/src/*.cpp" "${SRC_ROOT}/${lib}/src/*.hpp"
                          "${SRC_ROOT}/${lib}/include/*.hpp")
  foreach(f IN LISTS files)
    file(RELATIVE_PATH rel "${SRC_ROOT}" "${f}")
    file(READ "${f}" body)
    string(REGEX MATCHALL "solving conduction \\(CG\\)" t "${body}")
    foreach(hit IN LISTS t)
      list(APPEND text_hits "${rel}")
    endforeach()
    string(REGEX MATCHALL "kSingleSolveProgressNote" n "${body}")
    foreach(hit IN LISTS n)
      list(APPEND name_hits "${rel}")
    endforeach()
    if(rel STREQUAL "plate/src/simulate.cpp")
      string(REGEX MATCHALL "progress\\([^;]*,[ \t\r\n]*kSingleSolveProgressNote[ \t\r\n]*\\)" r "${body}")
      list(LENGTH r report_sites)
    endif()
  endforeach()
endforeach()
set(ok TRUE)
if(NOT text_hits STREQUAL "plate/include/cryo/plate/simulate.hpp")
  string(REPLACE ";" ", " shown "${text_hits}")
  message(SEND_ERROR "single_solve_note_pin: the text \"solving conduction (CG)\" must appear only in "
                     "plate/include/cryo/plate/simulate.hpp; found in: ${shown}")
  set(ok FALSE)
endif()
list(SORT name_hits)
if(NOT name_hits STREQUAL "plate/include/cryo/plate/simulate.hpp;plate/src/simulate.cpp")
  string(REPLACE ";" ", " shown "${name_hits}")
  message(SEND_ERROR "single_solve_note_pin: kSingleSolveProgressNote must appear only at its "
                     "definition (plate/include/cryo/plate/simulate.hpp) and at one call site in "
                     "plate/src/simulate.cpp; found in: ${shown}")
  set(ok FALSE)
endif()
if(NOT report_sites EQUAL 1)
  message(SEND_ERROR "single_solve_note_pin: plate/src/simulate.cpp must report the note once, "
                     "as progress(..., kSingleSolveProgressNote); found ${report_sites}")
  set(ok FALSE)
endif()
if(ok)
  message(STATUS "single_solve_note_pin: one definition, one call site (plate/src/simulate.cpp)")
endif()
