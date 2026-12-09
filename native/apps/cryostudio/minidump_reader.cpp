// ============================================================================================
// minidump_reader.cpp — see minidump_reader.hpp.
// ============================================================================================
#include "minidump_reader.hpp"

#include <algorithm>
#include <cstdint>
#include <functional>

namespace cryostudio::crash {
namespace {

constexpr std::size_t kHeaderSize = 32;
constexpr std::size_t kDirectoryEntrySize = 12;
constexpr std::size_t kStreamCountOffset = 8;
constexpr std::size_t kDirectoryRvaOffset = 12;
constexpr std::size_t kFlagsOffset = 24;

constexpr std::uint32_t kThreadListStream = 3;
constexpr std::uint32_t kModuleListStream = 4;
constexpr std::uint32_t kMemoryListStream = 5;
constexpr std::uint32_t kExceptionStream = 6;
constexpr std::uint32_t kSystemInfoStream = 7;

// Little-endian reads. The caller has checked that [offset, offset + width) lies in `bytes`.
std::uint32_t readU32(std::span<const unsigned char> bytes, std::size_t offset) {
  std::uint32_t v = 0;
  for (std::size_t i = 0; i < 4; ++i) v |= static_cast<std::uint32_t>(bytes[offset + i]) << (8 * i);
  return v;
}

std::uint64_t readU64(std::span<const unsigned char> bytes, std::size_t offset) {
  std::uint64_t v = 0;
  for (std::size_t i = 0; i < 8; ++i) v |= static_cast<std::uint64_t>(bytes[offset + i]) << (8 * i);
  return v;
}

}  // namespace

MinidumpSummary readMinidumpSummary(std::span<const unsigned char> bytes) {
  MinidumpSummary out;
  if (bytes.size() < kHeaderSize) return out;
  if (bytes[0] != 'M' || bytes[1] != 'D' || bytes[2] != 'M' || bytes[3] != 'P') return out;
  const std::uint32_t count = readU32(bytes, kStreamCountOffset);
  const std::uint32_t rva = readU32(bytes, kDirectoryRvaOffset);
  if (count == 0) return out;
  // The directory is [rva, rva + count * 12). Compared by division, so no sum or product can
  // wrap, whatever the width of std::size_t and whatever count the buffer claims.
  if (rva > bytes.size()) return out;
  const std::size_t room = bytes.size() - rva;
  if (count > room / kDirectoryEntrySize) return out;

  out.flags = readU64(bytes, kFlagsOffset);
  out.streamCount = count;
  for (std::uint32_t i = 0; i < count; ++i) {
    const std::size_t entry = static_cast<std::size_t>(rva) + std::size_t{i} * kDirectoryEntrySize;
    switch (readU32(bytes, entry)) {
      case kThreadListStream: out.hasThreadList = true; break;
      case kModuleListStream: out.hasModuleList = true; break;
      case kMemoryListStream: out.hasMemoryList = true; break;
      case kExceptionStream: out.hasException = true; break;
      case kSystemInfoStream: out.hasSystemInfo = true; break;
      default: break;  // other stream types are ignored, as the documentation asks
    }
  }
  out.valid = true;
  return out;
}

bool containsBytes(std::span<const unsigned char> haystack, std::span<const unsigned char> needle) {
  if (needle.empty()) return true;
  if (needle.size() > haystack.size()) return false;
  const auto it = std::search(haystack.begin(), haystack.end(),
                              std::boyer_moore_horspool_searcher(needle.begin(), needle.end()));
  return it != haystack.end();
}

}  // namespace cryostudio::crash
