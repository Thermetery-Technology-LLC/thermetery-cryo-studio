#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>

#include "thread_pool.hpp"

namespace cryo::conduction {

// Size-based scheduling only: no timings or numerical values participate in this policy.
// A small pool can amortize dispatches before a large wake-all pool becomes worthwhile.
// Admit it only after enough total work, then retain the coarse policy for wider workloads.
// Explicit requests remain available for other machines and profiling.
inline unsigned automaticCpuThreadCount(int64_t activeCells, unsigned available) {
  constexpr int64_t kSmallPoolMinimumCells = 16384;
  constexpr unsigned kSmallPoolLimit = 4;
  constexpr int64_t kCellsPerWorker = 32768;
  constexpr unsigned kAutomaticLimit = 32;
  const unsigned budget = std::min(available > 0 ? available : 1u, kAutomaticLimit);
  if (activeCells <= 0) return 1;
  // Power-of-two widths divide the fixed 256 reduction blocks evenly. Retain a smaller
  // machine's full available width when that hardware limit is reached.
  const auto balancedWidth = [](int64_t needed, unsigned limit) {
    if (needed >= limit) return limit;
    unsigned width = 1;
    while (static_cast<int64_t>(width) * 2 <= needed) width *= 2;
    return width;
  };
  // The same activation threshold keeps both two- and four-CPU tiny jobs off a wake-all pool.
  const unsigned smallWidth = activeCells >= kSmallPoolMinimumCells
                                  ? std::min(budget, kSmallPoolLimit)
                                  : 1u;
  const unsigned coarseWidth =
      balancedWidth(1 + (activeCells - 1) / kCellsPerWorker, budget);
  return std::max(smallWidth, coarseWidth);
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
