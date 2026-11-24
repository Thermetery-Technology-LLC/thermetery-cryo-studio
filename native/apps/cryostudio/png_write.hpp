// ============================================================================================
// png_write.hpp — the File > Export PNG items' pixel path (E17 1C.6, spec 1C "Image export").
//
// The window captures the presented swapchain image into a host buffer (window_frame_renderer),
// crops it here to the exported rectangle as 8-bit RGB, and encodes that as PNG with the vendored
// stb_image_write v1.16 (native/third_party/stb). png_write.cpp is the one translation unit that
// compiles the stb implementation. Pure functions of their arguments: no Vulkan calls, no clock,
// no file I/O (the shell writes the bytes), so a test runs them on synthetic buffers.
//
// Formats. GpuWindow asks for B8G8R8A8, R8G8B8A8, B8G8R8 or R8G8B8 UNORM with the sRGB-nonlinear
// colour space, and ImGui's surface-format helper may fall back to another format the surface
// offers. cropToRgb reads those four orders in both the _UNORM and the _SRGB variants. The copy is
// raw texels in both cases, and in both cases the stored bytes are the sRGB-encoded values the
// display shows (an _SRGB image encodes on write; a _UNORM image is presented as sRGB-nonlinear),
// so the crop only reorders channels and drops alpha: no transfer function is applied, and the
// PNG (which viewers read as sRGB) shows what the screen showed. Any other format is refused, and
// the shell disables the PNG items for it.
//
// Determinism. stb's deflate (fixed Huffman, or stored blocks when smaller) and its per-row filter
// choice are integer arithmetic only, and no tIME chunk is written: the same pixels give the same
// bytes on every machine and compiler. No clock reaches the file except through the footer the
// capture frame draws from the 1C.1 stamp (ExportStamp::exportedUtc).
// ============================================================================================
#pragma once

#include <volk.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace cryostudio {

/// A rectangle in framebuffer pixels, origin at the top-left texel.
struct CropRect {
  std::uint32_t x{0};
  std::uint32_t y{0};
  std::uint32_t width{0};
  std::uint32_t height{0};
};

/// Largest width or height encodePng accepts (keeps stb's int arithmetic in range).
inline constexpr std::uint32_t kPngMaxSide = 16384;

/// Bytes per texel of a capture format cropToRgb reads (4 or 3); 0 for any other format.
std::uint32_t captureBytesPerPixel(VkFormat format);

/// True when cropToRgb reads `format`: B8G8R8A8, R8G8B8A8, B8G8R8 or R8G8B8, UNORM or SRGB.
bool captureFormatSupported(VkFormat format);

/// The framebuffer rectangle of an ImGui screen rectangle (min inclusive, max exclusive, in ImGui
/// coordinates relative to the display origin). Each edge is scaled by DisplayFramebufferScale
/// (HiDPI), the minimum rounded down and the maximum up so a partly covered texel is kept, then
/// clamped to the framebuffer. nullopt when the result is empty.
std::optional<CropRect> cropRectFromUi(float minX, float minY, float maxX, float maxY,
                                       float scaleX, float scaleY, std::uint32_t fbWidth,
                                       std::uint32_t fbHeight);

/// Crop `rect` out of a `width` x `height` image of `format` whose rows are `rowBytes` apart
/// (top row first) and return it as tightly packed 8-bit RGB, top row first. nullopt when the
/// format is not supported, the rectangle is empty or not inside the image, or `byteCount` is too
/// small for the image.
std::optional<std::vector<std::uint8_t>> cropToRgb(VkFormat format, const std::uint8_t* pixels,
                                                   std::size_t byteCount, std::uint32_t width,
                                                   std::uint32_t height, std::size_t rowBytes,
                                                   const CropRect& rect);

/// PNG bytes (IHDR bit depth 8, colour type 2, no interlace) of tightly packed RGB. nullopt when
/// `rgb` is not width * height * 3 bytes, a side is 0 or above kPngMaxSide, or stb fails.
std::optional<std::string> encodePng(const std::vector<std::uint8_t>& rgb, std::uint32_t width,
                                     std::uint32_t height);

}  // namespace cryostudio
