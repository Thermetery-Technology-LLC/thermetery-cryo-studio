# libs/props — fluid-property backend (CoolProp) + saturation tables.
#
# cryo_props_headers: the [F]-owned contract header (cryo/props.hpp). Header-only INTERFACE.
#
# N2.1 executor: add the STATIC `cryo_props` target here (coolprop_backend.cpp,
# props_cache.cpp, sat_table.cpp, fluid_tables.cpp), PUBLIC-linking cryo_props_headers and
# (guarded by CRYO_BUILD_COOLPROP) the coolprop static lib, with cryo_target_warnings() and
# cryo_fp_strict() applied. Do not modify cryo_props_headers.

add_library(cryo_props_headers INTERFACE)
target_include_directories(cryo_props_headers INTERFACE
  "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(cryo_props_headers INTERFACE cryo_core_headers)

# --------------------------------------------------------------------------------------------
# cryo_coolant (E15/M0, D-E15-2/16) — the CoolProp-FREE half of the coolant fluid source: the
# registry (coolantLibrary), the library knot table (isopropanol) and the custom
# constants + slopes expansion. ALWAYS built: the app shell's channels-card selector and the
# --check-coolant-table CLI need it in the light preset, and the custom-table math is gated there
# (props::custom_table / props::library_ipa are registered OUTSIDE the COOLPROP guard below).
# cryo_props links it PUBLIC and adds the CoolProp arms (buildCoolantTable).
# --------------------------------------------------------------------------------------------
add_library(cryo_coolant STATIC src/coolant_fluids.cpp)
target_link_libraries(cryo_coolant PUBLIC cryo_props_headers cryo_core)
cryo_target_warnings(cryo_coolant)
cryo_fp_strict(cryo_coolant)

if(CRYO_BUILD_TESTS)
  # props::custom_table — the (d) closed-form h / Andrade μ / zero-crossing refusal, plus the
  # (iii) march identity on the sample plate (cryo_plate's single-phase closure, CoolProp-free).
  add_executable(props_custom_table_test tests/custom_table_test.cpp)
  target_link_libraries(props_custom_table_test PRIVATE cryo_coolant cryo_plate)
  target_include_directories(props_custom_table_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
  cryo_target_warnings(props_custom_table_test)
  cryo_fp_strict(props_custom_table_test)
  add_test(NAME "props::custom_table" COMMAND props_custom_table_test)
  set_tests_properties("props::custom_table" PROPERTIES LABELS "cpu;props")

  # props::library_ipa — the promoted IPA knots `==` the bath's byte-frozen copy
  # (libs/plate/src/bath_ipa_props.hpp, a PRIVATE src header reached the solver_thread_test way).
  add_executable(props_library_ipa_test tests/library_ipa_test.cpp)
  target_link_libraries(props_library_ipa_test PRIVATE cryo_coolant cryo_plate)
  target_include_directories(props_library_ipa_test PRIVATE "${CMAKE_SOURCE_DIR}/libs/plate/src" "${CMAKE_SOURCE_DIR}/libs/conduction/src" "${CMAKE_CURRENT_SOURCE_DIR}/tests")
  cryo_target_warnings(props_library_ipa_test)
  cryo_fp_strict(props_library_ipa_test)
  add_test(NAME "props::library_ipa" COMMAND props_library_ipa_test)
  set_tests_properties("props::library_ipa" PROPERTIES LABELS "cpu;props")
endif()

# --------------------------------------------------------------------------------------------
# cryo_props (N2.1) — the CoolProp property backend + saturation/fluid tables.
#
# The STATIC library only exists when CRYO_BUILD_COOLPROP=ON (it needs the `coolprop` target,
# which is only defined behind that same option in the top-level CMakeLists). cryo_props_headers
# above stays usable standalone (the contract header alone) whether or not COOLPROP is built, so
# a consumer that only needs the contract types keeps compiling with COOLPROP OFF.
#
#   sources: coolprop_backend.cpp  props_cache.cpp  sat_table.cpp  fluid_tables.cpp
#   links  : cryo_props_headers (PUBLIC), coolprop (PRIVATE — CoolProp headers never leak past
#            this layer; nothing below props includes CoolProp.h)
#   policy : cryo_target_warnings() (our code: -Werror) + cryo_fp_strict() (contraction off).
# --------------------------------------------------------------------------------------------
if(CRYO_BUILD_COOLPROP)
  add_library(cryo_props STATIC
    src/coolprop_backend.cpp
    src/props_cache.cpp
    src/sat_table.cpp
    src/fluid_tables.cpp
    src/coolant_table.cpp)
  target_link_libraries(cryo_props PUBLIC cryo_props_headers cryo_coolant)
  target_link_libraries(cryo_props PRIVATE coolprop)
  # CoolProp's headers (and the fmtlib/msgpack headers they pull in) trip GCC-16 warnings
  # (e.g. -Wdangling-reference inside fmt/core.h via CPstrings.h) that must not break OUR
  # -Werror build. Re-declare coolprop's interface include dirs as SYSTEM for this target:
  # the compiler then treats them as system headers (warnings suppressed) while -Werror stays
  # fully strict for libs/props sources. (GCC ignores the duplicate -I when the same directory
  # is also given as -isystem.)
  get_target_property(_coolprop_incs coolprop INTERFACE_INCLUDE_DIRECTORIES)
  target_include_directories(cryo_props SYSTEM PRIVATE ${_coolprop_incs})
  # src/ holds the local (non-contract) headers: sat_interp.hpp, fluid_tables.hpp, props_cache.hpp.
  target_include_directories(cryo_props PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  cryo_target_warnings(cryo_props)
  cryo_fp_strict(cryo_props)

  # ---- N2.1 parity ctests (label cpu + coolprop; the whole block is COOLPROP-guarded so the
  # targets are cleanly ABSENT when the submodule is not built). ----
  if(CRYO_BUILD_TESTS)
    set(_props_test_defs
      "CRYO_NATIVE_FIXTURES_DIR=\"${CRYO_NATIVE_FIXTURES_DIR}\"")

    # E15/M0: incomp_table joins the COOLPROP-gated set (the (a) verbatim pin, the INCOMP MEG-30%
    # shape + realized freeze point, the INCOMP-vs-HEOS Water deltas, the refusals).
    foreach(_t props_parity sat_interp inlet_quality dome_smoke incomp_table)
      add_executable(${_t}_test tests/${_t}_test.cpp)
      target_link_libraries(${_t}_test PRIVATE cryo_props nlohmann_json)
      target_include_directories(${_t}_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
      target_compile_definitions(${_t}_test PRIVATE ${_props_test_defs})
      cryo_target_warnings(${_t}_test)
      cryo_fp_strict(${_t}_test)
      add_test(NAME "props::${_t}" COMMAND ${_t}_test)
      set_tests_properties("props::${_t}" PROPERTIES LABELS "cpu;coolprop")
    endforeach()
  endif()
endif()
