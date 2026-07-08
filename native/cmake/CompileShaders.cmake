# Shader pipeline per D-N1 / the N0.2 shader milestone.
#
# Committed truth: native/shaders/*.comp GLSL + native/shaders/compiled/*.comp.spv, the
# exact SPIR-V bytes validated on the 6800M (glslang 16.3.0, --target-env vulkan1.2).
#
# When glslang is available (CRYO_GLSLANG=ON and a runnable glslang), we recompile each
# shader to a build-tree .spv and register a `spirv_current` ctest that byte-compares the
# fresh output against the committed .spv (guards against source/committed drift). When
# glslang is absent, the committed .spv is consumed as-is and the ctest is SKIPPED.
#
# Apps consume the committed .spv directly (they never depend on a recompile); the compile
# step + byte-compare is purely a drift guard, so an MSVC CI box with no glslang still builds.

# Locate glslang. CRYO_GLSLANG gates the whole feature; CRYO_GLSLANG_EXE lets a caller point
# at a specific binary (CI fetches one); otherwise fall back to the toolchain default that the
# w64devkit toolchain file exports.
set(CRYO_GLSLANG ON CACHE BOOL "Recompile shaders with glslang and byte-compare vs committed .spv")

set(_glslang_exe "")
if(CRYO_GLSLANG)
  if(DEFINED CRYO_GLSLANG_EXE AND EXISTS "${CRYO_GLSLANG_EXE}")
    set(_glslang_exe "${CRYO_GLSLANG_EXE}")
  elseif(DEFINED CRYO_GLSLANG_DEFAULT AND EXISTS "${CRYO_GLSLANG_DEFAULT}")
    set(_glslang_exe "${CRYO_GLSLANG_DEFAULT}")
  else()
    find_program(_glslang_found NAMES glslang glslangValidator)
    if(_glslang_found)
      set(_glslang_exe "${_glslang_found}")
    endif()
  endif()
endif()

if(_glslang_exe)
  message(STATUS "cryo: glslang = ${_glslang_exe} (spirv_current byte-compare enabled)")
else()
  message(STATUS "cryo: glslang absent or disabled -> consuming committed .spv, spirv_current SKIPPED")
endif()

set(CRYO_SHADER_SRC_DIR      "${CMAKE_SOURCE_DIR}/shaders")
set(CRYO_SHADER_COMMITTED_DIR "${CMAKE_SOURCE_DIR}/shaders/compiled")

# cryo_compile_shader(<name.comp|.vert|.frag>): registers the recompile+compare for one
# shader. The committed .spv is always what the app loads; this only guards drift.
# N8.0: the glslang stage (-S) derives from the source extension — .comp shaders keep the
# byte-identical command line they always had; graphics stages (workshop_lambert.vert/.frag,
# lane V1) compile with -S vert / -S frag.
function(cryo_compile_shader shader_file)
  get_filename_component(_stem "${shader_file}" NAME)      # e.g. smoke.comp
  get_filename_component(_ext "${shader_file}" LAST_EXT)   # e.g. .comp
  string(SUBSTRING "${_ext}" 1 -1 _stage)                  # comp | vert | frag
  set(_src       "${CRYO_SHADER_SRC_DIR}/${shader_file}")
  set(_committed "${CRYO_SHADER_COMMITTED_DIR}/${_stem}.spv")

  if(NOT EXISTS "${_committed}")
    message(FATAL_ERROR "cryo: committed SPIR-V missing: ${_committed}")
  endif()

  if(_glslang_exe)
    set(_fresh "${CMAKE_BINARY_DIR}/shaders/${_stem}.spv")
    add_custom_command(
      OUTPUT  "${_fresh}"
      COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_BINARY_DIR}/shaders"
      COMMAND "${_glslang_exe}" -V --target-env vulkan1.2 -S "${_stage}" "${_src}" -o "${_fresh}"
      DEPENDS "${_src}"
      COMMENT "glslang ${shader_file} -> ${_stem}.spv (vulkan1.2)"
      VERBATIM)
    list(APPEND CRYO_SHADER_FRESH_OUTPUTS "${_fresh}")
    set(CRYO_SHADER_FRESH_OUTPUTS "${CRYO_SHADER_FRESH_OUTPUTS}" PARENT_SCOPE)

    # Byte-compare fresh vs committed. Enabled test.
    add_test(NAME "spirv_current::${_stem}"
      COMMAND "${CMAKE_COMMAND}" -E compare_files "${_fresh}" "${_committed}")
    set_tests_properties("spirv_current::${_stem}" PROPERTIES LABELS "shader")
  else()
    # No glslang: register a SKIPPED placeholder so the test name still shows up.
    add_test(NAME "spirv_current::${_stem}"
      COMMAND "${CMAKE_COMMAND}" -E true)
    set_tests_properties("spirv_current::${_stem}" PROPERTIES
      LABELS "shader"
      DISABLED TRUE)
  endif()
endfunction()

# Drive all shaders and (when glslang present) wire a build target that forces the recompiles
# so the byte-compare tests have their inputs.
function(cryo_finalize_shaders)
  if(_glslang_exe AND CRYO_SHADER_FRESH_OUTPUTS)
    add_custom_target(cryo_shaders ALL DEPENDS ${CRYO_SHADER_FRESH_OUTPUTS})
  else()
    add_custom_target(cryo_shaders ALL)
  endif()
endfunction()
