# N3.0 — Cryo Studio native application shell: GLFW + Vulkan + Dear ImGui (docking).
#
# Opens a window with a dockspace + placeholder panels and runs a FIFO-vsync frame loop.
# `--frames N` renders N frames headless then exits 0 (CI / executor verification path).
#
# GPU-only (needs Vulkan present); the parent guards add_subdirectory on CRYO_BUILD_GPU.
# Console kept (NOT WIN32) so printf diagnostics are visible.

add_executable(cryostudio
  main.cpp
  gpu_window.cpp
  field_texture.cpp
  solver_thread.cpp)

# imgui PUBLIC-links glfw + volk + cryo_vulkan_headers, and carries the
# IMGUI_IMPL_VULKAN_USE_VOLK + VK_NO_PROTOTYPES compile defs. Linking it transitively brings
# the windowing + Vulkan stack; we name glfw/volk/cryo_vulkan_headers explicitly for clarity.
target_link_libraries(cryostudio PRIVATE
  imgui
  glfw
  volk
  cryo_vulkan_headers
  cryo_plate)  # simulatePlate + viz helpers (COOLPROP-free E0/E1; brings cryo_conduction/core/cycle)

cryo_target_warnings(cryostudio)   # -Wall -Wextra -Werror  (our code, strict)
cryo_fp_strict(cryostudio)         # -ffp-contract=off / /fp:precise (determinism policy)
