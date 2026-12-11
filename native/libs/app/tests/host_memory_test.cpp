// app::host_memory and app::host_memory_environment — the per-run host memory budget.
#include <cstdint>
#include <cstdlib>
#include <string>

#include "cryo/app/host_memory.hpp"
#include "golden.hpp"

using cryo::app::HostMemoryOverride;
using cryo::app::hostPhysicalMemoryBytes;
using cryo::app::hostRunBudget;
using cryo::app::hostRunBudgetFromEnvironment;
using cryo::app::parseHostMemoryOverride;
using cryo::testing::check;

namespace {

bool unset(const char* v) {
  const HostMemoryOverride o = parseHostMemoryOverride(v);
  return o.kind == HostMemoryOverride::Kind::Unset && o.bytes == 0;
}

void setOverride(const char* value) {
#ifdef _WIN32
  _putenv_s("CRYO_HOST_MEMORY_BYTES", value);
#else
  setenv("CRYO_HOST_MEMORY_BYTES", value, 1);
#endif
}

}  // namespace

int main(int argc, char** argv) {
  constexpr std::uint64_t kGiB = 1024ull * 1024 * 1024;

  if (argc > 1 && std::string(argv[1]) == "--environment") {
    // Registered with ENVIRONMENT CRYO_HOST_MEMORY_BYTES=12345.
    const auto first = hostRunBudgetFromEnvironment();
    check(first && *first == 12345, "the override sets the budget exactly",
          first ? std::to_string(*first) : std::string("nullopt"));
    setOverride("off");
    const auto second = hostRunBudgetFromEnvironment();
    check(second && *second == 12345, "the override is latched on first use",
          second ? std::to_string(*second) : std::string("nullopt"));
    return cryo::testing::exitCode();
  }

  // ---- the parser --------------------------------------------------------------------------
  check(unset(nullptr), "absent is unset");
  for (const char* junk : {"", "abc", "0", "-5", "12x", "+5", " 5", "5 ", "OFF", "off ",
                           "18446744073709551616", "123456789012345678901"})
    check(unset(junk), std::string("unset for: '") + junk + "'");
  {
    const HostMemoryOverride off = parseHostMemoryOverride("off");
    check(off.kind == HostMemoryOverride::Kind::Off, "'off' disables the admission");
    const HostMemoryOverride mib = parseHostMemoryOverride("1048576");
    check(mib.kind == HostMemoryOverride::Kind::Budget && mib.bytes == 1'048'576, "'1048576' is 1,048,576");
    const HostMemoryOverride one = parseHostMemoryOverride("1");
    check(one.kind == HostMemoryOverride::Kind::Budget && one.bytes == 1, "'1' is 1");
    const HostMemoryOverride max = parseHostMemoryOverride("18446744073709551615");
    check(max.kind == HostMemoryOverride::Kind::Budget && max.bytes == 18'446'744'073'709'551'615ull,
          "the largest std::uint64_t parses");
  }

  // ---- the budget rule ---------------------------------------------------------------------
  check(hostRunBudget(34'190'692'352ull) == 29'916'855'808ull, "i9-10900K: P - P/8",
        std::to_string(hostRunBudget(34'190'692'352ull)));
  check(hostRunBudget(130'663'821'312ull) == 114'330'843'648ull, "DGX Spark: P - P/8",
        std::to_string(hostRunBudget(130'663'821'312ull)));
  check(hostRunBudget(8 * kGiB) == 6 * kGiB, "8 GiB: the 2 GiB floor binds",
        std::to_string(hostRunBudget(8 * kGiB)));
  check(hostRunBudget(16 * kGiB) == 14 * kGiB, "16 GiB: floor and P/8 meet");
  check(hostRunBudget(2 * kGiB) == 0 && hostRunBudget(1024) == 0 && hostRunBudget(0) == 0,
        "no budget at or below the reserve");

  // ---- the OS read: present and nonzero (its value is not asserted) ------------------------
  const auto physical = hostPhysicalMemoryBytes();
  check(physical && *physical > 0, "physical memory reads on this OS");
  if (std::getenv("CRYO_HOST_MEMORY_BYTES") == nullptr && physical) {
    const auto budget = hostRunBudgetFromEnvironment();
    check(budget && *budget == hostRunBudget(*physical), "with no override the budget is the machine's");
  }
  return cryo::testing::exitCode();
}
