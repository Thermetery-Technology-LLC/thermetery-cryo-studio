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
  // Smooth-shading variant (D-V4-4): the SAME image viewed through a VK_FILTER_LINEAR sampler, so
  // the slice view can bilinearly interpolate between texels without re-uploading. The pixels and
  // the temperature↔color mapping are identical — only the sampler filter differs. VK_NULL_HANDLE
  // (⇒ falls back to the nearest id) if the linear descriptor could not be created.
  ImTextureID smoothTextureId() const { return reinterpret_cast<ImTextureID>(texIdLinear_); }
  bool valid() const { return texId_ != VK_NULL_HANDLE; }
  int width() const { return w_; }
  int height() const { return h_; }

 private:
  bool createImage(int w, int h);
  void destroyImage();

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
  VkSampler sampler_{VK_NULL_HANDLE};        // nearest (voxel-honest) — the default look
  VkSampler linearSampler_{VK_NULL_HANDLE};  // bilinear — the smooth-shading toggle (D-V4-4)
  VkDescriptorSet texId_{VK_NULL_HANDLE};        // ImGui texture id, nearest sampler (from AddTexture)
  VkDescriptorSet texIdLinear_{VK_NULL_HANDLE};  // ImGui texture id, linear sampler (same view)
};

}  // namespace cryostudio
