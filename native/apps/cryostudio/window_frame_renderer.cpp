// ============================================================================================
// window_frame_renderer.cpp — checked acquire/record/submit/present transaction.
// ============================================================================================
#include "window_frame_renderer.hpp"

#include "gpu_window.hpp"
#include "png_write.hpp"
#include "vk_buffers.hpp"

#include <imgui_impl_vulkan.h>

#include <cstdint>
#include <cstring>
#include <string>

namespace cryostudio {
namespace {

FrameRenderResult fatal(const char* operation, VkResult result) {
  return {FrameOutcome::Fatal,
          std::string(operation) + " failed (" + vkResultString(result) + ")"};
}

/// E17 1C.6: the capture's readback buffer. Freed on every return path; once the command buffer
/// that copies into it has been submitted, it waits on that frame's fence first, so the GPU never
/// writes into freed memory (also on a fatal present).
struct CaptureReadback {
  VkDevice device{VK_NULL_HANDLE};
  HostBuffer buffer;
  const VkFence* fence{nullptr};  ///< set once submitted
  bool recorded{false};

  ~CaptureReadback() {
    if (fence != nullptr) (void)vkWaitForFences(device, 1, fence, VK_TRUE, UINT64_MAX);
    buffer.destroy(device);
  }
};

/// Record the copy of the presented image into `readback` after the render pass: PRESENT_SRC ->
/// TRANSFER_SRC, the copy, TRANSFER_SRC -> PRESENT_SRC and the buffer made visible to the host.
/// The first barrier waits on all prior commands, which covers the render pass's own final
/// transition to PRESENT_SRC.
void recordCapture(VkCommandBuffer cb, VkImage image, std::uint32_t width, std::uint32_t height,
                   VkBuffer readback) {
  VkImageMemoryBarrier toTransfer{};
  toTransfer.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
  toTransfer.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
  toTransfer.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
  toTransfer.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
  toTransfer.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
  toTransfer.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  toTransfer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  toTransfer.image = image;
  toTransfer.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                       0, nullptr, 0, nullptr, 1, &toTransfer);

  VkBufferImageCopy region{};
  region.bufferOffset = 0;
  region.bufferRowLength = 0;    // tightly packed
  region.bufferImageHeight = 0;
  region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  region.imageOffset = {0, 0, 0};
  region.imageExtent = {width, height, 1};
  vkCmdCopyImageToBuffer(cb, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback, 1, &region);

  VkImageMemoryBarrier toPresent = toTransfer;
  toPresent.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
  toPresent.dstAccessMask = 0;
  toPresent.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
  toPresent.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
  VkBufferMemoryBarrier toHost{};
  toHost.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
  toHost.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
  toHost.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
  toHost.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  toHost.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  toHost.buffer = readback;
  toHost.offset = 0;
  toHost.size = VK_WHOLE_SIZE;
  vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT,
                       VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT | VK_PIPELINE_STAGE_HOST_BIT, 0, 0,
                       nullptr, 1, &toHost, 1, &toPresent);
}

}  // namespace

FrameRenderResult renderAndPresentFrame(GpuWindow& gpu, ImDrawData* drawData,
                                        FrameCapture* capture) {
  if (capture != nullptr) *capture = FrameCapture{};
  ImGui_ImplVulkanH_Window* wd = gpu.imguiWindow();
  const VkDevice device = gpu.device();
  const VkSemaphore imageAcquired =
      wd->FrameSemaphores[wd->SemaphoreIndex].ImageAcquiredSemaphore;
  const VkSemaphore renderComplete =
      wd->FrameSemaphores[wd->SemaphoreIndex].RenderCompleteSemaphore;

  std::uint32_t imageIndex = 0;
  VkResult result = vkAcquireNextImageKHR(device, wd->Swapchain, UINT64_MAX, imageAcquired,
                                          VK_NULL_HANDLE, &imageIndex);
  if (result == VK_ERROR_OUT_OF_DATE_KHR) {
    gpu.requestRebuild();
    return {FrameOutcome::Rebuild, {}};
  }
  if (result == VK_SUBOPTIMAL_KHR) {
    gpu.requestRebuild();
  } else if (result != VK_SUCCESS) {
    return fatal("vkAcquireNextImageKHR", result);
  }

  ImGui_ImplVulkanH_Frame& frame = wd->Frames[imageIndex];
  result = vkWaitForFences(device, 1, &frame.Fence, VK_TRUE, UINT64_MAX);
  if (result != VK_SUCCESS) return fatal("vkWaitForFences", result);
  result = vkResetFences(device, 1, &frame.Fence);
  if (result != VK_SUCCESS) return fatal("vkResetFences", result);
  result = vkResetCommandPool(device, frame.CommandPool, 0);
  if (result != VK_SUCCESS) return fatal("vkResetCommandPool", result);

  VkCommandBufferBeginInfo begin{};
  begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  result = vkBeginCommandBuffer(frame.CommandBuffer, &begin);
  if (result != VK_SUCCESS) return fatal("vkBeginCommandBuffer", result);

  VkRenderPassBeginInfo renderPass{};
  renderPass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
  renderPass.renderPass = wd->RenderPass;
  renderPass.framebuffer = frame.Framebuffer;
  renderPass.renderArea.extent.width = static_cast<std::uint32_t>(wd->Width);
  renderPass.renderArea.extent.height = static_cast<std::uint32_t>(wd->Height);
  renderPass.clearValueCount = 1;
  renderPass.pClearValues = &wd->ClearValue;
  vkCmdBeginRenderPass(frame.CommandBuffer, &renderPass, VK_SUBPASS_CONTENTS_INLINE);
  ImGui_ImplVulkan_RenderDrawData(drawData, frame.CommandBuffer);
  vkCmdEndRenderPass(frame.CommandBuffer);

  // E17 1C.6: the optional capture, recorded after the render pass so the image is the one that
  // is presented. No capture requested: nothing below is recorded.
  CaptureReadback readback;
  readback.device = device;
  if (capture != nullptr) {
    const VkFormat format = gpu.swapchainFormat();
    const std::uint32_t width = static_cast<std::uint32_t>(wd->Width);
    const std::uint32_t height = static_cast<std::uint32_t>(wd->Height);
    const std::uint32_t texel = captureBytesPerPixel(format);
    if (!gpu.canCapture() || texel == 0) {
      capture->error = gpu.swapchainTransferSrc()
                           ? "the window's pixel format cannot be exported as PNG"
                           : "the display driver does not allow copying the window image "
                             "(no TRANSFER_SRC usage on the swapchain)";
    } else if (width == 0 || height == 0) {
      capture->error = "the window has no pixels to capture";
    } else {
      const VkDeviceSize bytes = static_cast<VkDeviceSize>(width) * height * texel;
      std::string err;
      if (!createHostBuffer(gpu.physicalDevice(), device, VK_BUFFER_USAGE_TRANSFER_DST_BIT, bytes,
                            readback.buffer, err)) {
        capture->error = "capture buffer: " + err;
      } else {
        recordCapture(frame.CommandBuffer, frame.Backbuffer, width, height,
                      readback.buffer.buffer);
        readback.recorded = true;
        capture->format = static_cast<std::uint32_t>(format);
        capture->width = width;
        capture->height = height;
        capture->rowBytes = static_cast<std::size_t>(width) * texel;
      }
    }
  }

  result = vkEndCommandBuffer(frame.CommandBuffer);
  if (result != VK_SUCCESS) return fatal("vkEndCommandBuffer", result);

  const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  VkSubmitInfo submit{};
  submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
  submit.waitSemaphoreCount = 1;
  submit.pWaitSemaphores = &imageAcquired;
  submit.pWaitDstStageMask = &waitStage;
  submit.commandBufferCount = 1;
  submit.pCommandBuffers = &frame.CommandBuffer;
  submit.signalSemaphoreCount = 1;
  submit.pSignalSemaphores = &renderComplete;
  result = vkQueueSubmit(gpu.queue(), 1, &submit, frame.Fence);
  if (result != VK_SUCCESS) return fatal("vkQueueSubmit", result);
  if (readback.recorded) readback.fence = &frame.Fence;

  VkPresentInfoKHR present{};
  present.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
  present.waitSemaphoreCount = 1;
  present.pWaitSemaphores = &renderComplete;
  present.swapchainCount = 1;
  present.pSwapchains = &wd->Swapchain;
  present.pImageIndices = &imageIndex;
  result = vkQueuePresentKHR(gpu.queue(), &present);

  // E17 1C.6: the capture's one wait, on this frame's fence, after the present was queued. The
  // copy completed with the frame's commands, so the pixels are the frame's even when the
  // present reports the swapchain out of date.
  if (readback.recorded && capture != nullptr) {
    const VkResult waited = vkWaitForFences(device, 1, &frame.Fence, VK_TRUE, UINT64_MAX);
    if (waited != VK_SUCCESS) {
      capture->error = std::string("capture: vkWaitForFences failed (") + vkResultString(waited) + ")";
    } else {
      capture->pixels.resize(static_cast<std::size_t>(readback.buffer.size));
      std::memcpy(capture->pixels.data(), readback.buffer.mapped, capture->pixels.size());
      capture->captured = true;
    }
  }

  if (result == VK_ERROR_OUT_OF_DATE_KHR) {
    gpu.requestRebuild();
    return {FrameOutcome::Rebuild, {}};
  }
  if (result == VK_SUBOPTIMAL_KHR) {
    gpu.requestRebuild();
  } else if (result != VK_SUCCESS) {
    return fatal("vkQueuePresentKHR", result);
  }

  wd->SemaphoreIndex = (wd->SemaphoreIndex + 1) % wd->SemaphoreCount;
  return {FrameOutcome::Presented, {}};
}

}  // namespace cryostudio
