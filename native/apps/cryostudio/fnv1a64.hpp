// ============================================================================================
// fnv1a64.hpp — the app's ONE FNV-1a 64-bit implementation (E17 1C.1).
//
// Hoisted from workshop_cli.cpp (its mesh-buffer pin, output unchanged) so the export input hash
// (submission_fingerprint), the Workshop dump pins and spec 2E's run records share one
// definition. Offset basis 14695981039346656037, prime 1099511628211, bytes in order; the hex
// form is 16 lowercase digits.
//
// NOT used by transient_cli.cpp: its fieldHash / gamma-regime hashes start from the TRUNCATED
// basis 1469598103934665603 and are pinned by the E9 byte-replay goldens, so they must not switch.
// ============================================================================================
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

namespace cryostudio {

/// Streaming FNV-1a 64: feed byte ranges in order; value()/hex() read the running hash.
class Fnv1a64 {
 public:
  static constexpr uint64_t kOffsetBasis = 14695981039346656037ULL;
  static constexpr uint64_t kPrime = 1099511628211ULL;

  void update(const void* data, std::size_t bytes) {
    const auto* p = static_cast<const unsigned char*>(data);
    for (std::size_t i = 0; i < bytes; i++) {
      h_ ^= static_cast<uint64_t>(p[i]);
      h_ *= kPrime;
    }
  }
  void update(std::string_view text) { update(text.data(), text.size()); }

  uint64_t value() const { return h_; }
  std::string hex() const {
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h_));
    return std::string(buf);
  }

 private:
  uint64_t h_{kOffsetBasis};
};

/// One-shot FNV-1a 64 of a byte string.
inline uint64_t fnv1a64(std::string_view text) {
  Fnv1a64 h;
  h.update(text);
  return h.value();
}

/// FNV-1a 64 over raw bytes → 16 lowercase hex digits (the workshop mesh-buffer pin).
inline std::string fnv1a64Hex(const void* data, std::size_t bytes) {
  Fnv1a64 h;
  h.update(data, bytes);
  return h.hex();
}

}  // namespace cryostudio
