#include "cryo/app/host_memory.hpp"

#include <cstdlib>
#include <cstring>
#include <limits>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace cryo::app {

HostMemoryOverride parseHostMemoryOverride(const char* value) {
  HostMemoryOverride out;
  if (value == nullptr || value[0] == '\0') return out;
  if (std::strcmp(value, "off") == 0) {
    out.kind = HostMemoryOverride::Kind::Off;
    return out;
  }
  constexpr std::uint64_t kMax = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t result = 0;
  for (const char* p = value; *p != '\0'; ++p) {
    if (*p < '0' || *p > '9') return out;
    const auto digit = static_cast<std::uint64_t>(*p - '0');
    if (result > (kMax - digit) / 10) return out;  // overflow
    result = result * 10 + digit;
  }
  if (result == 0) return out;
  out.kind = HostMemoryOverride::Kind::Budget;
  out.bytes = result;
  return out;
}

std::optional<std::uint64_t> hostPhysicalMemoryBytes() {
#ifdef _WIN32
  MEMORYSTATUSEX status{};
  status.dwLength = sizeof(status);
  if (!GlobalMemoryStatusEx(&status)) return std::nullopt;
  return static_cast<std::uint64_t>(status.ullTotalPhys);
#else
  const long pages = sysconf(_SC_PHYS_PAGES);
  const long pageSize = sysconf(_SC_PAGESIZE);
  if (pages <= 0 || pageSize <= 0) return std::nullopt;
  const auto p = static_cast<std::uint64_t>(pages);
  const auto s = static_cast<std::uint64_t>(pageSize);
  if (p > std::numeric_limits<std::uint64_t>::max() / s) return std::numeric_limits<std::uint64_t>::max();
  return p * s;
#endif
}

std::uint64_t hostRunBudget(std::uint64_t physicalBytes) {
  constexpr std::uint64_t kFloor = 2ull * 1024 * 1024 * 1024;
  const std::uint64_t eighth = physicalBytes / 8;
  const std::uint64_t reserve = eighth > kFloor ? eighth : kFloor;
  return physicalBytes > reserve ? physicalBytes - reserve : 0;
}

std::optional<std::uint64_t> hostRunBudgetFromEnvironment() {
  static const std::optional<std::uint64_t> budget = []() -> std::optional<std::uint64_t> {
    const HostMemoryOverride o = parseHostMemoryOverride(std::getenv("CRYO_HOST_MEMORY_BYTES"));
    if (o.kind == HostMemoryOverride::Kind::Budget) return o.bytes;
    if (o.kind == HostMemoryOverride::Kind::Off) return std::nullopt;
    const std::optional<std::uint64_t> physical = hostPhysicalMemoryBytes();
    if (!physical) return std::nullopt;
    return hostRunBudget(*physical);
  }();
  return budget;
}

}  // namespace cryo::app
