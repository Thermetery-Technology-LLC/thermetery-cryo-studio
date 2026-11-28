// ============================================================================================
// vk_buffers.hpp — the shared host-visible buffer helper of the window's Vulkan code (E17 1C.6).
//
// createHostBuffer, HostBuffer and findMemoryType moved here unchanged from workshop_renderer.cpp
// (where they were file-local), so the swapchain capture in window_frame_renderer.cpp allocates its
// readback buffer the same way the workshop renderer's readback does. Raw vkAllocateMemory, no
// VMA: the app stays VMA-free (VMA lives PRIVATE inside cryo_conduction). Entry points come from
// the process-global volk tables the GpuWindow loaded; never call these from the conduction lane.
// ============================================================================================
#pragma once

#include <volk.h>

#include <cstdint>
#include <string>

namespace cryostudio {

/// The first memory type in `typeBits` whose flags include every bit of `props`; UINT32_MAX when
/// none does.
uint32_t findMemoryType(VkPhysicalDevice phys, uint32_t typeBits, VkMemoryPropertyFlags props);

/// A host-visible|coherent buffer that stays mapped for its lifetime (geometry, UBO, readback).
/// Also holds the workshop renderer's device-local buffers, with `mapped` null.
struct HostBuffer {
  VkBuffer buffer{VK_NULL_HANDLE};
  VkDeviceMemory memory{VK_NULL_HANDLE};
  VkDeviceSize size{0};
  void* mapped{nullptr};

  void destroy(VkDevice device);
};

/// Create `out` (destroying what it held) as a HOST_VISIBLE | HOST_COHERENT buffer of `size` bytes
/// with `usage`, bound and persistently mapped. On failure returns false, sets `err` and leaves
/// `out` empty.
bool createHostBuffer(VkPhysicalDevice phys, VkDevice device, VkBufferUsageFlags usage,
                      VkDeviceSize size, HostBuffer& out, std::string& err);

}  // namespace cryostudio
