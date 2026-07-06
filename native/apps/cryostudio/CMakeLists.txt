# N3.0 — Cryo Studio native application shell: GLFW + Vulkan + Dear ImGui (docking).
#
# Opens a window with a dockspace + placeholder panels and runs a FIFO-vsync frame loop.
# `--frames N` renders N frames headless then exits 0 (CI / executor verification path).
#
# GPU-only (needs Vulkan present); the parent guards add_subdirectory on CRYO_BUILD_GPU.
# Console kept (NOT WIN32) so printf diagnostics are visible.

# Embed the third-party manifest into the binary at build time so the Credits screen stays in
# lockstep with the shipped tree (design N3.2). Reconfigures when the manifest changes.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  "${CMAKE_SOURCE_DIR}/third_party/MANIFEST.json")
file(READ "${CMAKE_SOURCE_DIR}/third_party/MANIFEST.json" CRYO_MANIFEST_JSON)
configure_file(
  "${CMAKE_CURRENT_SOURCE_DIR}/credits_manifest.hpp.in"
  "${CMAKE_CURRENT_BINARY_DIR}/generated/credits_manifest.hpp"
  @ONLY)

add_executable(cryostudio
  main.cpp
  gpu_window.cpp
  field_texture.cpp
  solver_thread.cpp
  render3d.cpp
  win32_dialog.cpp)

# Win32 native file dialogs (IFileOpenDialog / IFileSaveDialog) need the COM + shell libraries.
if(WIN32)
  target_link_libraries(cryostudio PRIVATE ole32 uuid shell32)
endif()
target_include_directories(cryostudio PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")

# imgui PUBLIC-links glfw + volk + cryo_vulkan_headers, and carries the
# IMGUI_IMPL_VULKAN_USE_VOLK + VK_NO_PROTOTYPES compile defs. Linking it transitively brings
# the windowing + Vulkan stack; we name glfw/volk/cryo_vulkan_headers explicitly for clarity.
target_link_libraries(cryostudio PRIVATE
  imgui
  glfw
  volk
  cryo_vulkan_headers
  cryo_plate)  # simulatePlate + viz helpers (COOLPROP-free E0/E1; brings cryo_conduction/core/cycle)

# E1 in the app: when CoolProp is built, link the props lane so the app can build a saturation
# table (buildSatTable) for channels-enabled designs and run the coupled solve. Off by default —
# the app stays COOLPROP-free and rejects E1 designs with a clear message.
if(CRYO_BUILD_COOLPROP)
  target_link_libraries(cryostudio PRIVATE cryo_props)
  target_compile_definitions(cryostudio PRIVATE CRYO_HAVE_COOLPROP)
endif()

cryo_target_warnings(cryostudio)   # -Wall -Wextra -Werror  (our code, strict)
cryo_fp_strict(cryostudio)         # -ffp-contract=off / /fp:precise (determinism policy)

# Credits-integrity guard: `--credits` parses the build-time-embedded third_party manifest and
# exits 0 iff it is non-empty. Combined with the configure_file CONFIGURE_DEPENDS re-embed, the
# credits screen cannot silently drift from third_party/MANIFEST.json. Returns before any GLFW /
# Vulkan init, so it runs on headless CI too.
if(CRYO_BUILD_TESTS)
  add_test(NAME "cryostudio::credits" COMMAND cryostudio --credits)
  set_tests_properties("cryostudio::credits" PROPERTIES LABELS "app")

  # File > Save logic (headless): open the E0 design, save it both document-preserving and
  # fresh-build, re-open each, and confirm the plate scalars round-trip. Exits 0 iff both paths
  # match. Returns before any GLFW/Vulkan init.
  add_test(NAME "cryostudio::save_roundtrip"
           COMMAND cryostudio --save-roundtrip
                   "${CRYO_VALIDATION_DIR}/designs/plate-e0-sample-200w.design.json"
                   "${CMAKE_CURRENT_BINARY_DIR}/save_rt_out.json")
  set_tests_properties("cryostudio::save_roundtrip" PROPERTIES LABELS "app")
endif()
