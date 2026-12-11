// ============================================================================================
// cryo/app/host_memory.hpp — the per-run host memory budget of this machine.
//
// The no-cap ruling (2026-12-11) refuses a Uniform run only when the hardware cannot take it.
// The engine (simprep::preparePlate) checks its memory estimate against a budget it is GIVEN
// (PlateSimInput::hostMemoryBudgetBytes); nothing in libs/plate reads the machine. This is
// where the machine is read, once, by the app and the solving CLIs.
//
// The budget is installed physical memory less a reserve for the OS, the desktop and the
// window's retained results:
//
//   B = P - max(2 GiB, P / 8)
//
// Physical, not available, memory, so one machine always answers the same way.
// CRYO_HOST_MEMORY_BYTES=<digits> sets B exactly (how tests inject it); "off" disables the
// admission. The environment is read once per process and latched.
// ============================================================================================
#pragma once

#include <cstdint>
#include <optional>

namespace cryo::app {

/// CRYO_HOST_MEMORY_BYTES, parsed.
struct HostMemoryOverride {
  enum class Kind {
    Unset,   ///< absent, empty, junk, zero or overflow: use the machine's figure
    Off,     ///< "off": no memory admission
    Budget,  ///< digits only, > 0: the per-run budget in bytes
  };
  Kind kind = Kind::Unset;
  std::uint64_t bytes = 0;  ///< the budget when kind == Budget, else 0
};

/// Pure. Digits only and > 0 give Budget; exactly "off" gives Off; anything else gives Unset.
HostMemoryOverride parseHostMemoryOverride(const char* value);

/// Installed physical memory in bytes: sysconf(_SC_PHYS_PAGES) * sysconf(_SC_PAGESIZE) on POSIX,
/// GlobalMemoryStatusEx ullTotalPhys on Windows. nullopt when the OS does not answer.
std::optional<std::uint64_t> hostPhysicalMemoryBytes();

/// B = P - max(2 GiB, P / 8), and 0 when the reserve is at least P.
std::uint64_t hostRunBudget(std::uint64_t physicalBytes);

/// The budget of one run on this machine: the CRYO_HOST_MEMORY_BYTES override when it is set,
/// nullopt when it is "off" or when physical memory cannot be read, otherwise
/// hostRunBudget(hostPhysicalMemoryBytes()). Read once and latched for the process.
std::optional<std::uint64_t> hostRunBudgetFromEnvironment();

}  // namespace cryo::app
