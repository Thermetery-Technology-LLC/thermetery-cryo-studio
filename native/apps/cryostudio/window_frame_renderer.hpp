// ============================================================================================
// window_frame_renderer.hpp — fail-closed Vulkan/ImGui frame submission for the native shell.
//
// The frame loop must distinguish a recoverable swapchain rebuild from a fatal driver/command
// failure. Only a genuinely presented frame advances a --frames verification run.
// ============================================================================================
#pragma once

#include <string>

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

/// Acquire, record, submit, and present one ImGui frame. Every fallible Vulkan call is checked.
/// OUT_OF_DATE is recoverable and requests a swapchain rebuild; other errors are fatal.
FrameRenderResult renderAndPresentFrame(GpuWindow& gpu, ImDrawData* drawData);

}  // namespace cryostudio
