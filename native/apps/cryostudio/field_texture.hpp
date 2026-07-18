// ============================================================================================
// field_texture.hpp — a host-uploaded RGBA8 GPU texture exposed to Dear ImGui via
// ImGui_ImplVulkan_AddTexture, for the Viewport's colorized field heatmap (N4.4 v0: a
// CPU-colorized 2D slice; the 3D instanced/zero-copy path is a later refinement). Owns its own
// image/memory/view/sampler + a transient upload command pool on the app's device/queue.
// ============================================================================================
#pragma once

#include <volk.h>

#include <imgui.h>

#include <array>
#include <cstdint>
#include <vector>

namespace cryostudio {

class FieldTexture {
 public:
  FieldTexture(VkPhysicalDevice phys, VkDevice device, uint32_t queueFamily, VkQueue queue);
  ~FieldTexture();
  FieldTexture(const FieldTexture&) = delete;
  FieldTexture& operator=(const FieldTexture&) = delete;

  // (Re)create the image if the size changed, then upload w*h row-major RGBA8 pixels. Returns
  // false + leaves the previous texture on failure. Must be called with the device idle w.r.t.
  // this texture (call it before recording the frame that samples it, or after a queue wait).
  bool upload(int w, int h, const std::vector<std::array<uint8_t, 4>>& rgba);

  ImTextureID textureId() const { return reinterpret_cast<ImTextureID>(texId_); }
  // D-V4-9: point-sampling for the slice image. The ImGui Vulkan backend (post-2026-04-22 redesign)
  // uses SEPARATE image + sampler descriptor sets and IGNORES the sampler passed to AddTexture —
  // every image is drawn through the backend's GLOBAL LINEAR sampler, so the "nearest" look was a
  // no-op (D-V4-9). We instead own a NEAREST sampler DESCRIPTOR (set = 1, binding = 0) the viewport
  // binds around the image via an ImDrawList callback (window_app), then resets to the backend's
  // default. Returns a stable pointer to the VkDescriptorSet handle for the callback's UserCallbackData
  // (nullptr when the descriptor could not be created ⇒ the caller keeps the default linear sampler).
  void* nearestSamplerData() {
    return nearestSamplerSet_ != VK_NULL_HANDLE ? static_cast<void*>(&nearestSamplerSet_) : nullptr;
  }
  bool valid() const { return texId_ != VK_NULL_HANDLE; }
  int width() const { return w_; }
  int height() const { return h_; }

 private:
  bool createImage(int w, int h);
  void destroyImage();
  void createNearestSamplerDescriptor();  // D-V4-9: own set-1 nearest sampler (ImGui-pipeline-compatible)

  VkPhysicalDevice phys_{VK_NULL_HANDLE};
  VkDevice device_{VK_NULL_HANDLE};
  uint32_t queueFamily_{0};
  VkQueue queue_{VK_NULL_HANDLE};
  VkCommandPool cmdPool_{VK_NULL_HANDLE};

  int w_{0};
  int h_{0};
  VkImage image_{VK_NULL_HANDLE};
  VkDeviceMemory memory_{VK_NULL_HANDLE};
  VkImageView view_{VK_NULL_HANDLE};
  VkSampler sampler_{VK_NULL_HANDLE};  // nearest (voxel-honest) — bound via nearestSamplerSet_
  VkDescriptorSet texId_{VK_NULL_HANDLE};  // ImGui texture id (SAMPLED_IMAGE, set = 0) from AddTexture
  // D-V4-9 nearest-sampler descriptor: a VK_DESCRIPTOR_TYPE_SAMPLER set structurally identical to the
  // ImGui backend's own sampler set (set = 1, binding = 0, FRAGMENT), so it is pipeline-compatible.
  VkDescriptorSetLayout samplerSetLayout_{VK_NULL_HANDLE};
  VkDescriptorPool samplerPool_{VK_NULL_HANDLE};
  VkDescriptorSet nearestSamplerSet_{VK_NULL_HANDLE};
};

}  // namespace cryostudio
