// vk_buffers.cpp — see vk_buffers.hpp. Moved unchanged from workshop_renderer.cpp (E17 1C.6).
#include "vk_buffers.hpp"

namespace cryostudio {

uint32_t findMemoryType(VkPhysicalDevice phys, uint32_t typeBits, VkMemoryPropertyFlags props) {
  VkPhysicalDeviceMemoryProperties mp{};
  vkGetPhysicalDeviceMemoryProperties(phys, &mp);
  for (uint32_t i = 0; i < mp.memoryTypeCount; ++i) {
    if ((typeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & props) == props) return i;
  }
  return UINT32_MAX;
}

void HostBuffer::destroy(VkDevice device) {
  if (mapped != nullptr && memory != VK_NULL_HANDLE) vkUnmapMemory(device, memory);
  if (buffer != VK_NULL_HANDLE) vkDestroyBuffer(device, buffer, nullptr);
  if (memory != VK_NULL_HANDLE) vkFreeMemory(device, memory, nullptr);
  *this = HostBuffer{};
}

bool createHostBuffer(VkPhysicalDevice phys, VkDevice device, VkBufferUsageFlags usage,
                      VkDeviceSize size, HostBuffer& out, std::string& err) {
  out.destroy(device);
  VkBufferCreateInfo bci{};
  bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  bci.size = size;
  bci.usage = usage;
  bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  if (vkCreateBuffer(device, &bci, nullptr, &out.buffer) != VK_SUCCESS) {
    err = "vkCreateBuffer failed (" + std::to_string(static_cast<long long>(size)) + " bytes)";
    return false;
  }
  VkMemoryRequirements mr{};
  vkGetBufferMemoryRequirements(device, out.buffer, &mr);
  VkMemoryAllocateInfo mai{};
  mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  mai.allocationSize = mr.size;
  mai.memoryTypeIndex = findMemoryType(
      phys, mr.memoryTypeBits,
      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
  if (mai.memoryTypeIndex == UINT32_MAX ||
      vkAllocateMemory(device, &mai, nullptr, &out.memory) != VK_SUCCESS) {
    err = "host buffer allocation failed (" + std::to_string(static_cast<long long>(size)) +
          " bytes)";
    out.destroy(device);
    return false;
  }
  if (vkBindBufferMemory(device, out.buffer, out.memory, 0) != VK_SUCCESS) {
    err = "host buffer memory binding failed (" + std::to_string(static_cast<long long>(size)) +
          " bytes)";
    out.destroy(device);
    return false;
  }
  if (vkMapMemory(device, out.memory, 0, VK_WHOLE_SIZE, 0, &out.mapped) != VK_SUCCESS) {
    err = "vkMapMemory failed";
    out.destroy(device);
    return false;
  }
  out.size = size;
  return true;
}

}  // namespace cryostudio
