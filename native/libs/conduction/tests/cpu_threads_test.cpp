#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "cpu_threads.hpp"
#include "cryo/conduction.hpp"
#include "default_threads_backend.hpp"
#include "golden.hpp"

using namespace cryo::conduction;
using cryo::testing::check;

namespace {

// E19 no-cap: the memory calls of ConductionBackend reach a wrapped backend.
class SpyBackend final : public ConductionBackend {
 public:
  ConductionSolution solve(const ConductionProblem&, int) override { return {}; }
  const char* kind() const override { return "spy"; }
  const std::string& fallbackReason() const override { return reason_; }
  void setHostHeadroom(std::optional<std::uint64_t> bytes) override { headrooms.push_back(bytes); }
  std::uint64_t retainedHostBytes() const override { return 777; }
  void releaseRetained() override { ++releases; }
  std::vector<std::optional<std::uint64_t>> headrooms;
  int releases = 0;

 private:
  std::string reason_;
};

void wrapperForwardsMemoryCalls() {
  auto spy = std::make_unique<SpyBackend>();
  SpyBackend* raw = spy.get();
  const std::unique_ptr<ConductionBackend> wrapped = wrapWithDefaultThreads(std::move(spy), 3);
  wrapped->setHostHeadroom(std::uint64_t{123});
  wrapped->setHostHeadroom(std::nullopt);
  check(raw->headrooms.size() == 2 && raw->headrooms[0] == std::optional<std::uint64_t>(123) &&
            !raw->headrooms[1].has_value(),
        "the default-width wrapper forwards setHostHeadroom");
  check(wrapped->retainedHostBytes() == 777, "the default-width wrapper forwards retainedHostBytes");
  wrapped->releaseRetained();
  check(raw->releases == 1, "the default-width wrapper forwards releaseRetained");
}

}  // namespace

int main(int argc, char**) {
  wrapperForwardsMemoryCalls();
  check(automaticCpuThreadCount(1, 64) == 1, "one unknown stays serial");
  check(automaticCpuThreadCount(8192, 2) == 1, "8k jobs avoid two-worker dispatch overhead");
  check(automaticCpuThreadCount(8192, 64) == 1, "8k jobs stay serial on larger machines too");
  check(automaticCpuThreadCount(16383, 64) == 1, "small pools remain inactive below their work threshold");
  check(automaticCpuThreadCount(16384, 64) == 4, "sufficient work admits a bounded four-worker pool");
  check(automaticCpuThreadCount(16384, 2) == 2, "the activation threshold respects two-CPU machines");
  check(automaticCpuThreadCount(32000, 4) == 4, "a small multicore grid uses all four available CPUs");
  check(automaticCpuThreadCount(32000, 2) == 2, "small pools respect two-CPU machines");
  check(automaticCpuThreadCount(16384, 3) == 3, "small pools retain a non-power-of-two hardware cap");
  check(automaticCpuThreadCount(32768, 64) == 4, "small grids avoid a large wake-all pool");
  check(automaticCpuThreadCount(229376, 64) == 4, "fine tier does not expand beyond four workers");
  check(automaticCpuThreadCount(229377, 64) == 8, "coarse tier expands the pool for larger grids");
  check(automaticCpuThreadCount(500000, 64) == 16, "500k uses sixteen workers on 64-thread host");
  check(automaticCpuThreadCount(600000, 64) == 16, "default solid cap uses balanced reduction blocks");
  check(automaticCpuThreadCount(4000000, 20) == 20, "hardware limit remains available");
  check(automaticCpuThreadCount(4000000, 64) == 32, "large grids cap automatic width at 32");
  check(automaticCpuThreadCount(16000000, 8) == 8, "available logical CPUs cap auto width");
  check(automaticCpuThreadCount(500000, 0) == 1, "unknown hardware count stays valid");
  // The two tiers must meet monotonically, including unavailable, serial, and uneven CPU caps.
  constexpr int64_t sizes[] = {-1, 0, 1, 4095, 4096, 8191, 8192, 12287, 12288, 16383,
                              16384, 32767, 32768, 32769, 65536, 131072, 131073, 163840,
                              163841, 196608, 196609, 229376, 229377,
                              360448, 360449, 491520, 491521, 500000, 600000, 622592, 622593,
                              1015808, 1015809, 4000000, 16000000,
                              std::numeric_limits<int64_t>::max()};
  for (unsigned available : {0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 12u, 20u, 64u}) {
    unsigned previous = 1;
    bool monotonicAndBounded = true;
    for (const int64_t cells : sizes) {
      const unsigned width = automaticCpuThreadCount(cells, available);
      monotonicAndBounded = monotonicAndBounded && width >= previous && width >= 1 &&
                            width <= std::min(available > 0 ? available : 1u, 32u);
      previous = width;
    }
    check(monotonicAndBounded,
          "automatic widths stay monotonic and within CPU budget " + std::to_string(available));
    check(automaticCpuThreadCount(std::numeric_limits<int64_t>::max(), available) ==
              std::min(available > 0 ? available : 1u, 32u),
          "large grids reach CPU budget " + std::to_string(available));
  }
  check(parseCpuThreadOverride("8") == 8 && parseCpuThreadOverride("256") == 256,
        "environment accepts supported explicit widths");
  for (const char* invalid : {"", "0", "-1", "+8", "8x", "8 ", " 8", "257", "99999999999"})
    check(parseCpuThreadOverride(invalid) == 0, std::string("auto for invalid override: ") + invalid);
  check(resolveCpuThreadCount(7, 1) == 7, "explicit call width overrides automatic grain");
  if (argc > 1) {
    check(resolveCpuThreadCount(0, 1) == 5, "environment overrides automatic sizing");
#ifdef _WIN32
    _putenv("CRYO_SOLVER_THREADS=7");
#else
    setenv("CRYO_SOLVER_THREADS", "7", 1);
#endif
    check(resolveCpuThreadCount(0, 1) == 5, "environment width is latched on first use");
    check(resolveCpuThreadCount(9, 1) == 9, "positive call still overrides latched environment");
  }

  // A real solve verifies that configured factory widths are consumed, not merely displayed.
  // A positive solve override changes the retained pool and a default call returns to its budget.
  ConductionProblem p;
  p.nx = 1; p.ny = 1; p.nz = 4; p.dx = 1e-3; p.k = 390;
  p.solid = freezeMask(std::vector<uint8_t>(4, 1));
  p.robin.push_back({3, 5000, 250});
  p.neumann.push_back({0, 1.0});
  p.tolerance = 1e-10;
  const auto reference = solveConduction(p, 1);
  const std::string unavailableDevice = "unavailable-device-for-test";
  const auto fallback = makeConductionBackend(BackendPreference::Gpu, 3, unavailableDevice);
  check(std::string(fallback->kind()) == "cpu" &&
            fallback->fallbackReason().find(unavailableDevice) != std::string::npos,
        "missing compute device falls back to CPU and identifies the requested device");
  check(fallback->solve(p).ok && fallback->describe().find("3 threads") != std::string::npos,
        "device fallback preserves the configured CPU thread budget");
  if (fallback->fallbackReason().find("built without Vulkan") != std::string::npos)
    check(listConductionDevices().empty(), "CPU-only builds report an empty compute-device list");
  auto backend = makeConductionBackend(BackendPreference::Cpu, 3);
  for (int requested : {0, 8, 0}) {
    const auto actual = backend->solve(p, requested);
    check(actual.ok && reference.ok, "configured CPU backend converges");
    check(actual.T.size() == reference.T.size() &&
              std::memcmp(actual.T.data(), reference.T.data(), actual.T.size() * sizeof(double)) == 0,
          "thread budget preserves the field bytes");
    const int expected = requested > 0 ? requested : 3;
    check(backend->describe().find(std::to_string(expected) + " threads") != std::string::npos,
          "configured or explicit width is the effective width");
  }
  return cryo::testing::exitCode();
}
