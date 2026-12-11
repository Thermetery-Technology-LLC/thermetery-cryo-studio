cmake_minimum_required(VERSION 3.24)
project(CryoStudioNative LANGUAGES C CXX)

# --------------------------------------------------------------------------------------------
# Cryo Studio native tree (Track C). N0.2 scaffold: third_party, the headless smoke app, the
# shader pipeline, and the determinism ctests (fp-contraction canary + spirv_current).
# libs/{core,props,cycle,conduction} and apps/cryoparity land in N1+.
# --------------------------------------------------------------------------------------------

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake")

# ---- options ----
option(CRYO_BUILD_GPU "Build GPU (Vulkan) code paths" ON)
option(CRYO_BUILD_TESTS "Build ctest suites" ON)
# CoolProp is a submodule; building it is opt-in until N2.1 wires props against it. When ON,
# the submodule (+ externals) must be initialised. Default OFF so the scaffold builds on a
# fresh clone with no submodule fetch.
option(CRYO_BUILD_COOLPROP "Build the CoolProp static library (requires the submodule)" OFF)
# CRYO_GLSLANG is defined in CompileShaders.cmake (default ON).

# Golden directory (D-N7): default to repo-root validation/, overridable.
set(CRYO_VALIDATION_DIR "${CMAKE_SOURCE_DIR}/../validation"
    CACHE PATH "Repo-root validation/ goldens directory")
# Native-only module references are intentionally separate from the web golden ledger.
set(CRYO_NATIVE_FIXTURES_DIR "${CMAKE_SOURCE_DIR}/tests/fixtures"
    CACHE PATH "Native-owned deterministic module reference fixtures")

include(Warnings)

enable_testing()

# ============================================================================================
# third_party (warnings silenced; never -Werror)
# ============================================================================================

# --- Vulkan-Headers (interface: C headers only) ---
add_library(cryo_vulkan_headers INTERFACE)
target_include_directories(cryo_vulkan_headers INTERFACE
  "${CMAKE_SOURCE_DIR}/third_party/Vulkan-Headers/include")

# --- volk (static; owns all Vulkan entry points; VK_NO_PROTOTYPES globally) ---
add_library(volk STATIC third_party/volk/volk.c)
target_include_directories(volk PUBLIC "${CMAKE_SOURCE_DIR}/third_party/volk")
target_link_libraries(volk PUBLIC cryo_vulkan_headers)
target_compile_definitions(volk PUBLIC VK_NO_PROTOTYPES)
if(WIN32)
  target_compile_definitions(volk PUBLIC VK_USE_PLATFORM_WIN32_KHR)
endif()
# On Linux we deliberately do NOT define VK_USE_PLATFORM_XLIB/XCB_KHR: the app creates its surface
# through glfwCreateWindowSurface (GLFW owns the platform WSI), and pulling <X11/Xlib.h> in via
# vulkan.h would leak X11's None/Bool/Status/Success macros into the app's enums (enum class Kind
# { None, ... }, etc.).
cryo_thirdparty_warnings(volk)

# --- VulkanMemoryAllocator (interface header; consumers define VMA_IMPLEMENTATION once) ---
add_library(vma INTERFACE)
target_include_directories(vma INTERFACE
  "${CMAKE_SOURCE_DIR}/third_party/VulkanMemoryAllocator/include")
target_link_libraries(vma INTERFACE cryo_vulkan_headers)

# --- nlohmann/json (interface header) ---
add_library(nlohmann_json INTERFACE)
target_include_directories(nlohmann_json INTERFACE
  "${CMAKE_SOURCE_DIR}/third_party/nlohmann_json/include")

# --- GLFW (upstream CMake, trimmed; static, no examples/tests/docs) ---
# Windows selects the Win32 backend implicitly. On Linux the backend must be chosen explicitly;
# this box runs an X11 session (XDG_SESSION_TYPE=x11), so build the X11 backend (Wayland off).
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS    OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_DOCS     OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL        OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_WAYLAND  OFF CACHE BOOL "" FORCE)
if(WIN32)
  set(GLFW_BUILD_X11    OFF CACHE BOOL "" FORCE)
else()
  set(GLFW_BUILD_X11    ON  CACHE BOOL "" FORCE)
endif()
set(BUILD_SHARED_LIBS   OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/glfw)

# --- Dear ImGui (docking) + backends (glfw + vulkan via volk) ---
add_library(imgui STATIC
  third_party/imgui/imgui.cpp
  third_party/imgui/imgui_draw.cpp
  third_party/imgui/imgui_tables.cpp
  third_party/imgui/imgui_widgets.cpp
  third_party/imgui/backends/imgui_impl_glfw.cpp
  third_party/imgui/backends/imgui_impl_vulkan.cpp)
target_include_directories(imgui PUBLIC
  "${CMAKE_SOURCE_DIR}/third_party/imgui"
  "${CMAKE_SOURCE_DIR}/third_party/imgui/backends")
# The Vulkan backend loads Vulkan through volk (no import lib), matching the probe/smoke model.
target_compile_definitions(imgui PUBLIC
  IMGUI_IMPL_VULKAN_USE_VOLK
  VK_NO_PROTOTYPES)
target_link_libraries(imgui PUBLIC glfw volk cryo_vulkan_headers)
cryo_thirdparty_warnings(imgui)

# --- ImPlot (depends on ImGui) ---
add_library(implot STATIC
  third_party/implot/implot.cpp
  third_party/implot/implot_items.cpp)
target_include_directories(implot PUBLIC "${CMAKE_SOURCE_DIR}/third_party/implot")
target_link_libraries(implot PUBLIC imgui)
cryo_thirdparty_warnings(implot)

# ============================================================================================
# CoolProp (submodule static lib; opt-in via CRYO_BUILD_COOLPROP)
# ============================================================================================
if(CRYO_BUILD_COOLPROP)
  include(CoolProp)
endif()

# ============================================================================================
# libs (N1+: contract headers now; STATIC impl targets land with their milestones)
# ============================================================================================
add_subdirectory(libs/core)
add_subdirectory(libs/props)
add_subdirectory(libs/conduction)
add_subdirectory(libs/cycle)
add_subdirectory(libs/plate)  # N4 — cold-plate CHT lab
add_subdirectory(libs/coupled)  # v0.5 — coupled solve-for-power (D-V5-1; CoolProp lane)
add_subdirectory(libs/app)    # E3/N5 — app-layer store (graph, compile, demos, units)

# Explicitly requested timing utility; excluded from default builds and ctest.
add_executable(cpu_scaling_bench EXCLUDE_FROM_ALL bench/cpu_scaling.cpp)
target_link_libraries(cpu_scaling_bench PRIVATE cryo_conduction)
target_include_directories(cpu_scaling_bench PRIVATE "${CMAKE_SOURCE_DIR}/libs/conduction/src")
cryo_target_warnings(cpu_scaling_bench)
cryo_fp_strict(cpu_scaling_bench)

# ============================================================================================
# shaders (glslang recompile + spirv_current byte-compare; SKIPPED when glslang absent)
# ============================================================================================
include(CompileShaders)
cryo_compile_shader(smoke.comp)
# N1.3 CG kernel set ([F]-authored; contract in shaders/CG_KERNELS.md).
cryo_compile_shader(cg_stencil.comp)
cryo_compile_shader(cg_init_residual.comp)
cryo_compile_shader(cg_precond_dot1.comp)
cryo_compile_shader(cg_dot1_pq.comp)
cryo_compile_shader(cg_dot2.comp)
cryo_compile_shader(cg_scalar.comp)
cryo_compile_shader(csr_matvec.comp)
cryo_compile_shader(csr_scalar.comp)
cryo_compile_shader(cg_update_xr.comp)
cryo_compile_shader(cg_update_p.comp)
cryo_compile_shader(cg_true_residual.comp)
# E13/P1 per-face fine kernels (D-E13-6) — siblings of cg_stencil / cg_init_residual /
# cg_true_residual reading GF (binding 21) + DIAGT (binding 22); the scalar .spv stay untouched.
cryo_compile_shader(cg_stencil_gf.comp)
cryo_compile_shader(cg_init_residual_gf.comp)
cryo_compile_shader(cg_true_residual_gf.comp)
# Chebyshev–Jacobi preconditioner kernels (GPU-only; CG_KERNELS.md Chebyshev section).
cryo_compile_shader(cg_cheb_init.comp)
cryo_compile_shader(cg_cheb_step.comp)
cryo_compile_shader(cg_cheb_dot1.comp)
# Geometric-multigrid preconditioner kernels (GPU-only; design §5 of
# docs/design/gpu-multigrid-preconditioner.md). Level 0 reuses the unweighted kernels above;
# the *_w kernels carry the Galerkin edge weights G·mult and run on levels l ≥ 1.
cryo_compile_shader(mg_residual0.comp)
cryo_compile_shader(mg_cheb_step0.comp)
cryo_compile_shader(mg_cheb_init_w.comp)
cryo_compile_shader(mg_cheb_step_w.comp)
cryo_compile_shader(mg_residual_w.comp)
cryo_compile_shader(mg_restrict.comp)
cryo_compile_shader(mg_prolong_add_w.comp)
cryo_compile_shader(mg_prolong_add0.comp)
cryo_compile_shader(mg_diag_restrict.comp)
# N8 V1 workshop instanced-Lambert graphics pair (the first non-compute stages; the stage
# flag derives from the extension — see CompileShaders.cmake).
cryo_compile_shader(workshop_lambert.vert)
cryo_compile_shader(workshop_lambert.frag)
cryo_finalize_shaders()

if(CRYO_BUILD_TESTS)
  add_executable(shader_fp_contract_test tests/shader_fp_contract_test.cpp)
  target_compile_definitions(shader_fp_contract_test PRIVATE
    "CRYO_SHADER_CONTRACT_DIR=\"${CMAKE_SOURCE_DIR}/shaders/compiled\"")
  cryo_target_warnings(shader_fp_contract_test)
  cryo_fp_strict(shader_fp_contract_test)
  add_test(NAME "shader::fp_contract" COMMAND shader_fp_contract_test)
  set_tests_properties("shader::fp_contract" PROPERTIES LABELS "shader;determinism")
endif()

# ============================================================================================
# apps
# ============================================================================================
add_subdirectory(apps/smoke)

# ---- build identity: git sha (C1 hardening) + app version (E17 1C.1) -----------------------
# Computed BEFORE add_subdirectory(apps/cryostudio) so both cryostudio (build_info: the export
# stamp, About and issue-form release line) and cryoparity (the parity ledger) see it.
# Computed once at configure time and passed to cryoparity as -DCRYO_GIT_SHA (design D-N7 /
# C1-hardening: "prefer a -DCRYO_GIT_SHA compile definition wired in CMake with a fallback
# 'unknown'"). The CLI keeps a runtime ../.git read as a secondary fallback. find_package(Git)
# is header-free and already used by CoolProp.cmake on this box.
set(CRYO_GIT_SHA "unknown")
find_package(Git QUIET)
if(GIT_FOUND)
  execute_process(
    COMMAND "${GIT_EXECUTABLE}" -C "${CMAKE_SOURCE_DIR}" rev-parse HEAD
    OUTPUT_VARIABLE _cryo_git_sha
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
    RESULT_VARIABLE _cryo_git_rc)
  if(_cryo_git_rc EQUAL 0 AND _cryo_git_sha)
    set(CRYO_GIT_SHA "${_cryo_git_sha}")
  endif()
endif()
message(STATUS "cryo: CRYO_GIT_SHA = ${CRYO_GIT_SHA}")

# E17 1C.1 (D-E17-7): the compiled app version. "dev" for every local build; release.ps1 is the
# only setter (-DCRYO_APP_VERSION=$Version on both of its cmake --preset calls).
set(CRYO_APP_VERSION "dev" CACHE STRING "Cryo Studio app version compiled into build_info (release.ps1 sets it)")
message(STATUS "cryo: CRYO_APP_VERSION = ${CRYO_APP_VERSION}")

# N3.0 native application shell (GLFW + Vulkan + Dear ImGui docking). GPU-only — the window
# needs a Vulkan surface + swapchain, so it is guarded on CRYO_BUILD_GPU.
if(CRYO_BUILD_GPU)
  add_subdirectory(apps/cryostudio)
endif()

# cryoparity guards itself on CRYO_BUILD_COOLPROP + CRYO_BUILD_TESTS (see its CMakeLists).
add_subdirectory(apps/cryoparity)

# E19 alpha spike (test-only, never part of the app or of the default ctest battery).
option(CRYO_BUILD_E19_SPIKE "Build the E19 alpha CFD spike (native/spikes/e19_alpha)" OFF)
if(CRYO_BUILD_E19_SPIKE)
  add_subdirectory(spikes/e19_alpha)
endif()

# ============================================================================================
# tests (determinism ctests available from N0.2 day one)
# ============================================================================================
if(CRYO_BUILD_TESTS)
  add_executable(fp_contract_canary_test tests/fp_contract_canary_test.cpp)
  cryo_target_warnings(fp_contract_canary_test)
  cryo_fp_strict(fp_contract_canary_test)
  add_test(NAME "canary::fp_contract" COMMAND fp_contract_canary_test)
  set_tests_properties("canary::fp_contract" PROPERTIES LABELS "determinism")

  # ---- N1.1 core + golden-support ctests -------------------------------------------------
  # Shared golden/test support (golden.cpp) as a small STATIC lib so every suite reuses it.
  # The validation/ root is baked in as CRYO_VALIDATION_DIR_DEFAULT and also exported per-test
  # via the CRYO_VALIDATION_DIR environment variable (D-N7); the env var wins at runtime.
  add_library(cryo_test_support STATIC tests/support/golden.cpp)
  target_include_directories(cryo_test_support PUBLIC "${CMAKE_SOURCE_DIR}/tests/support")
  target_link_libraries(cryo_test_support PUBLIC cryo_core nlohmann_json)
  target_compile_definitions(cryo_test_support PUBLIC
    "CRYO_VALIDATION_DIR_DEFAULT=\"${CRYO_VALIDATION_DIR}\""
    "CRYO_NATIVE_FIXTURES_DIR_DEFAULT=\"${CRYO_NATIVE_FIXTURES_DIR}\"")
  cryo_target_warnings(cryo_test_support)
  cryo_fp_strict(cryo_test_support)

  function(cryo_add_cpu_test name src)
    add_executable(${name} ${src})
    target_link_libraries(${name} PRIVATE cryo_core cryo_test_support nlohmann_json)
    cryo_target_warnings(${name})
    cryo_fp_strict(${name})
    add_test(NAME "cpu::${name}" COMMAND ${name})
    set_tests_properties("cpu::${name}" PROPERTIES
      LABELS "cpu"
      ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")
  endfunction()

  cryo_add_cpu_test(design_roundtrip_test  tests/design_roundtrip_test.cpp)
  cryo_add_cpu_test(golden_support_test     tests/golden_support_test.cpp)
  cryo_add_cpu_test(warnings_registry_test  tests/warnings_registry_test.cpp)
endif()
