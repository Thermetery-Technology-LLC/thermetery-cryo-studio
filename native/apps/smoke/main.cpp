// Cryo Studio native — N0.2 headless smoke app.
//
// Purpose: prove the local toolchain + volk + Vulkan-Headers compile and link, and that the
// Vulkan runtime is reachable. It:
//   1. Initializes volk (dynamic loader; no Vulkan import library — the probe's model).
//   2. Creates a VK instance (apiVersion 1.2, matching the N0.1 probe / shaders).
//   3. Enumerates physical devices and prints, for each, deviceName + the shaderFloat64 flag.
//   4. Exits 0 on success.
//
// Headless by design: NO window is created. GLFW and ImGui are LINKED (to prove they build
// and link on this toolchain) but not initialized here — that is deferred to N3. If no Vulkan
// runtime / ICD is present the app prints a diagnostic and still exits 0 (CI compile-link is
// the gate; device presence is a local-only property).

#include <volk.h>

#include <cstdio>
#include <cstdlib>
#include <vector>

// Prove the GLFW + ImGui headers parse and their symbols link, without initializing them.
#include <GLFW/glfw3.h>
#include <imgui.h>

static const char* vk_result_str(VkResult r) {
    switch (r) {
        case VK_SUCCESS: return "VK_SUCCESS";
        case VK_ERROR_OUT_OF_HOST_MEMORY: return "VK_ERROR_OUT_OF_HOST_MEMORY";
        case VK_ERROR_OUT_OF_DEVICE_MEMORY: return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
        case VK_ERROR_INITIALIZATION_FAILED: return "VK_ERROR_INITIALIZATION_FAILED";
        case VK_ERROR_INCOMPATIBLE_DRIVER: return "VK_ERROR_INCOMPATIBLE_DRIVER";
        default: return "VK_ERROR_(other)";
    }
}

int main() {
    std::printf("cryo-native smoke: volk + Vulkan-Headers + GLFW(link) + ImGui(link)\n");

    // Touch a GLFW + ImGui symbol so the linker must resolve both libraries, without
    // creating a window or a context. glfwGetVersionString is pure (no init required);
    // ImGui::GetVersion() is likewise context-free.
    std::printf("linked GLFW      : %s\n", glfwGetVersionString());
    std::printf("linked Dear ImGui: %s\n", ImGui::GetVersion());

    // ---- volk: load the global Vulkan entry points from vulkan-1.dll dynamically. ----
    VkResult vr = volkInitialize();
    if (vr != VK_SUCCESS) {
        // No loadable Vulkan runtime (e.g. a headless CI box with no ICD). The toolchain +
        // link check is what CI gates; report and exit 0.
        std::printf("volkInitialize failed (%s) - no Vulkan runtime/ICD reachable.\n",
                    vk_result_str(vr));
        std::printf("smoke OK (compile+link proven; device enumeration skipped)\n");
        return 0;
    }
    std::printf("volk instance version: %u.%u.%u\n",
                VK_API_VERSION_MAJOR(volkGetInstanceVersion()),
                VK_API_VERSION_MINOR(volkGetInstanceVersion()),
                VK_API_VERSION_PATCH(volkGetInstanceVersion()));

    // ---- instance ----
    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "cryo-native-smoke";
    app.apiVersion = VK_API_VERSION_1_2;

    VkInstanceCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ici.pApplicationInfo = &app;

    VkInstance inst = VK_NULL_HANDLE;
    vr = vkCreateInstance(&ici, nullptr, &inst);
    if (vr != VK_SUCCESS) {
        std::printf("vkCreateInstance failed (%s) - no usable ICD.\n", vk_result_str(vr));
        std::printf("smoke OK (compile+link proven; device enumeration skipped)\n");
        return 0;
    }
    // Load instance-level entry points through volk.
    volkLoadInstance(inst);

    // ---- enumerate physical devices ----
    uint32_t n = 0;
    vkEnumeratePhysicalDevices(inst, &n, nullptr);
    std::printf("physical devices: %u\n", n);
    if (n > 0) {
        std::vector<VkPhysicalDevice> devs(n);
        vkEnumeratePhysicalDevices(inst, &n, devs.data());
        for (uint32_t i = 0; i < n; ++i) {
            VkPhysicalDeviceProperties props{};
            vkGetPhysicalDeviceProperties(devs[i], &props);
            VkPhysicalDeviceFeatures feats{};
            vkGetPhysicalDeviceFeatures(devs[i], &feats);
            std::printf("  [%u] %-40s  shaderFloat64=%s\n",
                        i, props.deviceName,
                        feats.shaderFloat64 == VK_TRUE ? "TRUE" : "FALSE");
        }
    }

    vkDestroyInstance(inst, nullptr);
    std::printf("smoke OK\n");
    return 0;
}
