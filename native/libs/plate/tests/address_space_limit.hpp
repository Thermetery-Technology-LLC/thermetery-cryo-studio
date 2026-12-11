#pragma once
// Test helper (E19 no-cap): run a callable with the process address space limited to its
// current size plus a margin, so an allocation larger than the margin throws std::bad_alloc.
// It proves that a refusal comes BEFORE a large allocation: with the limit set, a call that
// allocated first would throw instead of returning its refusal. Linux only; elsewhere the
// callable is not run and the helper returns false.
#include <cstdint>
#include <new>

#ifdef __linux__
#include <sys/resource.h>
#include <unistd.h>

#include <fstream>
#endif

namespace cryo::testing {

/// Returns true when the limit was set and fn ran without std::bad_alloc; false when the limit
/// could not be set (fn not run). Sets *threw when fn threw std::bad_alloc.
template <class Fn>
bool runUnderAddressSpaceLimit(std::uint64_t marginBytes, Fn&& fn, bool* threw) {
  *threw = false;
#ifdef __linux__
  std::ifstream statm("/proc/self/statm");
  std::uint64_t pages = 0;
  if (!(statm >> pages)) return false;
  const long pageSize = sysconf(_SC_PAGESIZE);
  if (pageSize <= 0) return false;
  rlimit old{};
  if (getrlimit(RLIMIT_AS, &old) != 0) return false;
  rlimit limited = old;
  limited.rlim_cur = static_cast<rlim_t>(pages * static_cast<std::uint64_t>(pageSize) + marginBytes);
  if (old.rlim_max != RLIM_INFINITY && limited.rlim_cur > old.rlim_max) return false;
  if (setrlimit(RLIMIT_AS, &limited) != 0) return false;
  try {
    fn();
  } catch (const std::bad_alloc&) {
    *threw = true;
  }
  setrlimit(RLIMIT_AS, &old);
  return true;
#else
  (void)marginBytes;
  (void)fn;
  return false;
#endif
}

}  // namespace cryo::testing
