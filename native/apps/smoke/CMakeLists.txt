# N0.2 headless smoke app: volk init, VK instance, device enumeration + shaderFloat64 print.
# Links GLFW + ImGui (proving they build/link) but never initializes them (headless).

add_executable(cryo_smoke main.cpp)

target_link_libraries(cryo_smoke PRIVATE
  volk
  cryo_vulkan_headers
  glfw
  imgui)

cryo_target_warnings(cryo_smoke)
cryo_fp_strict(cryo_smoke)

# Runs headless and exits 0 whether or not a Vulkan device is present.
add_test(NAME "smoke::run" COMMAND cryo_smoke)
set_tests_properties("smoke::run" PROPERTIES LABELS "smoke")
