# ============================================================================================
# smoke.cmake — ctest runner for cryoparity::smoke (labels cpu;coolprop;golden).
#
# Runs the cryoparity CLI on the CPU backend against a scratch ledger, then asserts:
#   1. exit code 0 (all executed cases passed and ownership validation succeeded);
#   2. the ledger file exists and parses as JSON (via CMake's string(JSON ...) reader);
#   3. it has >= 5 executed cases, all pass, and every skip is an owned delegation.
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
# Export the CTest manifest root so the delegated-owner gate can verify each delegated nativeGate
# resolves to a registered ctest in this build (review contracts#4).
if(DEFINED CRYO_CTEST_MANIFEST_DIR)
  set(ENV{CRYO_CTEST_MANIFEST_DIR} "${CRYO_CTEST_MANIFEST_DIR}")
endif()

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
string(JSON _delegatedCount GET "${_ledger}" summary delegated)
string(JSON _totalCount  GET "${_ledger}" summary total)

message(STATUS "cryoparity::smoke ledger summary: total=${_totalCount} pass=${_passCount} fail=${_failCount} skip=${_skipCount} delegated=${_delegatedCount}")

if(NOT _failCount EQUAL 0)
  message(FATAL_ERROR "cryoparity::smoke: ledger reports ${_failCount} failing case(s)")
endif()
if(NOT _skipCount EQUAL _delegatedCount)
  message(FATAL_ERROR "cryoparity::smoke: ${_skipCount} skip(s) but only ${_delegatedCount} delegated owner(s)")
endif()

math(EXPR _executed "${_passCount} + ${_failCount}")
if(_executed LESS 5)
  message(FATAL_ERROR "cryoparity::smoke: only ${_executed} executed case(s) (expected >= 5)")
endif()

# All executed cases must pass: fail==0 (checked above) AND pass==executed.
if(NOT _passCount EQUAL _executed)
  message(FATAL_ERROR "cryoparity::smoke: ${_passCount}/${_executed} executed cases pass (expected all)")
endif()

message(STATUS "cryoparity::smoke: OK (${_passCount} executed cases, all pass; ${_delegatedCount} delegated)")
