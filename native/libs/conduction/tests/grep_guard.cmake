# grep-guard: fail if any conduction SOLVER source references a nondeterminism primitive.
# Forbidden tokens: time(  rand(  std::random  std::chrono  (and the <random>/<chrono> headers).
# Run via ctest: `cmake -DCONDUCTION_SRC_DIR=<dir> -P grep_guard.cmake`.

if(NOT DEFINED CONDUCTION_SRC_DIR)
  message(FATAL_ERROR "grep_guard: CONDUCTION_SRC_DIR not set")
endif()

file(GLOB_RECURSE sources
  "${CONDUCTION_SRC_DIR}/*.cpp"
  "${CONDUCTION_SRC_DIR}/*.hpp"
  "${CONDUCTION_SRC_DIR}/*.h")

# Regex fragments matching the forbidden constructs. `time(` and `rand(` are matched with the
# open paren so plain identifiers containing those substrings (e.g. "runtime", "brand") do not
# trip; the std:: ones and the headers are matched literally.
set(patterns
  "time\\("
  "rand\\("
  "std::random"
  "std::chrono"
  "<random>"
  "<chrono>")

set(violations "")
foreach(src ${sources})
  file(READ "${src}" content)
  foreach(pat ${patterns})
    if(content MATCHES "${pat}")
      list(APPEND violations "${src}: matches /${pat}/")
    endif()
  endforeach()
endforeach()

if(violations)
  message(FATAL_ERROR "grep-guard FAILED — nondeterminism primitives in solver sources:\n${violations}")
endif()

list(LENGTH sources nsrc)
message(STATUS "grep-guard OK: ${nsrc} conduction source file(s) clean of time()/rand()/std::random/std::chrono.")
