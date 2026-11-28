# Warning + floating-point policy per D-N2.
#
#   cryo_target_warnings(<target>)      -> our code: strict warnings-as-errors.
#   cryo_thirdparty_warnings(<target>)  -> vendored code: warnings silenced (-w / /W0).
#   cryo_fp_strict(<target>)            -> deterministic FP: no contraction, precise.
#
# FP policy (binding, D-N2 / cross-track reconciliation 4):
#   GCC : -std=c++20 -ffp-contract=off, on top of CMake's default Release flags (-O3 -DNDEBUG);
#         the GCC presets set no optimisation level of their own
#   MSVC: /O2 /std:c++20 /fp:precise + a forced-include pragma header (fp_contract off)

function(cryo_target_warnings tgt)
  if(MSVC)
    target_compile_options(${tgt} PRIVATE /W4 /WX)
    # Standard C/C++ calls (getenv, fopen, …) trip MSVC's CRT-security deprecation
    # (C4996) under /WX. The "_s" variants are Microsoft-only; we write standard C++
    # and keep /WX strict for everything else.
    target_compile_definitions(${tgt} PRIVATE _CRT_SECURE_NO_WARNINGS)
  else()
    target_compile_options(${tgt} PRIVATE -Wall -Wextra -Werror)
  endif()
endfunction()

function(cryo_thirdparty_warnings tgt)
  if(MSVC)
    target_compile_options(${tgt} PRIVATE /W0)
  else()
    target_compile_options(${tgt} PRIVATE -w)
  endif()
endfunction()

function(cryo_fp_strict tgt)
  if(MSVC)
    target_compile_options(${tgt} PRIVATE /fp:precise)
    # Force-include a header that emits #pragma fp_contract(off) in every TU.
    target_compile_options(${tgt} PRIVATE
      "/FI${CMAKE_SOURCE_DIR}/cmake/fp_contract_off.h")
  else()
    target_compile_options(${tgt} PRIVATE -ffp-contract=off)
  endif()
endfunction()
