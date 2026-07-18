// field_texture.cpp — see field_texture.hpp. Standard Vulkan host→device RGBA8 upload: staging
// buffer → one-time command buffer (UNDEFINED→TRANSFER_DST, copy, TRANSFER_DST→SHADER_READ_ONLY)
// → submit + fence wait (the context.cpp-proven pattern). No validation layers on the box, so we
// stay strictly on the well-trodden path.
#include "field_texture.hpp"

#include <imgui_impl_vulkan.h>

#include <cstdio>
#include <cstring>

namespace cryostudio {

namespace {
uint32_t findMemoryType(VkPhysicalDevice phys, uint32_t typeBits, VkMemoryPropertyFlags props) {
  VkPhysicalDeviceMemoryProperties mp{};
  vkGetPhysicalDeviceMemoryProperties(phys, &mp);
  for (uint32_t i = 0; i < mp.memoryTypeCount; ++i) {
    if ((typeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & props) == props) return i;
  }
  return UINT32_MAX;
}
}  // namespace

FieldTexture::FieldTexture(VkPhysicalDevice phys, VkDevice device, uint32_t queueFamily,
                           VkQueue queue)
    : phys_(phys), device_(device), queueFamily_(queueFamily), queue_(queue) {
  VkCommandPoolCreateInfo pci{};
  pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
  pci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT | VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  pci.queueFamilyIndex = queueFamily_;
  vkCreateCommandPool(device_, &pci, nullptr, &cmdPool_);

  VkSamplerCreateInfo sci{};
  sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
  sci.magFilter = VK_FILTER_NEAREST;  // voxel-honest (no bilinear blur across cells)
  sci.minFilter = VK_FILTER_NEAREST;
  sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
  sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  sci.maxLod = 1.0f;
  vkCreateSampler(device_, &sci, nullptr, &sampler_);

  // Smooth-shading sampler (D-V4-4): identical config but LINEAR mag/min filter, so the slice view
  // can bilinearly interpolate between texels. R8G8B8A8_UNORM linear filtering is a Vulkan-mandated
  // format feature, so this is always available. Same clamp-to-edge addressing as the nearest one.
  sci.magFilter = VK_FILTER_LINEAR;
  sci.minFilter = VK_FILTER_LINEAR;
  vkCreateSampler(device_, &sci, nullptr, &linearSampler_);
}

FieldTexture::~FieldTexture() {
  destroyImage();
  if (sampler_ != VK_NULL_HANDLE) vkDestroySampler(device_, sampler_, nullptr);
  if (linearSampler_ != VK_NULL_HANDLE) vkDestroySampler(device_, linearSampler_, nullptr);
  if (cmdPool_ != VK_NULL_HANDLE) vkDestroyCommandPool(device_, cmdPool_, nullptr);
}

void FieldTexture::destroyImage() {
  if (texId_ != VK_NULL_HANDLE) {
    ImGui_ImplVulkan_RemoveTexture(texId_);
    texId_ = VK_NULL_HANDLE;
  }
  if (texIdLinear_ != VK_NULL_HANDLE) {
    ImGui_ImplVulkan_RemoveTexture(texIdLinear_);
    texIdLinear_ = VK_NULL_HANDLE;
  }
  if (view_ != VK_NULL_HANDLE) { vkDestroyImageView(device_, view_, nullptr); view_ = VK_NULL_HANDLE; }
  if (image_ != VK_NULL_HANDLE) { vkDestroyImage(device_, image_, nullptr); image_ = VK_NULL_HANDLE; }
  if (memory_ != VK_NULL_HANDLE) { vkFreeMemory(device_, memory_, nullptr); memory_ = VK_NULL_HANDLE; }
  w_ = h_ = 0;
}

bool FieldTexture::createImage(int w, int h) {
  destroyImage();
  VkImageCreateInfo ici{};
  ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
  ici.imageType = VK_IMAGE_TYPE_2D;
  ici.format = VK_FORMAT_R8G8B8A8_UNORM;
  ici.extent = {static_cast<uint32_t>(w), static_cast<uint32_t>(h), 1};
  ici.mipLevels = 1;
  ici.arrayLayers = 1;
  ici.samples = VK_SAMPLE_COUNT_1_BIT;
  ici.tiling = VK_IMAGE_TILING_OPTIMAL;
  ici.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  if (vkCreateImage(device_, &ici, nullptr, &image_) != VK_SUCCESS) return false;

  VkMemoryRequirements mr{};
  vkGetImageMemoryRequirements(device_, image_, &mr);
  VkMemoryAllocateInfo mai{};
  mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  mai.allocationSize = mr.size;
  mai.memoryTypeIndex = findMemoryType(phys_, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
  if (mai.memoryTypeIndex == UINT32_MAX ||
      vkAllocateMemory(device_, &mai, nullptr, &memory_) != VK_SUCCESS) {
    destroyImage();
    return false;
  }
  vkBindImageMemory(device_, image_, memory_, 0);

  VkImageViewCreateInfo vci{};
  vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
  vci.image = image_;
  vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
  vci.format = VK_FORMAT_R8G8B8A8_UNORM;
  vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  if (vkCreateImageView(device_, &vci, nullptr, &view_) != VK_SUCCESS) {
    destroyImage();
    return false;
  }
  texId_ = ImGui_ImplVulkan_AddTexture(sampler_, view_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  // Smooth-shading descriptor over the SAME image view (D-V4-4). Best-effort: if it fails,
  // smoothTextureId() is null and the caller falls back to the nearest id (the toggle just shows no
  // smoothing) — the default nearest path is unaffected.
  texIdLinear_ =
      ImGui_ImplVulkan_AddTexture(linearSampler_, view_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  w_ = w;
  h_ = h;
  return texId_ != VK_NULL_HANDLE;
}

bool FieldTexture::upload(int w, int h, const std::vector<std::array<uint8_t, 4>>& rgba) {
  if (w <= 0 || h <= 0 || rgba.size() != static_cast<std::size_t>(w) * static_cast<std::size_t>(h))
    return false;
  if (w != w_ || h != h_ || image_ == VK_NULL_HANDLE) {
    if (!createImage(w, h)) return false;
  }
  const VkDeviceSize bytes = rgba.size() * 4;

  // Staging buffer (host-visible).
  VkBuffer staging = VK_NULL_HANDLE;
  VkDeviceMemory stagingMem = VK_NULL_HANDLE;
  VkBufferCreateInfo bci{};
  bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  bci.size = bytes;
  bci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
  bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  if (vkCreateBuffer(device_, &bci, nullptr, &staging) != VK_SUCCESS) return false;
  VkMemoryRequirements mr{};
  vkGetBufferMemoryRequirements(device_, staging, &mr);
  VkMemoryAllocateInfo mai{};
  mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  mai.allocationSize = mr.size;
  mai.memoryTypeIndex = findMemoryType(phys_, mr.memoryTypeBits,
                                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
  if (mai.memoryTypeIndex == UINT32_MAX ||
      vkAllocateMemory(device_, &mai, nullptr, &stagingMem) != VK_SUCCESS) {
    vkDestroyBuffer(device_, staging, nullptr);
    return false;
  }
  vkBindBufferMemory(device_, staging, stagingMem, 0);
  void* mapped = nullptr;
  vkMapMemory(device_, stagingMem, 0, bytes, 0, &mapped);
  std::memcpy(mapped, rgba.data(), static_cast<std::size_t>(bytes));
  vkUnmapMemory(device_, stagingMem);

  // One-time command buffer: layout transitions + copy.
  VkCommandBufferAllocateInfo cbai{};
  cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
  cbai.commandPool = cmdPool_;
  cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  cbai.commandBufferCount = 1;
  VkCommandBuffer cb = VK_NULL_HANDLE;
  vkAllocateCommandBuffers(device_, &cbai, &cb);
  VkCommandBufferBeginInfo cbbi{};
  cbbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  cbbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  vkBeginCommandBuffer(cb, &cbbi);

  auto barrier = [&](VkImageLayout oldL, VkImageLayout newL, VkAccessFlags srcA, VkAccessFlags dstA,
                     VkPipelineStageFlags srcS, VkPipelineStageFlags dstS) {
    VkImageMemoryBarrier b{};
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.oldLayout = oldL;
    b.newLayout = newL;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image_;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    b.srcAccessMask = srcA;
    b.dstAccessMask = dstA;
    vkCmdPipelineBarrier(cb, srcS, dstS, 0, 0, nullptr, 0, nullptr, 1, &b);
  };
  barrier(VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
          VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
  VkBufferImageCopy region{};
  region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  region.imageExtent = {static_cast<uint32_t>(w), static_cast<uint32_t>(h), 1};
  vkCmdCopyBufferToImage(cb, staging, image_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
  barrier(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
          VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
          VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);

  vkEndCommandBuffer(cb);
  VkFenceCreateInfo fci{};
  fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
  VkFence fence = VK_NULL_HANDLE;
  vkCreateFence(device_, &fci, nullptr, &fence);
  VkSubmitInfo si{};
  si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
  si.commandBufferCount = 1;
  si.pCommandBuffers = &cb;
  const VkResult sr = vkQueueSubmit(queue_, 1, &si, fence);
  if (sr == VK_SUCCESS) vkWaitForFences(device_, 1, &fence, VK_TRUE, UINT64_MAX);

  vkDestroyFence(device_, fence, nullptr);
  vkFreeCommandBuffers(device_, cmdPool_, 1, &cb);
  vkDestroyBuffer(device_, staging, nullptr);
  vkFreeMemory(device_, stagingMem, nullptr);
  return sr == VK_SUCCESS;
}

}  // namespace cryostudio
