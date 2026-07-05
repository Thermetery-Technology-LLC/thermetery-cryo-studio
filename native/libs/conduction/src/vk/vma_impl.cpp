// ============================================================================================
// vk/vma_impl.cpp — the single VMA_IMPLEMENTATION translation unit (third_party CMake note:
// "consumers define VMA_IMPLEMENTATION once"). Compiled with third-party warning silencing —
// VMA's implementation is vendored code and is never held to our -Werror bar.
//
// VK_NO_PROTOTYPES build: no static Vulkan functions exist, so VMA fetches every entry point
// itself from the volk-provided vkGetInstanceProcAddr/vkGetDeviceProcAddr pair passed via
// VmaVulkanFunctions at allocator creation (context.cpp).
// ============================================================================================
#include <volk.h>

#define VMA_IMPLEMENTATION
#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 1
#include <vk_mem_alloc.h>
