// ============================================================================================
// vk/vma_impl.cpp — the single VMA_IMPLEMENTATION translation unit (third_party CMake note:
// "consumers define VMA_IMPLEMENTATION once"). Compiled with third-party warning silencing —
// VMA's implementation is vendored code and is never held to our -Werror bar.
//
// VK_NO_PROTOTYPES build: no static Vulkan functions exist, so VMA fetches every entry point
// itself from the PER-CONTEXT vkGetInstanceProcAddr/vkGetDeviceProcAddr pair (loaded privately
// from the OS loader — see vk/context.hpp) passed via VmaVulkanFunctions at allocator creation
// (context.cpp). This TU still includes <volk.h> only for the Vulkan type declarations.
// ============================================================================================
#include <volk.h>

#define VMA_IMPLEMENTATION
#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 1
#include <vk_mem_alloc.h>
