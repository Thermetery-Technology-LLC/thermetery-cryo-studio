// ============================================================================================
// png_write_test.cpp — E17 1C.6, spec 1C acceptance test 8 (ctest cryostudio::png_write).
//
// Crop a 4x4 synthetic swapchain buffer to 2x2 for every format cropToRgb reads (the four
// candidate orders GpuWindow asks for, UNORM and SRGB), then encode it. Passes when the bytes
// start with the PNG signature, IHDR is 2x2 colour type 2, and a red source texel comes out as RGB
// (255,0,0) in every format. Beyond the spec's checks, the PNG is decoded here (chunk CRCs, a
// small inflate for the stored and fixed-Huffman blocks stb writes, the five row filters, the
// Adler-32) and compared texel for texel, on the 2x2 crop and on a larger gradient, and the 2x2
// encoding is pinned by FNV-1a 64. The pin depends on stb_image_write's bytes only: its deflate
// and filter choice are integer arithmetic with no machine-dependent input, so it holds on every
// platform and compiler that builds the same vendored header.
// ============================================================================================
#include "fnv1a64.hpp"
#include "png_write.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

namespace {

int failures = 0;

void check(bool condition, const std::string& message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message.c_str());
  ++failures;
}

struct FormatCase {
  VkFormat format;
  const char* name;
  std::uint32_t bytes;
  std::array<std::uint32_t, 3> rgbOffsets;  // where R, G and B sit inside a texel
};

const FormatCase kFormats[] = {
    {VK_FORMAT_B8G8R8A8_UNORM, "B8G8R8A8_UNORM", 4, {2, 1, 0}},
    {VK_FORMAT_B8G8R8A8_SRGB, "B8G8R8A8_SRGB", 4, {2, 1, 0}},
    {VK_FORMAT_R8G8B8A8_UNORM, "R8G8B8A8_UNORM", 4, {0, 1, 2}},
    {VK_FORMAT_R8G8B8A8_SRGB, "R8G8B8A8_SRGB", 4, {0, 1, 2}},
    {VK_FORMAT_B8G8R8_UNORM, "B8G8R8_UNORM", 3, {2, 1, 0}},
    {VK_FORMAT_B8G8R8_SRGB, "B8G8R8_SRGB", 3, {2, 1, 0}},
    {VK_FORMAT_R8G8B8_UNORM, "R8G8B8_UNORM", 3, {0, 1, 2}},
    {VK_FORMAT_R8G8B8_SRGB, "R8G8B8_SRGB", 3, {0, 1, 2}},
};

using Rgb = std::array<std::uint8_t, 3>;

/// The colour of texel (x, y) of the synthetic image: (1,1) is pure red, (2,1) mid grey 0x80
/// (an sRGB transfer would move it), the rest distinct per texel.
Rgb texelColour(std::uint32_t x, std::uint32_t y) {
  if (x == 1 && y == 1) return {255, 0, 0};
  if (x == 2 && y == 1) return {0x80, 0x80, 0x80};
  return {static_cast<std::uint8_t>(10 + 40 * x), static_cast<std::uint8_t>(20 + 50 * y),
          static_cast<std::uint8_t>(30 + 7 * x + 11 * y)};
}

/// A width x height image in `fc`'s byte order, rows `rowBytes` apart; alpha (where present)
/// 0x7f and padding 0xee, so a crop that leaked either would show it.
std::vector<std::uint8_t> makeImage(const FormatCase& fc, std::uint32_t width, std::uint32_t height,
                                    std::size_t rowBytes) {
  std::vector<std::uint8_t> image(rowBytes * height, 0xee);
  for (std::uint32_t y = 0; y < height; ++y) {
    for (std::uint32_t x = 0; x < width; ++x) {
      std::uint8_t* t = image.data() + rowBytes * y + static_cast<std::size_t>(x) * fc.bytes;
      const Rgb c = texelColour(x, y);
      if (fc.bytes == 4) t[3] = 0x7f;
      for (int k = 0; k < 3; ++k) t[fc.rgbOffsets[k]] = c[k];
    }
  }
  return image;
}

// ---- a minimal PNG reader for what stb writes ----------------------------------------------

std::uint32_t be32(const std::string& s, std::size_t at) {
  return (static_cast<std::uint32_t>(static_cast<unsigned char>(s[at])) << 24) |
         (static_cast<std::uint32_t>(static_cast<unsigned char>(s[at + 1])) << 16) |
         (static_cast<std::uint32_t>(static_cast<unsigned char>(s[at + 2])) << 8) |
         static_cast<std::uint32_t>(static_cast<unsigned char>(s[at + 3]));
}

std::uint32_t crc32(const std::string& s, std::size_t at, std::size_t n) {
  std::uint32_t c = 0xffffffffu;
  for (std::size_t i = 0; i < n; ++i) {
    c ^= static_cast<unsigned char>(s[at + i]);
    for (int k = 0; k < 8; ++k) c = (c & 1u) ? (0xedb88320u ^ (c >> 1)) : (c >> 1);
  }
  return c ^ 0xffffffffu;
}

struct BitReader {
  const std::string& data;
  std::size_t pos{0};
  int bit{0};
  bool overrun{false};

  unsigned next() {
    if (pos >= data.size()) {
      overrun = true;
      return 0;
    }
    const unsigned b = (static_cast<unsigned char>(data[pos]) >> bit) & 1u;
    if (++bit == 8) {
      bit = 0;
      ++pos;
    }
    return b;
  }
  /// `n` bits, least significant first (deflate's integer fields).
  unsigned bits(int n) {
    unsigned v = 0;
    for (int i = 0; i < n; ++i) v |= next() << i;
    return v;
  }
  void alignByte() {
    if (bit != 0) {
      bit = 0;
      ++pos;
    }
  }
};

/// zlib stream with stored (BTYPE 0) and fixed-Huffman (BTYPE 1) blocks; nullopt on anything
/// else or a bad checksum.
std::optional<std::string> inflateZlib(const std::string& z) {
  if (z.size() < 6) return std::nullopt;
  const unsigned cmf = static_cast<unsigned char>(z[0]);
  const unsigned flg = static_cast<unsigned char>(z[1]);
  if ((cmf & 0x0f) != 8 || ((cmf << 8) | flg) % 31 != 0 || (flg & 0x20) != 0) return std::nullopt;
  static const unsigned lenBase[] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                     31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
  static const unsigned lenExtra[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                      2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
  static const unsigned distBase[] = {1,    2,    3,    4,    5,    7,     9,     13,    17,  25,
                                      33,   49,   65,   97,   129,  193,   257,   385,   513, 769,
                                      1025, 1537, 2049, 3073, 4097, 6145,  8193,  12289, 16385, 24577};
  static const unsigned distExtra[] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                       6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
  BitReader in{z, 2, 0, false};
  std::string out;
  bool last = false;
  while (!last) {
    last = in.next() != 0;
    const unsigned type = in.bits(2);
    if (type == 0) {
      in.alignByte();
      if (in.pos + 4 > z.size()) return std::nullopt;
      const unsigned len = static_cast<unsigned char>(z[in.pos]) |
                           (static_cast<unsigned>(static_cast<unsigned char>(z[in.pos + 1])) << 8);
      const unsigned nlen = static_cast<unsigned char>(z[in.pos + 2]) |
                            (static_cast<unsigned>(static_cast<unsigned char>(z[in.pos + 3])) << 8);
      if ((len ^ 0xffffu) != nlen || in.pos + 4 + len > z.size()) return std::nullopt;
      out.append(z, in.pos + 4, len);
      in.pos += 4 + len;
    } else if (type == 1) {
      for (;;) {
        // Fixed literal/length code, read most significant bit first.
        unsigned code = 0;
        for (int i = 0; i < 7; ++i) code = (code << 1) | in.next();
        unsigned sym;
        if (code <= 0x17) {
          sym = 256 + code;
        } else {
          code = (code << 1) | in.next();
          if (code >= 0x30 && code <= 0xbf) sym = code - 0x30;
          else if (code >= 0xc0 && code <= 0xc7) sym = 280 + (code - 0xc0);
          else {
            code = (code << 1) | in.next();
            if (code < 0x190 || code > 0x1ff) return std::nullopt;
            sym = 144 + (code - 0x190);
          }
        }
        if (in.overrun) return std::nullopt;
        if (sym < 256) {
          out.push_back(static_cast<char>(sym));
        } else if (sym == 256) {
          break;
        } else {
          const unsigned li = sym - 257;
          if (li >= 29) return std::nullopt;
          const unsigned length = lenBase[li] + in.bits(static_cast<int>(lenExtra[li]));
          unsigned dsym = 0;
          for (int i = 0; i < 5; ++i) dsym = (dsym << 1) | in.next();
          if (dsym >= 30) return std::nullopt;
          const unsigned dist = distBase[dsym] + in.bits(static_cast<int>(distExtra[dsym]));
          if (dist > out.size()) return std::nullopt;
          for (unsigned i = 0; i < length; ++i) out.push_back(out[out.size() - dist]);
        }
      }
    } else {
      return std::nullopt;  // stb writes no dynamic-Huffman block
    }
    if (in.overrun) return std::nullopt;
  }
  in.alignByte();
  if (in.pos + 4 > z.size()) return std::nullopt;
  std::uint32_t a = 1, b = 0;
  for (char ch : out) {
    a = (a + static_cast<unsigned char>(ch)) % 65521u;
    b = (b + a) % 65521u;
  }
  if (be32(z, in.pos) != ((b << 16) | a)) return std::nullopt;
  return out;
}

struct DecodedPng {
  std::uint32_t width{0};
  std::uint32_t height{0};
  int bitDepth{0};
  int colourType{-1};
  std::vector<std::uint8_t> rgb;
  std::string error;
};

int paeth(int a, int b, int c) {
  const int p = a + b - c;
  const int pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
  if (pa <= pb && pa <= pc) return a;
  if (pb <= pc) return b;
  return c;
}

DecodedPng decodePng(const std::string& png) {
  DecodedPng d;
  static const unsigned char sig[8] = {0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a};
  if (png.size() < 8 || png.compare(0, 8, std::string(reinterpret_cast<const char*>(sig), 8)) != 0) {
    d.error = "signature";
    return d;
  }
  std::string idat;
  bool sawEnd = false;
  bool first = true;
  std::size_t at = 8;
  while (at + 12 <= png.size()) {
    const std::uint32_t len = be32(png, at);
    if (at + 12 + len > png.size()) {
      d.error = "chunk overruns the file";
      return d;
    }
    const std::string type = png.substr(at + 4, 4);
    if (crc32(png, at + 4, 4 + len) != be32(png, at + 8 + len)) {
      d.error = "bad CRC on " + type;
      return d;
    }
    if (first && type != "IHDR") {
      d.error = "first chunk is not IHDR";
      return d;
    }
    first = false;
    if (type == "IHDR") {
      if (len != 13) {
        d.error = "IHDR length";
        return d;
      }
      d.width = be32(png, at + 8);
      d.height = be32(png, at + 12);
      d.bitDepth = static_cast<unsigned char>(png[at + 16]);
      d.colourType = static_cast<unsigned char>(png[at + 17]);
      if (png[at + 18] != 0 || png[at + 19] != 0 || png[at + 20] != 0) {
        d.error = "compression, filter or interlace method";
        return d;
      }
    } else if (type == "IDAT") {
      idat.append(png, at + 8, len);
    } else if (type == "IEND") {
      sawEnd = true;
      at += 12 + len;
      break;
    }
    at += 12 + len;
  }
  if (!sawEnd || at != png.size()) {
    d.error = "IEND missing or trailing bytes";
    return d;
  }
  if (d.bitDepth != 8 || d.colourType != 2) {
    d.error = "not 8-bit RGB";
    return d;
  }
  const std::optional<std::string> raw = inflateZlib(idat);
  const std::size_t stride = static_cast<std::size_t>(d.width) * 3;
  if (!raw || raw->size() != (stride + 1) * d.height) {
    d.error = "inflate";
    return d;
  }
  d.rgb.assign(stride * d.height, 0);
  for (std::uint32_t y = 0; y < d.height; ++y) {
    const int filter = static_cast<unsigned char>((*raw)[(stride + 1) * y]);
    const char* line = raw->data() + (stride + 1) * y + 1;
    for (std::size_t i = 0; i < stride; ++i) {
      const int x = static_cast<unsigned char>(line[i]);
      const int a = i >= 3 ? d.rgb[stride * y + i - 3] : 0;
      const int b = y > 0 ? d.rgb[stride * (y - 1) + i] : 0;
      const int c = (i >= 3 && y > 0) ? d.rgb[stride * (y - 1) + i - 3] : 0;
      int v = 0;
      switch (filter) {
        case 0: v = x; break;
        case 1: v = x + a; break;
        case 2: v = x + b; break;
        case 3: v = x + (a + b) / 2; break;
        case 4: v = x + paeth(a, b, c); break;
        default:
          d.error = "row filter " + std::to_string(filter);
          return d;
      }
      d.rgb[stride * y + i] = static_cast<std::uint8_t>(v & 0xff);
    }
  }
  return d;
}

// The FNV-1a 64 of encodePng over the 2x2 crop (source texels (1,1)..(2,2)); see the banner.
constexpr const char* kPinned2x2 = "740e1380aeba8d53";

}  // namespace

int main() {
  using cryostudio::CropRect;

  // ---- crop and encode, every format (acceptance test 8) ----
  const CropRect crop{1, 1, 2, 2};
  std::optional<std::string> firstPng;
  for (const FormatCase& fc : kFormats) {
    const std::string name = fc.name;
    check(cryostudio::captureFormatSupported(fc.format), name + ": supported");
    check(cryostudio::captureBytesPerPixel(fc.format) == fc.bytes, name + ": texel size");
    const std::size_t rowBytes = 4u * fc.bytes;
    const std::vector<std::uint8_t> image = makeImage(fc, 4, 4, rowBytes);
    const std::optional<std::vector<std::uint8_t>> rgb =
        cryostudio::cropToRgb(fc.format, image.data(), image.size(), 4, 4, rowBytes, crop);
    check(rgb.has_value() && rgb->size() == 2 * 2 * 3, name + ": 2x2 RGB crop");
    if (!rgb) continue;
    bool same = true;
    for (std::uint32_t y = 0; y < 2; ++y)
      for (std::uint32_t x = 0; x < 2; ++x) {
        const Rgb want = texelColour(x + 1, y + 1);
        for (int k = 0; k < 3; ++k) same = same && (*rgb)[(y * 2 + x) * 3 + k] == want[k];
      }
    check(same, name + ": every cropped texel in R, G, B order, alpha dropped");
    check((*rgb)[0] == 255 && (*rgb)[1] == 0 && (*rgb)[2] == 0,
          name + ": the red source texel is RGB (255,0,0)");
    check((*rgb)[3] == 0x80 && (*rgb)[4] == 0x80 && (*rgb)[5] == 0x80,
          name + ": mid grey stays 0x80 (no sRGB transfer applied)");

    const std::optional<std::string> png = cryostudio::encodePng(*rgb, 2, 2);
    check(png.has_value(), name + ": encodes");
    if (!png) continue;
    static const unsigned char sig[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
    check(png->size() > 8 && png->compare(0, 8, std::string(reinterpret_cast<const char*>(sig), 8)) == 0,
          name + ": starts with 89 50 4E 47 0D 0A 1A 0A");
    check(png->size() > 33 && png->compare(12, 4, "IHDR") == 0 && be32(*png, 16) == 2 &&
              be32(*png, 20) == 2 && (*png)[24] == 8 && (*png)[25] == 2,
          name + ": IHDR 2x2, bit depth 8, colour type 2");
    const DecodedPng d = decodePng(*png);
    check(d.error.empty(), name + ": decodes (" + d.error + ")");
    check(d.width == 2 && d.height == 2 && d.rgb == *rgb, name + ": decoded texels equal the crop");
    check(d.rgb.size() == 12 && d.rgb[0] == 255 && d.rgb[1] == 0 && d.rgb[2] == 0,
          name + ": decoded red texel is (255,0,0)");
    if (!firstPng) firstPng = png;
    check(*png == *firstPng, name + ": the same pixels give the same bytes in every format");
  }

  // ---- determinism and the pinned encoding ----
  if (firstPng) {
    const std::string hash = cryostudio::fnv1a64Hex(firstPng->data(), firstPng->size());
    std::printf("2x2 PNG: %zu bytes, fnv1a64 %s\n", firstPng->size(), hash.c_str());
    check(hash == kPinned2x2, "the 2x2 encoding matches its pin (" + hash + ")");
    std::vector<std::uint8_t> rgb;
    for (std::uint32_t y = 1; y < 3; ++y)
      for (std::uint32_t x = 1; x < 3; ++x)
        for (std::uint8_t c : texelColour(x, y)) rgb.push_back(c);
    check(cryostudio::encodePng(rgb, 2, 2) == firstPng, "encoding twice gives the same bytes");
  }

  // ---- a larger image: padding rows, a crop away from the origin, back references ----
  {
    const FormatCase& fc = kFormats[0];  // B8G8R8A8_UNORM, the first format GpuWindow asks for
    const std::uint32_t w = 97, h = 61;
    const std::size_t rowBytes = w * 4 + 12;  // a padded stride
    std::vector<std::uint8_t> image(rowBytes * h, 0xee);
    for (std::uint32_t y = 0; y < h; ++y)
      for (std::uint32_t x = 0; x < w; ++x) {
        std::uint8_t* t = image.data() + rowBytes * y + x * 4;
        t[2] = static_cast<std::uint8_t>(x * 2);
        t[1] = static_cast<std::uint8_t>(y * 4);
        t[0] = static_cast<std::uint8_t>((x / 8 + y / 8) % 2 ? 200 : 40);
        t[3] = 0xff;
      }
    const CropRect area{5, 3, 80, 50};
    const auto rgb = cryostudio::cropToRgb(fc.format, image.data(), image.size(), w, h, rowBytes, area);
    check(rgb.has_value() && rgb->size() == 80u * 50u * 3u, "gradient: crop size");
    if (rgb) {
      bool same = true;
      for (std::uint32_t y = 0; y < 50 && same; ++y)
        for (std::uint32_t x = 0; x < 80 && same; ++x) {
          const std::uint8_t* t = image.data() + rowBytes * (y + 3) + (x + 5) * 4;
          const std::uint8_t* o = rgb->data() + (y * 80 + x) * 3;
          same = o[0] == t[2] && o[1] == t[1] && o[2] == t[0];
        }
      check(same, "gradient: crop reads the padded stride");
      const auto png = cryostudio::encodePng(*rgb, 80, 50);
      check(png.has_value(), "gradient: encodes");
      if (png) {
        const DecodedPng d = decodePng(*png);
        check(d.error.empty() && d.width == 80 && d.height == 50 && d.rgb == *rgb,
              "gradient: decodes to the crop (" + d.error + ")");
      }
    }
  }

  // ---- refusals ----
  {
    const FormatCase& fc = kFormats[2];
    const std::vector<std::uint8_t> image = makeImage(fc, 4, 4, 16);
    check(!cryostudio::captureFormatSupported(VK_FORMAT_R16G16B16A16_SFLOAT) &&
              cryostudio::captureBytesPerPixel(VK_FORMAT_A2B10G10R10_UNORM_PACK32) == 0,
          "refuse: a format outside the eight is not supported");
    check(!cryostudio::cropToRgb(VK_FORMAT_R16G16B16A16_SFLOAT, image.data(), image.size(), 4, 4, 16, crop),
          "refuse: crop of an unsupported format");
    check(!cryostudio::cropToRgb(fc.format, image.data(), image.size(), 4, 4, 16, CropRect{3, 3, 2, 1}),
          "refuse: a rectangle past the right edge");
    check(!cryostudio::cropToRgb(fc.format, image.data(), image.size(), 4, 4, 16, CropRect{0, 0, 0, 2}),
          "refuse: an empty rectangle");
    check(!cryostudio::cropToRgb(fc.format, image.data(), image.size() - 1, 4, 4, 16, crop),
          "refuse: a buffer shorter than the image");
    check(!cryostudio::cropToRgb(fc.format, image.data(), image.size(), 4, 4, 12, crop),
          "refuse: a stride shorter than a row");
    check(!cryostudio::encodePng(std::vector<std::uint8_t>(11), 2, 2), "refuse: rgb of the wrong size");
    check(!cryostudio::encodePng({}, 0, 0), "refuse: an empty image");
    check(!cryostudio::encodePng(std::vector<std::uint8_t>(3u * (cryostudio::kPngMaxSide + 1)),
                                 cryostudio::kPngMaxSide + 1, 1),
          "refuse: a side above kPngMaxSide");
  }

  // ---- the ImGui rectangle to framebuffer pixels (HiDPI scaling, spec 1C "Edge cases") ----
  {
    const auto r1 = cryostudio::cropRectFromUi(10, 20, 30, 40, 1.0f, 1.0f, 100, 100);
    check(r1 && r1->x == 10 && r1->y == 20 && r1->width == 20 && r1->height == 20, "rect: scale 1");
    const auto r15 = cryostudio::cropRectFromUi(10, 20, 30, 40, 1.5f, 1.5f, 100, 100);
    check(r15 && r15->x == 15 && r15->y == 30 && r15->width == 30 && r15->height == 30,
          "rect: scale 1.5 multiplies every edge");
    const auto r125 = cryostudio::cropRectFromUi(10.2f, 0.0f, 20.2f, 8.0f, 1.25f, 1.25f, 100, 100);
    check(r125 && r125->x == 12 && r125->width == 14 && r125->height == 10,
          "rect: scale 1.25 keeps partly covered texels (floor the minimum, ceil the maximum)");
    const auto clamped = cryostudio::cropRectFromUi(-5, -5, 500, 500, 1.0f, 1.0f, 64, 48);
    check(clamped && clamped->x == 0 && clamped->y == 0 && clamped->width == 64 && clamped->height == 48,
          "rect: clamped to the framebuffer");
    check(!cryostudio::cropRectFromUi(70, 10, 90, 20, 1.0f, 1.0f, 64, 48), "rect: outside is empty");
    check(!cryostudio::cropRectFromUi(10, 10, 10, 20, 1.0f, 1.0f, 64, 48), "rect: zero width is empty");
  }

  if (failures != 0) {
    std::fprintf(stderr, "png_write_test: %d failure(s)\n", failures);
    return 1;
  }
  std::printf("png_write_test: all checks passed\n");
  return 0;
}
