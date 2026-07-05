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
