# Executable-level wiring proof: SaveRoundTrip precedes Credits and reaches the matching runner.
# CMakeLists.txt is an existing, deliberately invalid design file, so the selected runner must
# fail with its own diagnostic. If Credits wins or the enum is miswired, this test fails.
if(NOT DEFINED EXE OR NOT DEFINED INVALID_DESIGN OR NOT DEFINED UNUSED_OUT)
  message(FATAL_ERROR "EXE, INVALID_DESIGN, and UNUSED_OUT are required")
endif()

execute_process(
  COMMAND "${EXE}" --credits --save-roundtrip "${INVALID_DESIGN}" "${UNUSED_OUT}"
  RESULT_VARIABLE _rc
  OUTPUT_VARIABLE _stdout
  ERROR_VARIABLE _stderr)

if(NOT _rc EQUAL 1)
  message(FATAL_ERROR "expected SaveRoundTrip failure exit 1, got ${_rc}\n${_stdout}\n${_stderr}")
endif()
string(FIND "${_stderr}" "save-rt open:" _save_diag)
if(_save_diag EQUAL -1)
  message(FATAL_ERROR "SaveRoundTrip runner diagnostic missing\n${_stdout}\n${_stderr}")
endif()
string(FIND "${_stdout}" "third-party components" _credits_diag)
if(NOT _credits_diag EQUAL -1)
  message(FATAL_ERROR "lower-priority Credits runner unexpectedly executed\n${_stdout}")
endif()
