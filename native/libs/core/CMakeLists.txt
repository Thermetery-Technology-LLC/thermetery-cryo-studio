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

# cryo_core: STATIC impl target (N1.1). JSON adapters, the document-preserving design-file
# model, and the warnings registry. PUBLIC-links the contract headers + nlohmann_json so every
# consumer sees the same types and the same JSON reader. Strict warnings + deterministic FP.
add_library(cryo_core STATIC
  src/json_adapters.cpp
  src/discretization_json.cpp
  src/design_file.cpp
  src/warnings_registry.cpp)
target_include_directories(cryo_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(cryo_core PUBLIC cryo_core_headers nlohmann_json)
cryo_target_warnings(cryo_core)
cryo_fp_strict(cryo_core)
