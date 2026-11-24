// ============================================================================================
// window_frame_renderer.hpp — fail-closed Vulkan/ImGui frame submission for the native shell.
//
// The frame loop must distinguish a recoverable swapchain rebuild from a fatal driver/command
// failure. Only a genuinely presented frame advances a --frames verification run.
// ============================================================================================
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct ImDrawData;

namespace cryostudio {

class GpuWindow;

enum class FrameOutcome { Presented, Rebuild, Fatal };

struct FrameRenderResult {
  FrameOutcome outcome{FrameOutcome::Fatal};
  std::string error;
};

enum class ZeroExtentAction { Wait, Fail };

/// A persistent interactive window waits while minimized. A bounded --frames verification fails
/// closed because it cannot make progress toward its promised presented-frame count.
constexpr ZeroExtentAction zeroExtentAction(bool frameLimited) {
  return frameLimited ? ZeroExtentAction::Fail : ZeroExtentAction::Wait;
}

constexpr bool countsAsPresented(FrameOutcome outcome) {
  return outcome == FrameOutcome::Presented;
}

/// E17 1C.6 (spec 1C "Image export"): a copy of the image a frame presents, for File > Export
/// PNG. The shell passes one only on the frame the user's export asked for; every other frame
/// passes none and records exactly the commands it always did.
struct FrameCapture {
  bool captured{false};  ///< `pixels` hold the frame's image
  std::string error;     ///< why not, when the copy was attempted and failed
  std::uint32_t format{0};  ///< the swapchain's VkFormat value (cropToRgb reads the channel order)
  std::uint32_t width{0};
  std::uint32_t height{0};
  std::size_t rowBytes{0};  ///< tightly packed: width times the format's texel size
  std::vector<std::uint8_t> pixels;  ///< top row first, exactly as the swapchain image holds it
};

/// Acquire, record, submit, and present one ImGui frame. Every fallible Vulkan call is checked.
/// OUT_OF_DATE is recoverable and requests a swapchain rebuild; other errors are fatal.
///
/// With `capture` (and gpu.canCapture()), after the render pass ends the same command buffer adds
/// a barrier PRESENT_SRC -> TRANSFER_SRC, one vkCmdCopyImageToBuffer of the whole image into a
/// host-visible buffer (vk_buffers), and a barrier back to PRESENT_SRC (plus a buffer barrier to
/// host reads). The draw commands, the render pass and the present are unchanged, so the capture
/// changes nothing that is rendered. After the present the shell waits on that frame's fence, the
/// one wait the capture adds, then copies the texels out and frees the buffer. A frame that ends
/// before its submit (OUT_OF_DATE at acquire) leaves `capture->captured` false with no error, so
/// the shell can ask again on the next frame.
FrameRenderResult renderAndPresentFrame(GpuWindow& gpu, ImDrawData* drawData,
                                        FrameCapture* capture = nullptr);

}  // namespace cryostudio
