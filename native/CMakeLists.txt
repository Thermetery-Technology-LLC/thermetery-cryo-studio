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

# --- GLFW (upstream CMake, trimmed; static, Windows-only, no examples/tests/docs) ---
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS    OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_DOCS     OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL        OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_WAYLAND  OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_X11      OFF CACHE BOOL "" FORCE)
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
cryo_compile_shader(cg_update_xr.comp)
cryo_compile_shader(cg_update_p.comp)
cryo_compile_shader(cg_true_residual.comp)
cryo_finalize_shaders()

# ============================================================================================
# apps
# ============================================================================================
add_subdirectory(apps/smoke)

# ============================================================================================
# tests (determinism ctests available from N0.2 day one)
# ============================================================================================
if(CRYO_BUILD_TESTS)
  add_executable(fp_contract_canary_test tests/fp_contract_canary_test.cpp)
  cryo_target_warnings(fp_contract_canary_test)
  cryo_fp_strict(fp_contract_canary_test)
  add_test(NAME "canary::fp_contract" COMMAND fp_contract_canary_test)
  set_tests_properties("canary::fp_contract" PROPERTIES LABELS "determinism")
endif()
