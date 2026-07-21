# DeterminismGuard.cmake — ctest grep-guard: no nondeterministic primitive in coupled solver
# sources (mirror of libs/plate, D-V5-6). Run via `cmake -DCOUPLED_SRC_DIR=… -P`.
file(GLOB_RECURSE _srcs "${COUPLED_SRC_DIR}/*.cpp" "${COUPLED_SRC_DIR}/*.hpp")

set(_forbidden
    "std::rand" "srand" " rand(" "std::random" "random_device" "mt19937"
    "std::chrono" "::clock(" "time(NULL)" "time(nullptr)" "hardware_concurrency")

set(_hits "")
foreach(_f ${_srcs})
  file(READ "${_f}" _txt)
  foreach(_tok IN LISTS _forbidden)
    string(FIND "${_txt}" "${_tok}" _pos)
    if(NOT _pos EQUAL -1)
      list(APPEND _hits "  ${_f}: '${_tok}'")
    endif()
  endforeach()
endforeach()

list(LENGTH _srcs _n)
if(_hits)
  string(REPLACE ";" "\n" _hits_str "${_hits}")
  message(FATAL_ERROR "coupled determinism guard: forbidden token(s) in solver sources:\n${_hits_str}")
endif()
message(STATUS "coupled determinism guard: clean (${_n} files scanned)")
