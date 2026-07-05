# ============================================================================================
# smoke.cmake — ctest runner for cryoparity::smoke (labels cpu;coolprop;golden).
#
# Runs the cryoparity CLI on the CPU backend against a scratch ledger, then asserts:
#   1. exit code 0 (all non-skip cases passed);
#   2. the ledger file exists and parses as JSON (via CMake's string(JSON ...) reader);
#   3. it has >= 5 non-skip cases, ALL of which are "pass".
#
# Pure CMake so it has no jq/python dependency and runs identically under MSVC CI (nlohmann is
# C++-only, not reachable from a -P script). Invoked with -DCRYOPARITY_EXE, -DCRYOPARITY_OUT,
# -DCRYO_VALIDATION_DIR from the app's CMakeLists add_test().
# ============================================================================================
cmake_minimum_required(VERSION 3.24)

if(NOT DEFINED CRYOPARITY_EXE)
  message(FATAL_ERROR "smoke.cmake: CRYOPARITY_EXE not set")
endif()

# Export the validation root so the CLI finds the goldens (mirrors the other golden ctests).
set(ENV{CRYO_VALIDATION_DIR} "${CRYO_VALIDATION_DIR}")

# ---- run the CLI on the CPU backend, deterministic-checked ----------------------------------
execute_process(
  COMMAND "${CRYOPARITY_EXE}" --backend cpu --out "${CRYOPARITY_OUT}" --check-determinism
  RESULT_VARIABLE _rc
  OUTPUT_VARIABLE _out
  ERROR_VARIABLE _err)
message(STATUS "cryoparity stdout:\n${_out}")
if(_err)
  message(STATUS "cryoparity stderr:\n${_err}")
endif()

if(NOT _rc EQUAL 0)
  message(FATAL_ERROR "cryoparity::smoke: CLI exited ${_rc} (expected 0 — all non-skip cases pass)")
endif()

# ---- parse the ledger + assert the summary --------------------------------------------------
if(NOT EXISTS "${CRYOPARITY_OUT}")
  message(FATAL_ERROR "cryoparity::smoke: ledger not written at ${CRYOPARITY_OUT}")
endif()

file(READ "${CRYOPARITY_OUT}" _ledger)

# string(JSON ...) both proves the file parses and lets us read the summary counts.
string(JSON _passCount   ERROR_VARIABLE _je GET "${_ledger}" summary pass)
if(_je)
  message(FATAL_ERROR "cryoparity::smoke: ledger did not parse / missing summary.pass: ${_je}")
endif()
string(JSON _failCount   GET "${_ledger}" summary fail)
string(JSON _skipCount   GET "${_ledger}" summary skip)
string(JSON _totalCount  GET "${_ledger}" summary total)

message(STATUS "cryoparity::smoke ledger summary: total=${_totalCount} pass=${_passCount} fail=${_failCount} skip=${_skipCount}")

if(NOT _failCount EQUAL 0)
  message(FATAL_ERROR "cryoparity::smoke: ledger reports ${_failCount} failing case(s)")
endif()

math(EXPR _nonSkip "${_passCount} + ${_failCount}")
if(_nonSkip LESS 5)
  message(FATAL_ERROR "cryoparity::smoke: only ${_nonSkip} non-skip case(s) (expected >= 5)")
endif()

# All non-skip must be pass: fail==0 (checked above) AND pass==nonSkip.
if(NOT _passCount EQUAL _nonSkip)
  message(FATAL_ERROR "cryoparity::smoke: ${_passCount}/${_nonSkip} non-skip cases pass (expected all)")
endif()

message(STATUS "cryoparity::smoke: OK (${_passCount} non-skip cases, all pass; ${_skipCount} skipped)")
