# libs/core — engine contract mirror + design-file model + warnings registry.
#
# cryo_core_headers: the [F]-owned contract header (cryo/types.hpp). Header-only INTERFACE
# target so every port links the same contract without a TU.
#
# N1.1 executor: add the STATIC `cryo_core` target here (design_json.cpp, warnings.cpp,
# result_json.cpp), PUBLIC-linking cryo_core_headers + nlohmann_json, with
# cryo_target_warnings() and cryo_fp_strict() applied. Do not modify cryo_core_headers.

add_library(cryo_core_headers INTERFACE)
target_include_directories(cryo_core_headers INTERFACE
  "${CMAKE_CURRENT_SOURCE_DIR}/include")
