# CoolProp static library (N0.2 P3).
#
# CoolProp is vendored as a git submodule at native/third_party/CoolProp, pinned to the tag
# matching coolprop-wasm ^6.6.0 (v6.6.0). Rather than drive CoolProp's large upstream
# CMakeLists (Python detection, dozens of wrapper options, shared/OBJECT variants), this module
# builds a self-contained STATIC library target `coolprop` from the same source set the upstream
# COOLPROP_STATIC_LIBRARY target uses: src/*.cpp + src/Backends/**/*.cpp, minus the test and
# C-library-export translation units.
#
# Design goals (D-N1 / D-N2):
#   * static lib, third-party warnings OFF (never -Werror on vendored code)
#   * EIGEN_MPL2_ONLY defined (Eigen is MPL-2.0, "flag" bucket) so only MPL2 Eigen modules build
#   * cache-friendly: a plain static lib with a stable source list; the CI caches its .obj/.a
#     keyed on {submodule SHA, compiler, config}
#   * FP determinism: fp-strict applied (contraction off) so props results are cross-compiler
#     reproducible within the parity gates
#
# Required externals (initialised via `git submodule update --init --recursive`):
#   Eigen (MPL-2.0), msgpack-c (BSL-1.0), fmtlib (MIT)  -- named in D-N1
#   rapidjson (MIT), IF97 (MIT), REFPROP-headers (MIT)   -- ALSO required: CoolProp sources
#                                                           #include them (rapidjson/IF97 via the
#                                                           repo-root path; REFPROP-headers by the
#                                                           REFPROP backend TU, compiled but inert
#                                                           unless a REFPROP DLL is present at run).
#
# Generated headers: CoolProp embeds fluid data as C++ headers produced at build time by
# dev/generate_headers.py (all_fluids_JSON.h, all_cubics_JSON.h, gitrevision.h, cpversion.h, ...).
# This module runs that generator as a build step (needs python + git on PATH; both present on
# this box and on GitHub Actions windows-latest). The generated headers land in the submodule's
# include/ and are NOT committed (they are reproducible from the pinned submodule).
#
# Build status (N0.2, GCC 16.1.0 on the box): CLEAN. No source patches were needed -- the only
# blockers were the generated headers and the un-inited externals above, both handled here. The
# native/third_party/patches/ escape hatch is wired but currently empty.

set(COOLPROP_ROOT "${CMAKE_SOURCE_DIR}/third_party/CoolProp")

if(NOT EXISTS "${COOLPROP_ROOT}/CMakeLists.txt")
  message(FATAL_ERROR
    "CoolProp submodule not initialised at ${COOLPROP_ROOT}. Run:\n"
    "  git submodule update --init --recursive native/third_party/CoolProp")
endif()

# --- verify the required externals are present (fail early with a clear message) ---
foreach(_ext Eigen msgpack-c fmtlib rapidjson IF97 REFPROP-headers)
  if(NOT EXISTS "${COOLPROP_ROOT}/externals/${_ext}")
    message(FATAL_ERROR
      "CoolProp external '${_ext}' missing. Run the recursive submodule init:\n"
      "  git submodule update --init --recursive native/third_party/CoolProp")
  endif()
endforeach()

# --- apply any committed patches (idempotent; guarded by a stamp) ---
# Applied FIRST -- before header generation and the source glob -- so a patch may fix a source,
# the generator, or fluid data. The escape hatch for cross-compiler breaks (D-N1 / the N0.2
# timebox); currently empty (CoolProp v6.6.0 builds clean under GCC 16 with no patches).
set(_patch_dir "${CMAKE_SOURCE_DIR}/third_party/patches")
if(EXISTS "${_patch_dir}")
  file(GLOB _patches "${_patch_dir}/*.patch")
  find_program(GIT_EXECUTABLE git)
  foreach(_p ${_patches})
    get_filename_component(_pn "${_p}" NAME)
    set(_stamp "${CMAKE_BINARY_DIR}/coolprop-patch-${_pn}.applied")
    if(NOT EXISTS "${_stamp}" AND GIT_EXECUTABLE)
      execute_process(
        COMMAND "${GIT_EXECUTABLE}" apply --whitespace=nowarn "${_p}"
        WORKING_DIRECTORY "${COOLPROP_ROOT}"
        RESULT_VARIABLE _pr OUTPUT_VARIABLE _po ERROR_VARIABLE _pe)
      if(_pr EQUAL 0)
        file(WRITE "${_stamp}" "applied")
        message(STATUS "cryo: applied CoolProp patch ${_pn}")
      else()
        # A patch that is already applied (re-configure) is not fatal.
        message(STATUS "cryo: CoolProp patch ${_pn} not applied (may already be present): ${_pe}")
      endif()
    endif()
  endforeach()
endif()

# --- generated headers: run dev/generate_headers.py (embeds fluid JSON as C++ headers) ---
# We drive it at configure time (execute_process) so the headers exist before the coolprop
# target's compile, and also register a custom target so a re-generate is available. The
# generator is idempotent (hash-guarded) and cheap.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(NOT Python3_Interpreter_FOUND)
  find_program(Python3_EXECUTABLE NAMES python python3 py)
endif()
if(NOT Python3_EXECUTABLE)
  message(FATAL_ERROR
    "CoolProp needs Python to generate its fluid-data headers (dev/generate_headers.py). "
    "No python/python3 found on PATH.")
endif()

# The generator is incremental: it stores content hashes in dev/hashes.json and SKIPS rewriting
# any header whose hash is unchanged. That is unsafe for us -- if a header file is missing but
# its hash is still recorded (e.g. a partially-cleaned tree, or a header CoolProp .gitignores such
# as gitrevision.h / cpversion.h), the generator leaves it missing and the build breaks. We force
# a complete, deterministic regeneration by removing the hash-guard state, then require that BOTH
# a JSON header and gitrevision.h exist afterward.
set(_cp_gen_sentinel  "${COOLPROP_ROOT}/include/all_fluids_JSON.h")
set(_cp_gen_gitrev    "${COOLPROP_ROOT}/include/gitrevision.h")
if(NOT EXISTS "${_cp_gen_sentinel}" OR NOT EXISTS "${_cp_gen_gitrev}")
  message(STATUS "cryo: generating CoolProp fluid-data headers (dev/generate_headers.py)")
  file(REMOVE "${COOLPROP_ROOT}/dev/hashes.json")  # force a full regen (defeat the skip-guard)
  execute_process(
    COMMAND "${Python3_EXECUTABLE}" "${COOLPROP_ROOT}/dev/generate_headers.py"
    WORKING_DIRECTORY "${COOLPROP_ROOT}"
    RESULT_VARIABLE _cp_gen_rc
    OUTPUT_VARIABLE _cp_gen_out
    ERROR_VARIABLE  _cp_gen_err)
  if(NOT _cp_gen_rc EQUAL 0)
    message(FATAL_ERROR "CoolProp generate_headers.py failed:\n${_cp_gen_out}\n${_cp_gen_err}")
  endif()
  if(NOT EXISTS "${_cp_gen_sentinel}" OR NOT EXISTS "${_cp_gen_gitrev}")
    message(FATAL_ERROR "CoolProp generate_headers.py ran but did not produce the expected headers "
                        "(all_fluids_JSON.h / gitrevision.h).")
  endif()
endif()

# --- source set: mirror the upstream COOLPROP_STATIC_LIBRARY glob ---
file(GLOB _cp_app_sources "${COOLPROP_ROOT}/src/*.cpp")
file(GLOB_RECURSE _cp_backend_sources "${COOLPROP_ROOT}/src/Backends/*.cpp")
list(APPEND _cp_app_sources ${_cp_backend_sources})

# Remove the test TUs and the C-library-export TU (upstream removes these for the core lib).
list(REMOVE_ITEM _cp_app_sources "${COOLPROP_ROOT}/src/Tests/Tests.cpp")
list(REMOVE_ITEM _cp_app_sources "${COOLPROP_ROOT}/src/Tests/CoolProp-Tests.cpp")
list(REMOVE_ITEM _cp_app_sources "${COOLPROP_ROOT}/src/CoolPropLib.cpp")
# SpeedTest defines a main()-ish bench harness that is not part of the library API surface we use.
list(REMOVE_ITEM _cp_app_sources "${COOLPROP_ROOT}/src/SpeedTest.cpp")

add_library(coolprop STATIC ${_cp_app_sources})

target_include_directories(coolprop PUBLIC
  "${COOLPROP_ROOT}"                              # repo root: externals/IF97/..., externals/rapidjson/...
  "${COOLPROP_ROOT}/include"
  "${COOLPROP_ROOT}/src"
  "${COOLPROP_ROOT}/externals/Eigen"
  "${COOLPROP_ROOT}/externals/msgpack-c/include"
  "${COOLPROP_ROOT}/externals/fmtlib/include"
  "${COOLPROP_ROOT}/externals/fmtlib")

target_compile_definitions(coolprop PUBLIC
  EIGEN_MPL2_ONLY          # Eigen MPL-2.0: restrict to MPL2-licensed modules (license gate)
  FMT_HEADER_ONLY          # use fmtlib header-only, no separate fmt lib target
  COOLPROP_NO_INCUMBENT_HEADER)

# Third-party warnings OFF (never -Werror); fp-strict for determinism.
cryo_thirdparty_warnings(coolprop)
cryo_fp_strict(coolprop)

# CoolProp is C++; ensure C++20 like the rest of the tree.
target_compile_features(coolprop PUBLIC cxx_std_20)

set(COOLPROP_AVAILABLE ON CACHE INTERNAL "CoolProp static lib target 'coolprop' is defined")
