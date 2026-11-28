// png_write.cpp — see png_write.hpp (E17 1C.6). The single stb_image_write implementation unit.
#include "png_write.hpp"

#include <cmath>

// The vendored header comes in through a SYSTEM include directory (apps/cryostudio/CMakeLists.txt),
// so its own warnings stay out of -Wall -Wextra -Werror; this file's code is still held to it.
// STATIC keeps every stb symbol private to this unit; NO_STDIO drops the file writers (the shell
// writes the bytes itself, through its UTF-8 path helper).
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#define STBI_WRITE_NO_STDIO
#include <stb_image_write.h>

namespace cryostudio {
namespace {

/// Channel offsets of R, G and B inside one texel.
struct TexelLayout {
  std::uint32_t bytes{0};
  std::uint32_t r{0};
  std::uint32_t g{0};
  std::uint32_t b{0};
};

std::optional<TexelLayout> layoutOf(VkFormat format) {
  switch (format) {
    case VK_FORMAT_B8G8R8A8_UNORM:
    case VK_FORMAT_B8G8R8A8_SRGB:
      return TexelLayout{4, 2, 1, 0};
    case VK_FORMAT_R8G8B8A8_UNORM:
    case VK_FORMAT_R8G8B8A8_SRGB:
      return TexelLayout{4, 0, 1, 2};
    case VK_FORMAT_B8G8R8_UNORM:
    case VK_FORMAT_B8G8R8_SRGB:
      return TexelLayout{3, 2, 1, 0};
    case VK_FORMAT_R8G8B8_UNORM:
    case VK_FORMAT_R8G8B8_SRGB:
      return TexelLayout{3, 0, 1, 2};
    default:
      return std::nullopt;
  }
}

void appendBytes(void* context, void* data, int size) {
  if (size <= 0) return;
  static_cast<std::string*>(context)->append(static_cast<const char*>(data),
                                             static_cast<std::size_t>(size));
}

std::uint32_t clampEdge(double value, std::uint32_t limit) {
  if (!(value > 0.0)) return 0;  // also NaN
  if (value >= static_cast<double>(limit)) return limit;
  return static_cast<std::uint32_t>(value);
}

}  // namespace

std::uint32_t captureBytesPerPixel(VkFormat format) {
  const std::optional<TexelLayout> layout = layoutOf(format);
  return layout ? layout->bytes : 0;
}

bool captureFormatSupported(VkFormat format) { return layoutOf(format).has_value(); }

std::optional<CropRect> cropRectFromUi(float minX, float minY, float maxX, float maxY,
                                       float scaleX, float scaleY, std::uint32_t fbWidth,
                                       std::uint32_t fbHeight) {
  const std::uint32_t x0 = clampEdge(std::floor(static_cast<double>(minX) * scaleX), fbWidth);
  const std::uint32_t y0 = clampEdge(std::floor(static_cast<double>(minY) * scaleY), fbHeight);
  const std::uint32_t x1 = clampEdge(std::ceil(static_cast<double>(maxX) * scaleX), fbWidth);
  const std::uint32_t y1 = clampEdge(std::ceil(static_cast<double>(maxY) * scaleY), fbHeight);
  if (x1 <= x0 || y1 <= y0) return std::nullopt;
  return CropRect{x0, y0, x1 - x0, y1 - y0};
}

std::optional<std::vector<std::uint8_t>> cropToRgb(VkFormat format, const std::uint8_t* pixels,
                                                   std::size_t byteCount, std::uint32_t width,
                                                   std::uint32_t height, std::size_t rowBytes,
                                                   const CropRect& rect) {
  const std::optional<TexelLayout> layout = layoutOf(format);
  if (!layout || pixels == nullptr || width == 0 || height == 0) return std::nullopt;
  if (rowBytes < static_cast<std::size_t>(width) * layout->bytes) return std::nullopt;
  // The last row needs only its texels, not a whole stride.
  const std::size_t needed =
      rowBytes * (static_cast<std::size_t>(height) - 1) + static_cast<std::size_t>(width) * layout->bytes;
  if (byteCount < needed) return std::nullopt;
  if (rect.width == 0 || rect.height == 0 || rect.x >= width || rect.y >= height ||
      rect.width > width - rect.x || rect.height > height - rect.y)
    return std::nullopt;

  std::vector<std::uint8_t> rgb(static_cast<std::size_t>(rect.width) * rect.height * 3);
  std::uint8_t* out = rgb.data();
  for (std::uint32_t row = 0; row < rect.height; ++row) {
    const std::uint8_t* texel = pixels + rowBytes * (rect.y + row) +
                                static_cast<std::size_t>(rect.x) * layout->bytes;
    for (std::uint32_t col = 0; col < rect.width; ++col, texel += layout->bytes) {
      *out++ = texel[layout->r];
      *out++ = texel[layout->g];
      *out++ = texel[layout->b];
    }
  }
  return rgb;
}

std::optional<std::string> encodePng(const std::vector<std::uint8_t>& rgb, std::uint32_t width,
                                     std::uint32_t height) {
  if (width == 0 || height == 0 || width > kPngMaxSide || height > kPngMaxSide) return std::nullopt;
  if (rgb.size() != static_cast<std::size_t>(width) * height * 3) return std::nullopt;
  std::string png;
  const int stride = static_cast<int>(width * 3);
  if (stbi_write_png_to_func(&appendBytes, &png, static_cast<int>(width), static_cast<int>(height),
                             3, rgb.data(), stride) == 0)
    return std::nullopt;
  return png;
}

}  // namespace cryostudio
