// ============================================================================================
// window_frame_renderer.cpp — checked acquire/record/submit/present transaction.
// ============================================================================================
#include "window_frame_renderer.hpp"

#include "gpu_window.hpp"

#include <imgui_impl_vulkan.h>

#include <cstdint>
#include <string>

namespace cryostudio {
namespace {

FrameRenderResult fatal(const char* operation, VkResult result) {
  return {FrameOutcome::Fatal,
          std::string(operation) + " failed (" + vkResultString(result) + ")"};
}

}  // namespace

FrameRenderResult renderAndPresentFrame(GpuWindow& gpu, ImDrawData* drawData) {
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

  VkPresentInfoKHR present{};
  present.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
  present.waitSemaphoreCount = 1;
  present.pWaitSemaphores = &renderComplete;
  present.swapchainCount = 1;
  present.pSwapchains = &wd->Swapchain;
  present.pImageIndices = &imageIndex;
  result = vkQueuePresentKHR(gpu.queue(), &present);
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
