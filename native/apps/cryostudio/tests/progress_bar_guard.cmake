# E19 run window: no placebo progress bar in the app (cryostudio::progress_bar_guard).
# Every ImGui::ProgressBar call under apps/cryostudio (tests excluded) must draw a measured
# fraction: its first argument may not read a clock (GetTime) and may not be a negative value
# (ImGui animates a cycling bar for a negative fraction). A fraction computed beforehand is caught
# by the second rule: no line of the app negates the clock ("-1.0 * ImGui::GetTime()",
# "-static_cast<float>(ImGui::GetTime())"), the form every cycling bar here was built from. Usage:
#   cmake -DAPP_SRC_DIR=<apps/cryostudio> -P progress_bar_guard.cmake
if(NOT APP_SRC_DIR)
  message(FATAL_ERROR "progress_bar_guard: APP_SRC_DIR is not set")
endif()
file(GLOB_RECURSE sources "${APP_SRC_DIR}/*.cpp" "${APP_SRC_DIR}/*.hpp")
set(bad "")
set(calls 0)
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
  string(REGEX MATCHALL "ProgressBar\\([^,;]*[,;]" hits "${text}")
  foreach(hit IN LISTS hits)
    math(EXPR calls "${calls} + 1")
    string(REGEX REPLACE "^ProgressBar\\(" "" arg "${hit}")
    if(arg MATCHES "GetTime" OR arg MATCHES "^[ \t\r\n]*-")
      list(APPEND bad "${rel}: ProgressBar(${arg}")
    endif()
  endforeach()
endforeach()
if(calls EQUAL 0)
  message(FATAL_ERROR "progress_bar_guard: no ProgressBar call found under ${APP_SRC_DIR}; the scan is broken")
endif()
if(bad)
  string(REPLACE ";" "\n  " list "${bad}")
  message(FATAL_ERROR "progress_bar_guard: a placebo progress bar (clock-driven or negative fraction):\n  ${list}")
endif()
message(STATUS "progress_bar_guard: ${calls} ProgressBar calls, each draws a measured fraction")
