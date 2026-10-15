#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>

#include "thread_pool.hpp"

namespace cryo::conduction {

// Size-based scheduling only: no timings or numerical values participate in this policy.
// Keep small grids off a large wake-all pool; SMT does not add bandwidth on the reference
// 32-core workstation. Explicit requests remain available for other machines and profiling.
inline unsigned automaticCpuThreadCount(int64_t activeCells, unsigned available) {
  constexpr int64_t kCellsPerWorker = 32768;
  constexpr unsigned kAutomaticLimit = 32;
  const unsigned budget = std::min(available > 0 ? available : 1u, kAutomaticLimit);
  if (activeCells <= 0) return 1;
  const int64_t needed = 1 + (activeCells - 1) / kCellsPerWorker;
  if (needed >= budget) return budget;
  // Power-of-two widths divide the fixed 256 reduction blocks evenly. Retain a smaller
  // machine's full available width when that hardware limit is reached.
  unsigned width = 1;
  while (static_cast<int64_t>(width) * 2 <= needed) width *= 2;
  return width;
}

// Reject partial numbers, signs, whitespace, and excessive widths. An invalid environment
// value selects auto rather than turning an otherwise valid physical solve into an error.
inline unsigned parseCpuThreadOverride(const char* value) {
  if (value == nullptr || value[0] == '\0') return 0;
  unsigned result = 0;
  for (const char* p = value; *p != '\0'; ++p) {
    if (*p < '0' || *p > '9') return 0;
    result = result * 10u + static_cast<unsigned>(*p - '0');
    if (result > 256u) return 0;
  }
  return result;
}

inline unsigned cpuThreadEnvironmentOverride() {
  static const unsigned width = parseCpuThreadOverride(std::getenv("CRYO_SOLVER_THREADS"));
  return width;
}

inline unsigned resolveCpuThreadCount(int requested, int64_t activeCells) {
  if (requested > 0) return static_cast<unsigned>(requested);
  if (const unsigned width = cpuThreadEnvironmentOverride(); width > 0) return width;
  return automaticCpuThreadCount(activeCells, ThreadPool::effectiveThreadCount(0));
}

}  // namespace cryo::conduction
