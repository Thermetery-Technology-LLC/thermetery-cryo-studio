#include <cstdint>
#include <cstring>
#include <string>

#include "cpu_threads.hpp"
#include "cryo/conduction.hpp"
#include "golden.hpp"

using namespace cryo::conduction;
using cryo::testing::check;

int main(int argc, char**) {
  check(automaticCpuThreadCount(1, 64) == 1, "one unknown stays serial");
  check(automaticCpuThreadCount(32768, 64) == 1, "one worker at grain boundary");
  check(automaticCpuThreadCount(32769, 64) == 2, "next worker above grain boundary");
  check(automaticCpuThreadCount(500000, 64) == 16, "500k uses sixteen workers on 64-thread host");
  check(automaticCpuThreadCount(600000, 64) == 16, "default solid cap uses balanced reduction blocks");
  check(automaticCpuThreadCount(4000000, 20) == 20, "hardware limit remains available");
  check(automaticCpuThreadCount(4000000, 64) == 32, "large grids cap automatic width at 32");
  check(automaticCpuThreadCount(16000000, 8) == 8, "available logical CPUs cap auto width");
  check(automaticCpuThreadCount(500000, 0) == 1, "unknown hardware count stays valid");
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
