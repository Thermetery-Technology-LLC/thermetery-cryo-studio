# E19 run window: no placebo progress bar in the app (cryostudio::progress_bar_guard).
# Every progress bar under apps/cryostudio (tests excluded) is drawn through one helper,
# drawMeasuredBar (ui/run_window.cpp), which draws measuredBarValue(fraction): a value clamped to
# [0, 1], so ImGui never gets the negative fraction for which it animates its cycling bar
# (cryostudio::run_window_model pins the clamp). This scan pins the rest:
#  1. the app has exactly one ImGui ProgressBar call, in ui/run_window.cpp, and it reads
#     "ImGui::ProgressBar(measuredBarValue(fraction), ..." (a space before the parenthesis is a
#     call too);
#  2. no file that draws a bar (ui/run_window.cpp and every file that calls drawMeasuredBar) reads
#     a clock or a frame counter: GetTime, GetFrameCount, DeltaTime, std::chrono, a fraction that
#     moves by itself instead of by a measurement;
#  3. no line of the app negates the clock ("-1.0 * ImGui::GetTime()",
#     "-static_cast<float>(ImGui::GetTime())"), the form every cycling bar here was built from.
# Usage:
#   cmake -DAPP_SRC_DIR=<apps/cryostudio> -P progress_bar_guard.cmake
if(NOT APP_SRC_DIR)
  message(FATAL_ERROR "progress_bar_guard: APP_SRC_DIR is not set")
endif()
file(GLOB_RECURSE sources "${APP_SRC_DIR}/*.cpp" "${APP_SRC_DIR}/*.hpp")
set(bad "")
set(bar_sites "")
set(bar_files "")
set(helper_calls 0)
foreach(src IN LISTS sources)
  file(RELATIVE_PATH rel "${APP_SRC_DIR}" "${src}")
  if(rel MATCHES "^tests/")
    continue()
  endif()
  file(READ "${src}" text)
  # One list element per source line: ';' (a CMake list separator) becomes '@' and the square
  # brackets (which stop CMake from splitting a list) become parentheses.
  string(REPLACE ";" "@" flat "${text}")
  string(REPLACE "[" "(" flat "${flat}")
  string(REPLACE "]" ")" flat "${flat}")
  string(REPLACE "\n" ";" lines "${flat}")
  foreach(line IN LISTS lines)
    if(line MATCHES "GetTime" AND line MATCHES "-[^>][^@]*GetTime")
      list(APPEND bad "${rel}: a negated clock: ${line}")
    endif()
  endforeach()
  string(REGEX MATCHALL "ProgressBar[ \t\r\n]*\\(" hits "${text}")
  foreach(hit IN LISTS hits)
    list(APPEND bar_sites "${rel}")
  endforeach()
  string(REGEX MATCHALL "drawMeasuredBar[ \t\r\n]*\\(" calls "${text}")
  list(LENGTH calls ncalls)
  if(hits OR ncalls GREATER 0)
    list(APPEND bar_files "${rel}")
  endif()
  if(NOT rel STREQUAL "ui/run_window.cpp" AND NOT rel STREQUAL "ui/run_window.hpp")
    math(EXPR helper_calls "${helper_calls} + ${ncalls}")
  endif()
  if(rel STREQUAL "ui/run_window.cpp")
    string(REGEX MATCHALL "ImGui::ProgressBar\\(measuredBarValue\\(fraction\\), " clamped "${text}")
    list(LENGTH clamped nclamped)
    if(NOT nclamped EQUAL 1)
      list(APPEND bad "ui/run_window.cpp: the bar must be ImGui::ProgressBar(measuredBarValue(fraction), ...)")
    endif()
  endif()
endforeach()
if(NOT bar_sites STREQUAL "ui/run_window.cpp")
  string(REPLACE ";" ", " shown "${bar_sites}")
  list(APPEND bad "one ProgressBar call is allowed, in ui/run_window.cpp (drawMeasuredBar); found in: ${shown}")
endif()
if(helper_calls EQUAL 0)
  list(APPEND bad "no drawMeasuredBar call outside ui/run_window.cpp; the scan is broken")
endif()
foreach(rel IN LISTS bar_files)
  if(rel STREQUAL "ui/run_window.hpp")
    continue()
  endif()
  file(READ "${APP_SRC_DIR}/${rel}" text)
  foreach(clock GetTime GetFrameCount DeltaTime "std::chrono")
    string(FIND "${text}" "${clock}" at)
    if(NOT at EQUAL -1)
      list(APPEND bad "${rel}: draws a bar and reads ${clock}")
    endif()
  endforeach()
endforeach()
if(bad)
  string(REPLACE ";" "\n  " list "${bad}")
  message(FATAL_ERROR "progress_bar_guard: a placebo progress bar (clock-driven, negative or unclamped fraction):\n  ${list}")
endif()
list(LENGTH bar_files nfiles)
message(STATUS "progress_bar_guard: one ProgressBar call (drawMeasuredBar, clamped), ${helper_calls} drawMeasuredBar call(s) in ${nfiles} file(s), no clock")
